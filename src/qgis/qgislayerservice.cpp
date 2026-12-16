// 层：QGIS 封装
#include "qgislayerservice.h"
#include "layervocabulary.h"
#include "constraintcrs.h"
#include "factorstylewriter.h"
#include "samplepointstyle.h"
#include "qgiserrors_internal.h"

#include "qgisprojectservice.h"
#include "layereditrollback.h"
#include "qgisstyleservice.h"
#include "mappingartifactwriter.h"
#include "projectmapreference.h"
#include "../services/canonicalfilepath.h"
#include "../services/errorhub.h"

#include <QSet>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QtGlobal>

#include <qgscoordinatereferencesystem.h>
#include <qgsmaplayer.h>
#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgsproject.h>
#include <qgsproviderregistry.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

namespace
{
using paleo::qgis_detail::setError;

// 旧声明没写 title，图层树和编辑下拉就露出 constraints.D62。
// 只在名字仍是机器 id 时补中文名，不覆盖用户改过的名字。
void applyConstraintDisplayName(QgsMapLayer *layer, const QString &layerId, const QString &declaredTitle)
{
  if (!layer)
    return;
  QString title = declaredTitle;
  const QString prefix = QStringLiteral("constraints.");
  if (title.isEmpty() && layerId.startsWith(prefix)) {
    const QString horizon = layerId.mid(prefix.size());
    if (!horizon.isEmpty() && !horizon.contains(QLatin1Char('.')))
      title = QObject::tr("%1 约束线").arg(horizon);
  }
  if (title.isEmpty())
    return;
  if (layer->name().isEmpty() || layer->name() == layerId)
    layer->setName(title);
}

  // The project service is the authority when present; a null service falls back
  // to the QgsProject singleton so tests/early boot can run without it.
  QgsProject *svcProject(QgisProjectService *svc)
  {
    if (svc)
      return svc->project();
    return QgsProject::instance();
  }

  QString vectorSourceKey(const QString &source)
  {
    auto parts = QgsProviderRegistry::instance()->decodeUri(QStringLiteral("ogr"), source);
    const QFileInfo file(parts.value(QStringLiteral("path")).toString());
    if (file.filePath().isEmpty()) return {};
    QString path = paleo::canonicalLocalFilePath(file);
    if (path.isEmpty()) path = file.absoluteFilePath();
#ifdef Q_OS_WIN
    path = path.toCaseFolded();
#endif
    parts.insert(QStringLiteral("path"), QDir::cleanPath(path));
    return QString::fromUtf8(QJsonDocument::fromVariant(parts).toJson(QJsonDocument::Compact));
  }
} // namespace

QgisLayerService::QgisLayerService(QgisProjectService *projectSvc, LayerManifest *manifest, QObject *parent)
  : QObject(parent)
  , m_projectSvc(projectSvc)
  , m_manifest(manifest)
{
  // m_instances caches raw QgsMapLayer* owned by the project. QgsProject
  // clear()/read() and any removeMapLayer() path delete layers without asking —
  // every removal signal drops the corresponding cache entries so the hash can
  // never go dangling (instantiate() would otherwise hand out freed pointers).
  QgsProject *proj = svcProject(m_projectSvc);
  if (proj)
  {
    connect(proj, &QgsProject::cleared, this, [this] { m_instances.clear(); });
    connect(proj, &QgsProject::layersRemoved, this,
            [this](const QStringList &removedIds) {
              for (auto it = m_instances.begin(); it != m_instances.end();)
              {
                // layersRemoved fires before the layers are deleted — id() is
                // still readable here; destroyed() covers the rest.
                if (!it.value() || removedIds.contains(it.value()->id()))
                  it = m_instances.erase(it);
                else
                  ++it;
              }
            });
  }
  // openProject()/createProject() swap the layer set wholesale (read() clears
  // first, but be explicit): drop every entry not still registered, then adopt
  // the layers read() restored from the .qgz (see adoptProjectLayers).
  if (m_projectSvc) {
    connect(m_projectSvc, &QgisProjectService::projectContextRequested, this,
            [this] {
              purgeDanglingInstances();
              adoptProjectLayers();
            });
    // The context signal also rebinds the manifest. Reconcile only after that
    // signal has finished, using the new project's declared boundary source.
    connect(m_projectSvc, &QgisProjectService::projectOpened, this, [this] {
      const auto boundary = declaration(QStringLiteral("boundary.project_range"));
      if (!boundary.layerId.isEmpty()) reconcileProjectBoundary(boundary);
    });
  }
}

