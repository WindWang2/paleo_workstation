// 层：QGIS 封装
#include "agentmapobservationadapter.h"
#include "agentmapobservation_internal.h"
#include "qgiscanvascontroller.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"

#include "../catalog/datacatalog.h"
#include "../metadata/layermanifest.h"
#include "../metadata/mapversionstore.h"
#include "../domain/canonicalfilepath.h"
#include "../services/paleotaskservice.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMetaObject>
#include <QPointer>
#include <QThreadPool>
#include <QTimeZone>

#include <qgscoordinatetransform.h>
#include <qgsdataprovider.h>
#include <qgsexception.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgsproviderregistry.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsunittypes.h>
#include <qgsvectorlayer.h>
#include <qgswkbtypes.h>

#include <algorithm>
#include <cmath>

namespace paleo::agent::mapobs::detail {

bool isSensitiveFieldName(const QString &name) {
  const QString lower = name.trimmed().toLower();
  static const QSet<QString> kBlocked{
      QStringLiteral("password"),   QStringLiteral("passwd"),
      QStringLiteral("secret"),     QStringLiteral("api_key"),
      QStringLiteral("apikey"),     QStringLiteral("private_key"),
      QStringLiteral("credential"), QStringLiteral("auth_token"),
      QStringLiteral("access_token")};
  return kBlocked.contains(lower);
}

WorkerOutcome failOutcome(const QString &code,
                          const QString &field,
                          const QString &message) {
  WorkerOutcome out;
  out.ok = false;
  out.errorCode = code;
  out.errorField = field;
  out.errorMessage = message;
  QJsonObject obj{
      {QStringLiteral("ok"), false},
      {QStringLiteral("contract"), QLatin1String(kContract)},
      {QStringLiteral("contract_version"), kContractVersion},
      {QStringLiteral("code"), code},
  };
  if (!field.isEmpty())
    obj.insert(QStringLiteral("field"), field);
  if (!message.isEmpty())
    obj.insert(QStringLiteral("message"), message);
  out.payload = obj;
  return out;
}

QgsCoordinateReferenceSystem parseExplicitCrs(const QString &text, QString *errorCode) {
  const QString trimmed = text.trimmed();
  if (trimmed.isEmpty()) {
    if (errorCode) *errorCode = QStringLiteral("invalid_crs");
    return {};
  }
  QgsCoordinateReferenceSystem crs;
  if (!crs.createFromString(trimmed) || !crs.isValid() ||
      crs.toWkt(Qgis::CrsWktVariant::Preferred).trimmed().isEmpty()) {
    if (errorCode) *errorCode = QStringLiteral("invalid_crs");
    return {};
  }
  return crs;
}

QJsonObject serializeCrsInfo(const QgsCoordinateReferenceSystem &crs,
                             const QString &provenance) {
  QJsonObject obj{
      {QStringLiteral("valid"), crs.isValid()},
      {QStringLiteral("authid"), crs.authid()},
      {QStringLiteral("wkt"), crs.toWkt(Qgis::CrsWktVariant::Preferred)},
      {QStringLiteral("is_geographic"), crs.isGeographic()},
      {QStringLiteral("units"), QgsUnitTypes::encodeUnit(crs.mapUnits())},
  };
  if (!provenance.isEmpty())
    obj.insert(QStringLiteral("provenance"), provenance);
  return obj;
}

QJsonObject serializeExtent(const QgsRectangle &rect, const QString &crsAuthId) {
  return QJsonObject{
      {QStringLiteral("xmin"), rect.xMinimum()},
      {QStringLiteral("ymin"), rect.yMinimum()},
      {QStringLiteral("xmax"), rect.xMaximum()},
      {QStringLiteral("ymax"), rect.yMaximum()},
      {QStringLiteral("crs_authid"), crsAuthId},
  };
}

QJsonObject basePayload(const ObservationSnapshot &snap) {
  return QJsonObject{
      {QStringLiteral("ok"), true},
      {QStringLiteral("contract"), QLatin1String(kContract)},
      {QStringLiteral("contract_version"), kContractVersion},
      {QStringLiteral("layer_id"), snap.layerId},
      {QStringLiteral("observation_token"), snap.observationToken},
  };
}

bool transformPointStrict(const QgsPointXY &inPt,
                          const QgsCoordinateReferenceSystem &src,
                          const QgsCoordinateReferenceSystem &dst,
                          const QgsCoordinateTransformContext &ctx,
                          QgsPointXY *outPt) {
  if (!src.isValid() || !dst.isValid() || !outPt)
    return false;
  if (src == dst) {
    *outPt = inPt;
    return std::isfinite(inPt.x()) && std::isfinite(inPt.y());
  }
  QgsCoordinateTransform xform(src, dst, ctx);
  if (!xform.isValid())
    return false;
  try {
    const QgsPointXY mapped = xform.transform(inPt);
    if (!std::isfinite(mapped.x()) || !std::isfinite(mapped.y()))
      return false;
    *outPt = mapped;
    return true;
  } catch (const QgsCsException &) {
    return false;
  }
}

namespace {

bool isRemoteOrVirtualUri(const QString &uri) {
  const QString lower = uri.trimmed().toLower();
  return lower.startsWith(QLatin1String("http://")) ||
         lower.startsWith(QLatin1String("https://")) ||
         lower.startsWith(QLatin1String("/vsicurl/")) ||
         lower.startsWith(QLatin1String("/vsis3/")) ||
         lower.startsWith(QLatin1String("vsicurl:")) ||
         lower.startsWith(QLatin1String("postgresql://")) ||
         lower.startsWith(QLatin1String("wfs:"));
}

bool decodeLocalLayerSource(const QgsMapLayer *layer,
                            const QString &providerName,
                            QString *outCanonicalFile,
                            QString *outSublayer,
                            QString *outFormat) {
  if (!layer || isRemoteOrVirtualUri(layer->source()))
    return false;
  QString path;
  QString sublayer;
  const QVariantMap decoded =
      QgsProviderRegistry::instance()->decodeUri(providerName, layer->source());
  if (decoded.contains(QStringLiteral("path")))
    path = decoded.value(QStringLiteral("path")).toString();
  if (decoded.contains(QStringLiteral("layerName")))
    sublayer = decoded.value(QStringLiteral("layerName")).toString();

  if (path.isEmpty()) {
    const QString src = layer->source();
    const int pipe = src.indexOf(QLatin1Char('|'));
    path = (pipe >= 0) ? src.left(pipe) : src;
    if (pipe >= 0) {
      const QString tail = src.mid(pipe + 1);
      const int idx = tail.indexOf(QLatin1String("layername="));
      if (idx >= 0) {
        const int end = tail.indexOf(QLatin1Char('|'), idx + 10);
        sublayer = (end >= 0) ? tail.mid(idx + 10, end - idx - 10) : tail.mid(idx + 10);
      }
    }
  }
  const QFileInfo fi(path);
  if (!fi.exists() || !fi.isFile())
    return false;
  *outCanonicalFile = paleo::canonicalLocalFilePath(fi);
  *outSublayer = sublayer;
  const QString suffix = fi.suffix().toLower();
  *outFormat = suffix.isEmpty() ? providerName : suffix;
  return !outCanonicalFile->isEmpty();
}

QString computeObservationToken(const ObservationSnapshot &snap,
                                const QFileInfo &fi) {
  QByteArray material;
  material += snap.documentId.toUtf8() + '|';
  material += QByteArray::number(snap.catalogRevision) + '|';
  material += snap.layerId.toUtf8() + '|';
  material += snap.layerKind.toUtf8() + '|';
  material += snap.filePath.toUtf8() + '|';
  material += snap.sublayerName.toUtf8() + '|';
  material += QByteArray::number(fi.size()) + '|';
  material += QByteArray::number(fi.lastModified(QTimeZone::utc()).toMSecsSinceEpoch()) + '|';
  material += snap.layerCrs.authid().toUtf8() + '|';
  material += snap.layerCrs.toWkt(Qgis::CrsWktVariant::Preferred).toUtf8() + '|';
  material += QJsonDocument(snap.versionBinding).toJson(QJsonDocument::Compact) + '|';
  if (snap.layerKind == QLatin1String("vector")) {
    material += QByteArray::number(snap.vectorFeatureCountHint) + '|';
    material += QByteArray::number(snap.vectorFields.size());
  } else {
    material += QByteArray::number(snap.rasterWidth) + 'x' +
                QByteArray::number(snap.rasterHeight) + 'x' +
                QByteArray::number(snap.rasterBandCount);
  }
  return QString::fromLatin1(QCryptographicHash::hash(material, QCryptographicHash::Sha256).toHex());
}

QString resolveVersionBinding(const QgsMapLayer *layer,
                              const LayerDeclaration &decl,
                              const QString &canonicalFile,
                              const ObservationHostEnv &env,
                              QJsonObject *outBinding) {
  const QString versionId = layer->customProperty(QStringLiteral("paleoVersionId")).toString().trimmed();
  const QString assetId = layer->customProperty(QStringLiteral("paleoAssetId")).toString().trimmed();
  const QString createdAt = layer->customProperty(QStringLiteral("paleoCreatedAt")).toString().trimmed();

  if (versionId.isEmpty()) {
    if (!decl.source.trimmed().isEmpty()) {
      const QFileInfo declFi(decl.source);
      if (declFi.exists() && declFi.isFile() &&
          paleo::canonicalLocalFilePath(declFi) != canonicalFile) {
        return QStringLiteral("version_source_mismatch");
      }
    }
    *outBinding = QJsonObject{
        {QStringLiteral("bound"), false},
        {QStringLiteral("status"), QStringLiteral("unbound")},
        {QStringLiteral("published_path_matches"), true},
    };
    if (!assetId.isEmpty())
      outBinding->insert(QStringLiteral("asset_id"), assetId);
    if (!createdAt.isEmpty())
      outBinding->insert(QStringLiteral("created_at"), createdAt);
    return {};
  }

  if (!env.catalog || !env.catalog->isOpen())
    return QStringLiteral("catalog_unavailable");

  const CatalogVersion ver = env.catalog->versionById(versionId);
  if (ver.id.isEmpty())
    return QStringLiteral("version_binding_not_found");
  if (!assetId.isEmpty() && !ver.assetId.isEmpty() && ver.assetId != assetId)
    return QStringLiteral("version_source_mismatch");

  const QString verPath = DataCatalog::resolvedVersionPath(env.catalog->projectDir(), ver);
  bool pathMatches = true;
  if (!verPath.isEmpty()) {
    const QFileInfo verFi(verPath);
    if (!verFi.exists() || !verFi.isFile() ||
        paleo::canonicalLocalFilePath(verFi) != canonicalFile) {
      return QStringLiteral("version_source_mismatch");
    }
  } else {
    pathMatches = false;
  }

  *outBinding = QJsonObject{
      {QStringLiteral("bound"), true},
      {QStringLiteral("status"), QStringLiteral("bound")},
      {QStringLiteral("version_id"), ver.id},
      {QStringLiteral("asset_id"), ver.assetId},
      {QStringLiteral("stage"), ver.stage},
      {QStringLiteral("sha256"), ver.sha256},
      {QStringLiteral("published_path_matches"), pathMatches},
  };
  if (!decl.horizon.isEmpty()) {
    const QString metaDbPath =
        QDir(env.catalog->projectDir()).filePath(QStringLiteral("metadata/project.sqlite"));
    if (QFileInfo::exists(metaDbPath)) {
      MapVersionStore mvStore(metaDbPath);
      mvStore.setReadOnly(true);
      const MapVersion mv = mvStore.latest(decl.horizon);
      if (mv.id > 0 && !mv.pdfSha256.isEmpty()) {
        outBinding->insert(QStringLiteral("map_version_id"), mv.id);
        outBinding->insert(QStringLiteral("pdf_sha256"), mv.pdfSha256);
      }
    }
  }
  return {};
}

} // namespace
} // namespace paleo::agent::mapobs::detail

