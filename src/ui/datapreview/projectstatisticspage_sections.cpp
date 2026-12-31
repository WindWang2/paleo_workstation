// 层：视图
#include "projectstatisticspage.h"
#include "workspacedashboardvisuals.h"
#include "../paleotheme.h"
#include "../workspace/workspacelayoutpresets.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <array>
#include <functional>

using namespace paleo::dashboard;

namespace {

constexpr int kStageCount = 5;
const std::array<const char *, kStageCount> kStageKeys = {
    "well", "seismic", "factor", "map", "output"};
const std::array<const char *, kStageCount> kStageLabels = {
    "测井预测", "地震预测", "单因素图", "编图成果", "图件输出"};

class ClickableBentoCard : public QFrame {
public:
  ClickableBentoCard(std::function<void()> onClick, QWidget *parent)
      : QFrame(parent), m_onClick(std::move(onClick)) {
    setObjectName(QStringLiteral("dashboardCard"));
    PaleoTheme::styleDashboardCard(this, bool(m_onClick));
    if (m_onClick) setCursor(Qt::PointingHandCursor);
  }

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    if (m_onClick && event->button() == Qt::LeftButton && rect().contains(event->pos())) {
      m_onClick();
    }
    QFrame::mouseReleaseEvent(event);
  }

private:
  std::function<void()> m_onClick;
};

// 极简 4px 彩色圆角竖条（地层色标 / 告警指示点）
class ColorAccentBar : public QWidget {
public:
  ColorAccentBar(const QColor &color, int w, int h, QWidget *parent)
      : QWidget(parent), m_color(color) {
    setFixedSize(w, h);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(m_color);
    const qreal rad = qMin(width(), height()) * 0.5;
    p.drawRoundedRect(rect(), rad, rad);
  }

private:
  QColor m_color;
};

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

void clearLayout(QLayout *lay) {
  if (!lay) return;
  while (auto *item = lay->takeAt(0)) {
    if (auto *childLay = item->layout()) {
      clearLayout(childLay);
      delete childLay;
      continue;
    }
    if (auto *w = item->widget()) {
      w->hide();
      w->setParent(nullptr);
      w->deleteLater();
    }
    delete item;
  }
}

QFrame *makeKpiCard(const QString &title, const QString &value, const QString &subtext,
                    const QString &valueName, DashboardIconKind icon, const QColor &accent,
                    double progressRatio, std::function<void()> onClick, QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  auto *card = new ClickableBentoCard(std::move(onClick), parent);
  auto *lay = new QVBoxLayout(card);
  lay->setContentsMargins(t.spacingSm + 4, t.spacingSm, t.spacingSm + 4, t.spacingSm);
  lay->setSpacing(t.spacingXs);

  // 顶行：彩色图标徽章 + 标题
  auto *top = new QHBoxLayout;
  top->setContentsMargins(0, 0, 0, 0);
  top->setSpacing(t.spacingXs + 2);
  top->addWidget(new DashboardIconBadge(icon, accent, 26, 14, card));
  auto *titleLbl = plainLabel(title, card, true);
  QFont tf = PaleoTheme::bodyFont(t.bodyPt);
  tf.setWeight(QFont::Medium);
  titleLbl->setFont(tf);
  top->addWidget(titleLbl, 1);
  lay->addLayout(top);

  // 大号等宽 KPI 数值
  auto *valLbl = plainLabel(value, card);
  valLbl->setObjectName(valueName);
  QFont vf = PaleoTheme::monoFont(t.displayPt);
  vf.setPointSize(t.displayPt + 3);
  vf.setBold(true);
  valLbl->setFont(vf);
  lay->addWidget(valLbl);

  // 纤细迷你占比进度条
  auto *miniBar = new DashboardMiniBar(accent, card);
  miniBar->setFraction(progressRatio);
  lay->addWidget(miniBar);

  // 副指标
  auto *subLbl = plainLabel(subtext, card, true);
  QFont sf = PaleoTheme::bodyFont(t.labelPt);
  subLbl->setFont(sf);
  lay->addWidget(subLbl);

  return card;
}

} // namespace

