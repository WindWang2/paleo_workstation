// 层：功能
#include "../qgis/layervocabulary.h"
#include "../services/jobrunner.h"
#include "capabilitygateway.h"
#include "workflows.h"
#include "closureeditstack.h" // #742 会话外绘制撤销
#include <QPointer>
#include <memory>
#include "constraintjobs.h" // #558：job 族完整定义（原内嵌 workflows.h）
#include "constraintanalysisidentity.h" // P3：单因素/插值稳定单元身份
#include "factorevidenceconfirmation.h" // P3：证据确认收口
#include "workflows_internal.h"

#include "../algorithms/geostat/kriging.h"     // KrigingParams / KrigingResult（方向18）
#include "../algorithms/geostat/sgs.h"         // SgsParams / SgsResult（方向18）
#include "../algorithms/geostat/variogram.h"   // 变差函数模型（方向18）
#include "../algorithms/paleoalgorithms.h"    // #1012 约束 IDW 像元预算
#include "../algorithms/rasterout.h"          // PaleoRasterOut / createFloatRaster
#include "../catalog/datacatalog.h"
#include "../algorithms/singlefactor/cartographicworkfile.h"
#include "../domain/arearules.h"
#include "../domain/singlefactorrequest.h"  // 制图工作场不进融合/分相
#include "../metadata/constraintstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/constraintlayerops.h"
#include "../qgis/factorcontour.h"
#include "../qgis/factorjobops.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/qgiseditingservice.h"    // 拓扑提交门（geometryCommitError）
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../services/jobrunner.h"
#include "../domain/singlefactordef.h"
#include "boundarysemantics.h"             // 相界地质语义类型词表
#include "derivedassets.h"
#include "versionedassetsession.h"
#include "algorithmpublish.h"
#include "mappingworkflow.h"
#include "io/areamodel.h"
#include <paleo_data/service.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <QVariantList>

#include <gdal.h>
#include <ogr_spatialref.h>
#include <cpl_conv.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "constraintworkflow_internal.h"

// 跨 TU 内部辅助（fileStem / sameFile / catalogPathMatches / removeIfPresent /
// readJsonObject）来自内部头——本文件与拆出的作业面文件共用同一 using。
using namespace paleo::constraint_detail;

// 约束与单因素工作流（②）。
// 方向20 轮4：按类边界从 workflows.cpp 析出——四个类里最大的一个（约 3730 行），
// 含约束 CRUD 与约束会话/迁移等 workflow 状态。#976 批2 删除生产零调用的
// ConstraintJob variant 适配面；已收口单因素路径 canonical 入口留在
// runFactorWork/JobRunner（约束页 contour 手工链后续收口）。头文件契约不动。
//
// 共享面已就位（workflows_internal.h）：setError / stampLayerAssetLink /
// derivedRegistrarOf / outputPathOf / isFileBackedSource / stamp 与 ORT 工区
// 网格辅助。约束作业的 fileStem / sameFile / catalogPathMatches /
// removeIfPresent / readJsonObject 单点定义在 constraintworkflow_internal.h，
// 供约束编排与拆分作业复用；不再在 TU 内重复实现。


// ---------------------------------------------------------------------------
// ConstraintWorkflow — ②约束与单因素
// ---------------------------------------------------------------------------

static bool toLegacyBool(const paleo::VoidResult &r, QString *out) { if (!r && out) *out = r.message(); return static_cast<bool>(r); }

ConstraintWorkflow::ConstraintWorkflow( QgisProcessingService *proc, QgisLayerService *layers, QObject *parent )
  : QObject( parent ), m_proc( proc ), m_layers( layers ), m_geometryTypes( std::make_unique<GeometryTypeCache>() )
{
}

ConstraintWorkflow::~ConstraintWorkflow() = default;

