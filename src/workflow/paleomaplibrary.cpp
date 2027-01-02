// 层：功能
#include "paleomaplibrary.h"
#include "paleomapimport_internal.h"
#include "../catalog/datacatalog.h"
#include "../domain/mappinghorizons.h"
#include "../io/areamodel.h"
#include "../io/areamodelmaps.h"
#include "../io/paleomapfiles.h"
#include <QJsonObject>
#include "../services/jsonsidecar.h"
#include <QJsonArray>
#include "../services/paleotaskservice.h"
#include "../qgis/paleomapsource.h"
#include "../qgis/qgislayerservice.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QTemporaryDir>
#include <memory>
namespace PaleoMapLibrary {
namespace {
QSet<QString> removedPaleomapIds(const DataCatalog *catalog, bool *readableOut = nullptr) {
  QSet<QString> removed;
  bool readable = false;
  const auto recycled = paleo::readJsonFile(
      paleo::dataopsSidecarPath(const_cast<DataCatalog *>(catalog), "recycle_bin.json"),
      "paleomap recycle", &readable).object();
  if (readableOut) *readableOut = readable;
  if (readable) {
    for (const auto &value : recycled.value("removed").toArray())
      removed.insert(value.toObject().value("assetId").toString());
  }
  return removed;
}
} // namespace
QStringList declareMaps(DataCatalog *catalog, QgisLayerService *layers) {
  QStringList errors; if (!catalog || !layers) return errors;
  // C-10（full-audit-20261020）：删除态（可回收清单内）资产不声明图层——
  // 数据树按回收清单隐藏，图层声明面不过滤会造成画布与数据树可见性矛盾。
  QSet<QString> removed;
  {
    bool readable = false;
    const auto recycled = paleo::readJsonFile(paleo::dataopsSidecarPath(catalog, "recycle_bin.json"),
                                              "paleomap recycle", &readable).object();
    if (readable)
      for (const auto &value : recycled.value("removed").toArray())
        removed.insert(value.toObject().value("assetId").toString());
  }
  for (const auto &asset : catalog->assets()) {
    if (asset.type != "paleogeographic_map" || removed.contains(asset.id)) continue;
    for (const auto &v : catalog->versionsForAsset(asset.id)) {
      if (!v.extra.value("spatial").toBool()) continue;
      LayerDeclaration d; d.layerId = v.extra.value("layer_id", "paleomap." + v.id).toString(); d.horizon = v.extra.value("horizon").toString();
      d.type = v.extra.value("source_type").toString(); d.source = catalog->versionFilePath(v) + v.extra.value("source_suffix").toString();
      const QString displayUnit = v.extra.value(QStringLiteral("unit_display_name"), d.horizon).toString();
      d.title = QObject::tr("%1 · %2 · v%3").arg(displayUnit, v.extra.value("title", asset.displayName).toString()).arg(v.versionNumber); d.group = "05_PaleoMap";
      QString why; if (!layers->declare(d, &why)) errors << why;
    }
  }
  return errors;
}
paleo::Result<PaleoTask *> importMaps(DataCatalog *catalog, QgisLayerService *layers, PaleoTaskService *tasks,
                                      const Request &request, QObject *receiver,
                                      std::function<void(const Result &)> done) {
  const auto rejected = []( const QString &message ) {
    return paleo::Result<PaleoTask *>::error( QStringLiteral( "paleomap.import_rejected" ), message );
  };
  const bool hasValidUnit = request.unitSelection.isValid();
  if (!catalog || !catalog->isOpen() || catalog->refusesWrites() || !tasks ||
      (request.assetIds.isEmpty() && !hasValidUnit && !isMappingHorizon(request.horizon)) ||
      (!request.assetIds.isEmpty() && (!request.files.isEmpty() || !request.folder.isEmpty())))
    return rejected(QObject::tr("请先打开可写工程并选择图件所属层位或层段"));
  const auto recyclePath = paleo::dataopsSidecarPath(catalog, "recycle_bin.json");
  bool readable = false;
  const auto recycled = paleo::readJsonFile(recyclePath, "paleomap recycle", &readable).object();
  if (!readable)
    return rejected(QObject::tr("无法读取可回收清单，请先修复后重试"));
  for (const auto &value : recycled.value("removed").toArray())
    if (request.assetIds.contains(value.toObject().value("assetId").toString()))
      return rejected(QObject::tr("选中的图件已删除，请先从可回收清单恢复"));
  const auto recycleHash = DataCatalog::sha256FileHex(recyclePath);
  // C-10：文件导入路径与 assetIds 路径同享回收防线——removed 集传入 worker，
  // prepare 按 sourceUri 匹配到删除态资产时拒绝。
  QSet<QString> removedAssetIds;
  for (const auto &value : recycled.value("removed").toArray())
    removedAssetIds.insert(value.toObject().value("assetId").toString());
  struct Job { std::unique_ptr<QTemporaryDir> stage; std::unique_ptr<DataCatalog> catalog; Result result; QStringList directories; };
  auto job = std::make_shared<Job>(); const auto directory = catalog->projectDir();
  job->stage = std::make_unique<QTemporaryDir>(QDir(directory).filePath(".paleomap-import-XXXXXX"));
  if (!job->stage->isValid())
    return rejected(QObject::tr("无法创建古地理图暂存目录"));
  job->catalog = catalog->createStagingCopy(job->stage->path());
  if (!job->catalog)
    return rejected(QObject::tr("无法准备图件目录快照"));
  const auto sequence = catalog->mutationSeq(); QPointer<DataCatalog> owner(catalog); QPointer<QgisLayerService> layerService(layers);
  QPointer<QObject> target(receiver ? receiver : tasks); const auto horizons = mappingHorizons();
  auto *task = tasks->start(request.assetIds.isEmpty() ? QObject::tr("导入现有古地理图") : QObject::tr("整理三级古地理图"), [job, request, directory, horizons, removedAssetIds](PaleoTask *task) -> QString {
    const auto cancelled = [task] { return task->cancelRequested(); };
    auto files = PaleoMapFiles::discover(request.files, request.folder, cancelled);
    auto ids = request.assetIds; ids.removeDuplicates();
    if (!ids.isEmpty()) files = ids;
    if (files.isEmpty()) return cancelled() ? QString() : QObject::tr("没有找到可导入的古地理图");
    auto *cat = job->catalog.get();
    for (int i = 0; i < files.size(); ++i) {
      if (cancelled()) return {};
      const auto existing = ids.isEmpty() ? QString() : files[i];
      const auto current = cat->currentVersion(existing);
      const auto raw = current.extra.contains("source_raw_version_id")
          ? cat->versionById(current.extra.value("source_raw_version_id").toString()) : current;
      const auto path = existing.isEmpty() ? files[i] : DataCatalog::resolvedVersionPath(directory, raw);
      if (existing.isEmpty() && path.startsWith(QDir(directory).filePath("artifacts/"))) continue;
      const auto existingUnit = existing.isEmpty()
          ? request.unitSelection
          : paleo::strat::fromMap(current.extra.value(QStringLiteral("unitSelection")).toMap());
      const bool useExplicitUnit = existing.isEmpty() && request.unitSelection.isValid();
      const auto horizon = existing.isEmpty()
          ? (useExplicitUnit
                 ? paleo::strat::analysisLayerKey(request.unitSelection)
                 : (request.inferHorizons ? PaleoMapFiles::inferredHorizon(path, horizons, request.horizon) : request.horizon))
          : current.extra.value("horizon").toString();
      if (!existing.isEmpty() && (path.isEmpty() || (!isMappingHorizon(horizon) && !existingUnit.isValid())))
      { job->result.errors << QObject::tr("图件 %1 缺少有效原件或层位，未整理").arg(existing); continue; }
      QString error; PaleoMapImport::Prepared result;
      if (!PaleoMapImport::prepare(cat, directory, job->stage->path(), path, horizon, request, cancelled, &result,
                                  &error, existing, removedAssetIds)) {
        if (cancelled()) return {};
        if (error.isEmpty()) return QObject::tr("图件准备失败：%1").arg(path);
        job->result.errors << QFileInfo(path).fileName() + ": " + error;
        // Catalog mutations are atomic across the batch; a bad source can be skipped.
        if (result.fatal) return error;
        continue;
      }
      job->result.errors += result.warnings;
      job->directories += result.directories;
      if (result.unchanged) ++job->result.unchanged;
      else if (!result.assetId.isEmpty()) job->result.assets << result.assetId;
      task->reportBytes(i + 1, files.size());
    }
    if (job->result.assets.isEmpty() && job->result.unchanged == 0 && !job->result.errors.isEmpty()) return job->result.errors.join("\n");
    return {};
  });
  QObject::connect(task, &PaleoTask::finished, tasks, [job, owner, layerService, tasks, task, target, sequence, directory, recyclePath, recycleHash, done] {
    job->result.cancelled = task->cancelRequested() || !owner || owner->projectDir() != directory || task->session() != tasks->session();
    QStringList moved;
    if (!job->result.cancelled && task->state() == PaleoTask::State::Succeeded) {
      QString error;
      if (owner->mutationSeq() != sequence || DataCatalog::sha256FileHex(recyclePath) != recycleHash)
        error = QObject::tr("图件处理期间目录或可回收清单已变化，请重试本批次");
      for (const auto &relative : job->directories) {
        if (!error.isEmpty()) break;
        const auto from = QDir(job->stage->path()).filePath(relative), to = QDir(directory).filePath(relative);
        if (!QDir().mkpath(QFileInfo(to).absolutePath()) || QFileInfo::exists(to) || !QDir().rename(from, to))
          error = QObject::tr("无法提交图件配套文件：%1").arg(to);
        else moved << to;
      }
      if (error.isEmpty()) owner->applyJournal(job->catalog->journal(), &error);
      if (!error.isEmpty()) { for (const auto &p : moved) QDir(p).removeRecursively(); job->result.errors << error; task->failPublication(error); job->result.assets.clear(); }
      else {
        job->result.errors << declareMaps(owner, layerService);
        if (!job->result.assets.isEmpty())
          (void)syncAreaModelMaps(owner, tasks, owner);
      }
    } else { job->result.assets.clear(); if (!task->errorText().isEmpty() && job->result.errors.join("\n") != task->errorText()) job->result.errors << task->errorText(); }
    if (job->result.cancelled) { task->discardPublication(); job->result.assets.clear(); }
    job->catalog.reset(); job->stage.reset(); if (target && done) done(job->result);
  });
  return paleo::Result<PaleoTask *>::ok( task );
}

bool versionHasManualEdits(const CatalogVersion &version) {
  return version.extra.value(QStringLiteral("method")).toString() == QLatin1String("manual-edit-save") ||
         version.extra.value(QStringLiteral("manual_edits")).toBool();
}

QString findSourceMapAsset(const DataCatalog *catalog, const QString &versionId) {
  if (!catalog || versionId.trimmed().isEmpty())
    return {};
  QQueue<QString> queue;
  QSet<QString> visited;
  queue.enqueue(versionId.trimmed());
  visited.insert(versionId.trimmed());
  while (!queue.isEmpty()) {
    const QString vid = queue.dequeue();
    const CatalogVersion v = catalog->versionById(vid);
    if (v.id.isEmpty())
      continue;
    if (catalog->assetById(v.assetId).type == QLatin1String("paleogeographic_map"))
      return v.assetId;
    QStringList parents = v.parentVersionIds;
    for (const auto &p : v.extra.value(QStringLiteral("computational_parent_versions")).toStringList())
      parents.append(p);
    for (const QString &pid : parents) {
      if (!pid.isEmpty() && !visited.contains(pid)) {
        visited.insert(pid);
        queue.enqueue(pid);
      }
    }
  }
  return {};
}

StoreEditedResult storeEdited(DataCatalog *catalog, QgisLayerService *layers,
                              const StoreEditedRequest &request) {
  StoreEditedResult out;
  if (!catalog || !catalog->isOpen() || catalog->refusesWrites()) {
    out.error = QObject::tr("请先打开可写工程");
    return out;
  }
  if (request.layerEditable) {
    out.error = QObject::tr("编辑副本仍在编辑中，请先点击“保存编辑”提交当前画布编辑");
    return out;
  }
  if (request.pendingRegistration) {
    out.error = QObject::tr("编辑副本有未完成的保存或版本登记，请先完成保存版本");
    return out;
  }
  const CatalogVersion edited = catalog->versionById(request.versionId.trimmed());
  if (edited.id.isEmpty()) {
    out.error = QObject::tr("未找到已登记的编图版本：%1").arg(request.versionId);
    return out;
  }
  const QString projectDir = catalog->projectDir();
  const QString editedAbs = DataCatalog::resolvedVersionPath(projectDir, edited);
  if (editedAbs.isEmpty() || !QFileInfo::exists(editedAbs)) {
    out.error = QObject::tr("已登记编图版本的数据文件缺失：%1").arg(edited.path);
    return out;
  }
  bool readable = false;
  const QSet<QString> removed = removedPaleomapIds(catalog, &readable);
  if (!readable) {
    out.error = QObject::tr("无法读取可回收清单，请先修复后重试");
    return out;
  }

  QString targetAssetId;
  if (!request.saveAsNew) {
    targetAssetId = request.targetAssetId.trimmed().isEmpty()
                        ? findSourceMapAsset(catalog, edited.id)
                        : request.targetAssetId.trimmed();
  }
  CatalogAsset existingAsset;
  CatalogVersion sourceVer;
  CatalogVersion rawVer;
  if (!targetAssetId.isEmpty()) {
    if (removed.contains(targetAssetId)) {
      out.error = QObject::tr("来源图件已在可回收清单中，请先恢复或选择另存为新图件");
      return out;
    }
    existingAsset = catalog->assetById(targetAssetId);
    if (existingAsset.id.isEmpty() || existingAsset.type != QLatin1String("paleogeographic_map")) {
      out.error = QObject::tr("目标不是有效的古地理图图件：%1").arg(targetAssetId);
      return out;
    }
    sourceVer = catalog->currentVersion(targetAssetId);
    const QString rawId = sourceVer.extra.value(QStringLiteral("source_raw_version_id")).toString();
    rawVer = !rawId.isEmpty() ? catalog->versionById(rawId)
                              : (sourceVer.stage == QLatin1String("RAW") ? sourceVer : CatalogVersion());
  }

  const bool createNew = targetAssetId.isEmpty();
  const QString assetId = createNew ? catalog->nextAssetId() : targetAssetId;
  const QString versionId = catalog->nextVersionId();
  const QString ext = QFileInfo(editedAbs).suffix().toLower();
  const QString fileName = ext == QLatin1String("gpkg") ? QStringLiteral("facies.gpkg")
                                                        : QFileInfo(editedAbs).fileName();
  const QString relPath = QStringLiteral("artifacts/") +
                          DataCatalog::managedPath(QStringLiteral("derived"), assetId, versionId, fileName);
  const QString destAbs = QDir(projectDir).filePath(relPath);
  if (!QDir().mkpath(QFileInfo(destAbs).absolutePath()) || !QFile::copy(editedAbs, destAbs)) {
    QDir(QFileInfo(destAbs).absolutePath()).removeRecursively();
    out.error = QObject::tr("无法复制编图成果到古地理图库：%1").arg(destAbs);
    return out;
  }
  QFile::setPermissions(destAbs, QFileDevice::ReadOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);

  const QString horizon = edited.extra.value(QStringLiteral("horizon"),
                                             sourceVer.extra.value(QStringLiteral("horizon"))).toString();
  const auto unitMap = edited.extra.contains(QStringLiteral("unitSelection"))
      ? edited.extra.value(QStringLiteral("unitSelection")).toMap()
      : sourceVer.extra.value(QStringLiteral("unitSelection")).toMap();
  const auto unitSel = paleo::strat::fromMap(unitMap);
  QString unitDisplay = edited.extra.value(QStringLiteral("unit_display_name"),
                                           sourceVer.extra.value(QStringLiteral("unit_display_name"))).toString();
  if (unitDisplay.isEmpty() && unitSel.isValid())
    unitDisplay = paleo::strat::unitDisplayPath(unitSel);
  if (unitDisplay.isEmpty())
    unitDisplay = horizon;
  QString title = request.titleOverride.trimmed();
  if (title.isEmpty()) {
    title = createNew
                ? edited.extra.value(QStringLiteral("title"),
                                     QObject::tr("%1 · 修订古地理图").arg(unitDisplay)).toString()
                : sourceVer.extra.value(QStringLiteral("title"), existingAsset.displayName).toString();
  }

  QVariantMap extra = edited.extra;
  // 编辑会话键不属于图库版本：残留 draft_id/working_path 会让
  // MappingWorkbench::synchronizeCatalogLayers 把库版本再声明成 draft.<旧id>
  // 工作副本层（覆盖草稿标题/复活已下架声明），其余会话字段同样无意义。
  for (const QString &key :
       {QStringLiteral("draft_id"), QStringLiteral("working_path"),
        QStringLiteral("requires_edit_evidence"), QStringLiteral("reference_layers"),
        QStringLiteral("edit_save_token"), QStringLiteral("edit_revision"),
        QStringLiteral("sync_well_attributes"), QStringLiteral("spatial_edit_events"),
        QStringLiteral("spatial_edit_history")})
    extra.remove(key);
  extra.insert(QStringLiteral("horizon"), horizon);
  if (unitSel.isValid()) {
    extra.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(unitSel));
    extra.insert(QStringLiteral("unit_display_name"), unitDisplay);
    extra.insert(QStringLiteral("strat_level"), unitSel.isSecondaryInterval() ? 2 : 1);
  } else if (!unitDisplay.isEmpty() && unitDisplay != horizon) {
    extra.insert(QStringLiteral("unit_display_name"), unitDisplay);
  }
  extra.insert(QStringLiteral("kind"), QStringLiteral("existing_paleomap"));
  extra.insert(QStringLiteral("paleomap"), true);
  extra.insert(QStringLiteral("group"), QStringLiteral("05_PaleoMap"));
  extra.insert(QStringLiteral("title"), title);
  extra.insert(QStringLiteral("mapping_product"), true);
  extra.insert(QStringLiteral("manual_edits"), true);
  extra.insert(QStringLiteral("method"), QStringLiteral("manual-edit-save"));
  extra.insert(QStringLiteral("stored_from_version_id"), edited.id);
  extra.insert(QStringLiteral("layer_id"), QStringLiteral("product.") + versionId);
  if (!createNew) {
    // 沿用来源的原件引用与整理策略标记，使重复导入同一原件仍判“内容未变”。
    if (!rawVer.id.isEmpty()) {
      extra.insert(QStringLiteral("source_raw_version_id"), rawVer.id);
      const QString bundleSha = sourceVer.extra.value(
          QStringLiteral("source_bundle_sha256"),
          rawVer.extra.value(QStringLiteral("bundle_sha256"))).toString();
      if (!bundleSha.isEmpty())
        extra.insert(QStringLiteral("source_bundle_sha256"), bundleSha);
    }
    const QString policy = sourceVer.extra.value(
        QStringLiteral("normalization_policy"),
        rawVer.extra.value(QStringLiteral("normalization_policy"))).toString();
    if (!policy.isEmpty())
      extra.insert(QStringLiteral("normalization_policy"), policy);
  }

