// 层：视图
#include "projectstatisticspage.h"
#include "../../services/previewdoc.h"
#include "workspacedashboardvisuals.h"
#include "../decorations/paleodecorations.h"
#include "../paleotheme.h"
#include "../../catalog/datacatalog.h"
#include "../../qgis/dashboardsurveymap.h"

#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSizePolicy>
#include <QVBoxLayout>

using namespace paleo::dashboard;

namespace {

QLabel *plainLabel(const QString &text, QWidget *parent, bool muted = false) {
  auto *l = new QLabel(text, parent);
  l->setWordWrap(true);
  if (muted) PaleoTheme::styleMutedCaption(l);
  return l;
}

QFrame *makeBentoCard(QWidget *parent, const QString &objectName) {
  auto *card = new QFrame(parent);
  card->setObjectName(objectName);
  PaleoTheme::styleDashboardCard(card, false);
  return card;
}

QVBoxLayout *makeCardLayout(QWidget *card) {
  const auto &t = PaleoTheme::tokens();
  auto *lay = new QVBoxLayout(card);
  const int pad = t.spacingSm + 4;
  lay->setContentsMargins(pad, pad, pad, pad);
  lay->setSpacing(t.spacingXs + 2);
  return lay;
}

QHBoxLayout *makeCardHeader(QWidget *card, DashboardIconKind icon, const QColor &accent,
                            const QString &title, QWidget *trailing = nullptr) {
  const auto &t = PaleoTheme::tokens();
  auto *row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(t.spacingSm);
  row->addWidget(new DashboardIconBadge(icon, accent, 28, 15, card));
  auto *lbl = plainLabel(title, card);
  PaleoTheme::styleDashboardTitle(lbl, false);
  row->addWidget(lbl);
  row->addStretch();
  if (trailing) row->addWidget(trailing);
  return row;
}

} // namespace

ProjectStatisticsPage::ProjectStatisticsPage(CatalogQuery catalog, PreviewDocService *doc,
                                             QWidget *parent)
    : QWidget(parent), m_catalog(catalog), m_doc(doc) {
  setObjectName(QStringLiteral("projectStatisticsPage"));
  m_refreshTimer.setSingleShot(true);
  m_refreshTimer.setInterval(150);
  connect(&m_refreshTimer, &QTimer::timeout, this, &ProjectStatisticsPage::refresh);

  buildUi();
  bindCatalogSignal();
  refresh();
}

ProjectStatisticsPage::~ProjectStatisticsPage() {
}

void ProjectStatisticsPage::requestSurveyMap() { emit surveyMapRequested(); }

void ProjectStatisticsPage::buildUi() {
  const auto &t = PaleoTheme::tokens();
  auto *outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  m_scroll = new QScrollArea(this);
  m_scroll->setObjectName(QStringLiteral("dashboardScroll"));
  m_scroll->setWidgetResizable(true);
  m_scroll->setFrameShape(QFrame::NoFrame);
  m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  auto *body = new QWidget(m_scroll);
  body->setObjectName(QStringLiteral("dashboardBody"));
  PaleoTheme::styleDashboardScrollArea(m_scroll, body);

  m_content = new QVBoxLayout(body);
  m_content->setContentsMargins(t.spacingSm + 4, t.spacingSm + 2, t.spacingSm + 4, t.spacingMd);
  m_content->setSpacing(t.spacingSm + 2);

  buildHeroBar(body);
  buildEmptyStateCard(body);

  m_dashboardContentHost = new QWidget(body);
  m_dashboardContentHost->setObjectName(QStringLiteral("dashboardContentHost"));
  auto *hostLay = new QVBoxLayout(m_dashboardContentHost);
  hostLay->setContentsMargins(0, 0, 0, 0);
  hostLay->setSpacing(t.spacingSm + 2);

  // 空工区快速导入提示横幅
  m_onboardingBanner = makeBentoCard(m_dashboardContentHost, QStringLiteral("dashboardOnboardingBanner"));
  auto *onbLay = new QHBoxLayout(m_onboardingBanner);
  onbLay->setContentsMargins(t.spacingMd, t.spacingSm, t.spacingMd, t.spacingSm);
  onbLay->setSpacing(t.spacingSm);
  onbLay->addWidget(new DashboardIconBadge(DashboardIconKind::Import, t.primary, 32, 16, m_onboardingBanner));
  onbLay->addWidget(plainLabel(
      tr("当前工区尚未登记井位、测区或资料资产。先导入基础数据，看板图表与矩阵将实时亮起。"),
      m_onboardingBanner, true), 1);
  auto *onbImport = new QPushButton(tr("导入数据"), m_onboardingBanner);
  onbImport->setObjectName(QStringLiteral("dashboardOnboardingImport"));
  PaleoTheme::markPrimaryButton(onbImport);
  connect(onbImport, &QPushButton::clicked, this, [this] {
    if (m_host.onImportData) m_host.onImportData();
  });
  onbLay->addWidget(onbImport);
  m_onboardingBanner->setVisible(false);
  hostLay->addWidget(m_onboardingBanner);

  buildBentoGrid(m_dashboardContentHost);
  m_content->addWidget(m_dashboardContentHost);
  m_content->addStretch();

  m_scroll->setWidget(body);
  m_scroll->viewport()->installEventFilter(this);
  outer->addWidget(m_scroll);

  updateButtonIcons();
}

