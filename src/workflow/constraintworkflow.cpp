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
#include "../qgis/factorcontour.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/qgiseditingservice.h"    // 拓扑提交门（geometryCommitError）
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/qgisstyleservice.h"      // applyFaciesBoundaryStyle
#include "../services/jobrunner.h"
#include "../services/singlefactordef.h"
#include "boundarysemantics.h"             // 相界地质语义类型词表
#include "derivedassets.h"
#include "algorithmpublish.h"
#include "mappingworkflow.h"
#include "io/areamodel.h"
#include "qgis/projectmapreference.h"
#include <paleo_data/service.h>

#include <QDateTime>
#include <qgsexception.h>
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

#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsfield.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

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

ConstraintWorkflow::ConstraintWorkflow( QgisProcessingService *proc, QgisLayerService *layers, QObject *parent )
  : QObject( parent ), m_proc( proc ), m_layers( layers ), m_geometryTypes( std::make_unique<GeometryTypeCache>() )
{
}

ConstraintWorkflow::~ConstraintWorkflow() = default;

QString ConstraintWorkflow::ensureProjectBoundary(QString *error)
{
  if(error)error->clear();
  if(!catalog()||!layerService()||projectDir().isEmpty())return {};
  paleo::data::ProjectPlanarRange range;
  if(paleo::area_model::projectRange(paleo::area_model::directory(projectDir()),range,error)!=paleo::area_model::Read::Ready)return {};
  const auto &r=range.merged;
  if(!r.valid||r.coordinateUnit!="m"){
    if(error)*error=tr("工区范围不可用：%1").arg(QString::fromStdString(range.status));return {};
  }
  const QgsRectangle extent(r.minX,r.minY,r.maxX,r.maxY);
  const QgsCoordinateReferenceSystem crs(QString::fromStdString(r.coordinateSystem));
  const QString id=QStringLiteral("boundary.project_range");
  const QVariantMap signature{{"xmin",r.minX},{"ymin",r.minY},{"xmax",r.maxX},{"ymax",r.maxY},{"crs",crs.toWkt()}};
  DerivedAssetRegistrar registrar(catalog(),projectDir());
  QString path;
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
    if(!st.isValid()||!paleo::mapreference::writeAreaRange(st.absolutePath,extent,crs,error))return {};
    QVariantMap extra{{"range",signature},{"range_source","DataService.readProjectPlanarRange"},{"status",QString::fromStdString(range.status)}};
    if(!registrar.commit(st,{},paleo::area_model::directory(projectDir()),extra,error))return {};
    path=st.absolutePath;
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

namespace
{
QString semanticForStoredType( const QString &type, const QVariantMap &lineParams )
{
  const QString given = lineParams.value( QStringLiteral( "semantic" ) ).toString();
  if ( !given.isEmpty() )
    return given;
  if ( type == QLatin1String( "break_line" ) || type == QLatin1String( "hard_barrier" ) )
    return QStringLiteral( "hard_barrier" );
  if ( type == QLatin1String( "direction_line" ) || type == QLatin1String( "direction_guide" ) )
    return QStringLiteral( "direction_guide" );
  return type;
}

QString storageTypeForSemantic( const QString &semantic )
{
  if ( semantic == QLatin1String( "hard_barrier" ) || semantic == QLatin1String( "break_line" ) )
    return QStringLiteral( "break_line" );
  if ( semantic == QLatin1String( "direction_guide" ) || semantic == QLatin1String( "direction_line" ) )
    return QStringLiteral( "direction_line" );
  return semantic;
}

bool isPersistedConstraintType( const QString &type )
{
  return type == QLatin1String( "break_line" ) || type == QLatin1String( "direction_line" ) ||
         type == QLatin1String( "hard_barrier" ) || type == QLatin1String( "direction_guide" ) ||
         type == QLatin1String( "interpretive_boundary" ) || type == QLatin1String( "contour_stop" ) ||
         type == QLatin1String( "cartographic_detour" );
}

bool knownConstraintSemantic( const QString &semantic )
{
  return semantic == QLatin1String( "hard_barrier" ) || semantic == QLatin1String( "direction_guide" ) ||
         semantic == QLatin1String( "interpretive_boundary" ) || semantic == QLatin1String( "contour_stop" ) ||
         semantic == QLatin1String( "cartographic_detour" );
}

QString lineParamsJson( const QString &type, const QVariantMap &lineParams, QString *error )
{
  const int schema = lineParams.value( QStringLiteral( "schemaVersion" ), 1 ).toInt();
  if ( schema > 1 )
  {
    if ( error )
      *error = QObject::tr( "不认识的约束参数版本：%1" ).arg( schema );
    return QString();
  }
  const QString semantic = semanticForStoredType( type, lineParams );
  if ( !knownConstraintSemantic( semantic ) )
  {
    if ( error )
      *error = QObject::tr( "未知约束语义：%1" ).arg( semantic );
    return QString();
  }
  QVariantMap stored = lineParams;
  stored.insert( QStringLiteral( "schemaVersion" ), 1 );
  stored.insert( QStringLiteral( "semantic" ), semantic );
  if ( !stored.contains( QStringLiteral( "enabled" ) ) )
    stored.insert( QStringLiteral( "enabled" ), true );
  // 上游 BLK_MODE 缺省 = full_block（constraint_semantics.py：未知/缺省
  // 一律按硬隔断处理）。只挂到硬隔断语义上，方向线不写 blockMode。
  if ( semantic == QLatin1String( "hard_barrier" ) &&
       !stored.contains( QStringLiteral( "blockMode" ) ) )
    stored.insert( QStringLiteral( "blockMode" ), QStringLiteral( "full_block" ) );
  if ( !stored.contains( QStringLiteral( "ratio" ) ) )
    stored.insert( QStringLiteral( "ratio" ), semantic == QLatin1String( "direction_guide" ) ? 8.0 : 1.0 );
  if ( !stored.contains( QStringLiteral( "influenceRadius" ) ) )
    stored.insert( QStringLiteral( "influenceRadius" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "coreRadius" ) ) )
    stored.insert( QStringLiteral( "coreRadius" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "softStrength" ) ) )
    stored.insert( QStringLiteral( "softStrength" ), 0.35 );
  if ( !stored.contains( QStringLiteral( "softRadius" ) ) )
    stored.insert( QStringLiteral( "softRadius" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "displayBuffer" ) ) )
    stored.insert( QStringLiteral( "displayBuffer" ), 0.0 );
  if ( !stored.contains( QStringLiteral( "cartographicBuffer" ) ) )
    stored.insert( QStringLiteral( "cartographicBuffer" ), 0.0 );
  return QString::fromUtf8( QJsonDocument( QJsonObject::fromVariantMap( stored ) ).toJson( QJsonDocument::Compact ) );
}

QString constraintLayerTitle(const QString &horizon)
{
  return ConstraintWorkflow::tr("%1 约束线").arg(horizon);
}

// #742：层位几何类型快照。all 含空几何的类型（OGR 定型口径），present 只计
// 非空几何（伴随视图口径）；mainType 缓存主层探针结果，避免每次重开 OGR。
struct ConstraintGeometryTypes
{
  QString storeKey;
  quint64 revision = 0;
  QSet<Qgis::GeometryType> all;
  QSet<Qgis::GeometryType> present;
  bool probed = false;
  QString probedSource;
  Qgis::GeometryType probedMainType = Qgis::GeometryType::Unknown;
};

QString constraintStoreKey(const ConstraintStore *store)
{
  return QDir::cleanPath(QFileInfo(store->gpkgPath()).absoluteFilePath());
}

ConstraintGeometryTypes scanConstraintGeometryTypes(const QVector<QVariantMap> &rows)
{
  ConstraintGeometryTypes types;
  for (const QVariantMap &row : rows)
  {
    const QgsGeometry geometry = QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString());
    types.all.insert(geometry.type());
    if (!geometry.isNull() && !geometry.isEmpty())
      types.present.insert(geometry.type());
  }
  return types;
}

