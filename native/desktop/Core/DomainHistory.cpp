#include "DomainHistory.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
namespace helios {
namespace {
// The persisted file keeps the same per-object bounds as the session history;
// the total budget bounds the file itself for large multi-day libraries.
constexpr qsizetype maximumPersistedFixes = 200000;
constexpr qint64 saveIntervalSeconds = 60;
QJsonObject fixJSON(const DomainTrackFix &fix) {
  QJsonObject value{{"c", QJsonArray{fix.coordinate.latitude, fix.coordinate.longitude}},
                    {"t", fix.time.toUTC().toString(Qt::ISODateWithMs)}};
  if (fix.altitude && std::isfinite(*fix.altitude))
    value["a"] = *fix.altitude;
  if (fix.course && *fix.course >= 0 && *fix.course < 360)
    value["k"] = *fix.course;
  return value;
}
} // namespace
DomainHistory::DomainHistory(const QString &persistencePath) {
  setPersistencePath(persistencePath);
}
void DomainHistory::setPersistencePath(const QString &persistencePath) {
  persistencePath_ = persistencePath;
  lastSave_ = QDateTime();
  load();
}
void DomainHistory::load() {
  tracks_.clear();
  if (persistencePath_.isEmpty())
    return;
  QFile file(persistencePath_);
  if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024)
    return;
  const auto root = QJsonDocument::fromJson(file.readAll()).object();
  if (root["version"].toInt() != 1)
    return;
  const auto now = QDateTime::currentDateTimeUtc();
  const auto tracks = root["tracks"].toObject();
  for (auto track = tracks.begin(); track != tracks.end(); ++track) {
    const auto id = track.key();
    if (id.isEmpty() || id.size() > 512 || !track.value().isArray())
      continue;
    QVector<DomainTrackFix> fixes;
    for (const auto &entry : track.value().toArray()) {
      const auto object = entry.toObject();
      const auto position = object["c"].toArray();
      DomainTrackFix fix;
      if (position.size() != 2)
        continue;
      fix.coordinate = {position[0].toDouble(), position[1].toDouble()};
      fix.time = QDateTime::fromString(object["t"].toString(), Qt::ISODateWithMs);
      if (!fix.coordinate.valid() || !fix.time.isValid() || fix.time > now.addSecs(120) ||
          fix.time < now.addSecs(-retentionSeconds))
        continue;
      if (object.contains("a"))
        fix.altitude = object["a"].toDouble();
      if (object.contains("k") && object["k"].toDouble() >= 0 && object["k"].toDouble() < 360)
        fix.course = object["k"].toDouble();
      if (fixes.size() < 240)
        fixes.append(fix);
    }
    if (!fixes.isEmpty())
      tracks_[id] = fixes;
  }
  // Bound the loaded library by the most recently active objects first.
  qsizetype total = 0;
  for (const auto &fixes : tracks_)
    total += fixes.size();
  while (total > maximumPersistedFixes && !tracks_.isEmpty()) {
    auto oldest = tracks_.begin();
    for (auto i = tracks_.begin(); i != tracks_.end(); ++i)
      if (i.value().isEmpty() ||
          (!oldest->isEmpty() && i.value().back().time < oldest->back().time))
        oldest = i;
    total -= oldest->size();
    tracks_.erase(oldest);
  }
  while (tracks_.size() > 5000)
    tracks_.remove(tracks_.firstKey());
}
void DomainHistory::persist() {
  if (persistencePath_.isEmpty())
    return;
  QJsonObject tracks;
  qsizetype total = 0;
  for (auto track = tracks_.cbegin(); track != tracks_.cend() && total < maximumPersistedFixes;
       ++track) {
    if (track.value().isEmpty() || track.key().isEmpty() || track.key().size() > 512)
      continue;
    QJsonArray fixes;
    for (const auto &fix : track.value()) {
      if (total + fixes.size() >= maximumPersistedFixes)
        break;
      fixes.append(fixJSON(fix));
    }
    if (!fixes.isEmpty()) {
      tracks[track.key()] = fixes;
      total += fixes.size();
    }
  }
  const QJsonObject root{{"version", 1},
                         {"savedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                         {"basis", "Retained observed fixes; no interpolation or extrapolation"},
                         {"tracks", tracks}};
  QDir().mkpath(QFileInfo(persistencePath_).absolutePath());
  QSaveFile file(persistencePath_);
  if (!file.open(QIODevice::WriteOnly))
    return;
  const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
  if (file.write(bytes) != bytes.size() || !file.commit())
    return; // The previous file is retained; the next ingest retries.
  lastSave_ = QDateTime::currentDateTimeUtc();
}
void DomainHistory::saveIfDue() {
  if (persistencePath_.isEmpty())
    return;
  if (lastSave_.isValid() &&
      lastSave_.secsTo(QDateTime::currentDateTimeUtc()) < saveIntervalSeconds)
    return;
  persist();
}
void DomainHistory::ingest(const QVector<DomainRecord> &records, QDateTime now) {
  for (const auto &record : records) {
    if (!QStringList{"military", "vessels", "transit"}.contains(record.feed) ||
        !record.observedAt.isValid() || record.observedAt > now.addSecs(120) ||
        record.observedAt < now.addSecs(-retentionSeconds) || !record.coordinate.valid() ||
        (record.altitude && !std::isfinite(*record.altitude)))
      continue;
    auto &fixes = tracks_[record.id];
    if (!fixes.isEmpty() && fixes.back().time >= record.observedAt)
      continue;
    fixes.append({record.coordinate, record.altitude, record.observedAt, record.course});
    while (!fixes.isEmpty() &&
           (fixes.size() > 240 || fixes.front().time.secsTo(now) > retentionSeconds))
      fixes.removeFirst();
  }
  for (auto i = tracks_.begin(); i != tracks_.end();) {
    if (i->isEmpty() || i->back().time.secsTo(now) > retentionSeconds)
      i = tracks_.erase(i);
    else
      ++i;
  }
  if (tracks_.size() > 5000) {
    QVector<std::pair<QDateTime, QString>> ages;
    ages.reserve(tracks_.size());
    for (auto i = tracks_.begin(); i != tracks_.end(); ++i)
      ages.append({i->back().time, i.key()});
    std::sort(ages.begin(), ages.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    const auto remove = tracks_.size() - 5000;
    for (qsizetype i = 0; i < remove; ++i)
      tracks_.remove(ages[i].second);
  }
  saveIfDue();
}
std::optional<DomainRecord> DomainHistory::delayed(const DomainRecord &record, QDateTime at) const {
  const auto entries = tracks_.constFind(record.id);
  if (entries == tracks_.cend() || !at.isValid())
    return {};
  for (auto i = entries->crbegin(); i != entries->crend(); ++i)
    if (i->time <= at) {
      auto delayed = record;
      delayed.coordinate = i->coordinate;
      delayed.altitude = i->altitude;
      delayed.observedAt = i->time;
      delayed.course = i->course;
      delayed.paths.clear();
      delayed.footprint.clear();
      delayed.details["Playback"] = "Retained observed fix; no interpolation or extrapolation";
      delayed.details["Metadata basis"] =
          "Latest source metadata; displayed position and time come from the retained fix";
      delayed.raw = {{"id", record.id},
                     {"coordinate", i->coordinate.json()},
                     {"observedAt", i->time.toUTC().toString(Qt::ISODateWithMs)},
                     {"positionBasis", "Retained observed fix; no interpolation or extrapolation"}};
      delayed.raw["altitude"] = i->altitude ? QJsonValue(*i->altitude) : QJsonValue();
      delayed.raw["course"] = i->course ? QJsonValue(*i->course) : QJsonValue();
      return delayed;
    }
  return {};
}
} // namespace helios