QString ConstraintWorkflow::ensureProjectBoundary(QString *error)
{
  if(error)error->clear(); if(!catalog()||!layerService()||projectDir().isEmpty())return {};
  paleo::data::ProjectPlanarRange range;
  if(paleo::area_model::projectRange(paleo::area_model::directory(projectDir()),range,error)!=paleo::area_model::Read::Ready)return {};
  const auto &r=range.merged;
  if(!r.valid||r.coordinateUnit!="m"){
    if(error)*error=tr("工区范围不可用：%1").arg(QString::fromStdString(range.status));return {};
  }
  const QRectF extent(r.minX, r.minY, r.maxX - r.minX, r.maxY - r.minY);
  const QString crsStr = QString::fromStdString(r.coordinateSystem);
  const QString crsWkt = paleo::qgis::crsWktFromDefinition(crsStr);
  const QString id=QStringLiteral("boundary.project_range");
  const QVariantMap signature{{"xmin",r.minX},{"ymin",r.minY},{"xmax",r.maxX},{"ymax",r.maxY},{"crs",crsWkt}};
  DerivedAssetRegistrar registrar(catalog(),projectDir()); QString path;
  for(const auto &asset:catalog()->assets()){
    if(asset.type!="project_planar_range")continue;
    const auto v=catalog()->currentVersion(asset.id);
    const auto stored=DataCatalog::resolvedVersionPath(projectDir(),v);
    // Generated ranges are reproducible. Never reuse a damaged historical file
    // as a current export input, or silently rewrite its registered checksum.
    if(v.extra.value("range").toMap()==signature&&QFileInfo::exists(stored+".qml")&&
       !v.sha256.isEmpty()&&DataCatalog::sha256FileHex(stored)==v.sha256){path=stored;break;}
  }
  if(path.isEmpty()){
    const auto st=registrar.stage("project_planar_range",tr("工区范围"),"project_range.gpkg",error);
    if(!st.isValid())return {};
    if(!toLegacyBool(paleo::qgis::writeProjectAreaRangeGpkg(st.absolutePath,extent,crsStr),error)){
      // PR-2.1：写盘失败回收 artifacts/derived 暂存（WF-13 口径，统一实现）。
      paleo::workflow::GpkgWorkingCopyStore::discardDerivedStaging(st);
      return {};
    }
    QVariantMap extra{{"range",signature},{"range_source","DataService.readProjectPlanarRange"},{"status",QString::fromStdString(range.status)}};
    DerivedStaging committed;
    if(!registrar.commit(st,{},paleo::area_model::directory(projectDir()),extra,error,nullptr,&committed)){
      paleo::workflow::GpkgWorkingCopyStore::discardDerivedStaging(st);
      return {};
    }
    path=committed.absolutePath.isEmpty()?st.absolutePath:committed.absolutePath;
  }
  LayerDeclaration decl;decl.layerId=id;decl.type="vector";decl.source=path+"|layername=area";
  decl.styleRef=path+".qml";decl.group="00_Data";decl.title=tr("工区范围（井位与地震）");
  if(layerService()->declaration(id).source!=decl.source&&!layerService()->declare(decl,error))return {};
  if(!layerService()->instantiate(id,error))return {};
  return id;
}

void ConstraintWorkflow::setConstraintStore( ConstraintStore *store )
{
  m_externalConstraintStore = store;
}

void ConstraintWorkflow::setThicknessSamples( const QVariantList &rows, const QString &message )
{
  m_thicknessRows = rows;
  m_thicknessMessage = message;
}

// L-01：替代 paleo.constraint.snapshot.* 动态属性暗道（ARCH-02/06 家族）。
// 空路径按「无快照」处理——镜像旧 setProperty(key, QVariant()) 的移除语义。
void ConstraintWorkflow::setConstraintSnapshotPath( const QString &horizon, const QString &path )
{
  if ( path.isEmpty() )
    m_constraintSnapshots.remove( horizon );
  else
    m_constraintSnapshots.insert( horizon, path );
}

void ConstraintWorkflow::clearConstraintSnapshots()
{
  m_constraintSnapshots.clear();
}

void ConstraintWorkflow::setCatalog( DataCatalog *catalog, const QString &projectDir )
{
  ++m_publishGeneration;
  if (m_factorRunner)
    m_factorRunner->requestCancel();
  m_catalog = catalog;
  m_projectDir = projectDir;
  paleo::workflow_detail::stampDerivedCatalogBinding(this, catalog, projectDir);
  m_preparedWellFactors.clear();
  m_wellFactorRows.clear();
  m_wellFactorMessage.clear();
}
void ConstraintWorkflow::setStore( PaleoProjectStore *store )
{
  ++m_publishGeneration;
  if ( m_projectStore != store )
  {
    m_projectStore = store;
    m_ownedConstraintStore.reset();
  }
}