QString constraintSource(const ConstraintStore *store, const ConstraintGeometryTypes &geometry, const QString &subset)
{
  const QSet<Qgis::GeometryType> &types = geometry.all;
  QString source = QStringLiteral("%1|layername=constraints").arg(store->gpkgPath());
  // OGR 从全表首要素推断类型；单一几何层位显式定型，空约束层默认是线。
  if (types.isEmpty() || types == QSet<Qgis::GeometryType>{Qgis::GeometryType::Line})
    source += QStringLiteral("|geometrytype=LineString");
  else if (types == QSet<Qgis::GeometryType>{Qgis::GeometryType::Point})
    source += QStringLiteral("|geometrytype=Point");
  else if (types == QSet<Qgis::GeometryType>{Qgis::GeometryType::Polygon})
    source += QStringLiteral("|geometrytype=Polygon");
  return source + subset;
}

// 混合几何层位的主层不按类型过滤，以覆盖全部行；伴随矢量视图补齐
// 主层渲染类型之外的点/线/面。单一几何层位则使用明确的类型，避免空表推断。
QString constraintGeometryViewSuffix( Qgis::GeometryType type )
{
  switch ( type )
  {
    case Qgis::GeometryType::Point:
      return QStringLiteral( "point" );
    case Qgis::GeometryType::Line:
      return QStringLiteral( "line" );
    case Qgis::GeometryType::Polygon:
      return QStringLiteral( "polygon" );
    default:
      return {};
  }
}

void syncConstraintGeometryViews( QgisLayerService *layers, ConstraintStore *store, const QString &horizon,
                                  ConstraintGeometryTypes &geometry )
{
  if ( !layers || !store || horizon.isEmpty() )
    return;
  const QString base = QStringLiteral( "%1|layername=constraints" ).arg( store->gpkgPath() );
  const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon );
  if ( subset.isEmpty() )
  {
    // 层位名含 '|' 等无法安全进入 OGR URI 的字符：主约束层本就无法声明，
    // 伴随视图同步无从谈起——如实告警，绝不退化成无过滤全表层。
    qWarning() << "[ConstraintWorkflow] horizon not representable in subset URI, skip view sync:" << horizon;
    return;
  }
  const QSet<Qgis::GeometryType> &present = geometry.present;
  Qgis::GeometryType mainType = Qgis::GeometryType::Unknown;
  if ( !present.isEmpty() )
  {
    const QString source = constraintSource( store, geometry, subset );
    if ( !geometry.probed || geometry.probedSource != source )
    {
      const QgsVectorLayer probe( source, QStringLiteral( "probe" ), QStringLiteral( "ogr" ) );
      geometry.probed = true;
      geometry.probedSource = source;
      geometry.probedMainType = probe.isValid() ? probe.geometryType() : Qgis::GeometryType::Unknown;
    }
    mainType = geometry.probedMainType;
  }
  if (auto *live = qobject_cast<QgsVectorLayer *>(layers->layer(QStringLiteral("constraints.%1").arg(horizon))))
    mainType = live->geometryType();
  static const struct
  {
    Qgis::GeometryType type;
    const char *ogrName;
    const char *title;
  } kViews[] = { { Qgis::GeometryType::Point, "Point", "约束（点）" },
                 { Qgis::GeometryType::Line, "LineString", "约束（线）" },
                 { Qgis::GeometryType::Polygon, "Polygon", "约束（面）" } };
  for ( const auto &view : kViews )
  {
    const QString layerId =
        QStringLiteral( "%1%2.%3" ).arg( PaleoLayerVocabulary::kConstraintGeometryViewPrefix, horizon, constraintGeometryViewSuffix( view.type ) );
    if ( present.contains( view.type ) && view.type != mainType )
    {
      LayerDeclaration decl;
      decl.layerId = layerId;
      decl.horizon = horizon;
      decl.type = QStringLiteral( "vector" );
      decl.source = base + QStringLiteral( "|geometrytype=%1" ).arg( QLatin1String( view.ogrName ) ) + subset;
      decl.group = PaleoLayerVocabulary::kConstraintsGroup;
      decl.title = QStringLiteral( "%1 · %2" ).arg( QString::fromUtf8( view.title ), horizon );
      const LayerDeclaration existing = layers->declaration( layerId );
      if ( existing.source != decl.source || existing.title != decl.title )
        layers->declare( decl );
    }
    else if ( !layers->declaration( layerId ).layerId.isEmpty() )
    {
      layers->removeDeclaration( layerId );
    }
  }
}

} // namespace

struct ConstraintWorkflow::GeometryTypeCache
{
  QHash<QString, ConstraintGeometryTypes> byHorizon;
  int parses = 0;

  // rows 非空 = 调用方刚按该层位读出的当前行，未命中时直接用它解析（不再重读）。
  ConstraintGeometryTypes &lookup( ConstraintStore *store, const QString &horizon,
                                   const QVector<QVariantMap> *rows = nullptr )
  {
    const QString key = constraintStoreKey( store );
    const quint64 revision = ConstraintStore::revision( store->gpkgPath() );
    auto it = byHorizon.find( horizon );
    if ( it != byHorizon.end() && it->storeKey == key && it->revision == revision )
      return *it;
    ConstraintGeometryTypes fresh = scanConstraintGeometryTypes( rows ? *rows : store->load( horizon ) );
    ++parses;
    fresh.storeKey = key;
    fresh.revision = revision;
    return *byHorizon.insert( horizon, fresh );
  }

  // 只查不建：store 自上次解析后未被写过才返回条目。
  ConstraintGeometryTypes *peek( ConstraintStore *store, const QString &horizon )
  {
    auto it = byHorizon.find( horizon );
    if ( it == byHorizon.end() || it->storeKey != constraintStoreKey( store ) ||
         it->revision != ConstraintStore::revision( store->gpkgPath() ) )
      return nullptr;
    return &*it;
  }
};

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
    const QgsMapLayer *layer = layers->layer( QStringLiteral( "constraints.%1" ).arg( it.key() ) );
    if ( qgisLayerId.isEmpty() || !layer || layer->id() == qgisLayerId )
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
    auto *layer = qobject_cast<QgsVectorLayer *>( layers->layer( layerId ) );
    return layer && layer->isEditable() && layer->property( "paleoConstraintEditSession" ).toBool();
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
    auto *layer = qobject_cast<QgsVectorLayer *>( layers->instantiate( layerId, &startError ) );
    started = layer && editing->beginEdit( layer, &startError );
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
  auto *sessionLayer = m_layers ? qobject_cast<QgsVectorLayer *>(m_layers->layer(layerId)) : nullptr;
  const bool inSession = sessionLayer && sessionLayer->isEditable();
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
    auto *layer = qobject_cast<QgsVectorLayer *>(m_layers->instantiate(layerId, &layerError));
    if (!layer) {
      paleo::workflow_detail::setError(message, tr("约束已保存，但矢量图层加载失败：%1").arg(layerError));
      return DrawResult::SavedLayerFailed;
    }
    QgisStyleService::applyConstraintLayerStyle(layer);
    layer->triggerRepaint();
  }
  return partial ? DrawResult::SavedLayerFailed : DrawResult::Saved;
}

bool ConstraintWorkflow::saveConstraintEdits(const QString &horizon, QString *error)
{
  auto *layer = m_layers ? qobject_cast<QgsVectorLayer *>(m_layers->layer(QStringLiteral("constraints.%1").arg(horizon))) : nullptr;
  if (!layer || !layer->isEditable())
    return true;
  if (!m_editingService || !layer->property("paleoConstraintEditSession").toBool()) {
    paleo::workflow_detail::setError(error, tr("约束图层未接入工程编辑服务，无法保存当前修改"));
    return false;
  }
  return m_editingService->commitEdit(layer, error);
}

