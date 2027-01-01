// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "workspacedashboardsnapshot.h"
#include "../../catalog/catalogquery.h"
#include "../../services/previewdoc_api.h"

#include <QPointer>
#include <QTimer>
#include <QVector>
#include <QWidget>

class QFrame;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class PaleoDecorationManager;
class PreviewDocService;

namespace paleo::dashboard {
class DashboardAssetChartWidget;
class DashboardCompletionRingWidget;
class DashboardIconBadge;
} // namespace paleo::dashboard

class PALEO_DOMAIN_UI_WORKSPACE_EXPORT ProjectStatisticsPage : public QWidget {
  Q_OBJECT
public:
  explicit ProjectStatisticsPage(CatalogQuery catalog, PreviewDocService *doc = nullptr,
                                 QWidget *parent = nullptr);
  ~ProjectStatisticsPage() override;
  void setHostContext(paleo::dashboard::WorkspaceDashboardHostContext host, bool refreshNow = true);
  void setCatalog(CatalogQuery catalog, bool refreshNow = true);

  void notifyDataChanged();
  void forceRefresh();
  void onViewActivated();
  void requestSurveyMap();

  const paleo::dashboard::WorkspaceDashboardSnapshot &lastSnapshot() const { return m_snapshot; }
  bool isRefreshPending() const { return m_refreshTimer.isActive(); }

signals:
  void surveyMapRequested();
  void dashboardRefreshed();

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void changeEvent(QEvent *event) override;

private:
  void buildUi();
  void buildHeroBar(QWidget *body);
  void buildEmptyStateCard(QWidget *body);
  void buildBentoGrid(QWidget *host);
  void buildSurveyMapCard(QWidget *parent);
  void ensureSurveyMapCanvas();
  void buildCompletionCard(QWidget *parent);
  void buildHorizonMatrixCard(QWidget *parent);
  void buildHealthCard(QWidget *parent);
  void buildWorkspaceCard(QWidget *parent);
  void buildAssetsCard(QWidget *parent);
  void buildRecentAssetsCard(QWidget *parent);
  void buildQuickActionsCard(QWidget *parent);

  void bindCatalogSignal();
  void bindErrorHubSignal();
  void refresh();
  void updateHeroSection();
  void updateEmptyStateVisibility();
  void rebuildMetricCards();
  void updateCompletionAndHorizons();
  void rebuildAssetsSection();
  void rebuildHealthSection();
  void rebuildWorkspaceSection();
  void updateButtonIcons();
  void arrangeCards();
  void refreshSurveyMap();
  void requestAreaRanges();

  CatalogQuery m_catalog;
  QPointer<PreviewDocService> m_doc;
  paleo::dashboard::WorkspaceDashboardHostContext m_host;
  paleo::dashboard::WorkspaceDashboardSnapshot m_snapshot;

  QMetaObject::Connection m_catalogConn;
  QMetaObject::Connection m_errorRaisedConn;
  QMetaObject::Connection m_errorClearedConn;
  QTimer m_refreshTimer;
  bool m_dirty = false;

  QScrollArea *m_scroll = nullptr;
  QVBoxLayout *m_content = nullptr;

  // 顶部工区顶栏
  QFrame *m_heroCard = nullptr;
  QGridLayout *m_heroGrid = nullptr;
  QWidget *m_heroInfoWidget = nullptr;
  QWidget *m_heroActionsWidget = nullptr;
  QLabel *m_projectTitle = nullptr;
  QLabel *m_statusBadge = nullptr;
  QLabel *m_projectMeta = nullptr;
  QLabel *m_refreshTimeLabel = nullptr;
  QPushButton *m_refreshBtn = nullptr;
  QPushButton *m_openMapBtn = nullptr;
  QPushButton *m_heroImportBtn = nullptr;
  QPushButton *m_heroMainMapBtn = nullptr;

  // 空态与引导
  QWidget *m_emptyStateWrap = nullptr;
  QFrame *m_emptyStateCard = nullptr;
  QFrame *m_onboardingBanner = nullptr;
  QWidget *m_dashboardContentHost = nullptr;

  // Row 1: KPI 4 格
  QGridLayout *m_metrics = nullptr;
  QVector<QWidget *> m_metricCards;

  // Row 2: 井位地图 (62%) + 成果完备度环形仪 (38%)
  QGridLayout *m_focusRowGrid = nullptr;
  QFrame *m_mapCard = nullptr;
  QVBoxLayout *m_mapCanvasSlot = nullptr;
  QPointer<QWidget> m_mapCanvas;
  QPointer<PaleoDecorationManager> m_decorations;
  QLabel *m_mapEnvelopeLabel = nullptr;
  QLabel *m_mapWellsSummary = nullptr;
  QFrame *m_completionCard = nullptr;
  paleo::dashboard::DashboardCompletionRingWidget *m_completionRing = nullptr;
  QLabel *m_completionBadge = nullptr;

  // Row 3: 层位热力矩阵 (62%) + 右侧(健康诊断 + 可视化布局预设) (38%)
  QGridLayout *m_matrixRowGrid = nullptr;
  QFrame *m_horizonMatrixCard = nullptr;
  QLabel *m_horizonCountBadge = nullptr;
  QGridLayout *m_horizons = nullptr;
  QLabel *m_horizonsEmptyHint = nullptr;
  QVector<QWidget *> m_horizonCards;
  QWidget *m_row3RightColumn = nullptr;
  QFrame *m_healthCard = nullptr;
  paleo::dashboard::DashboardIconBadge *m_healthIconBadge = nullptr;
  QVBoxLayout *m_healthBody = nullptr;
  QLabel *m_healthBadge = nullptr;
  QFrame *m_workspaceCard = nullptr;
  QVBoxLayout *m_workspaceBody = nullptr;

  // Row 4: 资产水平柱状图 (55%) + 右侧(近期资料 + 6格快捷入口) (45%)
  QGridLayout *m_bottomRowGrid = nullptr;
  QFrame *m_assetsCard = nullptr;
  QLabel *m_assetsCountBadge = nullptr;
  paleo::dashboard::DashboardAssetChartWidget *m_assetChart = nullptr;
  QWidget *m_row4RightColumn = nullptr;
  QFrame *m_recentAssetsCard = nullptr;
  QVBoxLayout *m_recentAssetsBody = nullptr;
  QFrame *m_quickActionsCard = nullptr;

  AreaPlanarRanges m_areaRanges;
  bool m_rangesFetched = false;
  int m_columns = 0;
  int m_horizonColumns = 0;
  int m_bentoColumns = 0;
  bool m_heroStacked = false;
};