bool QgisLayerService::declare(const LayerDeclaration &decl, QString *error)
{
  return declareWithPresentationMarker(decl,error,false);
}
bool QgisLayerService::declareForPresentation(const LayerDeclaration &decl, QString *error)
{
  return declareWithPresentationMarker(decl,error,true);
}
bool QgisLayerService::declareWithPresentationMarker(const LayerDeclaration &decl,QString *error,bool capture)
{
  if (decl.layerId.isEmpty())
  {
    setError(error, QStringLiteral("cannot declare a layer with an empty layerId"));
    return false;
  }
  QgsMapLayer *previous = m_instances.value(decl.layerId).data();
  auto *constraint = decl.layerId.startsWith(QLatin1String("constraints."))
      ? qobject_cast<QgsVectorLayer *>(previous) : nullptr;
  const auto sameSource = [&] {
    if (previous->source() == decl.source) return true;
    if (previous->providerType() != QLatin1String("ogr")) return false;
    const auto key = vectorSourceKey(previous->source());
    return !key.isEmpty() && key == vectorSourceKey(decl.source);
  };
  const bool replace = previous && (!previous->isValid() || (decl.type == QLatin1String("mbtiles")
      ? previous->customProperty("paleoBasemapPath").toString() != QFileInfo(QDir(QFileInfo(svcProject(m_projectSvc)->fileName()).absolutePath()).filePath(decl.source)).absoluteFilePath()
      : !sameSource()));
  if (replace)
  {
    if (auto *vector = qobject_cast<QgsVectorLayer *>(previous))
    {
      if (vector->isEditable())
      {
        setError(error, tr("请先保存或取消该图层的编辑，再替换图件"));
        return false;
      }
    }
  }
  if (!m_manifest->upsert(decl, error))
    return false;
  if(capture && !beginPresentationState(decl.layerId,decl.source,replace)) {
    setError(error,QStringLiteral("native_presentation_state_unavailable"));return false;
  }
  bool reconstructed=replace;
  if (replace && !constraint)
  {
    if (auto *project = svcProject(m_projectSvc))
      project->removeMapLayer(previous->id());
    // previous 此后可能已被 QgsProject 删除——不得再解引用。重建失败不回滚
    // 声明（清单已是新 source），但不能把失败文案塞进「成功」返回的 error，
    // 记 warning 留痕。
    QString reErr;
    if (!instantiate(decl.layerId, &reErr)) {
      if(capture){setError(error,reErr);return false;}
      qWarning("QgisLayerService::declare: re-instantiating '%s' after source change failed: %s",
               qPrintable(decl.layerId), qPrintable(reErr));
    }
  }
  if(capture && !previous && presentationNeedsInstance(decl.layerId,decl.source)) {
    if(!instantiate(decl.layerId,error))return false;
    reconstructed=true;
  }
  if (constraint && !constraint->isEditable()) {
    // 同一约束库新增要素时 source 字符串不变，但旧 provider 可能仍是无几何表。
    // 原位重开，保留图层身份、树中位置和可见性，不删除再新建矢量层。
    const auto selected = constraint->selectedFeatureIds();
    const auto crs = constraint->crs();
    const auto oldType = constraint->geometryType();
    QgsDataProvider::ProviderOptions options;
    options.transformContext = constraint->transformContext();
    constraint->setDataSource(decl.source, constraint->name(), QStringLiteral("ogr"), options);
    if (!constraint->crs().isValid() && crs.isValid())
      constraint->setCrs(crs);
    paleo::constraintcrs::assignStoreCrsIfMissing(constraint);
    constraint->selectByIds(selected);
    if (oldType != constraint->geometryType() || !constraint->renderer())
      QgisStyleService::applyConstraintLayerStyle(constraint);
    constraint->updateExtents();
    constraint->triggerRepaint();
  }
  if(!capture || !reconstructed)
    if (QgsMapLayer *live = m_instances.value(decl.layerId).data())
      applyConstraintDisplayName(live, decl.layerId, decl.title);
  if(capture && !rememberPresentationState(decl.layerId,decl.source)) {
    setError(error,QStringLiteral("native_presentation_state_unavailable"));return false;
  }
  notifyLayerDeclared(decl.layerId);
  return true;
}

