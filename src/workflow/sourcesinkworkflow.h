// 层：功能
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sequenceframework.h"
#include "../domain/sourcesink/sourcesinksystem.h"

#include <QObject>
#include <QPointF>
#include <QPolygonF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <limits>
#include <optional>

class DataCatalog;
class QgisEditingService;
class QgisLayerService;

// workflow/ — 源汇沉积系统工作流编排（无 QtWidgets、无 Qgs* 符号）。
//
// 生命周期对齐空白古地理图绘制（MappingWorkbench::createBlankMap）：
//   · 编辑先写入工作副本 artifacts/working/source_sink/{unitId}/source_sink.gpkg；
//   · 提交（commitVersion）在 catalog 登记 source_sink_system 的 DERIVED 版本；
//   · 发布（publishVersion）登记 OUTPUT 版本并可选登记 map_exports 进入「工区图件输出」；
//   · Ctrl+S 保持工程保存语义；只读工程一律拒绝修改与提交。
namespace SourceSink
{

class SourceSinkSessionBridge;
struct SelectedFaciesSinkSeed;

struct PALEO_DOMAIN_MAPPING_WF_EXPORT CommitResult
{
  QString assetId;
  QString versionId;
};

struct PALEO_DOMAIN_MAPPING_WF_EXPORT SeismicMarkerSeed
{
  QString sectionId;
  QString sectionTitle;
  QString markerId;
  QString markerLabel;
  QString category;
  QPointF mapPoint;
  QString crsWkt;
  double twtMs = std::numeric_limits<double>::quiet_NaN();
  double depthM = std::numeric_limits<double>::quiet_NaN();
  QString horizonName;
  QString unitId;
  QString unitPath;
};

using OriginMarkerLookup = std::function<std::optional<SeismicMarkerSeed>(
    const QString &sectionId, const QString &markerId )>;

class PALEO_DOMAIN_MAPPING_WF_EXPORT SourceSinkWorkflow : public QObject
{
  Q_OBJECT
  public:
    explicit SourceSinkWorkflow( QObject *parent = nullptr );

    void bindProject( DataCatalog *catalog, const QString &projectDir );
    void setCanvasController( QObject *canvasCtl ) { m_canvasCtl = canvasCtl; }
    void setLayerService( QgisLayerService *layerSvc ) { m_layerSvc = layerSvc; }
    void setEditingService( QgisEditingService *editingSvc );
    void setManagedEditStarter( std::function<bool( const QString &layerId )> starter );
    DataCatalog *catalog() const { return m_catalog; }
    QString projectDir() const { return m_projectDir; }

    paleo::VoidResult setReadOnly( bool readOnly );
    bool isReadOnly() const;

    // 格架前置查询：无格架时 UI 提示先建格架（格架先行）。
    bool hasFramework() const;
    QVector<SequenceFramework::FrameworkUnit> availableUnits() const;
    QString unitDisplayPath( const QString &unitId ) const;

    // 会话状态
    bool hasActiveDocument() const { return m_hasDocument; }
    bool isDirty() const { return m_dirty; }
    QString activeAssetId() const { return m_activeAssetId; }
    QString activeWorkingCopyPath() const { return m_workingCopyPath; }
    const SystemDocument &document() const { return m_doc; }

    // 新建或打开指定格架单元/两级地震层段的源汇系统（每单元一份文档）。
    paleo::VoidResult createOrOpenForUnit( const QString &unitId );
    paleo::VoidResult createOrOpenForStratigraphicUnit( const paleo::strat::UnitSelection &unit );
    paleo::VoidResult openAsset( const QString &assetId );
    void closeActiveDocumentIfClean();
    void discardAndCloseActiveDocument();

    static paleo::VoidResult checkFaciesSinkUnitCompatibility(
        const SystemDocument &doc, const SelectedFaciesSinkSeed &seed );

