// 层：视图
#include "projectstatisticspage.h"
#include "datapreviewtabs_internal.h"
#include "../../catalog/datacatalog.h"
#include "../../qgis/dashboardsurveymap.h"
#include "../decorations/paleodecorations.h"
#include "../paleotheme.h"

#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

using namespace paleo::datapreview_detail;
using namespace paleo::dashboard;

namespace {

QLabel *plainLabel(const QString &text, QWidget *parent, bool muted = false) {
  auto *label = new QLabel(text, parent);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  label->setMinimumWidth(0);
  if (muted) PaleoTheme::styleMutedCaption(label);
  return label;
}

QFrame *makeCard(QWidget *parent, const QString &objectName = {}) {
  auto *frame = new QFrame(parent);
  if (!objectName.isEmpty()) frame->setObjectName(objectName);
  frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  PaleoTheme::styleDashboardCard(frame, false);
  return frame;
}

QVBoxLayout *makeCardLayout(QWidget *frame) {
  const auto &t = PaleoTheme::tokens();
  auto *layout = new QVBoxLayout(frame);
  layout->setContentsMargins(t.spacingMd, t.spacingMd, t.spacingMd, t.spacingMd);
  layout->setSpacing(t.spacingSm);
  return layout;
}

// 动态重建的子控件延迟销毁：先从布局移除、隐藏并脱离父控件，再 deleteLater()，
// 避免在按钮点击回调栈内同步销毁自身（use-after-free），也不会被 findChild 再次命中。
void retireWidget(QWidget *w) {
  if (!w) return;
  w->hide();
  w->setParent(nullptr);
  w->deleteLater();
}

void clearCardList(QGridLayout *grid, QVector<QWidget *> &cards) {
  while (auto *item = grid->takeAt(0)) delete item;
  for (QWidget *card : cards) retireWidget(card);
  cards.clear();
}

} // namespace

ProjectStatisticsPage::ProjectStatisticsPage(CatalogQuery catalog, PreviewDocService *doc,
                                             QWidget *parent)
    : QWidget(parent), m_catalog(catalog), m_doc(doc) {
  setObjectName(QStringLiteral("projectStatisticsPage"));
  const auto &t = PaleoTheme::tokens();

  auto *outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);

  m_scroll = new QScrollArea(this);
  m_scroll->setObjectName(QStringLiteral("dashboardScroll"));
  m_scroll->setWidgetResizable(true);
  m_scroll->setFrameShape(QFrame::NoFrame);
  m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_scroll->viewport()->installEventFilter(this);
  outer->addWidget(m_scroll);

  auto *body = new QWidget(m_scroll);
  body->setObjectName(QStringLiteral("dashboardBody"));
  PaleoTheme::styleDashboardScrollArea(m_scroll, body);

  m_content = new QVBoxLayout(body);
  m_content->setContentsMargins(t.spacingMd, t.spacingMd, t.spacingMd, t.spacingMd);
  m_content->setSpacing(t.spacingMd);

  buildHeroCard(body);
  buildEmptyStateCard(body);

  m_dashboardContentHost = new QWidget(body);
  m_dashboardContentHost->setObjectName(QStringLiteral("dashboardContentHost"));
  auto *hostLay = new QVBoxLayout(m_dashboardContentHost);
  hostLay->setContentsMargins(0, 0, 0, 0);
  hostLay->setSpacing(t.spacingMd);

  // 空工区引导条（已打开工程但尚无资料时显示）
  m_onboardingBanner = makeCard(m_dashboardContentHost, QStringLiteral("dashboardOnboardingBanner"));
  auto *onbLay = new QHBoxLayout(m_onboardingBanner);
  onbLay->setContentsMargins(t.spacingMd, t.spacingSm, t.spacingMd, t.spacingSm);
  onbLay->setSpacing(t.spacingSm);
  onbLay->addWidget(
      plainLabel(tr("当前工区尚未登记资料，可先导入井位、测井、地震或古地理图开始工作。"),
                 m_onboardingBanner, true),
      1);
  auto *onbImport = new QPushButton(tr("导入数据"), m_onboardingBanner);
  onbImport->setObjectName(QStringLiteral("dashboardOnboardingImport"));
  PaleoTheme::markPrimaryButton(onbImport);
  connect(onbImport, &QPushButton::clicked, this, [this] {
    if (m_host.onImportData) m_host.onImportData();
  });
  onbLay->addWidget(onbImport);
  m_onboardingBanner->setVisible(false);
  hostLay->addWidget(m_onboardingBanner);

  // 实时 KPI 行
  m_metrics = new QGridLayout;
  m_metrics->setSpacing(t.spacingSm);
  hostLay->addLayout(m_metrics);

  // 响应式双栏主体（宽屏 2 栏 65/35，窄屏自动叠放 1 栏）
  m_mainGrid = new QGridLayout;
  m_mainGrid->setSpacing(t.spacingMd);

  m_leftColumn = new QWidget(m_dashboardContentHost);
  m_leftColumn->setObjectName(QStringLiteral("dashboardLeftColumn"));
  m_leftLayout = new QVBoxLayout(m_leftColumn);
  m_leftLayout->setContentsMargins(0, 0, 0, 0);
  m_leftLayout->setSpacing(t.spacingMd);
  buildCoverageCard(m_leftColumn);
  buildAssetsCard(m_leftColumn);
  m_leftLayout->addStretch();

  m_rightColumn = new QWidget(m_dashboardContentHost);
  m_rightColumn->setObjectName(QStringLiteral("dashboardRightColumn"));
  m_rightLayout = new QVBoxLayout(m_rightColumn);
  m_rightLayout->setContentsMargins(0, 0, 0, 0);
  m_rightLayout->setSpacing(t.spacingMd);
  buildHealthCard(m_rightColumn);
  buildQuickActionsCard(m_rightColumn);
  buildWorkspaceCard(m_rightColumn);
  m_rightLayout->addStretch();

  hostLay->addLayout(m_mainGrid);
  hostLay->addWidget(
      plainLabel(tr("“已有”表示目录中已登记成果，含历史版本，不代表质量验收或解释完成度。"
                    "测区面积取有效角点并集；井位包络仅估算分布范围。"),
                 m_dashboardContentHost, true));
  m_content->addWidget(m_dashboardContentHost);
  m_content->addStretch();
  m_scroll->setWidget(body);

  m_refreshTimer.setSingleShot(true);
  m_refreshTimer.setInterval(150);
  connect(&m_refreshTimer, &QTimer::timeout, this, &ProjectStatisticsPage::refresh);

  bindCatalogSignal();
  bindErrorHubSignal();
  refresh();
}