bool ConstraintWorkflow::addConstraintThroughSession(QgsVectorLayer *layer, ConstraintStore *store,
                                                     const QString &horizon, const QString &id, const QString &wkt,
                                                     const QString &storedType, int faciesCode,
                                                     const QString &paramsJson, bool extended, QString *error)
{
  QgsFeature feature(layer->fields());
  const auto set = [&](const QString &name, const QVariant &value) {
    const int index = layer->fields().indexFromName(name);
    if (index >= 0)
      feature.setAttribute(index, value);
    return index >= 0;
  };
  if (!set(QStringLiteral("id"), id) || !set(QStringLiteral("horizon"), horizon) ||
      !set(QStringLiteral("type"), storedType) ||
      (extended && (!set(QStringLiteral("params_json"), paramsJson) || !set(QStringLiteral("schema_version"), 1))))
  {
    paleo::workflow_detail::setError(error, tr("约束编辑缓冲区缺少身份或语义字段"));
    return false;
  }
  set(QStringLiteral("facies_code"), faciesCode);
  set(QStringLiteral("weight"), 1.0); // 与 ConstraintStore::append 默认权重一致
  feature.setGeometry(QgsGeometry::fromWkt(wkt));
  layer->beginEditCommand(tr("绘制约束"));
  if (!layer->addFeature(feature))
  {
    layer->destroyEditCommand();
    paleo::workflow_detail::setError(error, tr("约束写入编辑缓冲区失败"));
    return false;
  }
  layer->endEditCommand();
  // 会话在命令结束时同步写 store；被拒时它已撤回该命令，这里如实报错。
  for (const QVariantMap &row : store->load(horizon))
    if (row.value(QStringLiteral("id")).toString() == id &&
        row.value(QStringLiteral("type")).toString() == storedType &&
        (!extended || row.value(QStringLiteral("params_json")).toString() == paramsJson) &&
        QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString()).equals(QgsGeometry::fromWkt(wkt)))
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
  if ( const QString geomErr = QgisEditingService::geometryCommitError(
           QgsGeometry::fromWkt( wkt ), tr( "constraint geometry" ) );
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

  auto *editing = qobject_cast<QgsVectorLayer *>(layers->layer(QStringLiteral("constraints.%1").arg(horizon)));
  if (editing && !editing->isEditable())
    editing = nullptr;
  // 无 store 同步会话的编辑缓冲区不能接收新约束（写 store 会被会话回滚覆盖）。
  if (editing && (!constraintStore() || !editing->property("paleoConstraintEditSession").toBool()))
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
      if ( !addConstraintThroughSession( editing, cs, horizon, c.id, wkt, persist ? storedType : type, faciesCode,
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

bool ConstraintWorkflow::updateConstraintLine(const QString &id, const QVariantMap &lineParams, QString *error)
{
  return updateConstraintLines({id}, lineParams, error);
}

bool ConstraintWorkflow::updateConstraintLines(const QStringList &ids, const QVariantMap &patch, QString *error)
{
  if (ids.isEmpty() || ids.contains(QString()))
  {
    paleo::workflow_detail::setError(error, tr("缺少约束 id"));
    return false;
  }
  ConstraintStore *cs = constraintStore();
  auto rows = cs ? cs->load() : m_inMemoryConstraints;
  QString horizon;
  QSet<QString> pending(ids.cbegin(), ids.cend());
  QHash<QString, QVariantMap> updates;
  for (QVariantMap &row : rows)
  {
    const QString id = row.value(QStringLiteral("id")).toString();
    if (!pending.contains(id))
      continue;
    const QString h = row.value(QStringLiteral("horizon")).toString();
    if (!horizon.isEmpty() && horizon != h)
    {
      paleo::workflow_detail::setError(error, tr("批量编辑仅允许同一层位的约束"));
      return false;
    }
    horizon = h;
    if (QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString()).type() != Qgis::GeometryType::Line)
    {
      paleo::workflow_detail::setError(error, tr("约束语义改型仅适用于线要素"));
      return false;
    }
    const QByteArray json = row.value(QStringLiteral("params_json")).toString().toUtf8();
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson(json, &parseError);
    if (!json.isEmpty() && (parseError.error != QJsonParseError::NoError || !doc.isObject()))
    {
      paleo::workflow_detail::setError(error, tr("约束参数 JSON 无效：%1").arg(id));
      return false;
    }
    QVariantMap params = doc.object().toVariantMap();
    for (auto it = patch.cbegin(); it != patch.cend(); ++it)
      if (it.key() != QLatin1String("geometryAzimuth"))
        params.insert(it.key(), it.value());
    if (patch.contains(QStringLiteral("geometryAzimuth")))
    {
      QgsGeometry geometry = QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString());
      const auto line = geometry.asPolyline();
      const double angle = patch.value(QStringLiteral("geometryAzimuth")).toDouble();
      if (line.size() < 2 || !std::isfinite(angle) || angle < 0 || angle > 360)
      {
        paleo::workflow_detail::setError(error, tr("方向角仅适用于非空约束折线，范围为 0–360 度"));
        return false;
      }
      const auto &a = line.first(), &b = line.last();
      if (a == b)
      {
        paleo::workflow_detail::setError(error, tr("闭合约束线没有唯一方向角"));
        return false;
      }
      const double current = std::atan2(b.x()-a.x(), b.y()-a.y()) * 180.0 / std::acos(-1.0);
      geometry.rotate(angle - current, geometry.centroid().asPoint());
      row.insert(QStringLiteral("wkt"), geometry.asWkt(17));
    }
    const QString text = lineParamsJson(row.value(QStringLiteral("type")).toString(), params, error);
    if (text.isEmpty())
      return false;
    row.insert(QStringLiteral("type"), storageTypeForSemantic(semanticForStoredType(row.value(QStringLiteral("type")).toString(), params)));
    row.insert(QStringLiteral("params_json"), text);
    row.insert(QStringLiteral("schema_version"), 1);
    updates.insert(id, row);
    pending.remove(id);
  }
  if (!pending.isEmpty())
  {
    paleo::workflow_detail::setError(error, tr("找不到约束 %1").arg(*pending.cbegin()));
    return false;
  }
  // P4：可开会话时（UI 启动器或已绑定编辑服务）语义改型也走会话，进撤销栈；
  // 未绑定任何会话来源的裸用路径（测试壳/批处理）维持事务化直写。
  if (canStartConstraintSession() && !ensureConstraintSession(horizon, error))
    return false;
  auto *layer = m_layers ? qobject_cast<QgsVectorLayer *>(m_layers->layer(QStringLiteral("constraints.%1").arg(horizon))) : nullptr;
  if (layer && layer->isEditable())
  {
    if (!cs || !layer->property("paleoConstraintEditSession").toBool())
    {
      paleo::workflow_detail::setError(error, tr("约束编辑尚未接入 store 同步会话"));
      return false;
    }
    layer->beginEditCommand(tr("批量修改约束参数"));
    for (const QVariantMap &row : updates)
    {
      const qlonglong fid = row.value(QStringLiteral("fid")).toLongLong();
      QgsGeometry geometry = QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString());
      if (patch.contains(QStringLiteral("geometryAzimuth")) &&
          !layer->changeGeometry(fid, geometry))
      {
        layer->destroyEditCommand();
        paleo::workflow_detail::setError(error, tr("修改约束方向角失败"));
        return false;
      }
      for (const QString &key : {QStringLiteral("type"), QStringLiteral("params_json"), QStringLiteral("schema_version")})
        if (!layer->changeAttributeValue(fid, layer->fields().indexFromName(key), row.value(key)))
        {
          layer->destroyEditCommand();
          paleo::workflow_detail::setError(error, tr("修改约束编辑缓冲区失败"));
          return false;
        }
    }
    layer->endEditCommand();
    // A rejected store transaction reverts the native command synchronously.
    const auto persisted = cs->load(horizon);
    QSet<QString> verified;
    for (const QVariantMap &row : persisted)
    {
      const QString id = row.value(QStringLiteral("id")).toString();
      if (!updates.contains(id))
        continue;
      const auto expected = updates.value(id);
      if (row.value(QStringLiteral("params_json")) != expected.value(QStringLiteral("params_json")) ||
          row.value(QStringLiteral("type")) != expected.value(QStringLiteral("type")) ||
          !QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString()).equals(
              QgsGeometry::fromWkt(expected.value(QStringLiteral("wkt")).toString())))
      {
        paleo::workflow_detail::setError(error, tr("约束参数未写入 store"));
        return false;
      }
      verified.insert(id);
    }
    if (verified.size() != updates.size())
    {
      paleo::workflow_detail::setError(error, tr("约束参数未写入 store"));
      return false;
    }
  }
  else if (cs)
  {
    QVector<QVariantMap> horizonRows;
    for (const QVariantMap &row : rows)
      if (row.value(QStringLiteral("horizon")).toString() == horizon)
        horizonRows.append(row);
    if (!cs->replaceHorizon(horizon, horizonRows, error))
      return false;
    if (layer)
    {
      layer->reload();
      layer->triggerRepaint();
    }
  }
  else
    m_inMemoryConstraints = rows;
  for (auto it = updates.cbegin(); it != updates.cend(); ++it)
    notifyConstraintLineUpdated(it.key());
  return true;
}