    // 源/汇编辑（均写入工作副本并刷新图层；只读工程拒绝）。
    paleo::Result<QString> addSource( const QPointF &localPoint, double azimuthDeg,
                                      const QString &name = QString(),
                                      const QString &linkId = QString(),
                                      const QString &note = QString(),
                                      const SourceOriginProvenance &origin = {} );
    paleo::Result<QString> addSourceFromSeismicMarker( const SeismicMarkerSeed &seed,
                                                       double azimuthDeg = 0.0 );
    paleo::Result<QStringList> addSourcesFromSeismicMarkers( const QVector<SeismicMarkerSeed> &seeds,
                                                             double defaultAzimuthDeg = 0.0,
                                                             bool skipAlreadyLinked = true );
    int refreshOriginStaleStates( const OriginMarkerLookup &lookup );
    paleo::VoidResult realignSourceToOrigin( const QString &sourceId,
                                             const OriginMarkerLookup &lookup );
    paleo::VoidResult requestJumpToSourceOrigin( const QString &sourceId );
    paleo::VoidResult updateSourceAzimuth( const QString &sourceId, double azimuthDeg );
    paleo::VoidResult updateSourcePosition( const QString &sourceId, const QPointF &localPoint );
    paleo::VoidResult updateSourceAttributes( const QString &sourceId, const QString &name,
                                              double azimuthDeg, const QString &linkId,
                                              const QString &note );

    paleo::Result<QString> addSink( const QPolygonF &localPolygon,
                                    const QString &name = QString(),
                                    const QString &linkId = QString(),
                                    const QString &note = QString() );
    paleo::Result<QString> addSinkParts( const QVector<SinkPolygonPart> &localParts,
                                         const QString &name = QString(),
                                         const SinkOriginProvenance &origin = {},
                                         const QString &linkId = QString(),
                                         const QString &note = QString() );
    paleo::Result<QStringList> importSinksFromSelectedFacies();
    int refreshSinkOriginStaleStates();
    paleo::VoidResult removeFeature( const QString &featureId );

    // 提交版本（DERIVED）与发布（OUTPUT + 可选 map_exports 登记到「工区图件输出」）。
    paleo::Result<CommitResult> commitVersion();
    paleo::Result<CommitResult> publishVersion( bool registerMapExport = true );

    // 矢量导出（gpkg / shp / geojson），保留点几何与 azimuthDeg 属性、汇多边形几何。
    paleo::Result<QStringList> exportVector( const QString &destPath, const QString &format ) const;

    // 同步当前工作副本到 QGIS 图层（测试/无画布时可关闭 autoSyncLayers）。
    void setAutoSyncLayers( bool enabled ) { m_autoSyncLayers = enabled; }
    paleo::VoidResult syncWorkingCopyToLayers();
    paleo::VoidResult flushWorkingCopy();
    SourceSinkSessionBridge *nativeSession() const { return m_nativeSession; }

  signals:
    void documentChanged();
    void dirtyChanged( bool dirty );
    void versionCommitted( const QString &assetId, const QString &versionId );
    void originJumpRequested( const QString &sectionId, const QString &markerId,
                              const QPointF &localPoint, double twtMs );
    void statusMessage( const QString &text );

  private:
    paleo::VoidResult ensureWritable() const;
    paleo::VoidResult persistWorkingCopy();
    paleo::VoidResult upgradeWorkingCopyIfNeeded();
    void syncDocumentFromLiveSession( bool markDirty = true );
    void setDirty( bool dirty );

    DataCatalog *m_catalog = nullptr;
    QMetaObject::Connection m_catalogConn;
    QObject *m_canvasCtl = nullptr;
    QgisLayerService *m_layerSvc = nullptr;
    QgisEditingService *m_editingSvc = nullptr;
    SourceSinkSessionBridge *m_nativeSession = nullptr;
    QString m_projectDir;
    bool m_readOnly = false;
    bool m_hasDocument = false;
    bool m_dirty = false;
    bool m_autoSyncLayers = true;
    QString m_activeAssetId;
    QString m_workingCopyPath;
    SystemDocument m_doc;
};

} // namespace SourceSink