DataCatalog *ConstraintWorkflow::catalog() const
{
  return m_catalog.data();
}

QgisProcessingService *ConstraintWorkflow::processingService() const
{
  return m_proc.data();
}

QgisLayerService *ConstraintWorkflow::layerService() const
{
  return m_layers.data();
}

PaleoProjectStore *ConstraintWorkflow::projectStore() const
{
  return m_projectStore.data();
}

ConstraintStore *ConstraintWorkflow::constraintStore() const
{
  if ( m_externalConstraintStore )
    return m_externalConstraintStore;

  if ( m_projectStore && !m_projectStore->gpkgPath().isEmpty() )
  {
    if ( m_ownedConstraintStore && m_ownedConstraintStore->gpkgPath() == m_projectStore->gpkgPath() )
      return m_ownedConstraintStore.get();

    m_ownedConstraintStore = std::make_unique<ConstraintStore>( m_projectStore->gpkgPath(), m_projectStore.data() );
    return m_ownedConstraintStore.get();
  }

  m_ownedConstraintStore.reset();
  return nullptr;
}

// PR-2.1：原匿名命名空间辅助（semanticForStoredType / constraintSource /
// syncConstraintGeometryViews 等）并入 constraintworkflow_internal.h，供拆分 TU 共用。

int ConstraintWorkflow::constraintGeometryParseCount() const
{
  return m_geometryTypes ? m_geometryTypes->parses : 0;
}

void ConstraintWorkflow::invalidateConstraintGeometryCache()
{
  if ( m_geometryTypes )
    m_geometryTypes->byHorizon.clear();
}

void ConstraintWorkflow::invalidateConstraintGeometryCacheForLayer( const QString &qgisLayerId )
{
  QgisLayerService *layers = m_layers.data();
  if ( !m_geometryTypes || !layers )
    return;
  for ( auto it = m_geometryTypes->byHorizon.begin(); it != m_geometryTypes->byHorizon.end(); )
  {
    const QString liveId = paleo::qgis::liveLayerQgisId( layers, QStringLiteral( "constraints.%1" ).arg( it.key() ) );
    if ( qgisLayerId.isEmpty() || liveId.isEmpty() || liveId == qgisLayerId )
      it = m_geometryTypes->byHorizon.erase( it );
    else
      ++it;
  }
}

void ConstraintWorkflow::setEditingService( QgisEditingService *editing )
{
  if ( m_editingService )
    disconnect( m_editingService.data(), nullptr, this, nullptr );
  m_editingService = editing;
  if ( !editing )
    return;
  // P4：会话保存/取消后 store 内容可能变了（取消恢复会话起点），伴随视图重同步。
  // 信号只带 QGIS 图层 id，层位数通常很少：逐个已声明约束层位同步。
  // 原生图层提交可能绕过 ConstraintStore 写面（无修订号递增）：只失效被提交
  // 图层所属层位；未触及的层位继续命中缓存，不再逐层位全量重解析。
  const auto resync = [this]( const QString &qgisLayerId ) {
    invalidateConstraintGeometryCacheForLayer( qgisLayerId );
    syncAllConstraintGeometryViews();
  };
  connect( editing, &QgisEditingService::editCommitted, this, resync );
  connect( editing, &QgisEditingService::editRolledBack, this, resync );
}

void ConstraintWorkflow::syncAllConstraintGeometryViews()
{
  ConstraintStore *cs = constraintStore();
  QgisLayerService *layers = m_layers.data();
  if ( !cs || !layers )
    return;
  QVector<LayerDeclaration> declared;
  if ( !layers->tryDeclared( &declared, nullptr ) )
    return;
  const QString mainPrefix = QStringLiteral( "constraints." );
  QSet<QString> horizons;
  for ( const LayerDeclaration &d : declared )
    if ( !d.horizon.isEmpty() && ( d.layerId.startsWith( mainPrefix ) ||
                                   d.layerId.startsWith( PaleoLayerVocabulary::kConstraintGeometryViewPrefix ) ) )
      horizons.insert( d.horizon );
  for ( const QString &h : std::as_const( horizons ) ) {
    // #742：store 自上次解析后未写过、主层源也与缓存定型一致 → 免重载重解析，
    // 只按缓存核对伴随视图声明（O(1) 次声明比较）。否则保存/取消后重定型主层。
    const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( h );
    ConstraintGeometryTypes *cached = m_geometryTypes->peek( cs, h );
    const bool mainCurrent = cached && !subset.isEmpty() &&
        layers->declaration( QStringLiteral( "constraints.%1" ).arg( h ) ).source == constraintSource( cs, *cached, subset );
    if ( !mainCurrent )
      loadConstraints(h);
    syncConstraintGeometryViews(layers, cs, h, m_geometryTypes->lookup(cs, h));
  }
}