void ProjectStatisticsPage::buildHeroBar(QWidget *body) {
  const auto &t = PaleoTheme::tokens();
  m_heroCard = new QFrame(body);
  m_heroCard->setObjectName(QStringLiteral("dashboardHeroCard"));
  PaleoTheme::styleDashboardHeroCard(m_heroCard, QStringLiteral("dashboardHeroCard"));

  m_heroGrid = new QGridLayout(m_heroCard);
  m_heroGrid->setContentsMargins(t.spacingSm + 4, t.spacingSm, t.spacingSm + 4, t.spacingSm);
  m_heroGrid->setHorizontalSpacing(t.spacingSm + 4);
  m_heroGrid->setVerticalSpacing(t.spacingXs);

  m_heroInfoWidget = new QWidget(m_heroCard);
  auto *infoOuter = new QHBoxLayout(m_heroInfoWidget);
  infoOuter->setContentsMargins(0, 0, 0, 0);
  infoOuter->setSpacing(t.spacingSm + 2);

  auto *wsBadge = new DashboardIconBadge(DashboardIconKind::Workspace, t.primary, 36, 19, m_heroInfoWidget);
  infoOuter->addWidget(wsBadge, 0, Qt::AlignVCenter);

  auto *textCol = new QVBoxLayout;
  textCol->setContentsMargins(0, 0, 0, 0);
  textCol->setSpacing(t.spacingXs);

  auto *titleRow = new QHBoxLayout;
  titleRow->setContentsMargins(0, 0, 0, 0);
  titleRow->setSpacing(t.spacingSm);
  m_projectTitle = plainLabel(tr("工区看板"), m_heroInfoWidget);
  m_projectTitle->setObjectName(QStringLiteral("dashboardProjectTitle"));
  PaleoTheme::styleDashboardTitle(m_projectTitle, true);
  titleRow->addWidget(m_projectTitle);

  m_statusBadge = PaleoTheme::capsuleLabel(tr("未打开工程"), PaleoTheme::CapsuleKind::Neutral,
                                           m_heroInfoWidget);
  m_statusBadge->setObjectName(QStringLiteral("dashboardStatusBadge"));
  titleRow->addWidget(m_statusBadge);
  titleRow->addStretch();
  textCol->addLayout(titleRow);

  m_projectMeta = plainLabel(tr("实时汇总工区工程、井位空间分布、成果完备度与工作区布局"),
                             m_heroInfoWidget, true);
  m_projectMeta->setObjectName(QStringLiteral("dashboardProjectMeta"));
  m_projectMeta->setWordWrap(false);
  // 长路径单行文本不得撑大 Hero 卡片最小宽；全文经 tooltip 可读。
  m_projectMeta->setMinimumWidth(0);
  m_projectMeta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  textCol->addWidget(m_projectMeta);
  infoOuter->addLayout(textCol, 1);

  m_heroActionsWidget = new QWidget(m_heroCard);
  auto *actOuter = new QVBoxLayout(m_heroActionsWidget);
  actOuter->setContentsMargins(0, 0, 0, 0);
  actOuter->setSpacing(t.spacingXs);

  auto *btnRow = new QHBoxLayout;
  btnRow->setContentsMargins(0, 0, 0, 0);
  btnRow->setSpacing(t.spacingXs + 2);

  m_refreshBtn = new QPushButton(tr("刷新"), m_heroActionsWidget);
  m_refreshBtn->setObjectName(QStringLiteral("dashboardRefreshButton"));
  m_refreshBtn->setToolTip(tr("立即从实时数据源重新统计工区看板"));
  PaleoTheme::styleCompactBorderedButton(m_refreshBtn, false, false);
  connect(m_refreshBtn, &QPushButton::clicked, this, &ProjectStatisticsPage::forceRefresh);
  btnRow->addWidget(m_refreshBtn);

  m_heroImportBtn = new QPushButton(tr("导入"), m_heroActionsWidget);
  m_heroImportBtn->setObjectName(QStringLiteral("dashboardHeroImport"));
  PaleoTheme::styleCompactBorderedButton(m_heroImportBtn, false, false);
  connect(m_heroImportBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onImportData) m_host.onImportData();
  });
  m_heroImportBtn->setVisible(false);
  btnRow->addWidget(m_heroImportBtn);

  m_heroMainMapBtn = new QPushButton(tr("主地图"), m_heroActionsWidget);
  m_heroMainMapBtn->setObjectName(QStringLiteral("dashboardHeroMainMap"));
  PaleoTheme::styleCompactBorderedButton(m_heroMainMapBtn, false, false);
  connect(m_heroMainMapBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onOpenMainMap) m_host.onOpenMainMap();
  });
  m_heroMainMapBtn->setVisible(false);
  btnRow->addWidget(m_heroMainMapBtn);

  m_openMapBtn = new QPushButton(tr("打开全景地图"), m_heroActionsWidget);
  m_openMapBtn->setObjectName(QStringLiteral("dashboardOpenMap"));
  PaleoTheme::markPrimaryButton(m_openMapBtn);
  connect(m_openMapBtn, &QPushButton::clicked, this, &ProjectStatisticsPage::surveyMapRequested);
  btnRow->addWidget(m_openMapBtn);
  actOuter->addLayout(btnRow);

  m_refreshTimeLabel = plainLabel(QString(), m_heroActionsWidget, true);
  m_refreshTimeLabel->setObjectName(QStringLiteral("dashboardRefreshTime"));
  m_refreshTimeLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  actOuter->addWidget(m_refreshTimeLabel);

  m_heroGrid->addWidget(m_heroInfoWidget, 0, 0);
  m_heroGrid->addWidget(m_heroActionsWidget, 0, 1, Qt::AlignRight | Qt::AlignVCenter);
  m_heroGrid->setColumnStretch(0, 1);
  m_content->addWidget(m_heroCard);
}