bool ConstraintWorkflow::switchConstraintSemantic(const QString &id, const QString &semantic, QString *error)
{
  return updateConstraintLines({id}, {{QStringLiteral("semantic"), semantic}}, error);
}

bool ConstraintWorkflow::removeConstraint( const QString &constraintId, QString *error )
{
  return removeConstraintInternal( constraintId, error, ModifyOrigin::User );
}

bool ConstraintWorkflow::removeConstraintInternal( const QString &constraintId, QString *error,
                                                   ModifyOrigin origin )
{
  if ( constraintId.trimmed().isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "缺少约束 id" ) );
    return false;
  }
  ConstraintStore *cs = constraintStore();
  if ( !cs )
  {
    const auto removed = std::remove_if(
        m_inMemoryConstraints.begin(), m_inMemoryConstraints.end(),
        [&constraintId]( const QVariantMap &rec ) {
          return rec.value( QStringLiteral( "id" ) ).toString() == constraintId;
        } );
    if ( removed == m_inMemoryConstraints.end() )
    {
      paleo::workflow_detail::setError( error, tr( "找不到约束 %1" ).arg( constraintId ) );
      return false;
    }
    m_inMemoryConstraints.erase( removed, m_inMemoryConstraints.end() );
    emit constraintRemoved( constraintId );
    return true;
  }
  // 一次定位：行、层位、fid 全部来自同一份读取（旧实现 4 次全量 load）。
  QVariantMap target;
  for ( const QVariantMap &row : cs->load() )
  {
    if ( row.value( QStringLiteral( "id" ) ).toString() == constraintId )
    {
      target = row;
      break;
    }
  }
  if ( target.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "找不到约束 %1" ).arg( constraintId ) );
    return false;
  }
  const QString rowHorizon = target.value( QStringLiteral( "horizon" ) ).toString();
  // P4：同 updateConstraintLines——可开会话时删除也走会话（可撤销）。
  // W2：仅用户入口允许开会话；闭包重放绝不开启另一种编辑会话。
  if ( origin == ModifyOrigin::User )
  {
    if ( canStartConstraintSession() && !ensureConstraintSession( rowHorizon, error ) )
      return false;
  }
  auto *layer = m_layers ? qobject_cast<QgsVectorLayer *>( m_layers->layer(
      QStringLiteral( "constraints.%1" ).arg( rowHorizon ) ) ) : nullptr;
  if ( layer && layer->isEditable() )
  {
    if ( !cs || !layer->property( "paleoConstraintEditSession" ).toBool() )
    {
      paleo::workflow_detail::setError( error, tr( "约束编辑尚未接入 store 同步会话" ) );
      return false;
    }
    if ( origin == ModifyOrigin::ClosureReplay )
    {
      // W2：活会话内的删除有自己的原生撤销——闭包重放不得叠加第二份历史。
      paleo::workflow_detail::setError(
          error, tr( "该层位正在原生编辑会话中，请先保存或取消后再重放撤销/重做" ) );
      return false;
    }
    layer->beginEditCommand( tr( "删除约束" ) );
    if ( !layer->deleteFeature( target.value( QStringLiteral( "fid" ) ).toLongLong() ) )
    {
      layer->destroyEditCommand();
      paleo::workflow_detail::setError( error, tr( "删除约束失败" ) );
      return false;
    }
    layer->endEditCommand();
    // 会话命令结束同步写 store：按层位读回一份，既做删除验证也是视图
    // 同步的输入（不再全库重读）。
    const QVector<QVariantMap> remaining = cs->load( rowHorizon );
    for ( const auto &row : remaining )
      if ( row.value( QStringLiteral( "id" ) ).toString() == constraintId )
      {
        paleo::workflow_detail::setError( error, tr( "删除约束未写入 store" ) );
        return false;
      }
    noteSelfWrite( cs );
    syncConstraintGeometryViews( m_layers.data(), cs, rowHorizon,
                                 m_geometryTypes->lookup( cs, rowHorizon, &remaining ) );
    const auto pruned = std::remove_if(
        m_inMemoryConstraints.begin(), m_inMemoryConstraints.end(),
        [&constraintId]( const QVariantMap &rec ) {
          return rec.value( QStringLiteral( "id" ) ).toString() == constraintId;
        } );
    m_inMemoryConstraints.erase( pruned, m_inMemoryConstraints.end() );
    emit constraintRemoved( constraintId );
    return true;
  }
  // 直写删除（无会话；闭包重放也走这里——重放不开会话）。
  if ( !cs->remove( constraintId, error ) )
    return false;
  noteSelfWrite( cs );
  {
    // 视图同步：一次按层位读回，兼作几何类型缓存的输入。
    const QVector<QVariantMap> rows = cs->load( rowHorizon );
    syncConstraintGeometryViews( m_layers.data(), cs, rowHorizon,
                                 m_geometryTypes->lookup( cs, rowHorizon, &rows ) );
  }
  const auto removed = std::remove_if(
      m_inMemoryConstraints.begin(), m_inMemoryConstraints.end(),
      [&constraintId]( const QVariantMap &rec ) {
        return rec.value( QStringLiteral( "id" ) ).toString() == constraintId;
      } );
  m_inMemoryConstraints.erase( removed, m_inMemoryConstraints.end() );
  emit constraintRemoved( constraintId );
  return true;
}

bool ConstraintWorkflow::closureGuard( const QString &storeKey, QString *error ) const
{
  // W1：闭包携带归属存储身份。空 key = 绘制时无存储的内存工作流；此后若
  // 绑定了工程存储，该条目不再适用（重放只会对着新库找不到目标）——如实
  // 拒绝并保留条目，而非静默失败。换库/换工程后 key 不符同样拒绝。
  if ( storeKey.isEmpty() )
  {
    if ( constraintStore() )
    {
      paleo::workflow_detail::setError(
          error, tr( "该撤销条目绘制于无存储会话，当前已绑定工程存储，条目保留原位" ) );
      return false;
    }
    return true;
  }
  ConstraintStore *cs = constraintStore();
  if ( !cs || constraintStoreKey( cs ) != storeKey )
  {
    paleo::workflow_detail::setError(
        error, tr( "约束绘制所属工程已切换，撤销/重做条目保留原位" ) );
    return false;
  }
  return true;
}

bool ConstraintWorkflow::closureUndoDraw( const QString &constraintId, const QString &storeKey )
{
  QString error;
  return closureGuard( storeKey, &error ) &&
         removeConstraintInternal( constraintId, &error, ModifyOrigin::ClosureReplay );
}

