// 层：数据
#include "areamodel.h"
#include "areamodelmaps_internal.h"
#include "../catalog/datacatalog.h"
#include <paleo_data/service.h>
#include <QDir>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <algorithm>

namespace paleo::area_model {
namespace {
QMutex mutex;
QHash<const void *, QString> projects;
QHash<const void *, QHash<QString, QString>> aliases;
struct SourceIndex { QString stamp; QHash<QString, long long> ids; };
QHash<QString, SourceIndex> sourceIndexes;
QString key(const QString &path) {
  const QFileInfo info(path);
  auto result = QDir::cleanPath(info.canonicalFilePath().isEmpty() ? info.absoluteFilePath() : info.canonicalFilePath());
#ifdef Q_OS_WIN
  result = result.toCaseFolded();
#endif
  return result;
}
}
QString databaseStamp(const QString &root) {
  QString result;
  for (const auto &suffix : {"/data.sqlite", "/data.sqlite-wal"}) {
    const QFileInfo file(root + suffix);
    result += QString(":%1:%2:%3:%4").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch())
        .arg(file.metadataChangeTime().toMSecsSinceEpoch()).arg(file.birthTime().toMSecsSinceEpoch());
  }
  return result;
}
namespace {
bool indexedSource(const QString &root, const QString &wanted, long long &id, QString *error) {
  const QString stamp = databaseStamp(root);
  { QMutexLocker lock(&mutex);
    const auto found = sourceIndexes.constFind(root);
    if (found != sourceIndexes.cend() && found->stamp == stamp) {
      id = found->ids.value(wanted); return true;
    }
  }
  paleo::data::DataService reader; std::string detail;
  std::vector<paleo::data::SourceIndexEntry> sources;
  if (!reader.openProjectReadOnly(root.toUtf8().toStdString(), detail) || !reader.listSourceIndexEntries(sources, detail)) {
    if (error) *error = QString::fromUtf8(detail); return false;
  }
  SourceIndex index; index.stamp = stamp;
  for (const auto &source : sources) {
    if (!source.active || source.status=="failed" || source.status=="ignored") continue;
    const QString original = QString::fromUtf8(source.path);
    const QString stored = QString::fromUtf8(source.storedPath);
    const auto addPath = [&](const QString &path) {
      if (path.isEmpty()) return;
      const QString normalized=key(path);
      if (!index.ids.contains(normalized)) index.ids.insert(normalized,source.id);
    };
    addPath(original);
    if (!stored.isEmpty() && stored!=original)
      addPath(QFileInfo(stored).isAbsolute() ? stored : QDir(root).filePath(stored));
  }
  id = index.ids.value(wanted);
  if (databaseStamp(root) == stamp) { QMutexLocker lock(&mutex); sourceIndexes.insert(root, std::move(index)); }
  return true;
}
}
QStringList mappingBoundaries(const QString &project) {
  const QString root = directory(project);
  if (!QFileInfo::exists(QDir(root).filePath(QStringLiteral("data.sqlite")))) return {};
  paleo::data::DataService reader;
  paleo::data::StratigraphicScheme scheme;
  std::string detail;
  if (!reader.openProjectReadOnly(root.toUtf8().toStdString(), detail) ||
      !reader.readStratigraphicScheme("default", {}, scheme, detail)) return {};
  std::stable_sort(scheme.boundaries.begin(), scheme.boundaries.end(),
                   [](const auto &a, const auto &b) { return a.order < b.order; });
  QStringList names;
  for (const auto &boundary : scheme.boundaries) {
    const QString name = QString::fromUtf8(boundary.name).trimmed();
    if (!name.isEmpty() && !names.contains(name, Qt::CaseInsensitive)) names.append(name);
  }
  return names;
}