void ProjectStatisticsPage::buildEmptyStateCard(QWidget *body) {
  const auto &t = PaleoTheme::tokens();
  m_emptyStateWrap = new QWidget(body);
  auto *wrapLay = new QVBoxLayout(m_emptyStateWrap);
  wrapLay->setContentsMargins(0, t.spacingXl, 0, t.spacingXl);
  wrapLay->setAlignment(Qt::AlignCenter);

  m_emptyStateCard = new QFrame(m_emptyStateWrap);
  m_emptyStateCard->setObjectName(QStringLiteral("dashboardEmptyState"));
  m_emptyStateCard->setMaximumWidth(560);
  PaleoTheme::styleDashboardEmptyCard(m_emptyStateCard, QStringLiteral("dashboardEmptyState"));

  auto *lay = new QVBoxLayout(m_emptyStateCard);
  lay->setContentsMargins(t.spacingXl, t.spacingLg, t.spacingXl, t.spacingLg);
  lay->setSpacing(t.spacingSm + 4);
  lay->setAlignment(Qt::AlignHCenter);

  lay->addWidget(new DashboardEmptyIllustrationWidget(m_emptyStateCard), 0, Qt::AlignHCenter);

  auto *heading = plainLabel(tr("尚未打开工区工程"), m_emptyStateCard);
  heading->setAlignment(Qt::AlignCenter);
  PaleoTheme::styleDashboardTitle(heading, true);
  lay->addWidget(heading);

  auto *desc = plainLabel(
      tr("打开已有 .qgz/.paleo 工区或新建工区，即可实时查看井位空间分布、成果完备度环形仪、层位解释矩阵与资产构成图表。"),
      m_emptyStateCard, true);
  desc->setAlignment(Qt::AlignCenter);
  lay->addWidget(desc);

  auto *actions = new QHBoxLayout;
  actions->setSpacing(t.spacingSm);
  actions->addStretch();

  auto *openBtn = new QPushButton(tr("打开工区"), m_emptyStateCard);
  openBtn->setObjectName(QStringLiteral("dashboardEmptyOpenProject"));
  PaleoTheme::markPrimaryButton(openBtn);
  connect(openBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onOpenProject) m_host.onOpenProject();
  });
  actions->addWidget(openBtn);

  auto *newBtn = new QPushButton(tr("新建工区"), m_emptyStateCard);
  newBtn->setObjectName(QStringLiteral("dashboardEmptyNewProject"));
  PaleoTheme::styleCompactBorderedButton(newBtn, false, false);
  connect(newBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onNewProject) m_host.onNewProject();
  });
  actions->addWidget(newBtn);

  auto *impBtn = new QPushButton(tr("导入数据"), m_emptyStateCard);
  impBtn->setObjectName(QStringLiteral("dashboardEmptyImportData"));
  PaleoTheme::styleCompactBorderedButton(impBtn, false, false);
  connect(impBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onImportData) m_host.onImportData();
  });
  actions->addWidget(impBtn);
  actions->addStretch();
  lay->addLayout(actions);

  wrapLay->addWidget(m_emptyStateCard, 0, Qt::AlignHCenter);
  m_emptyStateWrap->setVisible(false);
  m_content->addWidget(m_emptyStateWrap);
}