void ProjectStatisticsPage::buildCompletionCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_completionCard = makeBentoCard(parent, QStringLiteral("dashboardCompletionCard"));
  auto *lay = makeCardLayout(m_completionCard);

  m_completionBadge = PaleoTheme::capsuleLabel(tr("0% 完备"), PaleoTheme::CapsuleKind::Neutral,
                                               m_completionCard);
  lay->addLayout(makeCardHeader(m_completionCard, DashboardIconKind::PaleoMap,
                                PaleoTheme::dashboardSeriesColor(3),
                                tr("成果完备度"), m_completionBadge));

  m_completionRing = new DashboardCompletionRingWidget(m_completionCard);
  lay->addWidget(m_completionRing);

  static const QColor kStageColors[kStageCount] = {
      PaleoTheme::dashboardSeriesColor(0),
      PaleoTheme::dashboardSeriesColor(1),
      PaleoTheme::dashboardSeriesColor(2),
      PaleoTheme::dashboardSeriesColor(3),
      PaleoTheme::dashboardSeriesColor(4),
  };

  auto *stageList = new QVBoxLayout;
  stageList->setContentsMargins(0, 0, 0, 0);
  stageList->setSpacing(t.spacingXs + 2);
  for (int i = 0; i < kStageCount; ++i) {
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.spacingXs + 2);
    row->addWidget(new ColorAccentBar(kStageColors[i], 6, 6, m_completionCard));

    auto *nameLbl = new QLabel(QString::fromUtf8(kStageLabels[i]), m_completionCard);
    nameLbl->setFont(PaleoTheme::bodyFont(t.labelPt));
    nameLbl->setMinimumWidth(56);
    row->addWidget(nameLbl);

    auto *bar = new QProgressBar(m_completionCard);
    bar->setObjectName(QStringLiteral("coverage_%1").arg(QLatin1String(kStageKeys[i])));
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
    PaleoTheme::styleDashboardProgressBar(bar);
    row->addWidget(bar, 1);

    auto *cnt = new QLabel(QStringLiteral("0 / 0"), m_completionCard);
    cnt->setObjectName(QStringLiteral("count_%1").arg(QLatin1String(kStageKeys[i])));
    cnt->setFont(PaleoTheme::monoFont(t.labelPt));
    cnt->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    cnt->setMinimumWidth(38);
    PaleoTheme::styleMutedCaption(cnt);
    row->addWidget(cnt);

    stageList->addLayout(row);
  }
  lay->addLayout(stageList);
}

void ProjectStatisticsPage::buildHorizonMatrixCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_horizonMatrixCard = makeBentoCard(parent, QStringLiteral("dashboardCoverageCard"));
  auto *lay = makeCardLayout(m_horizonMatrixCard);

  m_horizonCountBadge = PaleoTheme::capsuleLabel(tr("0 层位"), PaleoTheme::CapsuleKind::Neutral,
                                                 m_horizonMatrixCard);
  lay->addLayout(makeCardHeader(m_horizonMatrixCard, DashboardIconKind::Horizon,
                                PaleoTheme::dashboardSeriesColor(2),
                                tr("层位 × 解释环节矩阵"), m_horizonCountBadge));

  lay->addWidget(new DashboardMatrixLegendWidget(m_horizonMatrixCard));

  m_horizonsEmptyHint = plainLabel(
      tr("暂无层位进度记录。导入层位或运行单因素/编图后，各层位完成度点阵将自动呈现。"),
      m_horizonMatrixCard, true);
  m_horizonsEmptyHint->setObjectName(QStringLiteral("dashboardHorizonsEmptyHint"));
  lay->addWidget(m_horizonsEmptyHint);

  m_horizons = new QGridLayout;
  m_horizons->setHorizontalSpacing(t.spacingSm + 2);
  m_horizons->setVerticalSpacing(t.spacingSm);
  lay->addLayout(m_horizons);
  lay->addStretch();
}

