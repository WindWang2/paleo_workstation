// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QWidget>
#include <QHash>
#include <QJsonObject>
class StratigraphyWorkflow;
class QListWidget;
class QTableWidget;
class QLabel;
class QMenu;
class StratigraphySectionView;
class QBoxLayout;class QComboBox;class QLineEdit;class QDoubleSpinBox;class QCheckBox;
class PALEO_DOMAIN_UI_WELLS_EXPORT StratigraphyPage : public QWidget {
 Q_OBJECT
public:
 explicit StratigraphyPage(StratigraphyWorkflow *workflow,QWidget *parent=nullptr);
 // ribbon「地层对比」选项卡命令面——与页内按钮行同一实现，两处入口。
 // 流程顺序对齐 Web workspace：聚类分组 → 大层框架 → 框架内层序 → 多井连井。
 void cmdClusterWells() { showClustering(); }
 void cmdComputeFramework() { startHorizons(); }
 void cmdDivideSequences();
 void cmdRunWebSequenceStep();
 void cmdRunCrosswellStep();
 void cmdSaveVersion();
 void cmdUndoEdit();
 void cmdRedoEdit();
 void cmdFitAll() { fitFormation(); }
 void cmdSetLinkEditMode(bool on);
 bool linkEditModeActive() const;
 void cmdPressButton(const QString& objectName); // ribbon 桥：触发页内既有按钮（含高级面板命令）
protected:
 void showEvent(QShowEvent *event) override;
private:
 void setStatus(const QString& message);
 void noteNotEditable();
 void refresh();
 void refreshPreview();
 void wireSectionLinks();
 void showConventions();
 void chooseResource();
 void buildActions(QBoxLayout* layout);
 void buildEditor(QBoxLayout* layout);
 void buildAdvanced(QBoxLayout* layout);
 void refreshVersions();
 void refreshRevisions();
 void clearSelection();
 void selectObject(qlonglong well,const QString& id,bool cycle=false);
 void showHierarchy();
 void showAlgorithms();
 void showDiagnostics();
 void showWellOrder();
 void showResults();
 void showAssignments();
 void buildRangeControls(QBoxLayout* layout);
 void fitFormation();
 void highlightSelection();
 void showGeometry();
 void showClustering();
 void showSequenceDialog();
 void showCrosswellDialog();
 void showWebCrosswell(const QJsonObject& payload);
 void startHorizons();
 void updateAvailability();
 bool confirmReplace();
 QList<qlonglong> selectedWells() const;
 void applyClusterColors(); // 井列表按相似聚类分组着色（Web workspace 语义）
 StratigraphyWorkflow *m_workflow;
 QListWidget *m_wells;
 QMenu *m_groupMenu=nullptr;
 QHash<qlonglong,int> m_clusterGroups;
 QTableWidget *m_results;
 QLabel *m_status;
 StratigraphySectionView *m_section=nullptr;
 bool m_reloadPreview=true;
 bool m_refreshing=false;
 bool m_refreshPending=true;
 qlonglong m_selectedWell=0;
 QString m_selectedObject;bool m_selectedCycle=false;
 QLineEdit* m_name=nullptr;
 QDoubleSpinBox* m_depth=nullptr;
 QDoubleSpinBox *m_rangeTop=nullptr,*m_rangeBottom=nullptr;
 QCheckBox* m_lock=nullptr;
 QComboBox *m_level=nullptr,*m_direction=nullptr,*m_flatten=nullptr,*m_scope=nullptr,*m_template=nullptr;
 QComboBox *m_saved=nullptr,*m_revision=nullptr;
 QLabel* m_source=nullptr;
 bool m_openCrosswellReportOnFinish=false;
};