void ProjectStatisticsPage::buildBentoGrid(QWidget *host) {
  const auto &t = PaleoTheme::tokens();
  auto *hostLay = qobject_cast<QVBoxLayout *>(host->layout());

  // Row 1: 4 列图标 KPI 仪表卡
  const int gridGap = t.spacingSm + 2;
  m_metrics = new QGridLayout;
  m_metrics->setHorizontalSpacing(gridGap);
  m_metrics->setVerticalSpacing(gridGap);
  hostLay->addLayout(m_metrics);

  // Row 2: 视觉焦点行 — 井位地图 (62%) + 成果完备度环形仪 (38%)
  m_focusRowGrid = new QGridLayout;
  m_focusRowGrid->setHorizontalSpacing(gridGap);
  m_focusRowGrid->setVerticalSpacing(gridGap);
  buildSurveyMapCard(host);
  buildCompletionCard(host);
  hostLay->addLayout(m_focusRowGrid);

  // Row 3: 地质核心矩阵行 — 层位热力矩阵 (62%) + 右侧健康与布局预设 (38%)
  m_matrixRowGrid = new QGridLayout;
  m_matrixRowGrid->setHorizontalSpacing(gridGap);
  m_matrixRowGrid->setVerticalSpacing(gridGap);
  buildHorizonMatrixCard(host);

  m_row3RightColumn = new QWidget(host);
  auto *r3Lay = new QVBoxLayout(m_row3RightColumn);
  r3Lay->setContentsMargins(0, 0, 0, 0);
  r3Lay->setSpacing(t.spacingMd);
  buildHealthCard(m_row3RightColumn);
  buildWorkspaceCard(m_row3RightColumn);
  r3Lay->addWidget(m_healthCard);
  r3Lay->addWidget(m_workspaceCard, 1);
  hostLay->addLayout(m_matrixRowGrid);

  // Row 4: 均衡收底行 — 资产水平柱状图 (55%) + 右侧近期资料与快捷入口 (45%)
  m_bottomRowGrid = new QGridLayout;
  m_bottomRowGrid->setHorizontalSpacing(gridGap);
  m_bottomRowGrid->setVerticalSpacing(gridGap);
  buildAssetsCard(host);

  m_row4RightColumn = new QWidget(host);
  auto *r4Lay = new QVBoxLayout(m_row4RightColumn);
  r4Lay->setContentsMargins(0, 0, 0, 0);
  r4Lay->setSpacing(t.spacingMd);
  buildRecentAssetsCard(m_row4RightColumn);
  buildQuickActionsCard(m_row4RightColumn);
  r4Lay->addWidget(m_recentAssetsCard);
  r4Lay->addWidget(m_quickActionsCard);
  hostLay->addLayout(m_bottomRowGrid);
}

void ProjectStatisticsPage::buildSurveyMapCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_mapCard = makeBentoCard(parent, QStringLiteral("dashboardSurveyMapCard"));
  auto *lay = makeCardLayout(m_mapCard);

  m_mapWellsSummary = PaleoTheme::capsuleLabel(tr("井位 —"), PaleoTheme::CapsuleKind::Neutral, m_mapCard);
  lay->addLayout(makeCardHeader(m_mapCard, DashboardIconKind::Map, t.primary,
                                tr("工区井位空间速览"), m_mapWellsSummary));

  m_mapCanvasSlot = new QVBoxLayout;
  m_mapCanvasSlot->setContentsMargins(0, 0, 0, 0);
  m_mapCanvasSlot->setSpacing(0);
  lay->addLayout(m_mapCanvasSlot, 1);

  m_mapEnvelopeLabel = plainLabel(tr("井位包络 —"), m_mapCard, true);
  m_mapEnvelopeLabel->setObjectName(QStringLiteral("dashboardEnvelope"));
  lay->addWidget(m_mapEnvelopeLabel);
}

