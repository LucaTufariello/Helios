#pragma once
#include "DomainFeeds.h"
#include <QSslSocket>
#include <QTimer>
namespace helios {
// Minimal RFC 6455 client for the single fixed AIS endpoint. No compression/extensions.
class DomainSocket : public QObject {
  Q_OBJECT
public:
  explicit DomainSocket(QObject *parent = nullptr);
  void start(QString key);
  void stop();
  bool running() const {
    return active_;
  }
  DomainSnapshot snapshot() const;
  static QByteArray clientFrame(quint8 opcode, const QByteArray &payload);
  // The single fixed AISStream subscription: world coverage, position reports
  // from class A and class B transponders, and the static voyage data that
  // carries call sign, type, dimensions, draught, destination and ETA.
  static QJsonObject subscriptionMessage(const QString &key);
  // Consumes one bounded server frame. nullopt means incomplete; false is invalid.
  static std::optional<bool> serverFrame(QByteArray &buffer, quint8 &opcode, bool &final,
                                         QByteArray &payload);
signals:
  void changed();

private:
  QSslSocket socket_;
  QTimer expire_, publish_;
  QByteArray buffer_, accept_, fragmented_;
  QString key_, issue_;
  // Human-readable connection phase ("connecting (TLS)", "WebSocket accepted;
  // AISStream subscription sent", "stopped") plus live message counters, shown
  // in the source Records status so a silent stream is diagnosable on the spot.
  QString link_;
  quint32 frames_ = 0, unsupported_ = 0;
  quint8 fragmentedOpcode_ = 0;
  bool handshake_ = false, active_ = false;
  QDateTime started_, lastMessage_;
  QMap<QString, std::pair<QDateTime, DomainRecord>> records_;
  // Vessel particulars received before the vessel's first position report.
  QMap<QString, std::pair<QDateTime, QJsonObject>> particulars_;
  void read();
  void fail(const QString &error);
};
} // namespace helios