struct AgentMapObservationAdapter::Impl {
  QPointer<QgisProjectService> projectSvc;
  QPointer<QgisLayerService> layerSvc;
  QPointer<QgisCanvasController> canvasCtl;
  QPointer<PaleoTaskService> tasks;

  quint64 activeRequestId = 0;
  std::shared_ptr<std::atomic_bool> activeCancel;
  QPointer<PaleoTask> activeTask;

  struct CacheEntry {
    QString key;
    QString observationToken;
    QJsonObject payload;
  };
  QVector<CacheEntry> cache;

  QString makeCacheKey(const paleo::agent::mapobs::detail::ObservationSnapshot &snap) const {
    const QByteArray argsCompact =
        QJsonDocument(snap.arguments).toJson(QJsonDocument::Compact);
    QString viewSuffix;
    if (snap.hasFrozenViewport) {
      viewSuffix = QStringLiteral("|vp:%1,%2,%3,%4|%5")
                       .arg(snap.frozenViewportExtent.xMinimum(), 0, 'g', 17)
                       .arg(snap.frozenViewportExtent.yMinimum(), 0, 'g', 17)
                       .arg(snap.frozenViewportExtent.xMaximum(), 0, 'g', 17)
                       .arg(snap.frozenViewportExtent.yMaximum(), 0, 'g', 17)
                       .arg(snap.frozenViewportCrs.authid());
    }
    return QStringLiteral("%1|%2|%3|%4%5")
        .arg(snap.documentId, snap.observationToken, snap.toolName,
             QString::fromUtf8(argsCompact), viewSuffix);
  }