void ProjectStatisticsPage::ensureSurveyMapCanvas() {
  if (m_mapCanvas || !m_mapCanvasSlot || !m_mapCard) return;
  QFont labelFont = PaleoTheme::bodyFont(PaleoTheme::tokens().bodyPt);
  labelFont.setWeight(QFont::Medium);
  auto *canvas = DashboardSurveyMap::create(
      m_mapCard, {PaleoTheme::kColorPrimary, labelFont, double(PaleoTheme::tokens().bodyPt),
                  tr("工区井位")});
  canvas->setObjectName(QStringLiteral("dashboardSurveyMapCanvas"));
  canvas->setMinimumHeight(268);
  canvas->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  m_mapCanvas = canvas;
  m_decorations = PaleoDecorationManager::forCanvasWidget(canvas, canvas);
  if (m_decorations) {
    m_decorations->setObjectName(QStringLiteral("dashboardSurveyDecor"));
    m_decorations->setScaleBarEnabled(true);
    m_decorations->setNorthArrowEnabled(true);
  }
  m_mapCanvasSlot->addWidget(canvas, 1);
  refreshSurveyMap();
}

void ProjectStatisticsPage::setHostContext(WorkspaceDashboardHostContext host, bool refreshNow) {
  m_host = std::move(host);
  if (m_heroImportBtn) m_heroImportBtn->setVisible(bool(m_host.onImportData));
  if (m_heroMainMapBtn) m_heroMainMapBtn->setVisible(bool(m_host.onOpenMainMap));
  bindErrorHubSignal();
  if (refreshNow) forceRefresh();
}

void ProjectStatisticsPage::setCatalog(CatalogQuery catalog, bool refreshNow) {
  if (m_catalog.get() == catalog.get()) {
    if (refreshNow) notifyDataChanged();
    return;
  }
  m_catalog = catalog;
  bindCatalogSignal();
  if (refreshNow) forceRefresh();
}

void ProjectStatisticsPage::bindCatalogSignal() {
  if (m_catalogConn) disconnect(m_catalogConn);
  if (m_catalog) {
    m_catalogConn = connect(m_catalog.get(), &DataCatalog::changed, this,
                            &ProjectStatisticsPage::notifyDataChanged);
  }
}

void ProjectStatisticsPage::bindErrorHubSignal() {
  if (m_errorRaisedConn) disconnect(m_errorRaisedConn);
  if (m_errorClearedConn) disconnect(m_errorClearedConn);
  ErrorHub *hub = m_host.errorHub ? m_host.errorHub.data() : ErrorHub::global();
  if (hub) {
    m_errorRaisedConn = connect(hub, &ErrorHub::errorRaised, this,
                                [this](const ErrorHub::Entry &, bool) { notifyDataChanged(); });
    m_errorClearedConn = connect(hub, &ErrorHub::historyCleared, this,
                                 &ProjectStatisticsPage::notifyDataChanged);
  }
}

void ProjectStatisticsPage::notifyDataChanged() {
  m_dirty = true;
  m_refreshTimer.start();
}

void ProjectStatisticsPage::forceRefresh() {
  m_refreshTimer.stop();
  m_dirty = false;
  refresh();
}

void ProjectStatisticsPage::onViewActivated() {
  if (m_dirty || m_refreshTimer.isActive() || !m_snapshot.refreshedAt.isValid()) {
    forceRefresh();
  }
}

void ProjectStatisticsPage::refresh() {
  m_dirty = false;
  m_rangesFetched = false;
  m_snapshot = buildWorkspaceDashboardSnapshot(m_catalog, m_host);

  updateHeroSection();
  updateEmptyStateVisibility();
  rebuildMetricCards();
  updateCompletionAndHorizons();
  rebuildAssetsSection();
  rebuildHealthSection();
  rebuildWorkspaceSection();
  updateButtonIcons();

  m_columns = 0;
  m_horizonColumns = 0;
  arrangeCards();
  refreshSurveyMap();
  emit dashboardRefreshed();
}