bool ConstraintWorkflow::closureRedoDraw( QString *current, const QString &horizon, const QString &wkt,
                                          const QString &type, int faciesCode,
                                          const QVariantMap &lineParams, const QString &storeKey )
{
  // W2：重放以原参数重画并更新闭包内共享的业务 id（合法的 id 再分配），
  // 绝不进入会话路径或以行号/几何相等猜回对象。
  if ( !current )
    return false;
  QString error;
  if ( !closureGuard( storeKey, &error ) )
    return false;
  QString again;
  if ( !addConstraintInternal( horizon, wkt, type, faciesCode, nullptr, &again, lineParams,
                               ModifyOrigin::ClosureReplay ) )
    return false;
  *current = again;
  return true;
}

int ConstraintWorkflow::nextConstraintSeq( ConstraintStore *store )
{
  // W4：编号索引。首次（或换库）一次全库扫描建索引；此后仅当 revision 与
  // 记录不符（他人写入/会话持久化/另一实例）才重扫并入已知最大值；自身
  // 写入经 noteSelfWrite 记录 revision，不把缓存顶掉。
  const QString key = constraintStoreKey( store );
  const quint64 revision = ConstraintStore::revision( store->gpkgPath() );
  const auto scan = [store] {
    int maxSeq = 0;
    for ( const QVariantMap &row : store->load() )
    {
      const QString id = row.value( QStringLiteral( "id" ) ).toString();
      if ( !id.startsWith( QLatin1String( "c-" ) ) )
        continue;
      bool ok = false;
      const int num = id.mid( 2 ).toInt( &ok );
      if ( ok && num > maxSeq )
        maxSeq = num;
    }
    return maxSeq;
  };
  if ( !m_seqIndex.seeded || m_seqIndex.storeKey != key )
  {
    m_seqIndex = SequenceIndex{ key, revision, scan(), true };
  }
  else if ( m_seqIndex.revision != revision )
  {
    m_seqIndex.maxSeq = std::max( m_seqIndex.maxSeq, scan() );
    m_seqIndex.revision = revision;
  }
  m_inMemorySeq = std::max( m_inMemorySeq, m_seqIndex.maxSeq );
  return ++m_seqIndex.maxSeq;
}

void ConstraintWorkflow::noteSelfWrite( ConstraintStore *store )
{
  // 自身写入（append/remove/会话持久化）后把当前 revision 记为已知，
  // 同实例的下一笔操作不必因自己的写而重扫编号索引。
  if ( m_seqIndex.seeded && m_seqIndex.storeKey == constraintStoreKey( store ) )
    m_seqIndex.revision = ConstraintStore::revision( store->gpkgPath() );
}

void ConstraintWorkflow::seedConstraintGeometry( ConstraintStore *store, const QString &horizon,
                                                 const QString &wkt )
{
  // W4：新增行的几何类型直接并入同库缓存条目并把 revision 记为已知——
  // 单条绘制后不再全量重读重解析整层位。换库或首条（无缓存条目）不动
  // 缓存，由 lookup 按需定型（正确性优先）。
  const QString key = constraintStoreKey( store );
  auto it = m_geometryTypes->byHorizon.find( horizon );
  if ( it == m_geometryTypes->byHorizon.end() || it->storeKey != key )
    return;
  const QgsGeometry geometry = QgsGeometry::fromWkt( wkt );
  it->all.insert( geometry.type() );
  if ( !geometry.isNull() && !geometry.isEmpty() )
    it->present.insert( geometry.type() );
  it->revision = ConstraintStore::revision( store->gpkgPath() );
}

bool ConstraintWorkflow::importConstraintBatch( const QString &horizon,
                                                const QVector<paleo::ImportedConstraintRecord> &records,
                                                QString *error, QStringList *createdOut )
{
  if ( createdOut )
    createdOut->clear();
  if ( horizon.isEmpty() || records.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "批量导入缺少层位或记录" ) );
    return false;
  }
  QgisLayerService *layers = m_layers.data();
  if ( !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to a layer service" ) );
    return false;
  }
  ConstraintStore *cs = constraintStore();
  if ( !cs )
  {
    // 无存储兜底（测试壳/内存工作流）：逐条走内存路径，行为与旧导入一致。
    for ( const auto &record : records )
    {
      QString cid;
      if ( !addConstraint( horizon, record.wkt, record.type, -1, error, &cid, record.params ) )
        return false;
      if ( createdOut )
        *createdOut << cid;
    }
    return true;
  }
  // 预验证（W4）：所有可判定的拒绝条件在写库前批量发现——层位 subset、
  // 活会话互斥（会话快照提交会把批外写入整层覆盖）、几何提交门、参数 JSON。
  QString subsetError;
  const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon, &subsetError );
  if ( subset.isEmpty() )
  {
    paleo::workflow_detail::setError( error, subsetError );
    return false;
  }
  auto *editing = qobject_cast<QgsVectorLayer *>(
      layers->layer( QStringLiteral( "constraints.%1" ).arg( horizon ) ) );
  if ( editing && editing->isEditable() )
  {
    paleo::workflow_detail::setError( error, tr( "该层位正在约束编辑会话中，请先保存或取消再导入" ) );
    return false;
  }
  QVector<ConstraintStore::BatchAppend> batch;
  batch.reserve( records.size() );
  for ( const auto &record : records )
  {
    if ( record.wkt.trimmed().isEmpty() )
    {
      paleo::workflow_detail::setError( error, tr( "constraint geometry WKT is empty" ) );
      return false;
    }
    if ( const QString geomErr = QgisEditingService::geometryCommitError(
             QgsGeometry::fromWkt( record.wkt ), tr( "constraint geometry" ) );
         !geomErr.isEmpty() )
    {
      paleo::workflow_detail::setError( error, geomErr );
      return false;
    }
    ConstraintStore::BatchAppend row;
    row.horizon = horizon;
    row.wkt = record.wkt;
    row.type = record.type;
    row.faciesCode = -1;
    if ( !record.params.isEmpty() || isPersistedConstraintType( record.type ) )
    {
      row.paramsJson = lineParamsJson( record.type, record.params, error );
      if ( row.paramsJson.isEmpty() )
        return false;
      row.type = storageTypeForSemantic( semanticForStoredType( record.type, record.params ) );
      row.schemaVersion = 1;
    }
    batch.append( row );
  }
  if ( !cs->ensureSchema( error ) )
    return false;
  // 一次编号扫描，整批连续分配（appendBatch 负责批内唯一 + 存量查重）。
  for ( auto &row : batch )
    row.id = QStringLiteral( "c-%1" ).arg( nextConstraintSeq( cs ) );
  if ( !cs->appendBatch( batch, error ) )
    return false;
  noteSelfWrite( cs );
  // 内存投影 + 几何缓存：一次合并更新，不逐条重读。
  for ( const auto &row : batch )
  {
    Constraint c;
    c.id = row.id;
    c.type = row.type;
    c.wkt = row.wkt;
    c.targetFaciesCode = row.faciesCode;
    QVariantMap rec = c.toMap();
    if ( !row.paramsJson.isEmpty() )
    {
      rec.insert( QStringLiteral( "params_json" ), row.paramsJson );
      rec.insert( QStringLiteral( "schema_version" ), row.schemaVersion );
    }
    rec.insert( QStringLiteral( "horizon" ), horizon );
    rec.insert( QStringLiteral( "facies_code" ), row.faciesCode );
    m_inMemoryConstraints.append( rec );
    seedConstraintGeometry( cs, horizon, row.wkt );
    if ( createdOut )
      *createdOut << row.id;
  }
  LayerDeclaration decl;
  decl.layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
  decl.horizon = horizon;
  decl.title = constraintLayerTitle( horizon );
  decl.type = QStringLiteral( "vector" );
  decl.source = constraintSource( cs, m_geometryTypes->lookup( cs, horizon ), subset );
  decl.group = PaleoLayerVocabulary::kConstraintsGroup;
  if ( !layers->declare( decl, error ) )
  {
    // 批已提交：声明失败＝「已保存、呈现未完成」（W4），不回滚持久批；
    // 快照/重载路径（loadConstraints）按 store 事实恢复呈现。与单条部分
    // 完成同口径：内存已发布、逐条发 constraintAdded。
    const QString declareError = error ? *error : QString();
    paleo::workflow_detail::setError(
        error, tr( "约束已批量保存，但图层声明失败：%1（重新加载后可见）" ).arg( declareError ) );
    for ( const auto &row : batch )
      notifyConstraintAdded( row.id );
    return true;
  }
  syncConstraintGeometryViews( layers, cs, horizon, m_geometryTypes->lookup( cs, horizon ) );
  for ( const auto &row : batch )
    notifyConstraintAdded( row.id );
  return true;
}

