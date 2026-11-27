#pragma once
#include "Core/Credentials.h"
#include "Core/Mistral.h"
#include "Core/Products.h"
#include <QFutureWatcher>
#include <QImage>
#include <QMainWindow>
#include <QSet>
#include <QSize>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QListWidget;
namespace helios {
// The bounded upload prepared off the UI thread: the exact JPEG, the hashes that
// identify it and the request body built from it.
struct MistralPreparedRequest {
  QJsonObject body;
  QImage image;
  QSize pixels;
  QByteArray sourceSHA256, contractSHA256;
  QString error;
};
// Sends one linked optical preview to a hosted Mistral vision model and converts
// accepted detections into ordinary unreviewed observations. Nothing is uploaded
// until the analyst presses Analyze.
class MistralWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MistralWindow(const QString &profile, bool online, QWidget *parent = nullptr);
  bool busy() const;
  // Call with the currently linked optical evidence. Changing it while a request
  // is in flight keeps the answer readable but prevents acceptance elsewhere.
  void setEvidence(const ProductLayer &layer, const QString &evidenceID, const QString &missionID);
  void invalidateEvidence();
  void cancel();
  void resolveProposal(const QString &id, bool saved, const QString &message = {});
signals:
  void proposalAccepted(QString missionID, QJsonObject observation);

private:
  QString profile_, evidenceID_, missionID_, runEvidenceID_, runMissionID_, runPreview_;
  QString runModel_;
  QByteArray runManifestHash_;
  Bounds runBounds_;
  double runObservedAt_ = 0;
  QSet<QString> pending_;
  ProductLayer layer_;
  bool online_ = false, keyBusy_ = false;
  bool keyRequested_ = false, keyLoaded_ = false;
  QString apiKey_;
  QComboBox *model_;
  QLineEdit *target_, *key_;
  QPushButton *saveKey_, *forgetKey_, *analyze_, *cancel_, *accept_;
  QLabel *source_, *keyState_, *status_, *previewCaption_, *preview_;
  QPlainTextEdit *analysis_;
  QListWidget *proposals_;
  QImage analyzedImage_;
  QByteArray analyzedSHA256_, analyzedContractSHA256_, analyzedResponseSHA256_;
  QSize analyzedPixels_;
  MistralClient client_;
  QFutureWatcher<MistralPreparedRequest> previewLoad_;
  QFutureWatcher<CredentialResult> keyLoad_;
  void start();
  void refresh();
  void storeKey(bool erase);
  void showAnalysis(const MistralAnswer &answer, const QString &note);

protected:
  // The credential store is read when the analyst first opens this window, not
  // at application startup.
  void showEvent(QShowEvent *event) override;
};
} // namespace helios