void registerProject(const QString &project, const void *owner) {
  QMutexLocker lock(&mutex);
  projects.insert(owner, directory(project));
  sourceIndexes.remove(directory(project));
}
void registerAliases(const DataCatalog &catalog, const void *owner) {
  QHash<QString, QString> entries;
  for (const auto &version : catalog.versions())
    if (version.stage == "RAW" && catalog.currentVersion(version.assetId).id == version.id && !version.sourceUri.isEmpty())
      entries.insert(key(catalog.versionFilePath(version)), key(version.sourceUri));
  QMutexLocker lock(&mutex); aliases.insert(owner, entries);
}
void unregisterProject(const void *owner) {
  QMutexLocker lock(&mutex); const auto root = projects.take(owner); aliases.remove(owner);
  if (!projects.values().contains(root)) sourceIndexes.remove(root);
}
Read openSource(const QString &path, paleo::data::DataService &service,
                long long &sourceId, QString *error) {
  QList<QString> roots;
  { QMutexLocker lock(&mutex); roots = projects.values(); }
  roots.removeDuplicates();
  QString selected;
  QString wanted = key(path);
  { QMutexLocker lock(&mutex);
    QString resolved;
    for (const auto &entries : aliases) if (entries.contains(wanted)) {
      if (!resolved.isEmpty() && resolved != entries.value(wanted)) {
        if (error) *error = QStringLiteral("ambiguous area source alias");
        return Read::Failed;
      }
      resolved = entries.value(wanted);
    }
    if (!resolved.isEmpty()) wanted = resolved;
  }
  std::string detail;
  for (const auto &root : roots) {
    if (!QFileInfo::exists(root + "/data.sqlite")) continue;
    long long candidate = 0;
    if (!indexedSource(root, wanted, candidate, error)) return Read::Failed;
    if (candidate) {
      if (!selected.isEmpty() && selected != root) {
        if (error) *error = QStringLiteral("source belongs to multiple open area models");
        return Read::Failed;
      }
      selected = root; sourceId = candidate;
    }
  }
  if (selected.isEmpty()) return Read::Unbound;
  if (!service.openProjectReadOnly(selected.toUtf8().toStdString(), detail)) {
    if (error) *error = QString::fromUtf8(detail);
    return Read::Failed;
  }
  return Read::Ready;
}
Read surveyRange(const QString &path, paleo::data::SeismicCoordinateRange &range,
                 QString *error, const std::function<bool()> &cancelled) {
  paleo::data::DataService service; long long source = 0;
  const auto state = openSource(path, service, source, error);
  if (state != Read::Ready) return state;
  std::string detail;
  std::vector<paleo::data::DataEntry> entries;
  if (!service.listSourceData("volumes", source, entries, detail)) {
    if (error) *error = QString::fromUtf8(detail); return Read::Failed;
  }
  if (entries.empty()) { if (error) *error = QStringLiteral("该来源未登记为地震体"); return Read::Failed; }
  const long long volume = entries.front().id;
  if (!service.readSeismicCoordinateRange(volume, range, detail, cancelled)) {
    if (error) *error = QString::fromUtf8(detail); return Read::Failed;
  }
  return Read::Ready;
}
Read wellHeadRange(const QString &root, paleo::data::WellHeadRange &range, QString *error) {
  if (root.isEmpty() || !QFileInfo::exists(root + "/data.sqlite")) {
    if (error) *error = QStringLiteral("工区数据模型尚未建立"); return Read::Unbound;
  }
  paleo::data::DataService service; std::string detail;
  if (!service.openProjectReadOnly(root.toUtf8().toStdString(), detail)) {
    if (error) *error = QString::fromUtf8(detail); return Read::Failed;
  }
  if (!service.readWellHeadRange(range, detail)) {
    if (error) *error = QString::fromUtf8(detail); return Read::Failed;
  }
  return Read::Ready;
}
Read projectRange(const QString &root, paleo::data::ProjectPlanarRange &range, QString *error) {
  if (root.isEmpty() || !QFileInfo::exists(root + "/data.sqlite")) {
    if (error) *error = QStringLiteral("工区数据模型尚未建立"); return Read::Unbound;
  }
  paleo::data::DataService service; std::string detail;
  if (!service.openProjectReadOnly(root.toUtf8().toStdString(), detail)) {
    if (error) *error = QString::fromUtf8(detail); return Read::Failed;
  }
  if (!service.readProjectPlanarRange(range, detail)) {
    if (error) *error = QString::fromUtf8(detail); return Read::Failed;
  }
  return Read::Ready;
}
QString cacheToken(const QString &path) {
  paleo::data::DataService service; long long source = 0; QString error;
  const auto state = openSource(path, service, source, &error);
  if (state == Read::Unbound) return {};
  if (state == Read::Failed) return "|area-error:" + error;
  QString result = "|area:" + QString::fromUtf8(service.projectPath()) + ":" + QString::number(source);
  for (const auto &suffix : {"/data.sqlite", "/data.sqlite-wal"}) {
    const QFileInfo file(QString::fromUtf8(service.projectPath()) + suffix);
    result += QString(":%1:%2:%3").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch())
        .arg(file.metadataChangeTime().toMSecsSinceEpoch());
  }
  return result;
}