int ConstraintWorkflow::constraintLayerCrsState() const
{
  // 0=无层/无库 1=legacy CRS-less 2=已登记 SRS（master #488 的存储契约探测）。
  ConstraintStore *store = constraintStore();
  if ( !store )
    return 0;
  const ConstraintStore::CrsStorageStatus status = store->inspectCrsStorage();
  if ( !status.layerExists )
    return 0;
  return status.legacyNoCrs ? 1 : 2;
}

bool ConstraintWorkflow::migrateConstraintLayerCrs( QString *error, QString *backupPath )
{
  ConstraintStore *store = constraintStore();
  if ( !store )
  {
    if ( error )
      *error = tr( "约束库未绑定" );
    return false;
  }
  return store->migrateLegacyCrs( error, backupPath );
}

QRectF ConstraintWorkflow::lastFactorComputeDomain( const QString &horizon ) const
{
  // 已提取井点样本的层位：点层包围盒 ±10%（与 paleo_constraint_idw 的
  // 网格 pad 同口径）作为「最近计算域」。域是运行时刻从井点算出的下界，
  // 页面只把它当作已知的最近域——未提取/换层位时返回空，保持域未知。
  if ( horizon.isEmpty() || m_preparedWellFactors.value( "horizon" ) != horizon )
    return QRectF();
  QgisLayerService *layers = m_layers.data();
  const QString pointsLayerId = m_preparedWellFactors.value( "points_layer_id" ).toString();
  if ( !layers || pointsLayerId.isEmpty() )
    return QRectF();
  auto *layer = qobject_cast<QgsVectorLayer *>( layers->layer( pointsLayerId ) );
  if ( !layer || !layer->isValid() )
    return QRectF();
  const QgsRectangle extent = layer->extent();
  if ( extent.isEmpty() || !std::isfinite( extent.width() ) || !std::isfinite( extent.height() ) )
    return QRectF();
  const double xPad = extent.width() > 0.0 ? extent.width() * 0.1 : 1.0;
  const double yPad = extent.height() > 0.0 ? extent.height() * 0.1 : 1.0;
  return QRectF( extent.xMinimum() - xPad, extent.yMinimum() - yPad,
                 extent.width() + 2 * xPad, extent.height() + 2 * yPad );
}

QVector<QVariantMap> ConstraintWorkflow::loadConstraints( const QString &horizon )
{
  ConstraintStore *cs = constraintStore();
  if ( !cs )
  {
    QVector<QVariantMap> res;
    for ( const QVariantMap &m : m_inMemoryConstraints )
    {
      if ( horizon.isEmpty() || m.value( QStringLiteral( "horizon" ) ).toString() == horizon )
        res.append( m );
    }
    return res;
  }

  QVector<QVariantMap> loaded = cs->load( horizon );

  if ( horizon.isEmpty() )
  {
    m_inMemoryConstraints.clear();
  }
  else
  {
    for ( int i = m_inMemoryConstraints.size() - 1; i >= 0; --i )
    {
      if ( m_inMemoryConstraints.at( i ).value( QStringLiteral( "horizon" ) ).toString() == horizon )
        m_inMemoryConstraints.removeAt( i );
    }
  }

  int maxSeq = m_inMemorySeq;
  for ( const QVariantMap &rec : loaded )
  {
    m_inMemoryConstraints.append( rec );
    const QString id = rec.value( QStringLiteral( "id" ) ).toString();
    if ( id.startsWith( QStringLiteral( "c-" ) ) )
    {
      bool ok = false;
      int num = id.mid( 2 ).toInt( &ok );
      if ( ok && num > maxSeq )
        maxSeq = num;
    }
  }
  m_inMemorySeq = maxSeq;

  QgisLayerService *layers = m_layers.data();
  if ( layers && !loaded.isEmpty() )
  {
    if ( !horizon.isEmpty() )
    {
      if (auto *active = layers->layer(QStringLiteral("constraints.%1").arg(horizon));
          active && active->property("paleoConstraintEditSession").toBool())
        return loaded; // the temporary provider belongs to the live session
      LayerDeclaration decl;
      decl.layerId = QStringLiteral( "constraints.%1" ).arg( horizon );
      decl.horizon = horizon;
      decl.title = constraintLayerTitle(horizon);
      decl.type = QStringLiteral( "vector" );
      const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( horizon );
      if ( !subset.isEmpty() )
      {
        decl.source = constraintSource(cs, m_geometryTypes->lookup(cs, horizon, &loaded), subset);
        decl.group = PaleoLayerVocabulary::kConstraintsGroup;
        layers->declare( decl );
      }
      syncConstraintGeometryViews( layers, cs, horizon, m_geometryTypes->lookup( cs, horizon, &loaded ) );
    }
    else
    {
      QSet<QString> horizons;
      for ( const QVariantMap &rec : loaded )
      {
        const QString h = rec.value( QStringLiteral( "horizon" ) ).toString();
        if ( !h.isEmpty() )
          horizons.insert( h );
      }
      for ( const QString &h : horizons )
      {
        if (auto *active = layers->layer(QStringLiteral("constraints.%1").arg(h));
            active && active->property("paleoConstraintEditSession").toBool())
          continue;
        LayerDeclaration decl;
        decl.layerId = QStringLiteral( "constraints.%1" ).arg( h );
        decl.horizon = h;
        decl.title = constraintLayerTitle(h);
        decl.type = QStringLiteral( "vector" );
        const QString subset = paleo::workflow_detail::constraintHorizonSubsetSuffix( h );
        if ( !subset.isEmpty() )
        {
          decl.source = constraintSource(cs, m_geometryTypes->lookup(cs, h), subset);
          decl.group = PaleoLayerVocabulary::kConstraintsGroup;
          layers->declare( decl );
        }
        syncConstraintGeometryViews(layers, cs, h, m_geometryTypes->lookup(cs, h));
      }
    }
  }

  return loaded;
}

