#pragma once
#include "Geography.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QSize>
#include <QStringList>

class QImage;
class QNetworkReply;

namespace helios {
// The hosted vision key lives only in the operating-system credential store
// under this account; nothing is written to the profile in plaintext.
QString mistralCredentialAccount();
// A key is a single opaque token: no whitespace, no header injection, bounded.
bool validMistralKey(const QString &key);

// Offered identifiers. The list is a client convenience, not a server contract:
// availability and pricing are the provider's to change.
QStringList mistralModels();
QString mistralDefaultModel();
bool validMistralModel(const QString &model);
QString mistralTarget(const QString &target);

// Re-encodes a bounded display preview for one vision request. The preview is
// downscaled so the upload stays a preview, never a bulk raster transfer.
QByteArray mistralJPEG(const QImage &preview, QSize *pixels, QString *error);
// Empty when the model identifier or target text is outside the contract.
QJsonObject mistralRequestBody(const QString &model, const QString &prompt, const QByteArray &jpeg,
                               QSize pixels);

struct MistralAnswer {
  QString text;            // The assistant message, shown even without boxes.
  QJsonArray objects;      // Detections with normalized upper-left image boxes.
  bool structured = false; // Whether the requested JSON contract parsed.
};
// Bounded parse of a chat-completions response. A prose-only answer is a valid
// result: `text` is retained and `structured` stays false.
MistralAnswer mistralAnswer(const QByteArray &response, QString *error);

struct MistralContext {
  QString missionID, evidenceID, model;
  Bounds bounds;
  QSize pixels;
  QByteArray sourceSHA256, contractSHA256, responseSHA256;
  double observedAt = 0; // Optional acquisition time in the mission epoch.
};
// Converts accepted detections into the ordinary unreviewed-observation shape so
// the existing analyst review records the decision separately from the model.
QJsonArray mistralProposals(const MistralAnswer &answer, const MistralContext &context,
                            QString *error);

// One bounded HTTPS request to the provider. The key travels in the
// Authorization header only and never appears in the URL or an error message.
class MistralClient : public QObject {
  Q_OBJECT
public:
  explicit MistralClient(QObject *parent = nullptr, QNetworkAccessManager *network = nullptr);
  ~MistralClient() override;
  void start(const QString &apiKey, const QJsonObject &body);
  void cancel();
  bool busy() const {
    return busy_;
  }
signals:
  void changed();
  // The body is kept verbatim so its hash can be recorded with a proposal.
  void completed(QByteArray body, QString error);

private:
  QNetworkAccessManager *network_;
  QPointer<QNetworkReply> reply_;
  quint64 generation_ = 0;
  bool busy_ = false;
};
} // namespace helios
