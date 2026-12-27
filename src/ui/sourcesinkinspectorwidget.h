// 层：视图
#pragma once

#include "../domain/paleoexport.h"

#include <QPointer>
#include <QString>
#include <QWidget>

class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QTreeWidget;
class QgisTopologyGuard;

namespace SourceSink
{

class SourceSinkDrawController;

// 源汇系统检查器面板（挂载于 WorkspaceInspectorPanel 扩展槽，零 Qgs* 头文件依赖）。
// 遵循 DESIGN.md 三段层级：头部摘要与快捷操作 → 源/汇清单与内联编辑/溯源卡片 → 拓扑质检定位。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT SourceSinkInspectorWidget : public QWidget
{
  Q_OBJECT
  public:
    explicit SourceSinkInspectorWidget( SourceSinkDrawController *controller,
                                        QWidget *parent = nullptr );

    void setTopologyGuard( QgisTopologyGuard *guard );
    void setReadOnly( bool readOnly );
    void refresh();

    QString selectedSourceId() const;
    QString selectedSinkId() const;
    void runTopologyCheck();
    int topologyIssueCount() const;

  signals:
    void locateMapPointRequested( double mapX, double mapY );

  private:
    void buildUi();
    void wireSignals();
    void refreshSources();
    void refreshSinks();
    void updateSourceDetailPanel();
    void updateSinkDetailPanel();
    void updateActionStates();

    QPointer<SourceSinkDrawController> m_controller;
    QPointer<QgisTopologyGuard> m_topologyGuard;
    bool m_readOnly = false;
    bool m_syncing = false;

    QLabel *m_titleLabel = nullptr;
    QLabel *m_unitLabel = nullptr;
    QPushButton *m_bindCurrentUnitBtn = nullptr;
    QPushButton *m_drawSourceBtn = nullptr;
    QPushButton *m_drawSinkBtn = nullptr;
    QPushButton *m_importSeismicBtn = nullptr;
    QPushButton *m_importFaciesBtn = nullptr;

    QTreeWidget *m_sourcesTree = nullptr;
    QDoubleSpinBox *m_azimuthSpin = nullptr;
    QPushButton *m_applyAzimuthBtn = nullptr;
    QPushButton *m_deleteSourceBtn = nullptr;

    QWidget *m_provenanceCard = nullptr;
    QLabel *m_provenanceDetailLabel = nullptr;
    QLabel *m_provenanceStatusLabel = nullptr;
    QPushButton *m_jumpOriginBtn = nullptr;
    QPushButton *m_realignOriginBtn = nullptr;

    QTreeWidget *m_sinksTree = nullptr;
    QLabel *m_sinkDetailLabel = nullptr;
    QPushButton *m_deleteSinkBtn = nullptr;

    QPushButton *m_topoCheckBtn = nullptr;
    QLabel *m_topoSummaryLabel = nullptr;
    QTreeWidget *m_topoTree = nullptr;
};

} // namespace SourceSink