void ProjectStatisticsPage::buildHealthCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_healthCard = makeBentoCard(parent, QStringLiteral("dashboardHealthCard"));
  auto *lay = makeCardLayout(m_healthCard);

  auto *header = new QHBoxLayout;
  header->setContentsMargins(0, 0, 0, 0);
  header->setSpacing(t.spacingSm);
  m_healthIconBadge = new DashboardIconBadge(DashboardIconKind::ShieldOk, t.success, 32, 17,
                                             m_healthCard);
  header->addWidget(m_healthIconBadge);
  auto *title = plainLabel(tr("数据健康与诊断"), m_healthCard);
  PaleoTheme::styleDashboardTitle(title, false);
  header->addWidget(title);
  header->addStretch();
  m_healthBadge = PaleoTheme::capsuleLabel(tr("状态良好"), PaleoTheme::CapsuleKind::Success,
                                           m_healthCard);
  m_healthBadge->setObjectName(QStringLiteral("dashboardHealthBadge"));
  header->addWidget(m_healthBadge);
  lay->addLayout(header);

  m_healthBody = new QVBoxLayout;
  m_healthBody->setContentsMargins(0, 0, 0, 0);
  m_healthBody->setSpacing(t.spacingXs);
  lay->addLayout(m_healthBody);

  auto *actions = new QHBoxLayout;
  actions->setContentsMargins(0, t.spacingXs, 0, 0);
  actions->setSpacing(t.spacingSm);
  auto *healthBtn = new QPushButton(tr("数据体检"), m_healthCard);
  healthBtn->setObjectName(QStringLiteral("dashboardHealthCheckBtn"));
  PaleoTheme::styleCompactBorderedButton(healthBtn, false, false);
  connect(healthBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onOpenHealthCheck) m_host.onOpenHealthCheck();
  });
  actions->addWidget(healthBtn, 1);

  auto *errBtn = new QPushButton(tr("错误历史"), m_healthCard);
  errBtn->setObjectName(QStringLiteral("dashboardErrorHistoryBtn"));
  PaleoTheme::styleCompactBorderedButton(errBtn, false, false);
  connect(errBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onOpenErrorHistory) m_host.onOpenErrorHistory();
  });
  actions->addWidget(errBtn, 1);
  lay->addLayout(actions);
}

void ProjectStatisticsPage::buildWorkspaceCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_workspaceCard = makeBentoCard(parent, QStringLiteral("dashboardWorkspaceCard"));
  auto *lay = makeCardLayout(m_workspaceCard);

  auto *resetBtn = new QPushButton(tr("重置默认"), m_workspaceCard);
  resetBtn->setObjectName(QStringLiteral("dashboardResetLayoutBtn"));
  PaleoTheme::styleCompactBorderedButton(resetBtn, false, true);
  connect(resetBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onResetLayout) m_host.onResetLayout();
  });
  lay->addLayout(makeCardHeader(m_workspaceCard, DashboardIconKind::Layout, t.primary,
                                tr("工作区布局预设"), resetBtn));

  m_workspaceBody = new QVBoxLayout;
  m_workspaceBody->setContentsMargins(0, 0, 0, 0);
  m_workspaceBody->setSpacing(t.spacingSm);
  lay->addLayout(m_workspaceBody);
}

void ProjectStatisticsPage::buildAssetsCard(QWidget *parent) {
  m_assetsCard = makeBentoCard(parent, QStringLiteral("dashboardAssetsCard"));
  auto *lay = makeCardLayout(m_assetsCard);

  m_assetsCountBadge = PaleoTheme::capsuleLabel(tr("0 项资产"), PaleoTheme::CapsuleKind::Neutral,
                                                m_assetsCard);
  lay->addLayout(makeCardHeader(m_assetsCard, DashboardIconKind::Assets,
                                PaleoTheme::dashboardSeriesColor(2),
                                tr("工区资产构成"), m_assetsCountBadge));

  m_assetChart = new DashboardAssetChartWidget(m_assetsCard);
  lay->addWidget(m_assetChart);
  lay->addStretch();
}

void ProjectStatisticsPage::buildRecentAssetsCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_recentAssetsCard = makeBentoCard(parent, QStringLiteral("dashboardRecentAssetsCard"));
  auto *lay = makeCardLayout(m_recentAssetsCard);
  lay->addLayout(makeCardHeader(m_recentAssetsCard, DashboardIconKind::Document,
                                PaleoTheme::dashboardSeriesColor(1),
                                tr("最近登记资料")));

  m_recentAssetsBody = new QVBoxLayout;
  m_recentAssetsBody->setContentsMargins(0, 0, 0, 0);
  m_recentAssetsBody->setSpacing(t.spacingXs);
  lay->addLayout(m_recentAssetsBody);
}