bool ConstraintWorkflow::canStartConstraintSession() const
{
  return constraintStore() && m_layers && ( m_drawSessionStarter || m_editingService );
}

bool ConstraintWorkflow::ensureConstraintSession( const QString &horizon, QString *error )
{
  ConstraintStore *cs = constraintStore();
  QgisLayerService *layers = m_layers.data();
  if ( !cs || !layers || horizon.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "约束编辑会话缺少约束库或图层服务" ) );
    return false;
  }
  const QString layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
  const auto liveSession = [&]() {
    bool editable = false, hasSession = false;
    paleo::qgis::constraintLayerEditState( layers, layerId, nullptr, &editable, &hasSession );
    return editable && hasSession;
  };
  if ( liveSession() )
    return true;
  // 空层位主动编辑：先建表（不改既有行），主图层才可实例化并开会话。
  if ( !cs->ensureSchema( error ) )
    return false;
  if ( layers->declaration( layerId ).layerId.isEmpty() )
  {
    LayerDeclaration decl;
    decl.layerId = layerId;
    decl.horizon = horizon;
    decl.type = QStringLiteral( "vector" );
    QString subsetError;
    const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon, &subsetError );
    if ( subset.isEmpty() )
    {
      if ( error )
        *error = subsetError;
      return false; // 层位名进不了安全过滤器：拒绝（不声明无过滤全表层）
    }
    decl.source = constraintSource(cs, m_geometryTypes->lookup(cs, horizon), subset);
    decl.group = PaleoLayerVocabulary::kConstraintsGroup;
    if ( !layers->declare( decl, error ) )
      return false;
  }
  QString startError;
  bool started = false;
  if ( m_drawSessionStarter )
  {
    started = m_drawSessionStarter( horizon, &startError );
  }
  else if ( QgisEditingService *editing = m_editingService.data() )
  {
    started = toLegacyBool(paleo::qgis::beginConstraintLayerEdit( editing, layers, layerId ), &startError);
  }
  else
  {
    startError = tr( "未绑定编辑服务" );
  }
  if ( !started || !liveSession() )
  {
    paleo::workflow_detail::setError(
        error, tr( "无法开始约束编辑会话，未写入：%1" )
                   .arg( startError.isEmpty() ? tr( "约束图层未进入编辑会话" ) : startError ) );
    return false;
  }
  return true;
}

bool ConstraintWorkflow::drawConstraint( const QString &horizon, const QString &wkt, const QString &type,
                                         int faciesCode, QString *error, QString *constraintIdOut,
                                         const QVariantMap &lineParams )
{
  return drawConstraintResult( horizon, wkt, type, faciesCode, error, constraintIdOut, lineParams )
         != DrawResult::Failed;
}