void ProjectStatisticsPage::buildHeroCard(QWidget *body) {
  const auto &t = PaleoTheme::tokens();
  m_heroCard = new QFrame(body);
  m_heroCard->setObjectName(QStringLiteral("dashboardHeroCard"));
  PaleoTheme::styleDashboardHeroCard(m_heroCard, QStringLiteral("dashboardHeroCard"));

  m_heroGrid = new QGridLayout(m_heroCard);
  m_heroGrid->setContentsMargins(t.spacingMd, t.spacingMd, t.spacingMd, t.spacingMd);
  m_heroGrid->setSpacing(t.spacingSm);

  m_heroInfoWidget = new QWidget(m_heroCard);
  auto *infoLay = new QVBoxLayout(m_heroInfoWidget);
  infoLay->setContentsMargins(0, 0, 0, 0);
  infoLay->setSpacing(t.spacingXs);

  auto *titleRow = new QHBoxLayout;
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
  infoLay->addLayout(titleRow);

  m_projectMeta = plainLabel(tr("实时汇总工区工程、资料资产、健康诊断与多视图工作区状态"),
                             m_heroInfoWidget, true);
  m_projectMeta->setObjectName(QStringLiteral("dashboardProjectMeta"));
  infoLay->addWidget(m_projectMeta);

  m_heroActionsWidget = new QWidget(m_heroCard);
  auto *actOuter = new QVBoxLayout(m_heroActionsWidget);
  actOuter->setContentsMargins(0, 0, 0, 0);
  actOuter->setSpacing(t.spacingXs);

  auto *btnRow = new QHBoxLayout;
  btnRow->setSpacing(t.spacingXs);
  m_refreshBtn = new QPushButton(tr("刷新"), m_heroActionsWidget);
  m_refreshBtn->setObjectName(QStringLiteral("dashboardRefreshButton"));
  m_refreshBtn->setToolTip(tr("立即从实时数据源重新统计工区看板"));
  PaleoTheme::styleCompactBorderedButton(m_refreshBtn);
  connect(m_refreshBtn, &QPushButton::clicked, this, &ProjectStatisticsPage::forceRefresh);
  btnRow->addWidget(m_refreshBtn);

  m_heroImportBtn = new QPushButton(tr("导入"), m_heroActionsWidget);
  m_heroImportBtn->setObjectName(QStringLiteral("dashboardHeroImport"));
  PaleoTheme::styleCompactBorderedButton(m_heroImportBtn);
  connect(m_heroImportBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onImportData) m_host.onImportData();
  });
  m_heroImportBtn->setVisible(false);
  btnRow->addWidget(m_heroImportBtn);

  m_heroMainMapBtn = new QPushButton(tr("主地图"), m_heroActionsWidget);
  m_heroMainMapBtn->setObjectName(QStringLiteral("dashboardHeroMainMap"));
  PaleoTheme::styleCompactBorderedButton(m_heroMainMapBtn);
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
  m_heroGrid->addWidget(m_heroActionsWidget, 0, 1, Qt::AlignRight | Qt::AlignTop);
  m_heroGrid->setColumnStretch(0, 1);
  m_content->addWidget(m_heroCard);
}