void ProjectStatisticsPage::updateHeroSection() {
  const auto &p = m_snapshot.project;
  const QString titleText =
      p.projectOpen && !p.projectName.isEmpty() ? p.projectName : tr("工区看板");
  m_projectTitle->setText(titleText);

  QString badgeText = tr("未打开工程");
  auto badgeKind = PaleoTheme::CapsuleKind::Neutral;
  if (p.projectOpen) {
    if (p.readOnly) {
      badgeText = tr("只读模式");
      badgeKind = PaleoTheme::CapsuleKind::Warning;
    } else if (p.hasUnsavedChanges) {
      badgeText = tr("有未保存修改");
      badgeKind = PaleoTheme::CapsuleKind::Warning;
    } else {
      badgeText = tr("已保存");
      badgeKind = PaleoTheme::CapsuleKind::Success;
    }
  }
  m_statusBadge->setText(badgeText);
  PaleoTheme::setCapsuleKind(m_statusBadge, badgeKind);

  QStringList metaParts;
  if (p.projectOpen) {
    if (!p.crsDisplay.isEmpty()) metaParts << tr("坐标系 %1").arg(p.crsDisplay);
    if (!p.activeHorizon.isEmpty()) metaParts << tr("活跃层位 %1").arg(p.activeHorizon);
    if (m_snapshot.views.openViewCount > 0) {
      QString viewPart = tr("视图 %1").arg(m_snapshot.views.openViewCount);
      if (!m_snapshot.views.activeViewTitle.isEmpty()) {
        viewPart += tr("（%1）").arg(m_snapshot.views.activeViewTitle);
      }
      metaParts << viewPart;
    }
    if (!p.projectPath.isEmpty()) {
      const QString compactPath = p.projectPath.size() > 44
                                      ? QStringLiteral("…") + p.projectPath.right(43)
                                      : p.projectPath;
      metaParts << compactPath;
    }
  } else {
    metaParts << tr("打开或新建工区工程后，此处将实时展示工区空间分布与分析进度");
  }
  m_projectMeta->setText(metaParts.join(QStringLiteral("  ·  ")));
  m_projectMeta->setToolTip(p.projectPath.isEmpty() ? m_projectMeta->text()
                                                    : m_projectMeta->text() + QLatin1Char('\n') + p.projectPath);

  const QString ts = m_snapshot.refreshedAt.isValid()
                         ? m_snapshot.refreshedAt.toString(QStringLiteral("HH:mm:ss"))
                         : QStringLiteral("--:--:--");
  m_refreshTimeLabel->setText(tr("更新于 %1").arg(ts));

  const bool ready = m_snapshot.catalogReady;
  m_openMapBtn->setEnabled(ready);
  m_openMapBtn->setToolTip(
      ready ? tr("打开带完整工具的工区全景地图页")
            : ((m_catalog && m_catalog->isOpen())
                   ? tr("统计数据还没就绪，暂时不能打开全景地图")
                   : tr("先打开工程，才能看工区全景地图")));
  if (m_heroImportBtn) m_heroImportBtn->setEnabled(p.projectOpen && !p.readOnly);
  if (m_heroMainMapBtn) m_heroMainMapBtn->setEnabled(p.projectOpen);
}

void ProjectStatisticsPage::updateEmptyStateVisibility() {
  const bool open = m_snapshot.project.projectOpen;
  if (m_emptyStateWrap) m_emptyStateWrap->setVisible(!open);
  if (m_emptyStateCard) m_emptyStateCard->setVisible(!open);
  if (m_dashboardContentHost) m_dashboardContentHost->setVisible(open);
  if (m_onboardingBanner) {
    const bool emptyData = open && m_snapshot.assetCount == 0 && m_snapshot.wellCount == 0 &&
                           m_snapshot.seismicSurveyCount == 0;
    m_onboardingBanner->setVisible(emptyData);
  }
  if (auto *openBtn = findChild<QPushButton *>(QStringLiteral("dashboardEmptyOpenProject"))) {
    openBtn->setEnabled(bool(m_host.onOpenProject));
  }
  if (auto *newBtn = findChild<QPushButton *>(QStringLiteral("dashboardEmptyNewProject"))) {
    newBtn->setEnabled(bool(m_host.onNewProject));
  }
  if (auto *impBtn = findChild<QPushButton *>(QStringLiteral("dashboardEmptyImportData"))) {
    impBtn->setEnabled(bool(m_host.onImportData));
  }
  if (auto *onbBtn = findChild<QPushButton *>(QStringLiteral("dashboardOnboardingImport"))) {
    onbBtn->setEnabled(bool(m_host.onImportData) && !m_snapshot.project.readOnly);
  }
}