  bool lookupCache(const QString &key, const QString &token, QJsonObject *out) const {
    for (const CacheEntry &entry : cache) {
      if (entry.key == key && entry.observationToken == token) {
        *out = entry.payload;
        return true;
      }
    }
    return false;
  }

  void storeCache(const QString &key, const QString &token, const QJsonObject &payload) {
    if (QJsonDocument(payload).toJson(QJsonDocument::Compact).size() >
        paleo::agent::mapobs::kMaxResponseBytes)
      return;
    for (int i = 0; i < cache.size(); ++i) {
      if (cache[i].key == key) {
        cache.removeAt(i);
        break;
      }
    }
    cache.append({key, token, payload});
    while (cache.size() > 16)
      cache.removeFirst();
  }

  QString buildSnapshot(const QString &toolName,
                        const QJsonObject &args,
                        const paleo::agent::mapobs::ObservationHostEnv &env,
                        paleo::agent::mapobs::detail::ObservationSnapshot *out) const;
};

QString AgentMapObservationAdapter::Impl::buildSnapshot(
    const QString &toolName,
    const QJsonObject &args,
    const paleo::agent::mapobs::ObservationHostEnv &env,
    paleo::agent::mapobs::detail::ObservationSnapshot *out) const {
  using namespace paleo::agent::mapobs;
  using namespace paleo::agent::mapobs::detail;

  if (!projectSvc || !projectSvc->project() || !layerSvc)
    return QStringLiteral("map_observation_provider_unavailable");

  const QString layerId = args.value(QStringLiteral("layer_id")).toString();
  const LayerDeclaration decl = layerSvc->declaration(layerId);
  if (decl.layerId.isEmpty())
    return QStringLiteral("layer_not_declared");

  QgsMapLayer *mapLayer = layerSvc->layer(layerId);
  if (!mapLayer)
    return QStringLiteral("layer_not_materialized");

  const QString stampedLayerId =
      mapLayer->customProperty(QStringLiteral("paleoLayerId")).toString().trimmed();
  if (!stampedLayerId.isEmpty() && stampedLayerId != layerId)
    return QStringLiteral("layer_identity_mismatch");

  const bool isVector = (mapLayer->type() == Qgis::LayerType::Vector);
  const bool isRaster = (mapLayer->type() == Qgis::LayerType::Raster);
  if (!isVector && !isRaster)
    return QStringLiteral("layer_type_mismatch");

  if ((decl.type == QLatin1String("vector") && !isVector) ||
      (decl.type == QLatin1String("raster") && !isRaster))
    return QStringLiteral("layer_type_mismatch");

  if (toolName == QLatin1String(kSchemaTool)) {
    const QString kindArg = args.value(QStringLiteral("kind")).toString();
    if ((kindArg == QLatin1String("vector") && !isVector) ||
        (kindArg == QLatin1String("raster") && !isRaster))
      return QStringLiteral("layer_type_mismatch");
  } else if (toolName == QLatin1String(kSampleRasterTool) && !isRaster) {
    return QStringLiteral("layer_type_mismatch");
  } else if ((toolName == QLatin1String(kIdentifyTool) ||
              toolName == QLatin1String(kFeatureGetTool)) &&
             !isVector) {
    return QStringLiteral("layer_type_mismatch");
  }

  const QString providerName = mapLayer->providerType();
  if ((isVector && providerName != QLatin1String("ogr")) ||
      (isRaster && providerName != QLatin1String("gdal")))
    return QStringLiteral("unsupported_layer_provider");

  if (!mapLayer->dataProvider() || !mapLayer->dataProvider()->isValid())
    return QStringLiteral("layer_source_invalid");

  if (isVector) {
    auto *vlayer = qobject_cast<QgsVectorLayer *>(mapLayer);
    if (!vlayer || vlayer->isEditable() || vlayer->isModified() || vlayer->editBuffer() != nullptr)
      return QStringLiteral("layer_dirty_editing");
  }

  QString canonicalFile;
  QString sublayer;
  QString sourceFormat;
  if (!decodeLocalLayerSource(mapLayer, providerName, &canonicalFile, &sublayer, &sourceFormat))
    return QStringLiteral("layer_source_missing");

  const QgsCoordinateReferenceSystem layerCrs = mapLayer->crs();
  if (!layerCrs.isValid() ||
      layerCrs.toWkt(Qgis::CrsWktVariant::Preferred).trimmed().isEmpty())
    return QStringLiteral("invalid_layer_crs");

  const QgsRectangle extent = mapLayer->extent();
  if (!extent.isFinite())
    return QStringLiteral("invalid_layer_extent");

  QJsonObject versionBinding;
  if (const QString verErr = resolveVersionBinding(mapLayer, decl, canonicalFile, env, &versionBinding);
      !verErr.isEmpty())
    return verErr;

  out->toolName = toolName;
  out->arguments = args;
  out->documentId = env.documentId;
  out->catalogRevision = env.catalog ? env.catalog->catalogRevision() : -1;
  out->layerId = layerId;
  out->layerKind = isVector ? QStringLiteral("vector") : QStringLiteral("raster");
  out->title = decl.title.isEmpty() ? mapLayer->name() : decl.title;
  out->horizon = decl.horizon;
  out->provider = providerName;
  out->sourceFormat = sourceFormat;
  out->filePath = canonicalFile;
  out->sublayerName = sublayer;
  out->versionBinding = versionBinding;
  out->cleanState = QJsonObject{{QStringLiteral("clean"), true},
                                {QStringLiteral("editable"), false},
                                {QStringLiteral("modified"), false}};
  out->layerCrs = layerCrs;
  out->transformContext = projectSvc->project()->transformContext();
  out->crsProvenance =
      mapLayer->customProperty(QStringLiteral("paleoCrsProvenance")).toString();
  out->layerExtent = extent;

  if (isVector) {
    auto *vlayer = qobject_cast<QgsVectorLayer *>(mapLayer);
    out->vectorFields = vlayer->fields();
    out->geometryTypeName = QgsWkbTypes::displayString(vlayer->wkbType());
    out->hasZ = QgsWkbTypes::hasZ(vlayer->wkbType());
    out->hasM = QgsWkbTypes::hasM(vlayer->wkbType());
    out->vectorFeatureCountHint = vlayer->featureCount();
  } else {
    auto *rlayer = qobject_cast<QgsRasterLayer *>(mapLayer);
    auto *rprov = rlayer ? rlayer->dataProvider() : nullptr;
    if (!rlayer || !rprov)
      return QStringLiteral("layer_source_invalid");
    out->rasterWidth = rlayer->width();
    out->rasterHeight = rlayer->height();
    out->rasterBandCount = rlayer->bandCount();
    out->customStyleFamily =
        mapLayer->customProperty(QStringLiteral("paleoStyleFamily")).toString();
    out->userNoDataPerBand.resize(out->rasterBandCount + 1);
    for (int b = 1; b <= out->rasterBandCount; ++b)
      out->userNoDataPerBand[b] = rprov->userNoDataValues(b);
  }

  const QFileInfo fi(canonicalFile);
  out->observationToken = computeObservationToken(*out, fi);

  if (args.contains(QStringLiteral("observation_token"))) {
    if (args.value(QStringLiteral("observation_token")).toString() != out->observationToken)
      return QStringLiteral("stale_observation_token");
  }

  if (toolName == QLatin1String(kIdentifyTool) &&
      args.value(QStringLiteral("mode")).toString() == QLatin1String("current_viewport")) {
    QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
    if (!canvas)
      return QStringLiteral("viewport_unavailable");
    const QgsRectangle viewRect = canvas->extent();
    const QgsCoordinateReferenceSystem viewCrs = canvas->mapSettings().destinationCrs();
    if (viewRect.isEmpty() || !viewRect.isFinite() ||
        viewRect.width() <= 0.0 || viewRect.height() <= 0.0 || !viewCrs.isValid())
      return QStringLiteral("viewport_unavailable");
    out->hasFrozenViewport = true;
    out->frozenViewportExtent = viewRect;
    out->frozenViewportCrs = viewCrs;
  }

  return {};
}