void ProjectStatisticsPage::buildEmptyStateCard(QWidget *body) {
  const auto &t = PaleoTheme::tokens();
  m_emptyStateCard = new QFrame(body);
  m_emptyStateCard->setObjectName(QStringLiteral("dashboardEmptyState"));
  PaleoTheme::styleDashboardEmptyCard(m_emptyStateCard, QStringLiteral("dashboardEmptyState"));
  auto *lay = new QVBoxLayout(m_emptyStateCard);
  lay->setContentsMargins(t.spacingLg, t.spacingLg, t.spacingLg, t.spacingLg);
  lay->setSpacing(t.spacingSm);

  auto *heading = plainLabel(tr("尚未打开工区工程"), m_emptyStateCard);
  PaleoTheme::styleDashboardTitle(heading, false);
  lay->addWidget(heading);

  lay->addWidget(plainLabel(
      tr("打开已有 .qgz/.paleo 工区，或从数据目录新建工区，即可实时查看井位分布、资产健康、分层位进度并切换地质工作区布局。"),
      m_emptyStateCard, true));

  auto *actions = new QHBoxLayout;
  actions->setSpacing(t.spacingSm);
  auto *openBtn = new QPushButton(tr("打开工区"), m_emptyStateCard);
  openBtn->setObjectName(QStringLiteral("dashboardEmptyOpenProject"));
  PaleoTheme::markPrimaryButton(openBtn);
  connect(openBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onOpenProject) m_host.onOpenProject();
  });
  actions->addWidget(openBtn);

  auto *newBtn = new QPushButton(tr("新建工区"), m_emptyStateCard);
  newBtn->setObjectName(QStringLiteral("dashboardEmptyNewProject"));
  PaleoTheme::styleCompactBorderedButton(newBtn);
  connect(newBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onNewProject) m_host.onNewProject();
  });
  actions->addWidget(newBtn);
  actions->addStretch();
  lay->addLayout(actions);

  m_emptyStateCard->setVisible(false);
  m_content->addWidget(m_emptyStateCard);
}

void ProjectStatisticsPage::setHostContext(WorkspaceDashboardHostContext host) {
  m_host = std::move(host);
  if (m_heroImportBtn) m_heroImportBtn->setVisible(bool(m_host.onImportData));
  if (m_heroMainMapBtn) m_heroMainMapBtn->setVisible(bool(m_host.onOpenMainMap));
  bindErrorHubSignal();
  forceRefresh();
}

void ProjectStatisticsPage::setCatalog(CatalogQuery catalog) {
  if (m_catalog.get() == catalog.get()) {
    notifyDataChanged();
    return;
  }
  m_catalog = catalog;
  bindCatalogSignal();
  forceRefresh();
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
  updateCoverageAndHorizons();
  rebuildAssetsSection();
  rebuildHealthSection();
  rebuildWorkspaceSection();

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
    if (!p.projectPath.isEmpty()) metaParts << p.projectPath;
    if (!p.crsDisplay.isEmpty()) metaParts << tr("坐标系：%1").arg(p.crsDisplay);
    if (!p.activeHorizon.isEmpty()) metaParts << tr("活跃层位：%1").arg(p.activeHorizon);
    if (m_snapshot.views.openViewCount > 0) {
      QString viewPart = tr("已开视图 %1").arg(m_snapshot.views.openViewCount);
      if (!m_snapshot.views.activeViewTitle.isEmpty()) {
        viewPart += tr("（当前：%1）").arg(m_snapshot.views.activeViewTitle);
      }
      metaParts << viewPart;
    }
  } else {
    metaParts << tr("请打开或新建工区工程以查看实时统计、健康状态与快捷工作流");
  }
  m_projectMeta->setText(metaParts.join(QStringLiteral("  ·  ")));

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
  if (auto *onbBtn = findChild<QPushButton *>(QStringLiteral("dashboardOnboardingImport"))) {
    onbBtn->setEnabled(bool(m_host.onImportData) && !m_snapshot.project.readOnly);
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
    buildSurveyMapCard();
  } else {
    refreshSurveyMap();
  }
}