void ProjectStatisticsPage::buildQuickActionsCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_quickActionsCard = makeBentoCard(parent, QStringLiteral("dashboardQuickActionsCard"));
  auto *lay = makeCardLayout(m_quickActionsCard);
  lay->addLayout(makeCardHeader(m_quickActionsCard, DashboardIconKind::Workspace,
                                PaleoTheme::dashboardSeriesColor(4),
                                tr("快捷工作流")));

  auto *grid = new QGridLayout;
  grid->setHorizontalSpacing(t.spacingSm);
  grid->setVerticalSpacing(t.spacingSm);

  struct TileSpec {
    const char *objName;
    const char *label;
    std::function<void()> fn;
  };
  const TileSpec specs[] = {
      {"dashboardQuickImport", "导入数据",
       [this] { if (m_host.onImportData) m_host.onImportData(); }},
      {"dashboardQuickMainMap", "主地图画布",
       [this] { if (m_host.onOpenMainMap) m_host.onOpenMainMap(); }},
      {"dashboardQuickSurveyMap", "工区全景",
       [this] { emit surveyMapRequested(); }},
      {"dashboardQuickDataGraph", "资料图谱",
       [this] { if (m_host.onOpenDataGraph) m_host.onOpenDataGraph(); }},
      {"dashboardQuickOpenProject", "打开工区",
       [this] { if (m_host.onOpenProject) m_host.onOpenProject(); }},
      {"dashboardQuickNewProject", "新建工区",
       [this] { if (m_host.onNewProject) m_host.onNewProject(); }},
  };

  for (int i = 0; i < 6; ++i) {
    auto *btn = new QPushButton(QString::fromUtf8(specs[i].label), m_quickActionsCard);
    btn->setObjectName(QLatin1String(specs[i].objName));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    btn->setMinimumHeight(34);
    PaleoTheme::styleDashboardActionTile(btn);
    connect(btn, &QPushButton::clicked, this, specs[i].fn);
    grid->addWidget(btn, i / 3, i % 3);
  }
  lay->addLayout(grid);
}

void ProjectStatisticsPage::rebuildMetricCards() {
  for (auto *card : m_metricCards) {
    card->hide();
    card->setParent(nullptr);
    card->deleteLater();
  }
  m_metricCards.clear();

  const auto &s = m_snapshot;
  const QLocale locale;
  const bool ready = s.catalogReady;

  const QString wellsVal = ready ? tr("%1 口").arg(s.wellCount) : tr("—");
  const double wellRatio = (ready && s.wellCount > 0)
      ? static_cast<double>(s.positionedWellCount) / s.wellCount : 0.0;
  const QString wellsSub = ready
      ? tr("%1 口含坐标 · 定位率 %2%").arg(s.positionedWellCount).arg(qRound(wellRatio * 100.0))
      : tr("尚未就绪");

  const QString surveyVal = ready && s.surveyAreaKm2 >= 0
      ? tr("%1 km²").arg(locale.toString(s.surveyAreaKm2, 'f', 1))
      : (ready ? tr("%1 个").arg(s.seismicSurveyCount) : tr("—"));
  const QString surveySub = ready
      ? (s.seismicSurveyCount > 0 ? tr("%1 个地震测区覆盖").arg(s.seismicSurveyCount)
                                  : tr("尚未登记三维测区"))
      : tr("尚未就绪");
  const double surveyRatio = ready && s.seismicSurveyCount > 0 ? 1.0 : 0.0;

  const QString assetsVal = ready ? tr("%1 项").arg(s.assetCount) : tr("—");
  const QString assetsSub = ready
      ? tr("%1 个版本 · %2 个类别").arg(s.versionCount).arg(s.assetBreakdown.size())
      : tr("尚未就绪");
  const double assetRatio = ready && s.assetCount > 0
      ? qMin(1.0, static_cast<double>(s.assetBreakdown.size()) / 8.0) : 0.0;

  const QString mapsVal = ready ? tr("%1 张").arg(s.paleomapCount) : tr("—");
  const QString mapsSub = ready
      ? tr("%1 项成果输出 · %2 个层位").arg(s.outputCount).arg(s.horizons.size())
      : tr("尚未就绪");
  const double mapsRatio = ready && s.paleomapCount > 0
      ? qMin(1.0, static_cast<double>(s.outputCount) / qMax(1, s.paleomapCount)) : 0.0;

  m_metricCards = {
      makeKpiCard(tr("井位总数"), wellsVal, wellsSub, QStringLiteral("dashboardWells"),
                  DashboardIconKind::Well, PaleoTheme::dashboardSeriesColor(0), wellRatio,
                  [this] { emit surveyMapRequested(); }, m_dashboardContentHost),
      makeKpiCard(tr("测区与面积"), surveyVal, surveySub, QStringLiteral("dashboardSurveys"),
                  DashboardIconKind::Survey, PaleoTheme::dashboardSeriesColor(1), surveyRatio,
                  [this] { emit surveyMapRequested(); }, m_dashboardContentHost),
      makeKpiCard(tr("资料资产"), assetsVal, assetsSub, QStringLiteral("dashboardAssets"),
                  DashboardIconKind::Assets, PaleoTheme::dashboardSeriesColor(2), assetRatio,
                  [this] { if (m_host.onOpenDataGraph) m_host.onOpenDataGraph(); },
                  m_dashboardContentHost),
      makeKpiCard(tr("古地理成果"), mapsVal, mapsSub, QStringLiteral("dashboardPaleomaps"),
                  DashboardIconKind::PaleoMap, PaleoTheme::dashboardSeriesColor(3), mapsRatio,
                  [this] { if (m_host.onOpenMainMap) m_host.onOpenMainMap(); },
                  m_dashboardContentHost),
  };
}