void ProjectStatisticsPage::updateButtonIcons() {
  const auto &t = PaleoTheme::tokens();
  const auto setBtnIcon = [&](const QString &name, DashboardIconKind kind, const QColor &col) {
    if (auto *b = findChild<QPushButton *>(name)) {
      b->setIcon(dashboardIcon(kind, 15, col));
      b->setIconSize(QSize(15, 15));
    }
  };
  setBtnIcon(QStringLiteral("dashboardRefreshButton"), DashboardIconKind::Refresh, t.text);
  setBtnIcon(QStringLiteral("dashboardHeroImport"), DashboardIconKind::Import, t.text);
  setBtnIcon(QStringLiteral("dashboardHeroMainMap"), DashboardIconKind::Map, t.text);
  setBtnIcon(QStringLiteral("dashboardOpenMap"), DashboardIconKind::PaleoMap, t.onPrimary);
  setBtnIcon(QStringLiteral("dashboardEmptyOpenProject"), DashboardIconKind::OpenProject, t.onPrimary);
  setBtnIcon(QStringLiteral("dashboardEmptyNewProject"), DashboardIconKind::NewProject, t.text);
  setBtnIcon(QStringLiteral("dashboardEmptyImportData"), DashboardIconKind::Import, t.text);
  setBtnIcon(QStringLiteral("dashboardOnboardingImport"), DashboardIconKind::Import, t.onPrimary);
  setBtnIcon(QStringLiteral("dashboardHealthCheckBtn"), DashboardIconKind::Checklist, t.text);
  setBtnIcon(QStringLiteral("dashboardErrorHistoryBtn"), DashboardIconKind::History, t.text);
  setBtnIcon(QStringLiteral("dashboardResetLayoutBtn"), DashboardIconKind::Reset, t.textMuted);

  setBtnIcon(QStringLiteral("dashboardQuickImport"), DashboardIconKind::Import, t.primary);
  setBtnIcon(QStringLiteral("dashboardQuickMainMap"), DashboardIconKind::Map, PaleoTheme::dashboardSeriesColor(1));
  setBtnIcon(QStringLiteral("dashboardQuickSurveyMap"), DashboardIconKind::PaleoMap, PaleoTheme::dashboardSeriesColor(3));
  setBtnIcon(QStringLiteral("dashboardQuickDataGraph"), DashboardIconKind::DataGraph, PaleoTheme::dashboardSeriesColor(2));
  setBtnIcon(QStringLiteral("dashboardQuickOpenProject"), DashboardIconKind::OpenProject, PaleoTheme::dashboardSeriesColor(4));
  setBtnIcon(QStringLiteral("dashboardQuickNewProject"), DashboardIconKind::NewProject, t.primary);

  if (m_recentAssetsCard) {
    const QIcon recentIcon = dashboardIcon(DashboardIconKind::Document, 14, t.primary);
    const auto buttons = m_recentAssetsCard->findChildren<QPushButton *>();
    for (auto *btn : buttons) {
      if (btn->objectName().startsWith(QStringLiteral("dashboardRecentAsset_"))) {
        btn->setIcon(recentIcon);
      }
    }
  }
}

void ProjectStatisticsPage::requestAreaRanges() {
  if (m_rangesFetched || !m_doc) return;
  m_rangesFetched = true;
  QPointer<ProjectStatisticsPage> guard(this);
  m_doc->requestProjectPlanarRange([guard](const AreaPlanarRanges &ranges) {
    if (!guard) return;
    guard->m_areaRanges = ranges;
    guard->refreshSurveyMap();
  });
}

void ProjectStatisticsPage::refreshSurveyMap() {
  if (!m_mapCanvas || !isVisible()) return;
  QVector<CatalogEntity> wells;
  CatalogEntity survey;
  bool hasSurvey = false;
  if (m_catalog && m_catalog->isOpen()) {
    wells = m_catalog->entities(QStringLiteral("well"));
    const auto surveys = m_catalog->entities(QStringLiteral("seismic_survey"));
    if (!surveys.isEmpty()) {
      survey = surveys.first();
      hasSurvey = true;
    }
  }
  DashboardSurveyMap::AreaRanges ranges;
  const auto convert = [](const AreaPlanarRange &in) {
    DashboardSurveyMap::RangeRect out;
    out.valid = in.valid;
    out.minX = in.minX;
    out.minY = in.minY;
    out.maxX = in.maxX;
    out.maxY = in.maxY;
    return out;
  };
  ranges.wells = convert(m_areaRanges.wells);
  ranges.seismic = convert(m_areaRanges.seismic);
  ranges.merged = convert(m_areaRanges.merged);
  DashboardSurveyMap::update(m_mapCanvas, wells, hasSurvey ? &survey : nullptr, &ranges);

  const QLocale locale;
  if (m_mapEnvelopeLabel) {
    const double env = m_snapshot.wellEnvelopeKm2;
    m_mapEnvelopeLabel->setText(
        m_snapshot.catalogReady && env >= 0
            ? tr("井位包络 %1 km²").arg(locale.toString(env, 'f', 3))
            : tr("井位包络 —"));
  }
  if (m_mapWellsSummary) {
    m_mapWellsSummary->setText(
        tr("井位 %1 / %2 口").arg(m_snapshot.positionedWellCount).arg(m_snapshot.wellCount));
  }
  requestAreaRanges();
}