void QgisLayerService::beginBatchUpdate()
{
  ++m_batchDepth;
}

void QgisLayerService::endBatchUpdate(bool flush)
{
  if (m_batchDepth > 0)
    --m_batchDepth;
  if (m_batchDepth)
    return;
  const auto pending = flush ? m_pendingLayerDeclared : QStringList{};
  m_pendingLayerDeclared.clear();
  for (const auto &id : pending)
    emit layerDeclared(id);
}

void QgisLayerService::notifyLayerDeclared(const QString &layerId)
{
  if (m_batchDepth > 0) {
    if (!m_pendingLayerDeclared.contains(layerId))
      m_pendingLayerDeclared.append(layerId);
    return;
  }
  emit layerDeclared(layerId);
}

QgsMapLayer *QgisLayerService::instantiate(const QString &layerId, QString *error)
{
  if (layerId == QLatin1String("boundary.project_range")) {
    const auto decl = declaration(layerId);
    if (!decl.layerId.isEmpty()) {
      if (auto *existing = reconcileProjectBoundary(decl)) return existing;
      m_instances.remove(layerId);
    }
  }
  if (QgsMapLayer *existing = m_instances.value(layerId).data())
  {
    // Paranoia guard: compare pointer identity against the project's live set
    // without dereferencing — a layer destroyed between signal deliveries must
    // never be handed back as live.
    QgsProject *proj = svcProject(m_projectSvc);
    const auto live = proj ? proj->mapLayers().values() : QList<QgsMapLayer *>();
    if (live.contains(existing) && existing->isValid()) {
      applyConstraintDisplayName(existing, layerId, {});
      return existing;
    }
    // QGS-14：无效恢复层不得挡住按清单源重建。
    if (live.contains(existing) && !existing->isValid()) {
      if (auto *vl = qobject_cast<QgsVectorLayer *>(existing); vl && vl->isEditable()) {
        if (m_editRollback)
          m_editRollback->rollbackEdit(vl);
        else
          vl->rollBack();
      }
      m_instances.remove(layerId);
      if (proj)
        proj->removeMapLayer(existing);
    } else {
      m_instances.remove(layerId); // stale entry — fall through and re-create
    }
  }
  else
  {
    m_instances.remove(layerId); // purge null QPointer entry
  }

  // A manifest read failure is a READ failure, not "no declaration" — report
  // the store error so callers don't misdiagnose a corrupt/unreadable manifest
  // as an undeclared layer.
  LayerDeclaration stored;
  QString readError;
  if (!m_manifest->find(layerId, &stored, &readError))
  {
    // #81：这些文案经 instantiateHorizon → horizonInstantiationFailed 直达用户
    // （layertreepanel 原样呈现），必须走 tr()——裸英文串在中文界面里是混排
    // 诊断，翻译管线也归类不到本类。
    setError(error, readError.isEmpty()
                        ? tr("读取图层清单失败")
                        : tr("读取图层清单失败：%1").arg(readError));
    return nullptr;
  }
  const LayerDeclaration *decl = stored.layerId.isEmpty() ? nullptr : &stored;
  if (!decl)
  {
    setError(error, tr("图层清单中没有「%1」的声明").arg(layerId));
    return nullptr;
  }

  QgsProject *proj = svcProject(m_projectSvc);
  if (!proj)
  {
    setError(error, tr("没有可承载「%1」的工程").arg(layerId));
    return nullptr;
  }

  std::unique_ptr<QgsMapLayer> layer;
  if (decl->type == QLatin1String("mbtiles"))
    layer.reset(paleo::mapreference::offlineBasemap(
        QDir(QFileInfo(proj->fileName()).absolutePath()).filePath(decl->source), decl->title));
  else if (decl->type.compare(QStringLiteral("raster"), Qt::CaseInsensitive) == 0)
    layer.reset(new QgsRasterLayer(decl->source, decl->layerId, QStringLiteral("gdal")));
  else
    layer.reset(new QgsVectorLayer(decl->source, decl->layerId, QStringLiteral("ogr")));

  if (!layer || !layer->isValid())
  {
    const QString detail = layer ? layer->error().message() : tr("离线底图不存在或无法读取");
    setError(error, tr("无法实例化图层「%1」：%2")
                        .arg(layerId, detail.isEmpty()
                                          ? tr("数据提供方拒绝了来源「%1」").arg(decl->source)
                                          : detail));
    return nullptr;
  }

  if (decl->type != QLatin1String("mbtiles")) {
    MappingArtifactWriter::restoreRasterCrs(layer.get());
    MappingArtifactWriter::restoreVectorCrs(layer.get());
  }

  // paleoLayerId/显示名在 addMapLayer 之前落——legendLayersAdded 在注册期
  // 即发（图层树布局器此刻归位，须已能认出声明归属）。
  if (!decl->title.isEmpty())
    layer->setName(decl->title); // 显示名优先 title，机器名仍在 paleoLayerId
  else
    applyConstraintDisplayName(layer.get(), decl->layerId, {});
  // P1-C：约束库 GPKG 层无 SRS——按库约定补本地工程网格 CRS，画布按工程
  // 转换上下文显示（配准工程走显式坐标操作），不再把无 CRS 层当画布坐标。
  paleo::constraintcrs::assignStoreCrsIfMissing(layer.get());
  if (!layer->crs().isValid()) {
    // 工程网格没有大地基准：不贴 EPSG:32650，也不标 confirmed_project_crs。
    // 未确认保持「无 CRS」（layerCrsProvenance 的 "none"），不另造状态串。
    const bool engineeringGrid = !proj || !proj->crs().isValid()
        || proj->crs().type() == Qgis::CrsType::Engineering;
    const auto *reference = m_projectSvc && m_projectSvc->georeference() ? &*m_projectSvc->georeference() : nullptr;
    if (!engineeringGrid && reference && reference->kind == QLatin1String("crs")
        && !reference->sourceCrs.isEmpty()) {
      const QgsCoordinateReferenceSystem confirmed(reference->sourceCrs);
      if (confirmed.isValid() && confirmed.type() != Qgis::CrsType::Engineering) {
        layer->setCrs(confirmed);
        layer->setCustomProperty(QStringLiteral("paleoCrsProvenance"), QStringLiteral("confirmed_project_crs"));
      }
    }
  }
  // P3：混合几何伴随视图直连约束库，只读——编辑必须走主图层的约束会话（审计/撤销）。
  if (decl->layerId.startsWith(PaleoLayerVocabulary::kConstraintGeometryViewPrefix))
    if (auto *vector = qobject_cast<QgsVectorLayer *>(layer.get()))
      vector->setReadOnly(true);

  if (decl->layerId.startsWith(QStringLiteral("contours.")) ||
      (decl->layerId.startsWith(QStringLiteral("cartographic.")) && decl->layerId.endsWith(QStringLiteral(".contours"))))
    FactorStyleWriter::applyContours(qobject_cast<QgsVectorLayer *>(layer.get()));
  // P5-W2：井点因子样点表达（井名+实际值双行）。samples./wellfactor. 声明
  // 前缀只是入口，身份核对以字段为准（isWellFactorPoints：factor_value +
  // 井识别字段），字段不齐不套用；声明带显式 styleRef 时让位给既有
  // QgisStyleService::applyStyle 消费链（用户/版本化样式优先）。
  if (decl->styleRef.isEmpty() &&
      (decl->layerId.startsWith(QStringLiteral("samples.")) ||
       decl->layerId.startsWith(QStringLiteral("wellfactor."))))
    if (auto *sampleVector = qobject_cast<QgsVectorLayer *>(layer.get());
        sampleVector && PaleoSamplePointStyle::isWellFactorPoints(sampleVector))
      PaleoSamplePointStyle::applyWellFactorLabels(sampleVector);
  if(decl->layerId==QLatin1String("boundary.project_range")){
    bool loaded=false;layer->loadNamedStyle(decl->styleRef,loaded);
    if(auto *vector=qobject_cast<QgsVectorLayer *>(layer.get()))vector->setReadOnly(true);
  }

  // QML includes custom properties and can replace them wholesale. Apply the
  // service identity AFTER styles, before registry/tree signals can observe it.
  layer->setCustomProperty(QStringLiteral("paleoLayerId"), decl->layerId);
  trackInstance(layerId, layer.get());
  if (!layer->customProperty(QStringLiteral("paleoCreatedAt")).isValid())
    layer->setCustomProperty(QStringLiteral("paleoCreatedAt"),QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
  initializePresentationState(layerId);

  // QgsProject takes ownership; keep only the raw pointer in the instance map.
  QgsMapLayer *added = proj->addMapLayer(layer.get());
  if (!added)
  {
    setError(error, tr("工程拒绝加入图层「%1」").arg(layerId));
    return nullptr;
  }
  layer.release();
  initializePresentationState(layerId);
  if (layerId == QLatin1String("boundary.project_range")) reconcileProjectBoundary(*decl);
  emit layerInstantiated(layerId);
  return added;
}

bool QgisLayerService::instantiateRuntimeInfo(const QString &layerId,
                                              QString *provider,
                                              QString *crsWkt,
                                              QString *sourceUri, QString *error)
{
  QgsMapLayer *layer = instantiate(layerId, error);
  if (!layer)
    return false;
  if (provider)
    *provider = layer->providerType();
  if (sourceUri)
    *sourceUri = layer->source();
  if (crsWkt)
    *crsWkt = layer->crs().toWkt();
  return true;
}

bool QgisLayerService::removeDeclaration(const QString &layerId, QString *error)
{
  return removeDeclarations({layerId}, error);
}

LayerDeclaration QgisLayerService::declaration(const QString &layerId) const
{
  LayerDeclaration result;
  m_manifest->find(layerId, &result);
  return result;
}

bool QgisLayerService::removeDeclarations(const QStringList &layerIds, QString *error)
{
  if (layerIds.isEmpty()) return true;
  const QSet<QString> selected(layerIds.begin(), layerIds.end());
  auto *project = svcProject(m_projectSvc);
  QStringList nativeIds;
  // 与 declare() 替换路径同口径：编辑中的层不可静默销毁——未提交的编辑
  // 缓冲会直接丢失，且编辑会话的 busy 标记无人释放（Issue #27 同族）。
  if (project)
    for (auto *layer : project->mapLayers()) {
      // #419：无 paleoLayerId 的层属性值是空串——若调用方传入空 layerId，
      // selected.contains("") 成立，无关图层会被连带删除。
      const QString paleoId = layer->customProperty("paleoLayerId").toString();
      if (paleoId.isEmpty() || !selected.contains(paleoId))
        continue;
      if (auto *vector = qobject_cast<QgsVectorLayer *>(layer); vector && vector->isEditable())
      {
        setError(error, tr("请先保存或取消该图层的编辑，再移除图件"));
        return false;
      }
      nativeIds << layer->id();
    }
  if (!m_manifest->removeMany(layerIds, error)) return false;
  if (project && !nativeIds.isEmpty()) project->removeMapLayers(nativeIds);
  notifyLayerDeclared(layerIds.size() == 1 ? layerIds.first() : QString());
  return true;
}

void QgisLayerService::refreshBasemaps()
{
  if (!m_projectSvc || m_projectSvc->projectPath().isEmpty()) return;
  const auto &config = m_projectSvc->mapConfiguration();
  const bool enabled = config.basemapEnabled && config.georeference &&
      m_projectSvc->project()->crs().type() != Qgis::CrsType::Engineering;
  for (const auto &id : {QStringLiteral("basemap.hillshade"), QStringLiteral("basemap.topo")}) {
    const auto source = id.endsWith("topo") ? config.basemapTopo : config.basemapHillshade;
    // 配准缺席时也卸下 .qgz 已保存的底图，避免把投影数据混进局部坐标。
    if (!enabled || source.isEmpty()) {
      // #483：卸除失败不再被吞——否则旧底图残留且无人知晓（ErrorHub 入账 +
      // qWarning，与下方 declare/instantiate 失败同可见度）。
      if (!m_manifest->isReadOnly()) {
        QString removeError;
        if (!removeDeclaration(id, &removeError)) {
          qWarning() << "Offline basemap removal:" << removeError;
          if (auto *hub = ErrorHub::global())
            hub->raise(ErrorHub::Level::Error, QStringLiteral("layers"),
                       tr("离线底图卸除失败"), removeError);
        }
      }
      else if (auto *project = svcProject(m_projectSvc))
        for (auto *layer : project->mapLayers())
          if (layer->customProperty("paleoLayerId").toString() == id) project->removeMapLayer(layer);
      continue;
    }
    LayerDeclaration declaration;
    declaration.layerId = id;
    declaration.type = QStringLiteral("mbtiles");
    declaration.source = source;
    declaration.group = QStringLiteral("01_Base");
    declaration.title = id.endsWith("topo") ? tr("离线地形底图") : tr("离线地形阴影");
    QString error;
    if (!m_manifest->isReadOnly() && !declare(declaration, &error))
      qWarning() << "Offline basemap declaration:" << error;
    if (!instantiate(id, &error)) qWarning() << "Offline basemap:" << error;
  }
}

int QgisLayerService::instantiateHorizon(const QString &horizon)
{
  int count = 0;
  QStringList failures;
  const QVector<LayerDeclaration> decls = m_manifest->forHorizon(horizon);
  for (const LayerDeclaration &d : decls)
  {
    QString error;
    if (instantiate(d.layerId, &error))
    {
      ++count;
      continue;
    }
    // 失败的声明层不进工程——树/画布/属性表都无迹可寻。收集原因经信号
    // 上抛（UI 呈现），不再无声消失（「不可用图层如实警告」口径）。
    const QString title = d.title.isEmpty() ? d.layerId : d.title;
    failures.push_back(tr("%1：%2").arg(title, error));
  }
  if (!failures.isEmpty())
    emit horizonInstantiationFailed(horizon, failures);
  return count;
}

void QgisLayerService::releaseHorizon(const QString &horizon)
{
  // Exact horizon match only: horizon-agnostic ('') declarations are not owned
  // by any horizon and survive the switch. A failed read must not look like
  // "this horizon declares nothing" and drop live layers.
  QVector<LayerDeclaration> decls;
  if (!m_manifest->readAll(&decls, nullptr))
    return;

  QStringList toRelease;
  for (const LayerDeclaration &d : decls)
    if (d.horizon == horizon && isInstantiated(d.layerId))
      toRelease.append(d.layerId);

  QgsProject *proj = svcProject(m_projectSvc);
  for (const QString &id : toRelease)
  {
    QgsMapLayer *l = m_instances.take(id).data();
    if (proj && l)
    {
      if (auto *vl = qobject_cast<QgsVectorLayer *>(l))
      {
        if (vl->isEditable())
        {
          // 经服务回滚：busy 标记随会话释放（Issue #27 残留——直接 rollBack
          // 会让该层位的「editing in progress」门控永久滞留）。未注入服务的
          // 裸用路径维持旧行为。
          if (m_editRollback)
            m_editRollback->rollbackEdit(vl);
          else
            vl->rollBack();
        }
      }
      proj->removeMapLayer(l); // project-owned: removal deletes the layer
    }
  }
  emit horizonReleased(horizon);
}

bool QgisLayerService::tryDeclared(QVector<LayerDeclaration> *out, QString *error) const
{
  if (!m_manifest)
  {
    setError(error, tr("图层服务未绑定图层清单"));
    return false;
  }
  return m_manifest->readAll(out, error);
}

void QgisLayerService::trackInstance(const QString &layerId, QgsMapLayer *layer)
{
  m_instances.insert(layerId, layer);
  // The project owns the layer — if it is destroyed by ANY path (clear(),
  // removeMapLayer(), an external consumer), the cache entry dies with it.
  if (layer)
  {
    // #81：只摘「仍指向这个已销毁对象（或已置空）」的条目。declare() 替换
    // 路径会在同一 layerId 下先删旧层、再登记新层；旧层的 destroyed 若晚于
    // 新层登记（延迟删除/外部持有者），按 layerId 无条件 remove 会把新层
    // 从缓存里摘掉——之后 layer() 返回空、paleoAssetId 盖章静默落空。
    connect(layer, &QObject::destroyed, this, [this, layerId](QObject *dead) {
      const auto it = m_instances.find(layerId);
      if (it != m_instances.end() && (it.value().isNull() || it.value().data() == dead))
        m_instances.erase(it);
    });
  }
}

void QgisLayerService::purgeDanglingInstances()
{
  QgsProject *proj = svcProject(m_projectSvc);
  const QList<QgsMapLayer *> live = proj ? proj->mapLayers().values()
                                         : QList<QgsMapLayer *>();
  for (auto it = m_instances.begin(); it != m_instances.end();)
  {
    if (!it.value() || !live.contains(it.value().data()))
      it = m_instances.erase(it);
    else
      ++it;
  }
  // .qgz 已恢复的实例归同一个服务缓存；再次打开不得为同一声明再造一层。
  for (auto *layer : live) {
    const auto id = layer->customProperty("paleoLayerId").toString();
    if (!id.isEmpty() && layer->isValid() && !m_instances.contains(id)) {
      if (layer->providerType() == QLatin1String("gdal")) MappingArtifactWriter::restoreRasterCrs(layer);
      else MappingArtifactWriter::restoreVectorCrs(layer);
      paleo::constraintcrs::assignStoreCrsIfMissing(layer); // .qgz 里旧的无 CRS 约束层
      trackInstance(id, layer);
    }
  }
}

void QgisLayerService::adoptProjectLayers()
{
  // #287：QgsProject::write() 会把实例化过的图层原样存进 .qgz，read() 后
  // 它们带着 paleoLayerId 自定义属性回来，但 cleared 钩子早已清空
  // m_instances——不收编的话：切层位时 instantiate 缓存未命中会对同一数据
  // 源重复 addMapLayer（图层树/画布出现双份）；恢复的副本对 layer()、
  // isEditingAnyLayer()、releaseHorizon 和编辑忙闸全部不可见，在它上面的
  // 编辑不受保护也不回滚。createProject 时 mapLayers 为空，收编是 no-op。
  QgsProject *proj = svcProject(m_projectSvc);
  if (!proj)
    return;
  const auto layers = proj->mapLayers();
  QStringList invalidRecovered;
  for (auto it = layers.cbegin(); it != layers.cend(); ++it)
  {
    const QString paleoId =
        it.value()->customProperty(QStringLiteral("paleoLayerId")).toString();
    if (paleoId.isEmpty())
      continue;
    if (!it.value()->isValid()) {
      // QGS-14：不收编无效恢复层，避免 instantiate 缓存命中后无法按清单重建。
      if (auto *vl = qobject_cast<QgsVectorLayer *>(it.value()); vl && vl->isEditable())
        continue;
      invalidRecovered.append(it.key());
      continue;
    }
    applyConstraintDisplayName(it.value(), paleoId, {});
    trackInstance(paleoId, it.value());
  }
  if (!invalidRecovered.isEmpty())
    proj->removeMapLayers(invalidRecovered);
}

QgsMapLayer *QgisLayerService::reconcileProjectBoundary(const LayerDeclaration &decl)
{
  auto *project = svcProject(m_projectSvc);
  const auto sourceKey = vectorSourceKey(decl.source);
  if (!project || sourceKey.isEmpty()) return nullptr;
  QList<QgsVectorLayer *> copies;
  QgsVectorLayer *keeper = nullptr;
  bool checked = false;
  for (auto *layer : project->mapLayers()) {
    auto *vector = qobject_cast<QgsVectorLayer *>(layer);
    if (!vector || vector->providerType() != QLatin1String("ogr")) continue;
    const auto identity = vector->customProperty(QStringLiteral("paleoLayerId")).toString();
    const bool sameSource = vectorSourceKey(vector->source()) == sourceKey;
    if (identity != decl.layerId && !(identity.isEmpty() && sameSource)) continue;
    copies.append(vector);
    if (auto *node = project->layerTreeRoot()->findLayer(vector->id()))
      checked = checked || node->itemVisibilityChecked();
    if (sameSource && vector->isValid() && (!keeper || vector == m_instances.value(decl.layerId).data()))
      keeper = vector;
  }
  // A replacement must open successfully before any old instances are removed.
  if (!keeper) return nullptr;
  keeper->setCustomProperty(QStringLiteral("paleoLayerId"), decl.layerId);
  applyConstraintDisplayName(keeper, decl.layerId, decl.title);
  if (!keeper->isEditable()) keeper->setReadOnly(true);
  if (m_instances.value(decl.layerId).data() != keeper) trackInstance(decl.layerId, keeper);
  if (auto *node = project->layerTreeRoot()->findLayer(keeper->id())) node->setItemVisibilityChecked(checked);
  QStringList redundant;
  for (auto *copy : copies)
    if (copy != keeper && !copy->isEditable()) redundant.append(copy->id());
  // Registry removal only: derived files, catalogue versions and manual layers
  // with another identity are preserved. Editable copies retain their buffers.
  if (!redundant.isEmpty()) project->removeMapLayers(redundant);
  return keeper;
}

QgsMapLayer *QgisLayerService::layer(const QString &layerId) const
{
  return m_instances.value(layerId).data();
}

bool QgisLayerService::isInstantiated(const QString &layerId) const
{
  return m_instances.value(layerId) != nullptr;
}

bool QgisLayerService::isEditingAnyLayer(QString *layerName) const
{
  for (auto it = m_instances.cbegin(); it != m_instances.cend(); ++it)
  {
    if (!it.value())
      continue;
    if (auto *vl = qobject_cast<QgsVectorLayer *>(it.value().data()))
    {
      if (vl->isEditable())
      {
        if (layerName)
          *layerName = vl->name().isEmpty() ? it.key() : vl->name();
        return true;
      }
    }
  }
  return false;
}

bool QgisLayerService::isEditingInHorizon(const QString &horizon, QString *layerName) const
{
  QVector<LayerDeclaration> decls;
  if (!m_manifest || !m_manifest->readAll(&decls, nullptr))
  {
    // 读不到清单时无法判定归属：保守按「任何编辑中」处理，不让调用方放行回滚。
    return isEditingAnyLayer(layerName);
  }
  for (const LayerDeclaration &d : decls)
  {
    if (d.horizon != horizon)
      continue;
    if (auto *vl = qobject_cast<QgsVectorLayer *>(layer(d.layerId)); vl && vl->isEditable())
    {
      if (layerName)
        *layerName = vl->name().isEmpty() ? d.layerId : vl->name();
      return true;
    }
  }
  return false;
}

void QgisLayerService::setActiveHorizon(const QString &horizon)
{
  QVector<LayerDeclaration> decls;
  if (!m_manifest->readAll(&decls, nullptr))
    return; // keep every instantiated layer; an empty read is not authoritative

  QHash<QString, QString> horizonOf;
  horizonOf.reserve(decls.size());
  for (const LayerDeclaration &d : decls)
    horizonOf.insert(d.layerId, d.horizon);

  QSet<QString> otherHorizons;
  QStringList orphanIds; // instantiated but declaration has since been removed
  for (auto it = m_instances.cbegin(); it != m_instances.cend(); ++it)
  {
    if (!it.value())
      continue;
    const auto hit = horizonOf.constFind(it.key());
    if (hit == horizonOf.constEnd())
      orphanIds.append(it.key());
    else if (!hit.value().isEmpty() && hit.value() != horizon)
      otherHorizons.insert(hit.value());
    // else: target horizon or horizon-agnostic layer stays instantiated
  }

  // QGS-15：不得绕过编辑闸静默回滚未保存编辑。
  QString editingName;
  for (const QString &h : otherHorizons) {
    if (isEditingInHorizon(h, &editingName)) {
      qWarning("QgisLayerService::setActiveHorizon: refused switch to %s; unsaved edits on %s (%s)",
               qPrintable(horizon), qPrintable(h), qPrintable(editingName));
      return;
    }
  }
  for (const QString &id : orphanIds) {
    auto *vl = qobject_cast<QgsVectorLayer *>(m_instances.value(id).data());
    if (vl && vl->isEditable()) {
      qWarning("QgisLayerService::setActiveHorizon: refused switch to %s; unsaved edits on %s",
               qPrintable(horizon), qPrintable(id));
      return;
    }
  }

  QgsProject *proj = svcProject(m_projectSvc);
  for (const QString &id : orphanIds)
  {
    QgsMapLayer *l = m_instances.take(id).data();
    if (proj && l)
    {
      if (auto *vl = qobject_cast<QgsVectorLayer *>(l))
      {
        // 经服务回滚：busy 标记随会话释放（Issue #27——与 releaseHorizon
        // 同口径，直接 rollBack 会让「editing in progress」门控永久滞留）。
        if (vl->isEditable())
        {
          if (m_editRollback)
            m_editRollback->rollbackEdit(vl);
          else
            vl->rollBack();
        }
      }
      proj->removeMapLayer(l);
    }
  }
  for (const QString &h : otherHorizons)
    releaseHorizon(h);

  m_activeHorizon = horizon;
  instantiateHorizon(horizon);
}