void ProjectStatisticsPage::updateCompletionAndHorizons() {
  const auto &s = m_snapshot;
  const int horizonCount = s.horizons.size();

  int totalCompleted = 0;
  for (int i = 0; i < kStageCount; ++i) {
    const QString key = QLatin1String(kStageKeys[i]);
    const int done = s.stageCounts.value(key, 0);
    totalCompleted += done;
    if (auto *cnt = findChild<QLabel *>(QStringLiteral("count_%1").arg(key))) {
      cnt->setText(QStringLiteral("%1 / %2").arg(done).arg(horizonCount));
    }
    if (auto *bar = findChild<QProgressBar *>(QStringLiteral("coverage_%1").arg(key))) {
      bar->setRange(0, qMax(1, horizonCount));
      bar->setValue(qMin(done, qMax(1, horizonCount)));
    }
  }

  const int totalSlots = horizonCount * kStageCount;
  if (m_completionRing) {
    m_completionRing->setProgress(totalCompleted, totalSlots, horizonCount);
  }
  if (m_completionBadge) {
    const int pct = totalSlots > 0 ? qRound(100.0 * totalCompleted / totalSlots) : 0;
    m_completionBadge->setText(tr("%1% 完备").arg(pct));
    const auto kind = totalSlots == 0 ? PaleoTheme::CapsuleKind::Neutral
        : (pct >= 80 ? PaleoTheme::CapsuleKind::Success
                     : (pct >= 40 ? PaleoTheme::CapsuleKind::Neutral
                                  : PaleoTheme::CapsuleKind::Warning));
    PaleoTheme::setCapsuleKind(m_completionBadge, kind);
  }

  if (m_horizonCountBadge) {
    m_horizonCountBadge->setText(tr("%1 层位").arg(horizonCount));
  }

  // 重建紧凑层位热力矩阵行卡（保留 dashboardHorizonCard 供测试断言与响应式 2/1 列重排）
  for (auto *card : m_horizonCards) {
    card->hide();
    card->setParent(nullptr);
    card->deleteLater();
  }
  m_horizonCards.clear();

  if (m_horizonsEmptyHint) m_horizonsEmptyHint->setVisible(s.horizons.isEmpty());
  const auto &t = PaleoTheme::tokens();
  for (const auto &h : s.horizons) {
    auto *card = makeBentoCard(m_horizonMatrixCard, QStringLiteral("dashboardHorizonCard"));
    auto *cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(t.spacingSm + 4, t.spacingSm + 2, t.spacingSm + 4, t.spacingSm + 2);
    cardLay->setSpacing(t.spacingSm);

    int doneStages = 0;
    for (bool ok : h.stagePresent) {
      if (ok) ++doneStages;
    }

    auto *topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(t.spacingSm);
    topRow->addWidget(new ColorAccentBar(PaleoTheme::sectionHorizonColor(h.horizon), 4, 18, card));

    auto *nameLbl = new QLabel(h.displayName, card);
    QFont nf = PaleoTheme::bodyFont(t.bodyPt + 1);
    nf.setWeight(QFont::DemiBold);
    nameLbl->setFont(nf);
    topRow->addWidget(nameLbl);

    auto *mapChip = PaleoTheme::capsuleLabel(tr("%1 张古地理图").arg(h.existingMaps),
                                             h.existingMaps > 0 ? PaleoTheme::CapsuleKind::Success
                                                                : PaleoTheme::CapsuleKind::Neutral,
                                             card, true);
    topRow->addWidget(mapChip);
    topRow->addStretch();

    auto *pctLbl = new QLabel(tr("%1/5 环节").arg(doneStages), card);
    pctLbl->setFont(PaleoTheme::monoFont(t.labelPt));
    PaleoTheme::styleMutedCaption(pctLbl);
    topRow->addWidget(pctLbl);
    cardLay->addLayout(topRow);

    cardLay->addWidget(new DashboardStageDotsWidget(h.stagePresent, h.displayName, card));
    m_horizonCards.append(card);
  }
}

