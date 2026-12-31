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

class PALEO_DOMAIN_UI_WORKSPACE_EXPORT ProjectStatisticsPage : public QWidget {
  Q_OBJECT
public:
  // doc 可空（既有测试壳只给 catalog）：空时不取三视图范围，取景回退角点/井位并集。
  explicit ProjectStatisticsPage(CatalogQuery catalog, PreviewDocService *doc = nullptr,
                                 QWidget *parent = nullptr);

  void setHostContext(paleo::dashboard::WorkspaceDashboardHostContext host);
  void setCatalog(CatalogQuery catalog);

  // 事件驱动防抖刷新（150ms 合并高频变更）与手动强制刷新。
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

private:
  void bindCatalogSignal();
  void bindErrorHubSignal();
  void refresh();
  void updateHeroSection();
  void updateEmptyStateVisibility();
  void rebuildMetricCards();
  void updateCoverageAndHorizons();
  void rebuildAssetsSection();
  void rebuildHealthSection();
  void rebuildWorkspaceSection();
  void buildHeroCard(QWidget *body);
  void buildEmptyStateCard(QWidget *body);
  void buildCoverageCard(QWidget *parent);
  void buildAssetsCard(QWidget *parent);
  void buildHealthCard(QWidget *parent);
  void buildQuickActionsCard(QWidget *parent);
  void buildWorkspaceCard(QWidget *parent);
  void refreshSurveyMap();
  void requestAreaRanges();
  void buildSurveyMapCard();
  void arrangeCards();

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

  // 头部与空态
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

  QFrame *m_emptyStateCard = nullptr;
  QFrame *m_onboardingBanner = nullptr;
  QWidget *m_dashboardContentHost = nullptr;

  // KPI 与双栏主体
  QGridLayout *m_metrics = nullptr;
  QGridLayout *m_mainGrid = nullptr;
  QWidget *m_leftColumn = nullptr;
  QVBoxLayout *m_leftLayout = nullptr;
  QWidget *m_rightColumn = nullptr;
  QVBoxLayout *m_rightLayout = nullptr;

  // 左栏子卡
  QFrame *m_coverageCard = nullptr;
  QGridLayout *m_horizons = nullptr;
  QLabel *m_horizonsEmptyHint = nullptr;
  QFrame *m_assetsCard = nullptr;
  QVBoxLayout *m_assetsBody = nullptr;

  // 右栏子卡
  QFrame *m_healthCard = nullptr;
  QVBoxLayout *m_healthBody = nullptr;
  QLabel *m_healthBadge = nullptr;
  QFrame *m_quickActionsCard = nullptr;
  QFrame *m_workspaceCard = nullptr;
  QVBoxLayout *m_workspaceBody = nullptr;

  // 工区地图卡
  QPointer<QWidget> m_mapCanvas;
  QPointer<PaleoDecorationManager> m_decorations;
  QLabel *m_mapEnvelopeLabel = nullptr;
  QLabel *m_mapWellsSummary = nullptr;
  QVector<QWidget *> m_metricCards;
  QVector<QWidget *> m_horizonCards;

  AreaPlanarRanges m_areaRanges;
  bool m_rangesFetched = false;
  int m_columns = 0;
  int m_horizonColumns = 0;
  int m_mainColumns = 0;
  bool m_heroStacked = false;
};