AgentMapObservationAdapter::AgentMapObservationAdapter(QgisProjectService *projectSvc,
                                                       QgisLayerService *layerSvc,
                                                       QgisCanvasController *canvasCtl,
                                                       PaleoTaskService *tasks,
                                                       QObject *parent)
    : QObject(parent), d(std::make_unique<Impl>()) {
  d->projectSvc = projectSvc;
  d->layerSvc = layerSvc;
  d->canvasCtl = canvasCtl;
  d->tasks = tasks;
}

AgentMapObservationAdapter::~AgentMapObservationAdapter() {
  cancelActive();
}

void AgentMapObservationAdapter::clearCache() {
  d->cache.clear();
}

void AgentMapObservationAdapter::cancelActive() {
  ++d->activeRequestId;
  if (d->activeCancel)
    d->activeCancel->store(true);
  if (d->activeTask)
    d->activeTask->requestInterruption();
  d->activeTask.clear();
}

QString AgentMapObservationAdapter::unavailabilityReason(const QString &toolName) const {
  if (!paleo::agent::mapobs::isMapObservationTool(toolName))
    return QStringLiteral("unknown_tool");
  if (!d->projectSvc || !d->projectSvc->project() || !d->layerSvc)
    return QStringLiteral("map_observation_provider_unavailable");
  return {};
}