bool ConstraintWorkflow::runConstraintIDW( const QString &horizon, const QString &pointsLayerId,
                                          const QString &field, double cellSize, QString *error,
                                          const QVariantMap &inputParams )
{
  QgisProcessingService *proc = m_proc.data();
  QgisLayerService *layers = m_layers.data();
  if (factorBusy()) {
    paleo::workflow_detail::setError(error, tr("已有单因素任务"));
    return false;
  }
  if ( !proc || !layers )
  {
    paleo::workflow_detail::setError( error, tr( "constraint workflow is not bound to services" ) );
    return false;
  }
  if ( pointsLayerId.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "没有井点图层" ) );
    return false;
  }
  if ( field.isEmpty() )
  {
    paleo::workflow_detail::setError( error, tr( "插值字段为空" ) );
    return false;
  }
  if ( !( cellSize > 0.0 ) )
  {
    paleo::workflow_detail::setError( error, tr( "像元大小必须是正数" ) );
    return false;
  }
  // P3/W1：正式约束 IDW 入口冻结稳定分析单元（DS 实体核验；拒绝伪造
  // subinterval/错修订/aggregate；工程已有方案时缺单元直接拒绝）。成果键
  // =layerToken，约束/井点键=父单元上界面——UI 只传键的旧接缝在此补齐完整
  // 单元上下文，引擎不再接受任意 horizon 冒充单元身份。
  QVariantMap identityParams = inputParams;
  paleo::constraint_identity::FrozenAnalysisIdentity identity;
  if ( !paleo::constraint_identity::resolveAnalysisIdentity(
          projectDir(), horizon, identityParams,
          identity, error ) )
    return false;
  identity.enrichParams( identityParams ); // 冻结身份回写上下文（发布 extra 与证据收口同源）
  const QString analysisKey = identity.analysisLayerKey;
  const QString constraintKey = identity.constraintHorizon;

  // INPUT is a QgsProcessingParameterFeatureSource: it accepts a QgsMapLayer*
  // variant, so resolve the declared points layer through the layer service.
  QgsMapLayer *points = layers->instantiate( pointsLayerId, error );
  if ( !points )
    return false;
  // #1012：与 generateFactor / 算法内 barrierMask 同一 400 万预算，超限先失败。
  try
  {
    PaleoAlgoGuards::gridDimsForExtent(
        PaleoAlgoGuards::paddedGridExtent( points->extent(), cellSize ), cellSize,
        PaleoAlgoGuards::kConstraintIdwMaxCells );
  }
  catch ( const QgsProcessingException & )
  {
    paleo::workflow_detail::setError(
        error, tr( "单因素网格超过 400 万像元，请增大像元大小或缩小输入范围" ) );
    return false;
  }

  // T26：IDW 单因素栅格落 artifacts/derived + DERIVED 版本（父版本 = 井点图层
  // 与约束图层的文件源版本）。
  QString regErr;
  DerivedAssetRegistrar registrar = paleo::workflow_detail::derivedRegistrarOf( this, &regErr );
  if ( !registrar.isBound() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  const DerivedStaging st = registrar.stage(
      QStringLiteral( "constraint_idw_raster" ), tr( "%1 约束 IDW" ).arg( analysisKey ),
      QStringLiteral( "IDW_%1.tif" ).arg( analysisKey ), &regErr );
  if ( !st.isValid() )
  {
    paleo::workflow_detail::setError( error, regErr );
    return false;
  }
  QStringList parentPaths{ points->source().section( QLatin1Char( '|' ), 0, 0 ) };

  QString paramCode;
  const QVariantMap effective = paleo::capability::effectiveScalarParams(
      QStringLiteral("paleo:paleo_constraint_idw"), 1,
      {{QStringLiteral("FIELD"), field}, {QStringLiteral("CELL_SIZE"), cellSize}}, &paramCode);
  if (paramCode != QLatin1String("ok"))
  {
    paleo::workflow_detail::setError(error, paramCode);
    return false;
  }
  QVariantMap params = effective;
  params.insert( QStringLiteral( "INPUT" ), QVariant::fromValue( points ) );
  params.insert( QStringLiteral( "FIELD" ), field );
  params.insert( QStringLiteral( "CELL_SIZE" ), cellSize );
  params.insert( QStringLiteral( "OUTPUT" ), st.absolutePath );
  params.insert( QStringLiteral( "LOCAL_GRID_WKT" ), DataCatalog::localGridCrsWkt() );

  QVector<LayerDeclaration> declared;
  QString manifestErr;
  if ( !layers->tryDeclared( &declared, &manifestErr ) )
  {
    paleo::workflow_detail::setError( error, manifestErr.isEmpty() ? tr( "无法读取图层清单" ) : manifestErr );
    return false;
  }
  const QString constraintLayerId = QStringLiteral( "constraints.%1" ).arg( constraintKey );
  const bool hasConstraints = std::any_of(
      declared.cbegin(), declared.cend(),
      [&constraintLayerId]( const LayerDeclaration &d ) { return d.layerId == constraintLayerId; } );
  if ( hasConstraints )
  {
    QString constraintErr;
    QgsMapLayer *constraints = layers->instantiate( constraintLayerId, &constraintErr );
    if ( !constraints )
    {
      paleo::workflow_detail::setError( error, constraintErr.isEmpty()
                           ? tr( "无法加载约束图层 %1" ).arg( constraintLayerId )
                           : constraintErr );
      return false;
    }
    params.insert( QStringLiteral( "CONSTRAINTS" ), QVariant::fromValue( constraints ) );
    parentPaths.append( constraints->source().section( QLatin1Char( '|' ), 0, 0 ) );
  }

  return runFactorAlgorithm(
      analysisKey, QStringLiteral("paleo:paleo_constraint_idw"), params,
      [=, this](const QVariantMap &results, QString *error) mutable {
        const auto fingerprint = results.value("_derived_fingerprint")
                                     .value<DerivedFileFingerprint>();

        if (results.isEmpty())
          return false;

        const QString outPath = paleo::workflow_detail::outputPathOf(results);
        if (outPath.isEmpty()) {
          paleo::workflow_detail::setError(
              error, tr("constraint IDW returned no output path"));
          return false;
        }
        QVariantMap idwExtra;
        idwExtra.insert(QStringLiteral("field"), field);
        idwExtra.insert(QStringLiteral("cell_size"), cellSize);
        idwExtra.insert(QStringLiteral("constrained"), hasConstraints);
        // P3/W2：冻结单元身份贯穿发布 extra（unitSelection/subIntervalId/
        // schemeId/schemeRevision/horizon=analysisKey）——证据投影按此绑定。
        const QVariantMap publishId = identity.publishIdentity();
        for (auto it = publishId.cbegin(); it != publishId.cend(); ++it)
          idwExtra.insert(it.key(), it.value());
        idwExtra.insert(QStringLiteral("manifest_layer_id"),
                        QStringLiteral("factor.%1.idw").arg(analysisKey));
        idwExtra.insert(QStringLiteral("kind"), QStringLiteral("single_factor_raster"));
        // algo-atom P1：经统一 publishArtifacts（等价 commitExternal）
        const AlgorithmRunResult runResult =
            paleo::runResultFromProcessingOutput( results );
        QString commitErr;
        if ( !paleo::publishArtifacts(
                 registrar, st, runResult,
                 registrar.parentVersionIdsFor( parentPaths ),
                 QStringLiteral( "paleo:paleo_constraint_idw" ), idwExtra,
                 &commitErr,
                 fingerprint.sha256.isEmpty() ? nullptr : &fingerprint ) )
        {
          paleo::workflow_detail::setError( error, commitErr );
          return false;
        }

        // 证据未确认不发 factorDone。版本与 evidence_pending 已留下，不回滚。
        finalizeFactorEvidence( st.versionId, identityParams );
        const QString blocked = property( "factorEvidenceBlocked" ).toString();
        setProperty( "factorEvidenceBlocked", QString() );
        if ( !blocked.isEmpty() )
          return paleo::workflow_detail::setError( error, blocked ), false;
        LayerDeclaration decl;
        decl.layerId = QStringLiteral("factor.%1.idw").arg(analysisKey);
        decl.horizon = analysisKey;
        decl.type = QStringLiteral("raster");
        decl.source = st.absolutePath;
        decl.group = QStringLiteral("04_SingleFactor");
        ++m_publishGeneration;
        if (!layers->declare(decl, error))
          return false;
        paleo::workflow_detail::stampLayerAssetLink(layers, decl.layerId, st.assetId);
        emit factorDone(analysisKey, decl.layerId);
        return true;
      },
      error);
}