  CatalogVersion newVer;
  newVer.id = versionId;
  newVer.assetId = assetId;
  newVer.stage = QStringLiteral("DERIVED");
  newVer.managed = true;
  newVer.versionNumber = createNew ? 1 : sourceVer.versionNumber + 1;
  newVer.path = relPath;
  newVer.fileName = fileName;
  newVer.sourceUri = (!createNew && !rawVer.sourceUri.isEmpty())
                         ? rawVer.sourceUri
                         : (!createNew ? sourceVer.sourceUri : edited.sourceUri);
  newVer.sha256 = DataCatalog::sha256FileHex(destAbs);
  newVer.parentVersionIds.append(edited.id);
  if (!createNew && !sourceVer.id.isEmpty() && !newVer.parentVersionIds.contains(sourceVer.id))
    newVer.parentVersionIds.append(sourceVer.id);
  if (!createNew && !rawVer.id.isEmpty() && !newVer.parentVersionIds.contains(rawVer.id))
    newVer.parentVersionIds.append(rawVer.id);
  newVer.extra = extra;

  DataCatalog::BatchSave batch(catalog);
  QString err;
  if (createNew) {
    CatalogAsset newAsset;
    newAsset.id = assetId;
    newAsset.type = QStringLiteral("paleogeographic_map");
    newAsset.format = QFileInfo(fileName).suffix().toLower();
    newAsset.displayName = title;
    if (!catalog->addAsset(newAsset, &err)) {
      batch.abort();
      QDir(QFileInfo(destAbs).absolutePath()).removeRecursively();
      out.error = err;
      return out;
    }
  }
  if (!catalog->addVersion(newVer, &err) || !batch.flush(&err)) {
    batch.abort();
    QDir(QFileInfo(destAbs).absolutePath()).removeRecursively();
    out.error = err;
    return out;
  }
  const QStringList declareErrors = declareMaps(catalog, layers);
  out.assetId = assetId;
  out.versionId = versionId;
  out.createdNewAsset = createNew;
  if (!declareErrors.isEmpty()) {
    out.error = QObject::tr("图层声明失败 %1：%2")
                    .arg(versionId, declareErrors.join(QStringLiteral("；")));
    return out;
  }
  out.ok = true;
  return out;
}

