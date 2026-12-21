// 层：数据
#include "areainventory.h"
#include "catalog/datacatalog.h"
#include "io/areamodel.h"
#include <paleo_data/service.h>
#include <QFileInfo>
#include <algorithm>

namespace paleo::inventory {
namespace {

void populateHorizonHierarchy(QVector<Horizon> &horizons, const QStringList &extraPrimary = {}) {
  QStringList primaryNames = extraPrimary;
  for (Horizon &h : horizons) {
    if (h.level != horizon::HorizonLevel::Secondary)
      h.level = horizon::classifyHorizonLevel(h.name, h.sourcePath);
    if (h.level == horizon::HorizonLevel::Primary && !primaryNames.contains(h.name))
      primaryNames.append(h.name);
  }
  for (Horizon &h : horizons) {
    if (h.level != horizon::HorizonLevel::Secondary)
      continue;
    const auto parsed = horizon::parseSecondaryHorizonName(h.name, primaryNames);
    if (parsed.matched) {
      if (h.sourceIndex <= 0)
        h.sourceIndex = parsed.sourceIndex;
      if (h.parentInterval.isEmpty())
        h.parentInterval = parsed.parentIntervalKey();
    }
  }
}

void applyPersistedHorizonMeta(const data::DataService &service, Horizon &row) {
  data::SeismicHorizon meta;
  std::string metaErr;
  if (!service.readHorizon(row.id, 0, 1, meta, metaErr, false))
    return;
  if (meta.level == 2)
    row.level = horizon::HorizonLevel::Secondary;
  if (meta.sourceIndex > 0)
    row.sourceIndex = meta.sourceIndex;
  if (row.sourcePath.isEmpty() && !meta.sourceFile.empty())
    row.sourcePath = QString::fromUtf8(meta.sourceFile);
  if (row.level == horizon::HorizonLevel::Secondary && !meta.parentTop.empty() && !meta.parentBottom.empty()) {
    // 暂存原始 token（后续统一按一级名单规范化大小写与 "T" 前缀）。
    row.parentInterval = QStringLiteral("raw:%1|%2")
                             .arg(QString::fromUtf8(meta.parentTop),
                                  QString::fromUtf8(meta.parentBottom));
  }
}

void resolveRawParentIntervals(QVector<Horizon> &horizons, const QStringList &extraPrimary = {}) {
  QStringList primaryNames = extraPrimary;
  for (const Horizon &h : horizons) {
    if (h.level == horizon::HorizonLevel::Primary && !primaryNames.contains(h.name))
      primaryNames.append(h.name);
  }
  for (Horizon &h : horizons) {
    if (h.level != horizon::HorizonLevel::Secondary || !h.parentInterval.startsWith(QLatin1String("raw:")))
      continue;
    const QString payload = h.parentInterval.mid(4);
    const QStringList parts = payload.split(QLatin1Char('|'));
    h.parentInterval.clear();
    if (parts.size() != 2)
      continue;
    const QString synth = QStringLiteral("(%1-%2)%3_charisma")
                              .arg(parts[0], parts[1])
                              .arg(h.sourceIndex > 0 ? h.sourceIndex : 1);
    const auto parsed = horizon::parseSecondaryHorizonName(synth, primaryNames);
    if (parsed.resolvedParents())
      h.parentInterval = parsed.parentIntervalKey();
  }
}

} // namespace

GroupedHorizons groupHorizonsByLevel(const QVector<Horizon> &horizons) {
  GroupedHorizons out;
  QMap<QString, QVector<Horizon>> byParent;
  QStringList parentOrder;
  for (const Horizon &h : horizons) {
    if (h.level == horizon::HorizonLevel::Primary) {
      out.primary.append(h);
      continue;
    }
    if (h.parentInterval.isEmpty()) {
      out.unresolvedSecondary.append(h);
      continue;
    }
    if (!byParent.contains(h.parentInterval))
      parentOrder.append(h.parentInterval);
    byParent[h.parentInterval].append(h);
  }
  const auto compareSecondary = [](const Horizon &a, const Horizon &b) {
    const bool aHas = a.twtOrder >= 0;
    const bool bHas = b.twtOrder >= 0;
    if (aHas != bHas)
      return aHas;
    if (aHas && a.twtOrder != b.twtOrder)
      return a.twtOrder < b.twtOrder;
    if (a.sourceIndex != b.sourceIndex)
      return a.sourceIndex < b.sourceIndex;
    return a.name < b.name;
  };
  for (const QString &key : parentOrder) {
    auto list = byParent.value(key);
    std::stable_sort(list.begin(), list.end(), compareSecondary);
    out.secondaryGroups.append({key, std::move(list)});
  }
  std::stable_sort(out.unresolvedSecondary.begin(), out.unresolvedSecondary.end(), compareSecondary);
  return out;
}

std::optional<Area> readAreaInventory(const DataCatalog &catalog) {
  const auto root = area_model::directory(catalog.projectDir());
  if (!QFileInfo::exists(root + "/data.sqlite")) return {};
  data::DataService service;
  std::string why;
  std::vector<data::WellInfoRecord> wells;
  std::vector<data::DataEntry> volumes, horizons;
  QHash<qlonglong, WellDataAvailability> availability;
  if (!service.openProjectReadOnly(root.toUtf8().toStdString(), why) ||
      !service.listWellInfos(wells, why) || !service.listData("volumes", 0, volumes, why) ||
      !service.listData("horizons", 0, horizons, why) || !readWellDataAvailability(service, availability)) return {};
  Area out;
  for (const auto &well : wells)
    out.wells.append({well.id, QString::fromUtf8(well.value.wellName), well.value.wellheadX,
                      well.value.wellheadY, availability.value(well.id)});
  if (volumes.empty() && horizons.empty()) return out;
  QHash<qlonglong, QString> assets;
  for (const auto &version : catalog.versions()) {
    const auto source = version.extra.value("areaModelSourceId").toLongLong();
    if (source) assets.insert(source, version.assetId);
  }
  for (const auto &entry : volumes) {
    Volume row;
    row.asset = assets.value(entry.sourceId);
    row.name = QString::fromUtf8(entry.name);
    row.fileName = QFileInfo(QString::fromUtf8(entry.detail)).fileName();
    data::SeismicVolume metadata;
    if (service.readVolume(entry.id, metadata, why)) {
      if (!metadata.volumeName.empty()) row.name = QString::fromUtf8(metadata.volumeName);
      const auto &geometry = metadata.geometry;
      row.inlineMin = geometry.inlineMin; row.inlineMax = geometry.inlineMax;
      row.crosslineMin = geometry.crosslineMin; row.crosslineMax = geometry.crosslineMax;
      row.hasLines = geometry.traceCount > 0 && row.inlineMax > row.inlineMin;
      row.interval = metadata.sampling.sampleInterval;
      row.timeUnit = QString::fromUtf8(metadata.sampling.timeUnit);
    }
    out.volumes.append(row);
  }
  for (const auto &entry : horizons) {
    Horizon row;
    row.id = entry.id;
    row.asset = assets.value(entry.sourceId);
    row.name = QString::fromUtf8(entry.name);
    row.pointCount = entry.count;
    row.sourcePath = QString::fromUtf8(entry.detail);
    applyPersistedHorizonMeta(service, row);
    out.horizons.append(std::move(row));
  }
  populateHorizonHierarchy(out.horizons);
  resolveRawParentIntervals(out.horizons);
  return out;
}

QMap<QString, QStringList> secondaryHorizonsByParent(const QString &projectDir,
                                                     const QStringList &primaryBoundaries) {
  QMap<QString, QStringList> result;
  if (projectDir.isEmpty())
    return result;
  const auto root = area_model::directory(projectDir);
  if (!QFileInfo::exists(root + QStringLiteral("/data.sqlite")))
    return result;
  data::DataService service;
  std::string why;
  std::vector<data::DataEntry> entries;
  if (!service.openProjectReadOnly(root.toUtf8().toStdString(), why) ||
      !service.listData("horizons", 0, entries, why))
    return result;
  QVector<Horizon> horizons;
  horizons.reserve(qsizetype(entries.size()));
  for (const auto &entry : entries) {
    Horizon row;
    row.id = entry.id;
    row.name = QString::fromUtf8(entry.name);
    row.pointCount = entry.count;
    row.sourcePath = QString::fromUtf8(entry.detail);
    applyPersistedHorizonMeta(service, row);
    horizons.append(std::move(row));
  }
  populateHorizonHierarchy(horizons, primaryBoundaries);
  resolveRawParentIntervals(horizons, primaryBoundaries);
  const auto grouped = groupHorizonsByLevel(horizons);
  for (const auto &g : grouped.secondaryGroups) {
    QStringList names;
    names.reserve(g.horizons.size());
    for (const auto &h : g.horizons)
      names.append(h.name);
    result.insert(g.parentInterval, std::move(names));
  }
  return result;
}
}