namespace detail {

namespace {
AreaGeologicalMap fromSdkMap(const paleo::data::GeologicalMap &m) {
  AreaGeologicalMap out;
  out.mapId = m.mapId;
  out.mapName = QString::fromUtf8(m.mapName);
  out.mapType = QString::fromUtf8(m.mapType);
  out.areaName = QString::fromUtf8(m.areaName);
  for (const auto &s : m.stratigraphicNames)
    out.stratigraphicNames.append(QString::fromUtf8(s));
  out.imagePath = QString::fromUtf8(m.imagePath);
  out.sourceFile = QString::fromUtf8(m.sourceFile);
  out.sourceLocation = QString::fromUtf8(m.sourceLocation);
  out.coordinateSystem = QString::fromUtf8(m.coordinateSystem);
  out.georeferenceStatus = m.georeferenceStatus;
  out.georeferenceFile = QString::fromUtf8(m.georeferenceFile);
  out.description = QString::fromUtf8(m.description);
  return out;
}

paleo::data::GeologicalMap toSdkMap(const AreaGeologicalMap &m) {
  paleo::data::GeologicalMap out;
  out.mapId = m.mapId;
  out.mapName = m.mapName.toUtf8().toStdString();
  out.mapType = m.mapType.toUtf8().toStdString();
  out.areaName = m.areaName.toUtf8().toStdString();
  for (const QString &s : m.stratigraphicNames)
    out.stratigraphicNames.push_back(s.toUtf8().toStdString());
  out.imagePath = m.imagePath.toUtf8().toStdString();
  out.sourceFile = m.sourceFile.toUtf8().toStdString();
  out.sourceLocation = m.sourceLocation.toUtf8().toStdString();
  out.coordinateSystem = m.coordinateSystem.toUtf8().toStdString();
  out.georeferenceStatus = m.georeferenceStatus;
  out.georeferenceFile = m.georeferenceFile.toUtf8().toStdString();
  out.description = m.description.toUtf8().toStdString();
  return out;
}
} // namespace

paleo::VoidResult rawFindMaps(const QString &areaModelRoot, const QString &area,
                              const QString &type, const QString &stratum,
                              QVector<AreaGeologicalMap> *result) {
  paleo::data::DataService service;
  std::string detail;
  if (!service.openProjectReadOnly(areaModelRoot.toUtf8().toStdString(), detail))
    return paleo::VoidResult::error(QStringLiteral("area_model.open_failed"), QString::fromUtf8(detail));
  std::vector<paleo::data::GeologicalMap> found;
  if (!service.findMaps(area.toUtf8().toStdString(), type.toUtf8().toStdString(),
                        stratum.toUtf8().toStdString(), found, detail))
    return paleo::VoidResult::error(QStringLiteral("area_model.find_failed"), QString::fromUtf8(detail));
  if (result) {
    result->clear();
    result->reserve(static_cast<qsizetype>(found.size()));
    for (const auto &m : found)
      result->append(fromSdkMap(m));
  }
  return paleo::VoidResult::ok({});
}

paleo::VoidResult rawReadMap(const QString &areaModelRoot, long long id,
                             AreaGeologicalMap *result) {
  paleo::data::DataService service;
  std::string detail;
  if (!service.openProjectReadOnly(areaModelRoot.toUtf8().toStdString(), detail))
    return paleo::VoidResult::error(QStringLiteral("area_model.open_failed"), QString::fromUtf8(detail));
  paleo::data::GeologicalMap m;
  if (!service.readMap(id, m, detail))
    return paleo::VoidResult::error(QStringLiteral("area_model.read_failed"), QString::fromUtf8(detail));
  if (result)
    *result = fromSdkMap(m);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult rawSaveMap(const QString &areaModelRoot, long long *id,
                             const AreaGeologicalMap &value) {
  paleo::data::DataService service;
  std::string detail;
  if (!service.openProject(areaModelRoot.toUtf8().toStdString(), detail))
    return paleo::VoidResult::error(QStringLiteral("area_model.open_failed"), QString::fromUtf8(detail));
  long long targetId = id ? *id : 0LL;
  if (!service.saveMap(targetId, toSdkMap(value), detail))
    return paleo::VoidResult::error(QStringLiteral("area_model.save_failed"), QString::fromUtf8(detail));
  if (id)
    *id = targetId;
  return paleo::VoidResult::ok({});
}

} // namespace detail

}
