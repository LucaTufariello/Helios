#pragma once
#include "DomainFeeds.h"
#include <QDateTime>
#include <QString>
namespace helios {
struct DomainTrackFix {
  Coordinate coordinate;
  std::optional<double> altitude;
  QDateTime time;
  // Reported true bearing at the retained fix, when the source provided one.
  std::optional<double> course;
};
class DomainHistory {
public:
  // Observed fixes are retained for seven days (bounded per object below), not
  // merely the current session, when a persistence path is configured.
  static constexpr qint64 retentionSeconds = 7 * 24 * 60 * 60;
  DomainHistory() = default;
  explicit DomainHistory(const QString &persistencePath);
  // Loads the retained tracks from the profile (bounded) and enables saving.
  void setPersistencePath(const QString &persistencePath);
  // Writes the retained tracks immediately (used on close); otherwise saves
  // are throttled from ingest so an abrupt exit loses at most a minute.
  void persist();
  void ingest(const QVector<DomainRecord> &records,
              QDateTime now = QDateTime::currentDateTimeUtc());
  QVector<DomainTrackFix> fixes(const QString &id) const {
    return tracks_.value(id);
  }
  std::optional<DomainRecord> delayed(const DomainRecord &record, QDateTime time) const;
  qsizetype count() const {
    return tracks_.size();
  }

private:
  QString persistencePath_;
  QDateTime lastSave_;
  QMap<QString, QVector<DomainTrackFix>> tracks_;
  void load();
  void saveIfDue();
};
} // namespace helios
