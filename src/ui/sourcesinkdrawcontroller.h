// 层：视图
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../workflow/sourcesinkworkflow.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <functional>

class DataCatalog;
class QgisCanvasController;
class QgisEditingService;
class QgisLayerService;
class QWidget;

namespace SourceSink
{

class SourceSinkCanvasToolHost;

// ui/ — 源汇平面矢量绘制控制器（无 Qgs* 符号，所有写操作委托 SourceSinkWorkflow）。
// 组装根（src/app/plugins/mappingfeatureplugin.cpp）构造并注入 SourceSinkWorkflow。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT SourceSinkDrawController : public QObject
{
  Q_OBJECT
  public:
    explicit SourceSinkDrawController( SourceSinkWorkflow *workflow, QObject *parent = nullptr );
    ~SourceSinkDrawController() override;

    void bindProject( DataCatalog *catalog, const QString &projectDir,
                      QgisCanvasController *canvasCtl,
                      QgisLayerService *layerSvc = nullptr,
                      QgisEditingService *editingSvc = nullptr );
    enum class DirtyUnitSwitchChoice { Stay, SaveAndSwitch, DiscardAndSwitch };
    void setEditingService( QgisEditingService *editingSvc );
    void setManagedEditStarter( std::function<bool( const QString &layerId )> starter );
    void setLayerSelector( std::function<void( const QString &paleoLayerId )> selector );
    void setDirtyUnitSwitchPrompter(
        std::function<DirtyUnitSwitchChoice( const QString &currentTitle, const QString &nextUnitLabel )> prompter );
    bool createOrOpenLayersFromTree( QWidget *parent, const QString &kind );
    paleo::VoidResult setReadOnly( bool readOnly );
    bool isReadOnly() const;

    SourceSinkWorkflow *workflow() const { return m_wf; }

    // 注入当前选中的两级地震层段查询器（优先于传统 SequenceFramework 格架）。
    void setStratigraphicUnitProvider( std::function<paleo::strat::UnitSelection()> provider );
    paleo::strat::UnitSelection activeStratigraphicUnit() const;
    void onActiveStratigraphicUnitChanged( const paleo::strat::UnitSelection &unit );
    // 注入当前选中的地层格架单元查询器（例如来自 SequenceFrameworkPanel::currentUnitId）。
    void setFrameworkUnitProvider( std::function<QString()> provider );
    void setSeismicMarkerProvider( std::function<QVector<SeismicMarkerSeed>()> provider );
    void setOriginJumpHandler(
        std::function<void( const QString &sectionId, const QString &markerId,
                            const QPointF &localPoint, double twtMs )> handler );

    // 程序化入口（按钮与测试共用）
    paleo::VoidResult createOrOpenForUnit( const QString &unitId );
    paleo::VoidResult createOrOpenForStratigraphicUnit( const paleo::strat::UnitSelection &unit );
    paleo::VoidResult openAsset( const QString &assetId );
    paleo::VoidResult startDrawSource();
    paleo::VoidResult startDrawSink();
    void stopDrawing();
    bool isDrawing() const;

    // 编辑模式：打开/新建源汇系统后进入，画布上点击已有源点出现旋转手柄；
    // 拖曳手柄改方位，「绘制源/绘制汇」期间暂停，绘制结束（右键/Esc）后恢复。只读工程不进入。
    paleo::VoidResult enterEditMode();
    void leaveEditMode();
    bool isEditMode() const;
    bool isRotationHandleVisible() const;
    QString selectedEditSourceId() const;
    void selectEditSource( const QString &sourceId );
    // 度数输入（手柄旁度数标签双击、或程序化调用）：与「编辑源方位」对话框写同一 azimuthDeg。
    bool promptEditSourceAzimuthFor( const QString &sourceId, QWidget *parent = nullptr );

    // 无论通过属性面板还是画布拖曳/旋转手柄改方向，最终都写同一 azimuthDeg 点属性。
    paleo::VoidResult editSourceAzimuth( const QString &sourceId, double azimuthDeg );
    paleo::Result<QString> addSourceFromSeismicMarker( const QString &sectionId,
                                                       const QString &markerId,
                                                       QWidget *parent = nullptr );
    int refreshOriginStaleStates();
    paleo::VoidResult realignSourceToOrigin( const QString &sourceId );
    paleo::VoidResult jumpToSourceOrigin( const QString &sourceId );
    paleo::Result<QStringList> importSinksFromSelectedFacies( QWidget *parent = nullptr );
    paleo::Result<CommitResult> commitVersion();
    paleo::Result<CommitResult> publishVersion( bool registerMapExport = true );
    paleo::Result<QStringList> exportVector( const QString &destPath, const QString &format ) const;

    // UI 交互入口（Ribbon 按钮调用）
    bool promptNewOrOpen( QWidget *parent = nullptr );
    bool promptOpenExisting( QWidget *parent = nullptr );
    bool promptImportFromSeismicMarkers( QWidget *parent = nullptr );
    bool promptEditSourceAzimuth( QWidget *parent = nullptr );
    bool promptCommitVersion( QWidget *parent = nullptr );
    bool promptPublishVersion( QWidget *parent = nullptr );
    bool promptExportVector( QWidget *parent = nullptr );

  signals:
    void statusMessage( const QString &text );
    void documentChanged();
    void stratigraphicUnitChanged();
    void versionCommitted( const QString &assetId, const QString &versionId );
    void drawingStateChanged( bool active );
    void editModeChanged( bool active );
    void originJumpRequested( const QString &sectionId, const QString &markerId,
                              const QPointF &localPoint, double twtMs );

  private:
    bool ensureFrameworkAndDocument( QWidget *parent );
    QString chooseFrameworkUnitInteractive( QWidget *parent );
    void syncEditSources();
    void resumeEditModeAfterDrawing();

    SourceSinkWorkflow *m_wf = nullptr;
    SourceSinkCanvasToolHost *m_toolHost = nullptr;
    QPointer<QgisCanvasController> m_canvasCtl;
    std::function<void( const QString & )> m_layerSelector;
    std::function<DirtyUnitSwitchChoice( const QString &, const QString & )> m_dirtySwitchPrompter;
    bool m_hasManagedToolbar = false;
    std::function<paleo::strat::UnitSelection()> m_stratUnitProvider;
    std::function<QString()> m_unitProvider;
    std::function<QVector<SeismicMarkerSeed>()> m_markerProvider;
    std::function<void( const QString &, const QString &, const QPointF &, double )> m_originJumpHandler;
    bool m_editModeWanted = false;
    bool m_refreshingOrigins = false;
};

} // namespace SourceSink