ConstraintWorkflow::DrawResult ConstraintWorkflow::drawConstraintResult(
    const QString &horizon, const QString &wkt, const QString &type, int faciesCode, QString *message,
    QString *constraintIdOut, const QVariantMap &lineParams )
{
  // 完成绘制即持久化；用户已开启的矢量编辑会话走原生撤销栈，会话外（#742）
  // 记入工作台撤销栈：undo 删除该约束，redo 以原参数重画（id 随之更新）。
  if (horizon.isEmpty()) {
    paleo::workflow_detail::setError(message, tr("没有活动层位，无法绘制约束"));
    return DrawResult::Failed;
  }
  const QString layerId = QStringLiteral("constraints.%1").arg(horizon);
  bool inSession = false;
  paleo::qgis::constraintLayerEditState(m_layers.data(), layerId, nullptr, &inSession, nullptr);
  QString id;
  if (!addConstraint(horizon, wkt, type, faciesCode, message, &id, lineParams))
    return DrawResult::Failed;
  if (constraintIdOut)
    *constraintIdOut = id;
  // W3 部分完成：约束已入库（可撤销），仅图层声明失败且回滚失败——不得
  // 当作未写入（下次重试会制造重复约束）。
  const bool partial = message && !message->isEmpty();
  if (!inSession && m_propertyEdits) {
    auto current = std::make_shared<QString>(id);
    // W1/W2：闭包携带归属存储身份；重放走 ClosureReplay（受控业务修改），
    // 不再进入会话开启路径——同一操作只有闭包栈这一份撤销历史。
    ConstraintStore *cs = constraintStore();
    const QString storeKey = cs ? constraintStoreKey(cs) : QString();
    QPointer<ConstraintWorkflow> self(this);
    m_propertyEdits->record(
        tr("绘制约束"),
        [self, current, storeKey] { return self && self->closureUndoDraw(*current, storeKey); },
        [self, current, horizon, wkt, type, faciesCode, lineParams, storeKey] {
          return self && self->closureRedoDraw(current.get(), horizon, wkt, type, faciesCode, lineParams, storeKey);
        });
  }
  if (constraintStore() && m_layers) {
    QString layerError;
    if (!toLegacyBool(paleo::qgis::applyConstraintLayerStyleAndRepaint(m_layers.data(), layerId), &layerError)) {
      paleo::workflow_detail::setError(message, tr("约束已保存，但矢量图层加载失败：%1").arg(layerError));
      return DrawResult::SavedLayerFailed;
    }
  }
  return partial ? DrawResult::SavedLayerFailed : DrawResult::Saved;
}

bool ConstraintWorkflow::saveConstraintEdits(const QString &horizon, QString *error)
{
  return toLegacyBool(paleo::qgis::commitConstraintLayerEdit(
      m_editingService.data(), m_layers.data(), QStringLiteral("constraints.%1").arg(horizon)), error);
}

bool ConstraintWorkflow::addConstraintThroughSession(const QString &layerId, ConstraintStore *store,
                                                     const QString &horizon, const QString &id, const QString &wkt,
                                                     const QString &storedType, int faciesCode,
                                                     const QString &paramsJson, bool extended, QString *error)
{
  if (!toLegacyBool(paleo::qgis::addConstraintFeatureInSession(
          m_layers.data(), layerId, horizon, id, wkt, storedType, faciesCode, paramsJson, extended), error))
    return false;
  // 会话在命令结束时同步写 store；被拒时它已撤回该命令，这里如实报错。
  for (const QVariantMap &row : store->load(horizon))
    if (row.value(QStringLiteral("id")).toString() == id &&
        row.value(QStringLiteral("type")).toString() == storedType &&
        (!extended || row.value(QStringLiteral("params_json")).toString() == paramsJson) &&
        paleo::qgis::wktsEqual(row.value(QStringLiteral("wkt")).toString(), wkt))
      return true;
  paleo::workflow_detail::setError(error, tr("约束未写入 store（编辑会话已撤回该次绘制）"));
  return false;
}

bool ConstraintWorkflow::addConstraint( const QString &horizon, const QString &wkt,
                                        const QString &type, int faciesCode, QString *error,
                                        QString *constraintIdOut, const QVariantMap &lineParams )
{
  return addConstraintInternal( horizon, wkt, type, faciesCode, error, constraintIdOut, lineParams,
                                ModifyOrigin::User );
}