PaleoTask *syncAreaModelMaps(DataCatalog *catalog, PaleoTaskService *tasks,
                             QObject *receiver,
                             std::function<void(int updated, const QStringList &errors)> done) {
  if (!catalog || !catalog->isOpen() || catalog->refusesWrites() || !tasks) {
    if (done) done(0, {});
    return nullptr;
  }
  const QString projectDir = catalog->projectDir();
  if (!paleo::area_model::hasMapDatabase(projectDir)) {
    if (done) done(0, {});
    return nullptr;
  }

  struct SyncItem {
    QString assetId;
    QString versionId;
    QString mapName;
    QString horizon;
    QString absSource;
    QString suffix;
    QString crs;
    QString description;
  };
  const QSet<QString> removed = removedPaleomapIds(catalog);
  QVector<SyncItem> items;
  for (const CatalogAsset &asset : catalog->assets()) {
    if (asset.type != QLatin1String("paleogeographic_map") || removed.contains(asset.id))
      continue;
    const CatalogVersion v = catalog->currentVersion(asset.id);
    if (v.id.isEmpty())
      continue;
    const QString abs = DataCatalog::resolvedVersionPath(projectDir, v);
    if (abs.isEmpty() || !QFileInfo::exists(abs))
      continue;
    const QString ext = QFileInfo(abs).suffix().toLower();
    if (ext == QLatin1String("pdf") || ext == QLatin1String("svg"))
      continue;
    SyncItem item;
    item.assetId = asset.id;
    item.versionId = v.id;
    item.mapName = v.extra.value(QStringLiteral("title"), asset.displayName).toString();
    item.horizon = v.extra.value(QStringLiteral("horizon")).toString();
    item.absSource = abs;
    item.suffix = v.extra.value(QStringLiteral("source_suffix")).toString();
    item.crs = v.extra.value(QStringLiteral("crs")).toString();
    item.description = QStringLiteral("paleomap:%1:%2").arg(asset.id, v.id);
    items.append(std::move(item));
  }

  auto state = std::make_shared<std::pair<int, QStringList>>(0, QStringList{});
  QPointer<QObject> target(receiver ? receiver : tasks);
  auto *task = tasks->start(QObject::tr("同步古地理图到数据底座"), [projectDir, items, state](PaleoTask *t) -> QString {
    const QString areaDir = paleo::area_model::directory(projectDir);
    QVector<paleo::area_model::CatalogMapSyncInput> syncList;
    syncList.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
      if (t->cancelRequested())
        return {};
      const SyncItem &it = items[i];
      const QString previewPath = QDir(areaDir).filePath(
          QStringLiteral("previews/%1/%2.png").arg(it.assetId, it.versionId));
      QString layerName;
      QString detectedCrs;
      const paleo::VoidResult renderResult = PaleoMapSource::renderPreviewPng(
          it.absSource, it.suffix, previewPath, &layerName, &detectedCrs,
          640, 480, /*overwrite=*/false);
      if (!renderResult) {
        state->second.append(renderResult.message());
        qWarning("paleomap area-model preview skipped (%s): %s",
                 qPrintable(it.assetId), qPrintable(renderResult.message()));
        continue;
      }
      if (layerName.isEmpty()) {
        const QString sfx = it.suffix;
        const int idx = sfx.indexOf(QStringLiteral("layername="));
        layerName = idx >= 0 ? sfx.mid(idx + 10).section(QLatin1Char('|'), 0, 0)
                             : QFileInfo(it.absSource).completeBaseName();
      }
      paleo::area_model::CatalogMapSyncInput rec;
      rec.assetId = it.assetId;
      rec.versionId = it.versionId;
      rec.mapName = it.mapName;
      rec.mapType = QStringLiteral("古地理图");
      rec.horizon = it.horizon;
      rec.absSourceFile = it.absSource;
      rec.layerName = layerName;
      rec.coordinateSystem = !detectedCrs.isEmpty() ? detectedCrs : it.crs;
      rec.absPreviewPng = previewPath;
      rec.description = it.description;
      syncList.append(std::move(rec));
      t->reportBytes(i + 1, items.size());
    }
    int updated = 0;
    const paleo::VoidResult syncResult = paleo::area_model::syncCatalogMaps(projectDir, syncList, &updated);
    if (!syncResult) {
      state->second.append(syncResult.message());
      qWarning("paleomap area-model sync failed: %s", qPrintable(syncResult.message()));
    } else {
      state->first = updated;
    }
    return {};
  });
  QObject::connect(task, &PaleoTask::finished, tasks, [target, state, done] {
    if (target && done)
      done(state->first, state->second);
  });
  return task;
}