bool ProjectStatisticsPage::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_scroll->viewport() && event->type() == QEvent::Resize) arrangeCards();
  return QWidget::eventFilter(watched, event);
}

void ProjectStatisticsPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (m_dirty || m_refreshTimer.isActive()) {
    m_refreshTimer.stop();
    refresh();
  }
  if (!m_mapCanvas) {
    ensureSurveyMapCanvas();
  } else {
    refreshSurveyMap();
  }
}

void ProjectStatisticsPage::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::ApplicationPaletteChange ||
      event->type() == QEvent::PaletteChange) {
    updateButtonIcons();
    update();
  }
}

void ProjectStatisticsPage::arrangeCards() {
  const int width = m_scroll->viewport()->width();
  if (width <= 0) return;

  // Hero 顶栏响应式：窄屏自动折行
  const bool stackHero = width < 820;
  if (stackHero != m_heroStacked && m_heroGrid && m_heroInfoWidget && m_heroActionsWidget) {
    m_heroStacked = stackHero;
    m_heroGrid->removeWidget(m_heroInfoWidget);
    m_heroGrid->removeWidget(m_heroActionsWidget);
    if (stackHero) {
      m_heroGrid->addWidget(m_heroInfoWidget, 0, 0);
      m_heroGrid->addWidget(m_heroActionsWidget, 1, 0, Qt::AlignLeft);
      m_heroGrid->setColumnStretch(0, 1);
      m_heroGrid->setColumnStretch(1, 0);
    } else {
      m_heroGrid->addWidget(m_heroInfoWidget, 0, 0);
      m_heroGrid->addWidget(m_heroActionsWidget, 0, 1, Qt::AlignRight | Qt::AlignVCenter);
      m_heroGrid->setColumnStretch(0, 1);
      m_heroGrid->setColumnStretch(1, 0);
    }
  }

  // Bento 双栏行响应式（>=920px 2 列，<920px 1 列）
  const int bentoCols = width >= 920 ? 2 : 1;
  if (bentoCols != m_bentoColumns) {
    m_bentoColumns = bentoCols;
    const auto relayoutRow = [bentoCols](QGridLayout *grid, QWidget *left, QWidget *right,
                                         int leftStretch, int rightStretch) {
      if (!grid || !left || !right) return;
      grid->removeWidget(left);
      grid->removeWidget(right);
      if (bentoCols == 2) {
        grid->addWidget(left, 0, 0);
        grid->addWidget(right, 0, 1);
        grid->setColumnStretch(0, leftStretch);
        grid->setColumnStretch(1, rightStretch);
      } else {
        grid->addWidget(left, 0, 0);
        grid->addWidget(right, 1, 0);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 0);
      }
    };
    relayoutRow(m_focusRowGrid, m_mapCard, m_completionCard, 62, 38);
    relayoutRow(m_matrixRowGrid, m_horizonMatrixCard, m_row3RightColumn, 62, 38);
    relayoutRow(m_bottomRowGrid, m_assetsCard, m_row4RightColumn, 55, 45);
  }

  // KPI 与层位矩阵列数（1920x1080 带侧栏视口约 900-1020px 亦单行 4 列；保留 >=1220 2 列 / 1040-1219 1 列契约）
  const int columns = width >= 820 ? 4 : width >= 520 ? 2 : 1;
  const int horizonCols = bentoCols == 2 ? (width >= 1220 ? 2 : 1) : qMin(columns, 2);
  if (columns == m_columns && horizonCols == m_horizonColumns) return;
  m_columns = columns;
  m_horizonColumns = horizonCols;

  while (auto *item = m_metrics->takeAt(0)) delete item;
  while (auto *item = m_horizons->takeAt(0)) delete item;
  for (int i = 0; i < 4; ++i) {
    m_metrics->setColumnStretch(i, i < columns ? 1 : 0);
    m_horizons->setColumnStretch(i, i < horizonCols ? 1 : 0);
  }
  for (int i = 0; i < m_metricCards.size(); ++i) {
    m_metrics->addWidget(m_metricCards[i], i / columns, i % columns);
  }
  for (int i = 0; i < m_horizonCards.size(); ++i) {
    m_horizons->addWidget(m_horizonCards[i], i / horizonCols, i % horizonCols);
  }
}