bool ConstraintWorkflow::addConstraintInternal( const QString &horizon, const QString &wkt,
                                                const QString &type, int faciesCode, QString *error,
                                                QString *constraintIdOut,
                                                const QVariantMap &lineParams, ModifyOrigin origin )
{
  QgisLayerService *layers = m_layers.data();
  if ( !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to a layer service" ) );
    return false;
  }
  if ( wkt.trimmed().isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "constraint geometry WKT is empty" ) );
    return false;
  }
  // 拓扑提交门（QGIS_NATIVE_ADOPTION）：约束几何进 IDW 掩膜前经原生验证
  // ——自相交多边形会让掩膜语义失真，如实拒收不静默修形。
  if ( const QString geomErr = paleo::qgis::validateConstraintGeometry( wkt, tr( "constraint geometry" ) );
       !geomErr.isEmpty() )
  {
    paleo::workflow_detail::setError( error, geomErr );
    return false;
  }
  // W3 预检：subset 可表达性只取决于层位名，提前到任何持久写入之前——
  // 旧实现在持久 append 之后才发现层位进不了安全过滤器。
  if ( ConstraintStore *pre = constraintStore() )
  {
    QString subsetError;
    if ( paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon, &subsetError ).isEmpty() )
    {
      paleo::workflow_detail::setError( error, subsetError );
      return false;
    }
  }

  const QString layerId = QStringLiteral("constraints.%1").arg(horizon);
  bool editing = false, hasSession = false;
  paleo::qgis::constraintLayerEditState(layers, layerId, nullptr, &editing, &hasSession);
  // 无 store 同步会话的编辑缓冲区不能接收新约束（写 store 会被会话回滚覆盖）。
  if (editing && (!constraintStore() || !hasSession))
  {
    paleo::workflow_detail::setError(error, tr("先保存或取消约束编辑，再绘制新约束"));
    return false;
  }
  // W2：闭包重放不得把补偿写进活会话的原生栈（会话内的绘制有自己的原生
  // 撤销）。活会话时如实拒绝——闭包条目原地保留，等会话结束再重放。
  if (origin == ModifyOrigin::ClosureReplay && editing)
  {
    paleo::workflow_detail::setError(error, tr("该层位正在原生编辑会话中，请先保存或取消后再重放撤销/重做"));
    return false;
  }

  // 编号在全库唯一。只看当前层位会从 c-1 重新计，撞上其他层位已有的
  // c-1 后，保存被拒并撤回，空子集又被 QGIS 读成无几何属性表。
  // W4：经 store+revision 键控的编号索引分配，他人写入（revision 变化）后
  // 才重扫一次全库，连续绘制不再逐条全量 load。
  Constraint c;
  if ( ConstraintStore *existing = constraintStore() )
    c.id = QStringLiteral( "c-%1" ).arg( nextConstraintSeq( existing ) );
  else
    c.id = QStringLiteral( "c-%1" ).arg( ++m_inMemorySeq );
  c.type = type;
  c.wkt = wkt;
  c.targetFaciesCode = faciesCode;

  ConstraintStore *cs = constraintStore();
  if ( cs )
  {
    const bool persist = !lineParams.isEmpty() || isPersistedConstraintType( type );
    QString storedType = type;
    QString paramsJson;
    if ( persist )
    {
      paramsJson = lineParamsJson( type, lineParams, error );
      if ( paramsJson.isEmpty() )
        return false;
      storedType = storageTypeForSemantic( semanticForStoredType( type, lineParams ) );
    }
    if ( editing )
    {
      // P2：编辑会话内绘制 → 原生 edit command，进入撤销栈；会话在命令结束时
      // 原子写 store（失败则同步撤回该命令）。撤销/重做/取消会话均可回到绘制前。
      if ( !addConstraintThroughSession( layerId, cs, horizon, c.id, wkt, persist ? storedType : type, faciesCode,
                                         persist ? paramsJson : QString(), persist, error ) )
        return false;
      // 会话命令结束同步推进 store revision：记为已知，避免下一笔绘制重扫。
      noteSelfWrite( cs );
      // 显式编辑中的绘制按命令原子写 store，伴随视图即时同步。
      syncConstraintGeometryViews(layers, cs, horizon, m_geometryTypes->lookup(cs, horizon));
      if ( persist )
        c.type = storedType;
      QVariantMap rec = c.toMap();
      if ( persist )
      {
        rec.insert( QStringLiteral( "params_json" ), paramsJson );
        rec.insert( QStringLiteral( "schema_version" ), 1 );
      }
      rec.insert( QStringLiteral( "horizon" ), horizon );
      rec.insert( QStringLiteral( "facies_code" ), faciesCode );
      m_inMemoryConstraints.append( rec );
      if ( constraintIdOut )
        *constraintIdOut = c.id;
      emit constraintAdded( c.id );
      return true;
    }
    if ( persist )
    {
      if ( !cs->appendExtended( horizon, c.id, wkt, storedType, faciesCode, paramsJson, 1, error ) )
        return false;
      c.type = storedType;
    }
    else if ( !cs->append( horizon, c.id, wkt, type, faciesCode, error ) )
    {
      return false;
    }
    // durable 成功后才发布内存项/撤销项（W3）；自写 revision 记为已知（W4）。
    noteSelfWrite( cs );
    seedConstraintGeometry( cs, horizon, wkt );

    QString subsetError;
    const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon, &subsetError );
    LayerDeclaration decl;
    decl.layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
    decl.horizon = horizon;
    decl.title = constraintLayerTitle(horizon);
    decl.type = QStringLiteral( "vector" );
    decl.source = constraintSource(cs, m_geometryTypes->lookup(cs, horizon), subset);
    decl.group = PaleoLayerVocabulary::kConstraintsGroup;
    if ( !layers->declare( decl, error ) )
    {
      // W3 补偿：持久写入已发生——回收该行并如实报告；补偿失败时按
      // 「已保存、声明未完成」部分完成返回（true + 警告），不伪装未写入。
      QString removeError;
      if ( !cs->remove( c.id, &removeError ) )
      {
        paleo::workflow_detail::setError(
            error, tr( "约束 %1 已保存，但图层声明失败且回滚失败：%2；重新加载工程后可见该约束。" )
                       .arg( c.id, removeError ) );
        QVariantMap partial = c.toMap();
        if ( persist )
        {
          partial.insert( QStringLiteral( "params_json" ), paramsJson );
          partial.insert( QStringLiteral( "schema_version" ), 1 );
        }
        partial.insert( QStringLiteral( "horizon" ), horizon );
        partial.insert( QStringLiteral( "facies_code" ), faciesCode );
        m_inMemoryConstraints.append( partial );
        if ( constraintIdOut )
          *constraintIdOut = c.id;
        emit constraintAdded( c.id );
        return true;
      }
      // 干净回滚：几何缓存种子随 revision 失配自动失效，无内存残留。
      return false;
    }
    syncConstraintGeometryViews(layers, cs, horizon, m_geometryTypes->lookup(cs, horizon));

    QVariantMap rec = c.toMap();
    if ( persist )
    {
      rec.insert( QStringLiteral( "params_json" ), paramsJson );
      rec.insert( QStringLiteral( "schema_version" ), 1 );
    }
    rec.insert( QStringLiteral( "horizon" ), horizon );
    rec.insert( QStringLiteral( "facies_code" ), faciesCode );
    m_inMemoryConstraints.append( rec );
    if ( constraintIdOut )
      *constraintIdOut = c.id;
    emit constraintAdded( c.id );
    return true;
  }

  // Fallback when no store is configured (preserves memory-layer compatibility)
  QVariantMap rec = c.toMap();
  rec.insert( QStringLiteral( "horizon" ), horizon );
  if ( !lineParams.isEmpty() || isPersistedConstraintType( type ) )
  {
    const QString paramsJson = lineParamsJson( type, lineParams, error );
    if ( paramsJson.isEmpty() )
      return false;
    c.type = storageTypeForSemantic( semanticForStoredType( type, lineParams ) );
    rec.insert( QStringLiteral( "type" ), c.type );
    rec.insert( QStringLiteral( "params_json" ), paramsJson );
    rec.insert( QStringLiteral( "schema_version" ), 1 );
  }
  m_inMemoryConstraints.append( rec );

  QStringList wkts;
  for ( const QVariantMap &m : m_inMemoryConstraints )
  {
    if ( m.value( QStringLiteral( "horizon" ) ).toString() == horizon )
      wkts << m.value( QStringLiteral( "wkt" ) ).toString();
  }

  LayerDeclaration decl;
  decl.layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
  decl.horizon = horizon;
  decl.title = constraintLayerTitle(horizon);
  decl.type = QStringLiteral( "vector" );
  decl.source = QStringLiteral( "memory|%1" ).arg( wkts.join( QLatin1Char( '|' ) ) );
  decl.group = PaleoLayerVocabulary::kConstraintsGroup;
  if ( !layers->declare( decl, error ) )
  {
    m_inMemoryConstraints.removeLast();
    return false;
  }

  if ( constraintIdOut )
    *constraintIdOut = c.id;
  emit constraintAdded( c.id );
  return true;
}