bool hasAreaModelMaps(const DataCatalog *catalog) {
  return catalog && catalog->isOpen() && paleo::area_model::hasMapDatabase(catalog->projectDir());
}

paleo::VoidResult listExternalAreaMaps(const DataCatalog *catalog, const QString &typeFilter,
                                       const QString &stratumFilter, QVector<AreaMapCandidate> *out) {
  if (out) out->clear();
  if (!catalog || !catalog->isOpen())
    return paleo::VoidResult::error(QStringLiteral("paleomap.project_closed"), QObject::tr("请先打开工程"));
  const QString projectDir = catalog->projectDir();
  QVector<paleo::area_model::AreaGeologicalMap> maps;
  const paleo::VoidResult listResult = paleo::area_model::listExternalMaps(catalog, projectDir, typeFilter, stratumFilter, &maps);
  if (!listResult)
    return listResult;
  if (out) {
    out->reserve(maps.size());
    for (const auto &m : maps) {
      AreaMapCandidate c;
      c.mapId = m.mapId;
      c.mapName = m.mapName;
      c.mapType = m.mapType;
      c.areaName = m.areaName;
      c.stratigraphicNames = m.stratigraphicNames;
      c.absSourceFile = paleo::area_model::resolveAreaRelativePath(projectDir, m.sourceFile);
      c.coordinateSystem = m.coordinateSystem;
      c.description = m.description;
      out->append(std::move(c));
    }
  }
  return paleo::VoidResult::ok( {} );
}
}