void ProjectStatisticsPage::rebuildAssetsSection() {
  const auto &s = m_snapshot;
  if (m_assetsCountBadge) {
    m_assetsCountBadge->setText(tr("%1 项 · %2 版").arg(s.assetCount).arg(s.versionCount));
  }
  if (m_assetChart) {
    m_assetChart->setBreakdown(s.assetBreakdown, s.assetCount);
  }

  clearLayout(m_recentAssetsBody);
  const auto &t = PaleoTheme::tokens();
  if (s.recentAssets.isEmpty()) {
    m_recentAssetsBody->addWidget(
        plainLabel(tr("暂无近期登记资料。"), m_recentAssetsCard, true));
    return;
  }

  const int showCount = qMin(s.recentAssets.size(), 5);
  for (int i = 0; i < showCount; ++i) {
    const auto &ra = s.recentAssets[i];
    const QString text = tr("%1  ·  %2（v%3%4）")
                             .arg(ra.displayName, ra.typeLabel)
                             .arg(qMax(1, ra.versionCount))
                             .arg(ra.latestStage.isEmpty()
                                      ? QString()
                                      : QStringLiteral(" · ") + ra.latestStage);
    auto *btn = new QPushButton(text, m_recentAssetsCard);
    btn->setObjectName(QStringLiteral("dashboardRecentAsset_%1").arg(ra.assetId));
    btn->setIcon(dashboardIcon(DashboardIconKind::Document, 14, t.primary));
    btn->setIconSize(QSize(14, 14));
    btn->setEnabled(bool(m_host.onOpenAsset));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(tr("点击打开该资料预览"));
    PaleoTheme::styleDashboardActionTile(btn);
    const QString id = ra.assetId;
    connect(btn, &QPushButton::clicked, this, [this, id] {
      if (m_host.onOpenAsset) m_host.onOpenAsset(id);
    });
    m_recentAssetsBody->addWidget(btn);
  }
}

void ProjectStatisticsPage::rebuildHealthSection() {
  clearLayout(m_healthBody);
  const auto &s = m_snapshot;
  const auto &t = PaleoTheme::tokens();

  if (s.errorCount > 0) {
    m_healthBadge->setText(tr("存在错误 %1").arg(s.errorCount));
    PaleoTheme::setCapsuleKind(m_healthBadge, PaleoTheme::CapsuleKind::Error);
    if (m_healthIconBadge) m_healthIconBadge->setKindAndAccent(DashboardIconKind::ShieldError, t.error);
  } else if (!s.healthAlerts.isEmpty()) {
    m_healthBadge->setText(tr("待关注 %1").arg(s.healthAlerts.size()));
    PaleoTheme::setCapsuleKind(m_healthBadge, PaleoTheme::CapsuleKind::Warning);
    if (m_healthIconBadge) m_healthIconBadge->setKindAndAccent(DashboardIconKind::ShieldWarn, t.warning);
  } else {
    m_healthBadge->setText(tr("状态正常"));
    PaleoTheme::setCapsuleKind(m_healthBadge, PaleoTheme::CapsuleKind::Success);
    if (m_healthIconBadge) m_healthIconBadge->setKindAndAccent(DashboardIconKind::ShieldOk, t.success);
  }

  if (s.healthAlerts.isEmpty()) {
    m_healthBody->addWidget(
        plainLabel(tr("全部资产血缘与系统运行正常，无未解析引用或告警。"), m_healthCard, true));
  } else {
    for (const auto &alert : s.healthAlerts) {
      auto *row = new QHBoxLayout;
      row->setContentsMargins(0, 0, 0, 0);
      row->setSpacing(t.spacingXs + 2);
      const QColor dotColor =
          alert.severity == WorkspaceDashboardHealthAlert::Severity::Error
              ? t.error
              : (alert.severity == WorkspaceDashboardHealthAlert::Severity::Warning ? t.warning
                                                                                    : t.primary);
      row->addWidget(new ColorAccentBar(dotColor, 7, 7, m_healthCard), 0, Qt::AlignVCenter);
      auto *line = plainLabel(
          alert.detail.isEmpty() ? alert.title : QStringLiteral("%1 · %2").arg(alert.title, alert.detail),
          m_healthCard, false);
      line->setFont(PaleoTheme::bodyFont(t.labelPt));
      row->addWidget(line, 1);
      m_healthBody->addLayout(row);
    }
  }

  if (auto *btn = findChild<QPushButton *>(QStringLiteral("dashboardHealthCheckBtn"))) {
    btn->setEnabled(bool(m_host.onOpenHealthCheck));
  }
  if (auto *btn = findChild<QPushButton *>(QStringLiteral("dashboardErrorHistoryBtn"))) {
    btn->setEnabled(bool(m_host.onOpenErrorHistory));
  }
}

