#include "Mistral.h"
#include "Missions.h"
#include <QBuffer>
#include <QImage>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace helios {
namespace {
constexpr qsizetype maximumImage = 4 * 1024 * 1024;
constexpr qsizetype maximumBody = 8 * 1024 * 1024;
constexpr qsizetype maximumResponse = 2 * 1024 * 1024;
constexpr int maximumRequestMilliseconds = 180000;
const QUrl endpoint(QStringLiteral("https://api.mistral.ai/v1/chat/completions"));

bool validHash(const QJsonValue &value) {
  static const QRegularExpression sha("^[0-9a-f]{64}$");
  return value.isString() && value.toString().size() == 64 &&
         sha.match(value.toString()).hasMatch();
}
QString compact(const QString &value, int limit) {
  const auto text = value.simplified();
  return text.size() > limit ? text.left(limit) : text;
}
// Provider failures are surfaced without a stack trace, an echoed key or an
// unbounded body.
QString providerMessage(const QByteArray &body) {
  const auto document = QJsonDocument::fromJson(body.left(16384));
  return document.isObject() ? compact(document.object()["message"].toString(), 300) : QString{};
}
} // namespace

QString mistralCredentialAccount() {
  return QStringLiteral("mistral");
}
bool validMistralKey(const QString &key) {
  static const QRegularExpression shape("^[A-Za-z0-9_-]{16,256}$");
  return shape.match(key).hasMatch();
}
QStringList mistralModels() {
  return {QStringLiteral("pixtral-large-latest"), QStringLiteral("pixtral-12b-2409")};
}
QString mistralDefaultModel() {
  return mistralModels().first();
}
bool validMistralModel(const QString &model) {
  static const QRegularExpression name("^[A-Za-z0-9][A-Za-z0-9._-]{1,63}$");
  return name.match(model).hasMatch();
}
QString mistralTarget(const QString &target) {
  return compact(target, 120);
}
QByteArray mistralJPEG(const QImage &preview, QSize *pixels, QString *error) {
  const auto fail = [error](const QString &message) {
    if (error)
      *error = message;
    return QByteArray{};
  };
  if (preview.isNull() || preview.width() <= 0 || preview.height() <= 0 || preview.width() > 4096 ||
      preview.height() > 4096)
    return fail("The selected preview is missing or larger than the supported display image.");
  if (preview.hasAlphaChannel()) {
    // A transparent preview is a no-data mask, not an acquisition: uploading it
    // would invite the model to describe pixels that carry no observation.
    const auto rgba = preview.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < rgba.height(); ++y) {
      const auto *line = reinterpret_cast<const QRgb *>(rgba.constScanLine(y));
      for (int x = 0; x < rgba.width(); ++x)
        if (qAlpha(line[x]) != 255)
          return fail("The selected preview contains transparent or no-data pixels; it cannot be "
                      "analyzed as an acquisition.");
    }
  }
  auto image = preview.convertToFormat(QImage::Format_RGB888);
  if (std::max(image.width(), image.height()) > 1568)
    image = image.scaled(1568, 1568, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                .convertToFormat(QImage::Format_RGB888);
  QByteArray bytes;
  QBuffer buffer(&bytes);
  if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "JPEG", 90) || bytes.isEmpty() ||
      bytes.size() > maximumImage)
    return fail("The selected preview could not be encoded inside the request size limit.");
  if (pixels)
    *pixels = image.size();
  if (error)
    error->clear();
  return bytes;
}
QJsonObject mistralRequestBody(const QString &model, const QString &prompt, const QByteArray &jpeg,
                               QSize pixels) {
  if (!validMistralModel(model) || prompt.trimmed().isEmpty() || prompt.size() > 4096 ||
      jpeg.isEmpty() || jpeg.size() > maximumImage || pixels.width() <= 0 || pixels.height() <= 0)
    return {};
  const QJsonArray content{QJsonObject{{"type", "text"}, {"text", prompt}},
                           QJsonObject{{"type", "image_url"},
                                       {"image_url", QStringLiteral("data:image/jpeg;base64,") +
                                                         QString::fromLatin1(jpeg.toBase64())}}};
  const QJsonObject body{
      {"model", model},
      {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", content}}}},
      {"temperature", 0.0},
      {"max_tokens", 1500}};
  return QJsonDocument(body).toJson(QJsonDocument::Compact).size() > maximumBody ? QJsonObject{}
                                                                                 : body;
}
MistralAnswer mistralAnswer(const QByteArray &response, QString *error) {
  const auto fail = [error](const QString &message) {
    if (error)
      *error = message;
    return MistralAnswer{};
  };
  const auto document = QJsonDocument::fromJson(response);
  if (response.isEmpty() || !document.isObject())
    return fail("The provider did not return a readable chat-completions response.");
  const auto choices = document.object()["choices"].toArray();
  if (choices.isEmpty() || !choices.first().isObject())
    return fail("The provider response contains no assistant message.");
  const auto content = choices.first().toObject()["message"].toObject()["content"];
  QString text;
  if (content.isString()) {
    text = content.toString();
  } else if (content.isArray()) {
    // Some deployments answer with content parts instead of one string.
    for (const auto &part : content.toArray())
      if (part.isObject() && part.toObject()["type"].toString() == "text")
        text += part.toObject()["text"].toString();
  }
  text = text.trimmed();
  if (text.isEmpty())
    return fail("The provider returned an empty analysis.");
  MistralAnswer answer;
  answer.text = text.left(20000);
  const auto open = answer.text.indexOf('{');
  const auto close = answer.text.lastIndexOf('}');
  if (open < 0 || close <= open) {
    if (error)
      error->clear();
    return answer;
  }
  const auto parsed = QJsonDocument::fromJson(answer.text.mid(open, close - open + 1).toUtf8());
  if (!parsed.isObject()) {
    if (error)
      error->clear();
    return answer;
  }
  const auto object = parsed.object();
  const auto boxes = object.contains("objects") ? object["objects"] : object["detections"];
  if (!boxes.isArray()) {
    if (error)
      error->clear();
    return answer;
  }
  answer.structured = true;
  const auto validBox = [](const QJsonValue &value) {
    if (!value.isArray())
      return false;
    const auto box = value.toArray();
    return box.size() == 4 &&
           std::all_of(box.begin(), box.end(),
                       [](const QJsonValue &part) {
                         return part.isDouble() && std::isfinite(part.toDouble()) &&
                                part.toDouble() >= 0 && part.toDouble() <= 1;
                       }) &&
           box[0].toDouble() < box[2].toDouble() && box[1].toDouble() < box[3].toDouble();
  };
  for (const auto &value : boxes.toArray()) {
    if (answer.objects.size() >= 100)
      break;
    const auto entry = value.toObject();
    const auto label = compact(entry["label"].toString(), 120);
    // A detection without a usable label or box is dropped rather than repaired;
    // the model's prose answer already tells the analyst what it described.
    if (!value.isObject() || label.isEmpty() || !validBox(entry["box"]))
      continue;
    QJsonObject detection{{"label", label}, {"box", entry["box"]}};
    const auto confidence = entry["confidence"];
    if (confidence.isDouble() && std::isfinite(confidence.toDouble()) &&
        confidence.toDouble() >= 0 && confidence.toDouble() <= 1)
      detection["confidence"] = confidence;
    const auto note = compact(entry["note"].toString(), 500);
    if (!note.isEmpty())
      detection["note"] = note;
    answer.objects.append(detection);
  }
  if (error)
    error->clear();
  return answer;
}
QJsonArray mistralProposals(const MistralAnswer &answer, const MistralContext &context,
                            QString *error) {
  const auto fail = [error]() {
    if (error)
      *error = "The provider result or its provenance is invalid. No proposals were imported.";
    return QJsonArray{};
  };
  if (!context.bounds.valid() || QUuid(context.missionID).isNull() ||
      QUuid(context.evidenceID).isNull() || context.model.isEmpty() || context.model.size() > 200 ||
      context.pixels.width() <= 0 || context.pixels.height() <= 0 || answer.objects.size() > 100 ||
      !validHash(QString::fromLatin1(context.sourceSHA256)) ||
      !validHash(QString::fromLatin1(context.contractSHA256)) ||
      !validHash(QString::fromLatin1(context.responseSHA256)))
    return fail();
  const auto width = context.bounds.east - context.bounds.west;
  const auto height = context.bounds.north - context.bounds.south;
  QJsonArray proposals;
  for (const auto &value : answer.objects) {
    const auto detection = value.toObject();
    const auto box = detection["box"].toArray();
    if (box.size() != 4 || detection["label"].toString().trimmed().isEmpty())
      return fail();
    const QJsonArray imageBox{box[0].toDouble(), box[1].toDouble(), box[2].toDouble(),
                              box[3].toDouble()};
    const Bounds bounds{context.bounds.west + imageBox[0].toDouble() * width,
                        context.bounds.north - imageBox[3].toDouble() * height,
                        context.bounds.west + imageBox[2].toDouble() * width,
                        context.bounds.north - imageBox[1].toDouble() * height};
    if (!bounds.valid() || bounds.west < context.bounds.west - 1e-8 ||
        bounds.east > context.bounds.east + 1e-8 || bounds.south < context.bounds.south - 1e-8 ||
        bounds.north > context.bounds.north + 1e-8)
      return fail();
    const QJsonArray imagePixelBox{std::round(imageBox[0].toDouble() * context.pixels.width()),
                                   std::round(imageBox[1].toDouble() * context.pixels.height()),
                                   std::round(imageBox[2].toDouble() * context.pixels.width()),
                                   std::round(imageBox[3].toDouble() * context.pixels.height())};
    const auto label = detection["label"].toString();
    QJsonObject proposal{
        {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
        {"title", label},
        {"category", label},
        {"coordinate", bounds.center().json()},
        {"bounds", bounds.json()},
        {"evidenceID", context.evidenceID},
        {"state", "Unreviewed"},
        {"method", "Mistral vision request · " + context.model},
        {"modelName", context.model},
        {"modelBackend", "mistral-vision"},
        {"inputSHA256", QString::fromLatin1(context.sourceSHA256)},
        {"modelContractSHA256", QString::fromLatin1(context.contractSHA256)},
        {"responseSHA256", QString::fromLatin1(context.responseSHA256)},
        {"inputTransform",
         "JPEG display preview; normalized upper-left XYXY; no measured registration"},
        {"imageBox", imageBox},
        {"imagePixelBox", imagePixelBox},
        {"createdAt", foundationNow()},
        {"note", detection["note"].toString()}};
    if (detection.contains("confidence"))
      proposal["modelScore"] = detection["confidence"].toDouble();
    if (context.observedAt > 0)
      proposal["observedAt"] = context.observedAt;
    proposals.append(proposal);
  }
  if (error)
    error->clear();
  return proposals;
}
MistralClient::MistralClient(QObject *parent, QNetworkAccessManager *network)
    : QObject(parent), network_(network ? network : new QNetworkAccessManager(this)) {}
MistralClient::~MistralClient() {
  ++generation_;
  if (reply_)
    reply_->abort();
}
void MistralClient::cancel() {
  ++generation_;
  if (reply_)
    reply_->abort();
  reply_.clear();
  busy_ = false;
  emit changed();
}
void MistralClient::start(const QString &apiKey, const QJsonObject &body) {
  cancel();
  const auto bytes = QJsonDocument(body).toJson(QJsonDocument::Compact);
  if (!validMistralKey(apiKey) || body.isEmpty() || bytes.size() > maximumBody) {
    emit completed({}, "Save a valid Mistral API key and select the linked optical evidence "
                       "before requesting an analysis.");
    return;
  }
  QNetworkRequest request(endpoint);
  request.setRawHeader("Authorization", "Bearer " + apiKey.toUtf8());
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  request.setRawHeader("Accept", "application/json");
  request.setRawHeader("User-Agent", "HeliosNative/1.0");
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::ManualRedirectPolicy);
  request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  request.setTransferTimeout(maximumRequestMilliseconds);
  auto *reply = network_->post(request, bytes);
  reply_ = reply;
  busy_ = true;
  const auto generation = generation_;
  reply->setReadBufferSize(64 * 1024);
  auto received = std::make_shared<QByteArray>();
  auto exceeded = std::make_shared<bool>(false);
  const auto read = [reply, received, exceeded] {
    const auto chunk = reply->read(maximumResponse - received->size() + 1);
    if (chunk.size() > maximumResponse - received->size()) {
      *exceeded = true;
      reply->abort();
    } else
      received->append(chunk);
  };
  connect(reply, &QNetworkReply::readyRead, this, read);
  connect(reply, &QNetworkReply::metaDataChanged, this, [reply, exceeded] {
    if (reply->header(QNetworkRequest::ContentLengthHeader).toLongLong() > maximumResponse) {
      *exceeded = true;
      reply->abort();
    }
  });
  QTimer::singleShot(maximumRequestMilliseconds, reply, [reply] {
    if (!reply->isFinished())
      reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this,
          [this, reply, received, exceeded, generation, read] {
            reply->deleteLater();
            if (generation != generation_)
              return;
            read();
            reply_.clear();
            busy_ = false;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QString error;
            if (*exceeded)
              error = "The provider response exceeded its configured byte limit.";
            else if (status >= 300 && status < 400)
              error = "The provider redirected the request; the key and image were not forwarded.";
            else if (status == 401 || status == 403)
              error = "The Mistral API key was rejected. Check or replace the saved key.";
            else if (status == 429)
              error = "The Mistral account is rate limited or out of quota for this request.";
            else if (status == 422 || status == 400) {
              const auto detail = providerMessage(*received);
              error = "The provider rejected the analysis request" +
                      (detail.isEmpty() ? QString{} : ": " + detail) + ".";
            } else if (reply->error() != QNetworkReply::NoError || status < 200 || status >= 300)
              error = status ? QString("The provider request failed (HTTP %1).").arg(status)
                             : "The provider request failed or timed out. TLS verification "
                               "remains enabled.";
            emit changed();
            emit completed(error.isEmpty() ? *received : QByteArray{}, error);
          });
  emit changed();
}
} // namespace helios
