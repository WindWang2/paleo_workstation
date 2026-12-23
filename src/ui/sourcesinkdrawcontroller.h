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
                      QgisCanvasController *canvasCtl );
    void setReadOnly( bool readOnly );
    bool isReadOnly() const;

    SourceSinkWorkflow *workflow() const { return m_wf; }

    // 注入当前选中的地层格架单元查询器（例如来自 SequenceFrameworkPanel::currentUnitId）。
    void setFrameworkUnitProvider( std::function<QString()> provider );

    // 程序化入口（按钮与测试共用）
    paleo::VoidResult createOrOpenForUnit( const QString &unitId );
    paleo::VoidResult openAsset( const QString &assetId );
    paleo::VoidResult startDrawSource();
    paleo::VoidResult startDrawSink();
    void stopDrawing();
    bool isDrawing() const;

    // 无论通过属性面板还是画布拖曳/旋转手柄改方向，最终都写同一 azimuthDeg 点属性。
    paleo::VoidResult editSourceAzimuth( const QString &sourceId, double azimuthDeg );
    paleo::Result<CommitResult> commitVersion();
    paleo::Result<CommitResult> publishVersion( bool registerMapExport = true );
    paleo::Result<QStringList> exportVector( const QString &destPath, const QString &format ) const;

    // UI 交互入口（Ribbon 按钮调用）
    bool promptNewOrOpen( QWidget *parent = nullptr );
    bool promptOpenExisting( QWidget *parent = nullptr );
    bool promptEditSourceAzimuth( QWidget *parent = nullptr );
    bool promptCommitVersion( QWidget *parent = nullptr );
    bool promptPublishVersion( QWidget *parent = nullptr );
    bool promptExportVector( QWidget *parent = nullptr );

  signals:
    void statusMessage( const QString &text );
    void documentChanged();
    void versionCommitted( const QString &assetId, const QString &versionId );
    void drawingStateChanged( bool active );

  private:
    bool ensureFrameworkAndDocument( QWidget *parent );
    QString chooseFrameworkUnitInteractive( QWidget *parent );

    SourceSinkWorkflow *m_wf = nullptr;
    SourceSinkCanvasToolHost *m_toolHost = nullptr;
    QPointer<QgisCanvasController> m_canvasCtl;
    std::function<QString()> m_unitProvider;
};

} // namespace SourceSink