void ProjectStatisticsPage::rebuildWorkspaceSection() {
  clearLayout(m_workspaceBody);
  const auto &s = m_snapshot;
  const auto &t = PaleoTheme::tokens();

  const QString viewSummary = s.views.openViewCount > 0
      ? tr("已打开 %1 个视图 · 当前焦点：%2")
            .arg(s.views.openViewCount)
            .arg(s.views.activeViewTitle.isEmpty() ? tr("工区看板") : s.views.activeViewTitle)
      : tr("支持自由分屏、停靠与悬浮窗口，点击下方图示一键切换布局：");
  auto *summaryLbl = plainLabel(viewSummary, m_workspaceCard, true);
  summaryLbl->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_workspaceBody->addWidget(summaryLbl);

  using namespace paleo::workspace;
  const QList<QPair<QString, QString>> presets = m_host.layoutPresets.isEmpty()
      ? QList<QPair<QString, QString>>{
            {QString::fromLatin1(WorkspaceLayoutPresetIds::kSingleMap), tr("单图专注")},
            {QString::fromLatin1(WorkspaceLayoutPresetIds::kMapDataSplit), tr("地图 + 数据")},
            {QString::fromLatin1(WorkspaceLayoutPresetIds::kGeologyInterpret), tr("三窗综合解释")},
            {QString::fromLatin1(WorkspaceLayoutPresetIds::kDataAnalysis), tr("数据工作台")},
        }
      : m_host.layoutPresets;

  auto *grid = new QGridLayout;
  grid->setHorizontalSpacing(t.spacingSm);
  grid->setVerticalSpacing(t.spacingSm);
  for (int i = 0; i < presets.size(); ++i) {
    const QString id = presets[i].first;
    auto *btn = new DashboardLayoutPresetButton(id, presets[i].second, m_workspaceCard);
    btn->setObjectName(QStringLiteral("dashboardPreset_%1").arg(id));
    btn->setEnabled(bool(m_host.onApplyLayoutPreset));
    connect(btn, &QPushButton::clicked, this, [this, id] {
      if (m_host.onApplyLayoutPreset) m_host.onApplyLayoutPreset(id);
    });
    grid->addWidget(btn, i / 2, i % 2);
  }
  m_workspaceBody->addLayout(grid);

  if (auto *resetBtn = findChild<QPushButton *>(QStringLiteral("dashboardResetLayoutBtn"))) {
    resetBtn->setEnabled(bool(m_host.onResetLayout));
  }

  // 同步快捷工作流按钮可用状态
  const auto setEnabledIf = [&](const char *name, bool enabled) {
    if (auto *btn = findChild<QPushButton *>(QString::fromLatin1(name))) btn->setEnabled(enabled);
  };
  setEnabledIf("dashboardQuickImport",
               bool(m_host.onImportData) && s.project.projectOpen && !s.project.readOnly);
  setEnabledIf("dashboardQuickMainMap",
               bool(m_host.onOpenMainMap) && s.project.projectOpen);
  setEnabledIf("dashboardQuickSurveyMap", s.catalogReady);
  setEnabledIf("dashboardQuickDataGraph",
               bool(m_host.onOpenDataGraph) && s.project.projectOpen);
  setEnabledIf("dashboardQuickOpenProject", bool(m_host.onOpenProject));
  setEnabledIf("dashboardQuickNewProject", bool(m_host.onNewProject));
}
