#include "MistralWindow.h"
#include "WorkspaceStyle.h"
#include <QBuffer>
#include <QComboBox>
#include <QCryptographicHash>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace helios {
namespace {
// The analyst-facing instruction. The JSON contract is what makes a box usable;
// the prose fallback keeps an unstructured answer readable instead of lost.
QString requestPrompt(const QString &target) {
  return QStringLiteral(
             "You are assisting a geospatial analyst reviewing one satellite image display "
             "preview. The analyst is looking for: %1\n"
             "Report only what is visible in this image. Never infer a location, a count or an "
             "asset that the pixels do not show, and say so when the preview is too coarse to "
             "decide.\n"
             "Answer with one JSON object and no other text:\n"
             "{\"summary\": \"...\", \"objects\": [{\"label\": \"...\", \"box\": [x0, y0, x1, "
             "y1], \"confidence\": 0.0, \"note\": \"...\"}]}\n"
             "Box coordinates are normalized to 0..1 with the origin at the top-left corner of "
             "the image. Use an empty objects array when nothing can be localized. Keep the "
             "summary and every note short. A confidence is your own estimate, not a measured "
             "probability.")
      .arg(target);
}
QByteArray hash(const QByteArray &bytes) {
  return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}
} // namespace

MistralWindow::MistralWindow(const QString &profile, bool online, QWidget *parent)
    : QMainWindow(parent), profile_(profile), online_(online), client_(this) {
  setWindowTitle("Cloud vision analysis · Mistral");
  resize(1080, 720);
  auto *body = new QWidget(this);
  auto *columns = new QHBoxLayout(body);
  auto *controls = new QWidget;
  auto *layout = new QVBoxLayout(controls);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(12);
  design::heading(layout, "ANALYST ASSISTANCE", "Cloud image analysis", "Mistral vision");
  columns->addWidget(controls, 3);
  auto *review = new QWidget;
  auto *reviewLayout = new QVBoxLayout(review);
  reviewLayout->setContentsMargins(0, 0, 0, 0);
  review->setMinimumWidth(260);
  columns->addWidget(review, 2);
  auto *disclosure =
      new QLabel("Describe what to look for and send the linked optical preview to a Mistral "
                 "vision model. Nothing is uploaded until you press Analyze. The preview and your "
                 "question leave this computer; the key stays in the operating-system credential "
                 "store. Answers are model judgement, not validated detections: check every box "
                 "against the source image before recording an observation.");
  disclosure->setWordWrap(true);
  disclosure->setProperty("role", "secondary");
  layout->addWidget(disclosure);
  source_ = new QLabel("Select linked optical evidence from Mission Control.");
  source_->setWordWrap(true);
  layout->addWidget(source_);
  auto *form = new QFormLayout;
  auto *keyRow = new QWidget;
  auto *keyLayout = new QHBoxLayout(keyRow);
  keyLayout->setContentsMargins(0, 0, 0, 0);
  key_ = new QLineEdit;
  key_->setEchoMode(QLineEdit::Password);
  key_->setPlaceholderText("Paste a Mistral API key");
  key_->setObjectName("mistralKey");
  saveKey_ = new QPushButton("Save key");
  forgetKey_ = new QPushButton("Forget key");
  saveKey_->setObjectName("mistralSaveKey");
  forgetKey_->setObjectName("mistralForgetKey");
  keyLayout->addWidget(key_);
  keyLayout->addWidget(saveKey_);
  keyLayout->addWidget(forgetKey_);
  keyState_ = new QLabel(
      "A saved key is read from the operating-system credential store when this window opens. "
      "Create one at console.mistral.ai, then choose Save key.");
  keyState_->setWordWrap(true);
  keyState_->setObjectName("mistralKeyState");
  keyState_->setProperty("role", "secondary");
  auto *keyColumn = new QWidget;
  auto *keyStack = new QVBoxLayout(keyColumn);
  keyStack->setContentsMargins(0, 0, 0, 0);
  keyStack->addWidget(keyRow);
  keyStack->addWidget(keyState_);
  form->addRow("API key", keyColumn);
  model_ = new QComboBox;
  model_->setEditable(true);
  model_->addItems(mistralModels());
  model_->setCurrentText(QSettings(profile_ + "/mistral.ini", QSettings::IniFormat)
                             .value("mistral/model", mistralDefaultModel())
                             .toString());
  model_->setObjectName("mistralModel");
  form->addRow("Model", model_);
  target_ = new QLineEdit(QSettings(profile_ + "/mistral.ini", QSettings::IniFormat)
                              .value("mistral/target", "ships, docks and cranes")
                              .toString());
  target_->setPlaceholderText("ships, radars, antennas, trenches…");
  target_->setObjectName("mistralTarget");
  form->addRow("Look for", target_);
  layout->addLayout(form);
  auto *actions = new QHBoxLayout;
  analyze_ = new QPushButton("Analyze preview");
  cancel_ = new QPushButton("Cancel request");
  analyze_->setObjectName("mistralAnalyze");
  cancel_->setObjectName("mistralCancel");
  actions->addWidget(analyze_);
  actions->addWidget(cancel_);
  actions->addStretch();
  layout->addLayout(actions);
  status_ = new QLabel(
      "Save a Mistral key, pick a target and analyze a linked optical preview. Analysis needs "
      "network access; Helios never uploads a preview on its own.");
  status_->setWordWrap(true);
  status_->setObjectName("mistralStatus");
  layout->addWidget(status_);
  proposals_ = new QListWidget;
  proposals_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  proposals_->setObjectName("mistralProposals");
  layout->addWidget(proposals_);
  accept_ = new QPushButton("Add as an unreviewed observation");
  accept_->setObjectName("mistralAccept");
  layout->addWidget(accept_);
  previewCaption_ = new QLabel("Analyzed preview · model boxes are estimates");
  previewCaption_->setWordWrap(true);
  reviewLayout->addWidget(previewCaption_);
  preview_ = new QLabel("The uploaded preview and the model's boxes will appear here.");
  preview_->setMinimumHeight(220);
  preview_->setAlignment(Qt::AlignCenter);
  preview_->setObjectName("mistralPreview");
  reviewLayout->addWidget(preview_);
  reviewLayout->addWidget(design::label("MODEL ANSWER", "kicker"));
  analysis_ = new QPlainTextEdit;
  analysis_->setReadOnly(true);
  analysis_->setObjectName("mistralAnalysis");
  reviewLayout->addWidget(analysis_, 1);
  setCentralWidget(body);
  if (!online_)
    status_->setText("Helios is running offline. Cloud analysis is unavailable until the "
                     "application is started with network access.");
  connect(analyze_, &QPushButton::clicked, this, &MistralWindow::start);
  connect(cancel_, &QPushButton::clicked, this, &MistralWindow::cancel);
  connect(saveKey_, &QPushButton::clicked, this, [this] { storeKey(false); });
  connect(forgetKey_, &QPushButton::clicked, this, [this] { storeKey(true); });
  connect(proposals_, &QListWidget::itemSelectionChanged, this, &MistralWindow::refresh);
  connect(&client_, &MistralClient::changed, this, &MistralWindow::refresh);
  connect(
      &client_, &MistralClient::completed, this,
      [this](const QByteArray &response, const QString &error) {
        if (!error.isEmpty()) {
          status_->setText(error);
          analysis_->clear();
          proposals_->clear();
          analyzedImage_ = {};
          preview_->setPixmap({});
          preview_->setText("The request did not produce an answer.");
          refresh();
          return;
        }
        analyzedResponseSHA256_ = hash(response);
        QString parseError;
        const auto answer = mistralAnswer(response, &parseError);
        if (!parseError.isEmpty()) {
          status_->setText(parseError);
          analysis_->clear();
          proposals_->clear();
          refresh();
          return;
        }
        showAnalysis(answer, QString{});
        if (answer.objects.isEmpty()) {
          status_->setText(
              answer.structured
                  ? "The model reported no localizable object for this target. The answer text "
                    "is retained; nothing can be added as an observation."
                  : "The model answered without the requested boxes. The text is retained; "
                    "nothing can be added as an observation.");
          refresh();
          return;
        }
        MistralContext context;
        context.missionID = runMissionID_;
        context.evidenceID = runEvidenceID_;
        context.model = runModel_;
        context.bounds = runBounds_;
        context.pixels = analyzedPixels_;
        context.sourceSHA256 = analyzedSHA256_;
        context.contractSHA256 = analyzedContractSHA256_;
        context.responseSHA256 = analyzedResponseSHA256_;
        context.observedAt = runObservedAt_;
        QString proposalError;
        const auto values = mistralProposals(answer, context, &proposalError);
        if (!proposalError.isEmpty()) {
          status_->setText(proposalError);
          refresh();
          return;
        }
        for (const auto &value : values) {
          const auto proposal = value.toObject();
          const auto score =
              proposal.contains("modelScore")
                  ? QString("%1 model confidence").arg(proposal["modelScore"].toDouble(), 0, 'f', 2)
                  : QString("no confidence reported");
          auto *item = new QListWidgetItem(
              QString("%1 · %2 · %3, %4")
                  .arg(proposal["title"].toString(), score)
                  .arg(proposal["coordinate"].toObject()["latitude"].toDouble(), 0, 'f', 5)
                  .arg(proposal["coordinate"].toObject()["longitude"].toDouble(), 0, 'f', 5),
              proposals_);
          item->setData(Qt::UserRole, proposal);
        }
        status_->setText(
            QString("Model answer received: %1 boxes for “%2”. Review them against the "
                    "uploaded preview and the source image before adding anything.")
                .arg(values.size())
                .arg(mistralTarget(target_->text())));
        refresh();
      });
  connect(&previewLoad_, &QFutureWatcher<MistralPreparedRequest>::finished, this, [this] {
    const auto prepared = previewLoad_.result();
    if (!prepared.error.isEmpty()) {
      status_->setText(prepared.error);
      refresh();
      return;
    }
    analyzedImage_ = prepared.image;
    analyzedPixels_ = prepared.pixels;
    analyzedSHA256_ = prepared.sourceSHA256;
    analyzedContractSHA256_ = prepared.contractSHA256;
    analyzedResponseSHA256_.clear();
    previewCaption_->setText(QString("Uploaded preview · %1 × %2 pixels · red box marks the "
                                     "selected model detection")
                                 .arg(prepared.pixels.width())
                                 .arg(prepared.pixels.height()));
    preview_->setText("Waiting for the model answer…");
    preview_->setPixmap({});
    client_.start(apiKey_, prepared.body);
    refresh();
  });
  connect(&keyLoad_, &QFutureWatcher<CredentialResult>::finished, this, [this] {
    const auto result = keyLoad_.result();
    keyLoaded_ = true;
    if (result.ok && result.found) {
      apiKey_ = result.value;
      keyState_->setText("A saved key was found in " + result.backend +
                         ". Nothing is shown here; replace or forget it below.");
    } else {
      keyState_->setText(result.ok ? "No Mistral key is saved for this account." : result.error);
    }
    refresh();
  });
  refresh();
}
void MistralWindow::showEvent(QShowEvent *event) {
  QMainWindow::showEvent(event);
  if (keyRequested_)
    return;
  keyRequested_ = true;
  keyState_->setText("Reading the operating-system credential store…");
  keyLoad_.setFuture(
      QtConcurrent::run([] { return Credentials::read(mistralCredentialAccount()); }));
}