namespace paleo::capability {
namespace {

QgsVectorLayer *memoryPoints(const QVariantList &points, const QString &fieldName, QString *error) {
  auto *layer = new QgsVectorLayer(QStringLiteral("Point"), QStringLiteral("frozen-points"), QStringLiteral("memory"));
  if (!layer->isValid() || !layer->dataProvider()) {
    if (error)
      *error = QStringLiteral("points_layer_invalid");
    delete layer;
    return nullptr;
  }
  const QString valueField = fieldName.trimmed().isEmpty() ? QStringLiteral("z") : fieldName.trimmed();
  if (valueField == QLatin1String("well_id") ||
      !layer->dataProvider()->addAttributes({QgsField(valueField, QMetaType::Type::Double),
                                             QgsField(QStringLiteral("well_id"), QMetaType::Type::QString)})) {
    if (error)
      *error = QStringLiteral("invalid_field");
    delete layer;
    return nullptr;
  }
  layer->updateFields();
  const int valueIndex = layer->fields().indexFromName(valueField);
  const int wellIndex = layer->fields().indexFromName(QStringLiteral("well_id"));
  if (valueIndex < 0 || wellIndex < 0) {
    if (error)
      *error = QStringLiteral("invalid_field");
    delete layer;
    return nullptr;
  }
  QList<QgsFeature> features;
  for (const QVariant &value : points) {
    const QVariantMap row = value.toMap();
    if (!row.contains(QStringLiteral("x")) || !row.contains(QStringLiteral("y")) || !row.contains(QStringLiteral("z"))) {
      if (error)
        *error = QStringLiteral("invalid_point_value");
      delete layer;
      return nullptr;
    }
    bool okX = false;
    bool okY = false;
    bool okZ = false;
    const double x = row.value(QStringLiteral("x")).toDouble(&okX);
    const double y = row.value(QStringLiteral("y")).toDouble(&okY);
    const double z = row.value(QStringLiteral("z")).toDouble(&okZ);
    if (!okX || !okY || !okZ || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
      if (error)
        *error = QStringLiteral("invalid_point_value");
      delete layer;
      return nullptr;
    }
    QgsFeature feature(layer->fields());
    feature.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(x, y)));
    feature.setAttribute(valueIndex, z);
    feature.setAttribute(wellIndex, row.value(QStringLiteral("well_id")).toString());
    features.append(feature);
  }
  if (features.isEmpty() || !layer->dataProvider()->addFeatures(features)) {
    if (error)
      *error = QStringLiteral("no_usable_points");
    delete layer;
    return nullptr;
  }
  layer->updateExtents();
  return layer;
}

QgsVectorLayer *memoryLines(const QVariantList &lines, QString *error) {
  if (lines.isEmpty())
    return nullptr;
  auto *layer = new QgsVectorLayer(QStringLiteral("LineString?field=type:string"),
                                   QStringLiteral("frozen-lines"), QStringLiteral("memory"));
  if (!layer->isValid() || !layer->dataProvider()) {
    if (error)
      *error = QStringLiteral("constraint_layer_invalid");
    delete layer;
    return nullptr;
  }
  QList<QgsFeature> features;
  for (const QVariant &value : lines) {
    const QVariantMap row = value.toMap();
    const QgsGeometry geometry = QgsGeometry::fromWkt(row.value(QStringLiteral("wkt")).toString());
    if (geometry.isEmpty() || QgsWkbTypes::geometryType(geometry.wkbType()) != Qgis::GeometryType::Line) {
      if (error)
        *error = QStringLiteral("constraint_unreadable");
      delete layer;
      return nullptr;
    }
    QgsFeature feature(layer->fields());
    feature.setGeometry(geometry);
    feature.setAttribute(0, row.value(QStringLiteral("type")).toString());
    features.append(feature);
  }
  if (features.isEmpty() || !layer->dataProvider()->addFeatures(features)) {
    if (error)
      *error = QStringLiteral("constraint_unreadable");
    delete layer;
    return nullptr;
  }
  layer->updateExtents();
  return layer;
}

} // namespace

FrozenIdwResult runFrozenConstraintIdw(const FrozenIdwJob &job) {
  FrozenIdwResult result;
  const auto stopped = [&job] { return job.cancelled && job.cancelled(); };
  if (stopped()) {
    result.cancelled = true;
    result.code = QStringLiteral("cancelled");
    return result;
  }
  if (!(job.cellSize > 0.0) || !std::isfinite(job.cellSize)) {
    result.code = QStringLiteral("missing_required");
    return result;
  }
  if (!QgsApplication::instance()) {
    result.code = QStringLiteral("qgis_unavailable");
    return result;
  }
  QString built;
  const QString gridWkt = job.gridWkt;
  const QString fieldName = job.field.trimmed().isEmpty() ? QStringLiteral("z") : job.field.trimmed();
  QgsCoordinateReferenceSystem gridCrs;
  if (!gridWkt.isEmpty()) {
    gridCrs = QgsCoordinateReferenceSystem::fromWkt(gridWkt);
    if (!gridCrs.isValid()) {
      result.code = QStringLiteral("invalid_crs");
      return result;
    }
  }
  QgsVectorLayer *points = memoryPoints(job.points, fieldName, &built);
  if (points && gridCrs.isValid())
    points->setCrs(gridCrs);
  if (!points) {
    result.code = built.isEmpty() ? QStringLiteral("no_usable_points") : built;
    return result;
  }
  QgsVectorLayer *lines = nullptr;
  if (!job.lines.isEmpty()) {
    lines = memoryLines(job.lines, &built);
    if (!lines) {
      delete points;
      result.code = built.isEmpty() ? QStringLiteral("constraint_unreadable") : built;
      return result;
    }
    if (gridCrs.isValid())
      lines->setCrs(gridCrs);
  }
  QVariantMap params;
  params.insert(QStringLiteral("INPUT"), QVariant::fromValue(static_cast<QgsMapLayer *>(points)));
  params.insert(QStringLiteral("FIELD"), fieldName);
  params.insert(QStringLiteral("CELL_SIZE"), job.cellSize);
  params.insert(QStringLiteral("ANISO_RATIO"), job.aniso);
  params.insert(QStringLiteral("OUTPUT"), job.outputPath);
  if (!gridWkt.isEmpty())
    params.insert(QStringLiteral("LOCAL_GRID_WKT"), gridWkt);
  if (lines)
    params.insert(QStringLiteral("CONSTRAINTS"), QVariant::fromValue(static_cast<QgsMapLayer *>(lines)));
  try {
    PaleoAlgoGuards::gridDimsForExtent(
        PaleoAlgoGuards::paddedGridExtent(points->extent(), job.cellSize), job.cellSize,
        PaleoAlgoGuards::kConstraintIdwMaxCells);
  } catch (const QgsProcessingException &) {
    delete lines;
    delete points;
    result.code = QStringLiteral("grid_budget_exceeded");
    return result;
  }
  QString error;
  QgisProcessingService::ProcessingHooks hooks;
  hooks.cancelled = job.cancelled;
  const QVariantMap outputs = QgisProcessingService::runFrozenConstraintIdw(params, &error, hooks);
  delete lines;
  delete points;
  if (outputs.isEmpty()) {
    result.cancelled = stopped();
    result.code = result.cancelled ? QStringLiteral("cancelled")
                                   : (error.isEmpty() ? QStringLiteral("idw_failed") : error);
    return result;
  }
  result.rasterPath = outputs.value(QStringLiteral("OUTPUT")).toString();
  result.receipts = outputs.value(QStringLiteral("CONSTRAINT_RECEIPTS")).toString();
  GDALAllRegister();
  GDALDatasetH dataset = GDALOpen(result.rasterPath.toUtf8().constData(), GA_ReadOnly);
  if (!dataset) {
    result.code = QStringLiteral("raster_unreadable");
    return result;
  }
  result.width = GDALGetRasterXSize(dataset);
  result.height = GDALGetRasterYSize(dataset);
  GDALClose(dataset);
  if (result.width <= 0 || result.height <= 0) {
    result.code = QStringLiteral("raster_empty");
    return result;
  }
  result.ok = true;
  result.code = QStringLiteral("computed");
  return result;
}

} // namespace paleo::capability