void ProjectStatisticsPage::buildSurveyMapCard() {
  if (m_mapCanvas || !m_leftLayout || !m_leftColumn) return;
  auto *mapCard = makeCard(m_leftColumn, QStringLiteral("dashboardSurveyMapCard"));
  auto *mapLay = makeCardLayout(mapCard);

  auto *header = new QHBoxLayout;
  auto *mapTitle = plainLabel(tr("工区井位速览"), mapCard);
  PaleoTheme::styleDashboardTitle(mapTitle, false);
  header->addWidget(mapTitle);
  header->addStretch();
  m_mapWellsSummary = plainLabel(QString(), mapCard, true);
  header->addWidget(m_mapWellsSummary);
  mapLay->addLayout(header);

  QFont labelFont = PaleoTheme::bodyFont(PaleoTheme::tokens().bodyPt);
  labelFont.setWeight(QFont::Medium);
  auto *canvasWidget = DashboardSurveyMap::create(
      mapCard, {PaleoTheme::kColorPrimary, labelFont, double(PaleoTheme::tokens().bodyPt),
                tr("工区井位")});
  m_mapCanvas = canvasWidget;
  canvasWidget->setObjectName(QStringLiteral("dashboardSurveyMapCanvas"));
  m_mapCanvas->setMinimumHeight(210);
  mapLay->addWidget(m_mapCanvas);

  m_decorations = PaleoDecorationManager::forCanvasWidget(canvasWidget, canvasWidget);
  m_decorations->setObjectName(QStringLiteral("dashboardSurveyDecor"));
  m_decorations->setScaleBarEnabled(true);
  m_decorations->setNorthArrowEnabled(true);

  auto *footer = new QHBoxLayout;
  auto *legend = new QLabel(
      tr("<span style=\"color:%1\">●</span>&nbsp;井位（滚轮缩放 / 拖拽漫游）")
          .arg(qssHex(PaleoTheme::kColorPrimary)),
      mapCard);
  legend->setTextFormat(Qt::RichText);
  legend->setWordWrap(true);
  legend->setMinimumWidth(0);
  PaleoTheme::styleMutedCaption(legend);
  footer->addWidget(legend, 1);

  m_mapEnvelopeLabel = plainLabel(QString(), mapCard, true);
  m_mapEnvelopeLabel->setObjectName(QStringLiteral("dashboardEnvelope"));
  footer->addWidget(m_mapEnvelopeLabel);
  mapLay->addLayout(footer);

  m_leftLayout->insertWidget(0, mapCard);
  refreshSurveyMap();
}

void ProjectStatisticsPage::arrangeCards() {
  if (!m_scroll || !m_metrics || !m_horizons || !m_mainGrid) return;
  const int width = m_scroll->viewport()->width();

  // 头部宽窄屏自适应：窄屏将操作栏折到标题下方，避免 420px 下挤压溢出
  const bool stackHero = width < 720;
  if (m_heroGrid && m_heroInfoWidget && m_heroActionsWidget &&
      (stackHero != m_heroStacked || m_heroGrid->count() == 0)) {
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
      m_heroGrid->addWidget(m_heroActionsWidget, 0, 1, Qt::AlignRight | Qt::AlignTop);
      m_heroGrid->setColumnStretch(0, 1);
      m_heroGrid->setColumnStretch(1, 0);
    }
  }

  // 主体 2 栏（>=920px）或 1 栏（<920px）
  const int mainCols = width >= 920 ? 2 : 1;
  if (mainCols != m_mainColumns && m_leftColumn && m_rightColumn) {
    m_mainColumns = mainCols;
    m_mainGrid->removeWidget(m_leftColumn);
    m_mainGrid->removeWidget(m_rightColumn);
    if (mainCols == 2) {
      m_mainGrid->addWidget(m_leftColumn, 0, 0, Qt::AlignTop);
      m_mainGrid->addWidget(m_rightColumn, 0, 1, Qt::AlignTop);
      m_mainGrid->setColumnStretch(0, 13);
      m_mainGrid->setColumnStretch(1, 7);
    } else {
      m_mainGrid->addWidget(m_leftColumn, 0, 0, Qt::AlignTop);
      m_mainGrid->addWidget(m_rightColumn, 1, 0, Qt::AlignTop);
      m_mainGrid->setColumnStretch(0, 1);
      m_mainGrid->setColumnStretch(1, 0);
    }
  }

  // KPI 与层位卡列数
  const int columns = width >= 1040 ? 4 : width >= 560 ? 2 : 1;
  // 分层位列数另有 920/1220 阈值，必须一并比较，否则跨越阈值时停留在旧列数。
  const int horizonCols = mainCols == 2 ? (width >= 1220 ? 2 : 1) : qMin(columns, 2);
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