bool MistralWindow::busy() const {
  return client_.busy() || previewLoad_.isRunning() || keyBusy_ || !pending_.isEmpty();
}
void MistralWindow::setEvidence(const ProductLayer &layer, const QString &evidenceID,
                                const QString &missionID) {
  layer_ = layer;
  evidenceID_ = evidenceID;
  missionID_ = missionID;
  source_->setText(QString("Current linked evidence: %1 · %2 × %3 preview pixels · %4")
                       .arg(layer.label)
                       .arg(layer.pixelSize.width())
                       .arg(layer.pixelSize.height())
                       .arg(layer.resolution > 0
                                ? QString("%1 m source spacing").arg(layer.resolution)
                                : QString("source spacing unknown")));
  refresh();
}
void MistralWindow::invalidateEvidence() {
  evidenceID_.clear();
  missionID_.clear();
  source_->setText("Select linked optical evidence from Mission Control.");
  refresh();
}
void MistralWindow::cancel() {
  client_.cancel();
}
void MistralWindow::storeKey(bool erase) {
  if (keyBusy_)
    return;
  const auto value = key_->text().trimmed();
  if (!erase && !validMistralKey(value)) {
    keyState_->setText("This is not a supported Mistral key shape. It has not been saved.");
    return;
  }
  if (erase && apiKey_.isEmpty()) {
    keyState_->setText("No saved Mistral key was found for this account.");
    return;
  }
  keyBusy_ = true;
  key_->clear();
  saveKey_->setEnabled(false);
  forgetKey_->setEnabled(false);
  keyState_->setText("Updating the operating system credential store…");
  auto *watcher = new QFutureWatcher<CredentialResult>(this);
  connect(watcher, &QFutureWatcher<CredentialResult>::finished, this,
          [this, watcher, value, erase] {
            const auto result = watcher->result();
            watcher->deleteLater();
            keyBusy_ = false;
            keyLoaded_ = true;
            saveKey_->setEnabled(true);
            forgetKey_->setEnabled(true);
            if (!result.ok) {
              keyState_->setText(result.error);
            } else if (erase) {
              apiKey_.clear();
              keyState_->setText("The stored key was removed from " + result.backend + ".");
            } else {
              // Only a confirmed store keeps the key usable for requests.
              apiKey_ = value;
              keyState_->setText("Key saved in " + result.backend + ".");
            }
            refresh();
          });
  watcher->setFuture(QtConcurrent::run([value, erase] {
    return erase ? Credentials::erase(mistralCredentialAccount())
                 : Credentials::save(mistralCredentialAccount(), value);
  }));
  refresh();
}
void MistralWindow::showAnalysis(const MistralAnswer &answer, const QString &note) {
  QString text = answer.text;
  if (!answer.structured)
    text += "\n\nThe model did not return the requested JSON boxes, so only this text is "
            "available.";
  if (!note.isEmpty())
    text += "\n\n" + note;
  analysis_->setPlainText(text);
}
void MistralWindow::resolveProposal(const QString &id, bool saved, const QString &message) {
  pending_.remove(id);
  // A rejected acceptance always explains itself, even when the row is gone.
  if (!saved)
    status_->setText(
        message.isEmpty()
            ? "The detection could not be added. Its source link must still exist in this mission."
            : message);
  for (int i = 0; i < proposals_->count(); ++i) {
    auto *item = proposals_->item(i);
    if (item->data(Qt::UserRole).toJsonObject()["id"] != id)
      continue;
    if (saved) {
      item->setData(Qt::UserRole, QVariant{});
      item->setText(item->text() + " · added as an unreviewed observation");
      item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
    }
  }
  refresh();
}
void MistralWindow::start() {
  if (busy())
    return;
  const auto target = mistralTarget(target_->text());
  if (!online_) {
    status_->setText("Helios is offline; cloud analysis is not available.");
    return;
  }
  if (target.isEmpty()) {
    status_->setText("Describe what to look for before asking the model.");
    return;
  }
  if (!keyLoaded_ || apiKey_.isEmpty()) {
    status_->setText("Save a Mistral API key before requesting an analysis.");
    return;
  }
  if (!validMistralModel(model_->currentText().trimmed())) {
    status_->setText("The selected model identifier is outside the supported contract.");
    return;
  }
  auto settings = QSettings(profile_ + "/mistral.ini", QSettings::IniFormat);
  settings.setValue("mistral/model", model_->currentText().trimmed());
  settings.setValue("mistral/target", target_->text().trimmed());
  runEvidenceID_ = evidenceID_;
  runMissionID_ = missionID_;
  runPreview_ = layer_.preview;
  runManifestHash_ = layer_.manifestHash;
  runBounds_ = layer_.bounds;
  const auto acquiredAt = layer_.missionEvidence()["acquisition"].toObject()["acquiredAt"];
  runObservedAt_ = acquiredAt.isDouble() && acquiredAt.toDouble() > 0 ? acquiredAt.toDouble() : 0;
  proposals_->clear();
  analysis_->clear();
  analyzedImage_ = {};
  analyzedSHA256_.clear();
  analyzedContractSHA256_.clear();
  analyzedResponseSHA256_.clear();
  analyzedPixels_ = {};
  preview_->setPixmap({});
  preview_->setText("Preparing the linked preview…");
  status_->setText("Preparing the preview upload…");
  runModel_ = model_->currentText().trimmed();
  const auto model = runModel_;
  const auto prompt = requestPrompt(target);
  const auto previewPath = layer_.preview;
  previewLoad_.setFuture(QtConcurrent::run([previewPath, model, prompt] {
    MistralPreparedRequest prepared;
    QFile input(previewPath);
    if (!input.open(QIODevice::ReadOnly) || input.size() > 32 * 1024 * 1024) {
      prepared.error = "The linked preview is unavailable or exceeds its size limit.";
      return prepared;
    }
    const auto bytes = input.read(32 * 1024 * 1024 + 1);
    prepared.sourceSHA256 = hash(bytes);
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) {
      prepared.error = "The linked preview could not be opened.";
      return prepared;
    }
    QImageReader reader(&buffer);
    const auto size = reader.size();
    if (size.width() <= 0 || size.height() <= 0 || size.width() > 2048 || size.height() > 2048) {
      prepared.error = "The linked preview is outside the supported display dimensions.";
      return prepared;
    }
    const auto decoded = reader.read();
    QString encodeError;
    const auto jpeg = mistralJPEG(decoded, &prepared.pixels, &encodeError);
    if (!encodeError.isEmpty()) {
      prepared.error = encodeError;
      return prepared;
    }
    prepared.body = mistralRequestBody(model, prompt, jpeg, prepared.pixels);
    if (prepared.body.isEmpty()) {
      prepared.error = "The analysis request fell outside the supported size contract.";
      return prepared;
    }
    prepared.contractSHA256 = hash(QJsonDocument(prepared.body).toJson(QJsonDocument::Compact));
    prepared.image = QImage::fromData(jpeg);
    return prepared;
  }));
  refresh();
}
void MistralWindow::refresh() {
  const bool active = busy();
  analyze_->setEnabled(!active && online_ && keyLoaded_ && !apiKey_.isEmpty() &&
                       !evidenceID_.isEmpty() && !missionID_.isEmpty() &&
                       !target_->text().trimmed().isEmpty());
  cancel_->setEnabled(client_.busy());
  key_->setEnabled(!keyBusy_);
  saveKey_->setEnabled(!keyBusy_);
  forgetKey_->setEnabled(!keyBusy_);
  model_->setEnabled(!active);
  target_->setEnabled(!active);
  accept_->setEnabled(!active && !proposals_->selectedItems().isEmpty() && !missionID_.isEmpty() &&
                      !analyzedImage_.isNull() && missionID_ == runMissionID_ &&
                      evidenceID_ == runEvidenceID_ && layer_.preview == runPreview_ &&
                      layer_.manifestHash == runManifestHash_);
  if (analyzedImage_.isNull())
    return;
  auto image =
      analyzedImage_.scaled(preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  const auto selected = proposals_->selectedItems();
  for (int i = 0; i < proposals_->count(); ++i) {
    const auto proposal = proposals_->item(i)->data(Qt::UserRole).toJsonObject();
    const auto box = proposal["imageBox"].toArray();
    if (box.size() != 4)
      continue;
    const QRectF rectangle(box[0].toDouble() * image.width(), box[1].toDouble() * image.height(),
                           (box[2].toDouble() - box[0].toDouble()) * image.width(),
                           (box[3].toDouble() - box[1].toDouble()) * image.height());
    const bool highlight = selected.contains(proposals_->item(i));
    painter.setPen(QPen(highlight ? QColor(255, 70, 70) : QColor(255, 214, 92), 2));
    painter.drawRect(rectangle);
    if (highlight) {
      painter.drawText(rectangle.adjusted(2, -16, 0, 0), proposal["title"].toString());
    }
  }
  preview_->setPixmap(QPixmap::fromImage(image));
}
} // namespace helios