void AgentMapObservationAdapter::execute(const QString &toolName,
                                         const QJsonObject &arguments,
                                         const paleo::agent::mapobs::ObservationHostEnv &env,
                                         Completion done) {
  using namespace paleo::agent::mapobs;
  using namespace paleo::agent::mapobs::detail;
  if (!done)
    return;

  cancelActive();
  const quint64 reqId = d->activeRequestId;
  auto cancelFlag = std::make_shared<std::atomic_bool>(false);
  d->activeCancel = cancelFlag;

  ObservationSnapshot snap;
  if (const QString preErr = d->buildSnapshot(toolName, arguments, env, &snap);
      !preErr.isEmpty()) {
    done(false, failOutcome(preErr).payload);
    return;
  }

  const QString cacheKey = d->makeCacheKey(snap);
  QJsonObject cached;
  if (d->lookupCache(cacheKey, snap.observationToken, &cached)) {
    done(true, cached);
    return;
  }

  const QPointer<AgentMapObservationAdapter> guard(this);
  auto callback = std::make_shared<Completion>(std::move(done));
  auto delivered = std::make_shared<std::atomic_bool>(false);

  auto finishOnOwner = [guard, reqId, snap, env, cacheKey, callback,
                        delivered](const WorkerOutcome &res) {
    if (!guard || guard->d->activeRequestId != reqId || delivered->exchange(true))
      return;
    guard->d->activeTask.clear();
    if (!res.ok) {
      (*callback)(false, res.payload);
      return;
    }
    // 完工后复核（owner 线程）：若读取期间图层卸载/变脏/令牌漂移，诚实丢弃过时结果。
    ObservationSnapshot post;
    QJsonObject verifyArgs = snap.arguments;
    verifyArgs.insert(QStringLiteral("observation_token"), snap.observationToken);
    if (const QString postErr = guard->d->buildSnapshot(snap.toolName, verifyArgs, env, &post);
        !postErr.isEmpty()) {
      (*callback)(false, failOutcome(postErr).payload);
      return;
    }
    guard->d->storeCache(cacheKey, snap.observationToken, res.payload);
    (*callback)(true, res.payload);
  };

  QObject *app = QCoreApplication::instance();
  auto runWorker = [snap, cancelFlag, app, finishOnOwner](PaleoTask *task) -> QString {
    QElapsedTimer timer;
    timer.start();
    const auto cancelled = [cancelFlag, task, &timer]() -> bool {
      if (cancelFlag->load())
        return true;
      if (task && task->cancelRequested())
        return true;
      return timer.elapsed() > kWorkerDeadlineMs;
    };
    WorkerOutcome out = (snap.layerKind == QLatin1String("vector"))
                            ? executeVectorObservation(snap, cancelled)
                            : executeRasterObservation(snap, cancelled);
    const bool userCancelled = cancelFlag->load() || (task && task->cancelRequested());
    if ((cancelled() && !out.ok && out.errorCode.isEmpty()) || (userCancelled && out.ok))
      out = failOutcome(QStringLiteral("observation_cancelled"));

    if (app && !cancelFlag->load()) {
      QPointer<PaleoTask> taskPtr(task);
      QMetaObject::invokeMethod(
          app,
          [finishOnOwner, out, taskPtr]() {
            if (taskPtr && taskPtr->cancelRequested() && out.ok)
              finishOnOwner(failOutcome(QStringLiteral("observation_cancelled")));
            else
              finishOnOwner(out);
          },
          Qt::QueuedConnection);
    }
    return out.ok ? QString() : out.errorCode;
  };

  if (d->tasks) {
    PaleoTask *task = d->tasks->start(
        tr("地图只读观测：%1").arg(snap.layerId), runWorker, snap.layerId,
        PaleoTask::Priority::Normal, /*quiet=*/true);
    d->activeTask = task;
    if (task) {
      // 排队期取消/宿主中断：work 不执行，worker 不会回调；终态统一经 finished
      // 投递一次 done（delivered 单发守卫与 worker 回调互斥）。
      QPointer<PaleoTask> taskPtr(task);
      QObject::connect(task, &PaleoTask::finished, this,
                       [guard, reqId, taskPtr, finishOnOwner, delivered]() {
                         if (!guard || guard->d->activeRequestId != reqId || delivered->load())
                           return;
                         WorkerOutcome out = failOutcome(QStringLiteral("observation_cancelled"));
                         if (taskPtr && taskPtr->state() == PaleoTask::State::Failed &&
                             !taskPtr->errorText().isEmpty())
                           out = failOutcome(QStringLiteral("observation_failed"), QString(),
                                             taskPtr->errorText());
                         finishOnOwner(out);
                       });
    }
  } else {
    QThreadPool::globalInstance()->start([runWorker]() { (void)runWorker(nullptr); });
  }
}
