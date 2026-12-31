// 层：视图
#include "projectstatisticspage.h"
#include "../paleotheme.h"
#include "ui/workspace/workspacelayoutpresets.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

using namespace paleo::dashboard;

namespace {

const QStringList kStageKeys = {
    QStringLiteral("well"),   QStringLiteral("seismic"), QStringLiteral("factor"),
    QStringLiteral("map"),    QStringLiteral("output"),
};

QStringList stageDisplayNames() {
  return {
      ProjectStatisticsPage::tr("测井预测"), ProjectStatisticsPage::tr("地震预测"),
      ProjectStatisticsPage::tr("单因素图"), ProjectStatisticsPage::tr("编图成果"),
      ProjectStatisticsPage::tr("图件输出"),
  };
}

QLabel *sectionLabel(const QString &text, QWidget *parent, bool muted = false) {
  auto *label = new QLabel(text, parent);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  label->setMinimumWidth(0);
  if (muted) PaleoTheme::styleMutedCaption(label);
  return label;
}

QFrame *sectionCard(QWidget *parent, const QString &objectName = {}, bool clickable = false) {
  auto *frame = new QFrame(parent);
  if (!objectName.isEmpty()) frame->setObjectName(objectName);
  frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  PaleoTheme::styleDashboardCard(frame, clickable);
  return frame;
}

QVBoxLayout *sectionCardLayout(QWidget *frame) {
  const auto &t = PaleoTheme::tokens();
  auto *layout = new QVBoxLayout(frame);
  layout->setContentsMargins(t.spacingMd, t.spacingMd, t.spacingMd, t.spacingMd);
  layout->setSpacing(t.spacingSm);
  return layout;
}

class ClickableKpiCard final : public QFrame {
public:
  ClickableKpiCard(std::function<void()> onClick, QWidget *parent)
      : QFrame(parent), m_onClick(std::move(onClick)) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    PaleoTheme::styleDashboardCard(this, bool(m_onClick));
    if (m_onClick) setCursor(Qt::PointingHandCursor);
  }

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    if (m_onClick && event->button() == Qt::LeftButton && rect().contains(event->pos())) {
      m_onClick();
      event->accept();
      return;
    }
    QFrame::mouseReleaseEvent(event);
  }

private:
  std::function<void()> m_onClick;
};

QWidget *makeKpiCard(const QString &title, const QString &value, const QString &detail,
                     const QString &valueObjectName, std::function<void()> onClick,
                     QWidget *parent) {
  auto *frame = new ClickableKpiCard(std::move(onClick), parent);
  frame->setObjectName(QStringLiteral("dashboardCard"));
  auto *layout = sectionCardLayout(frame);
  layout->addWidget(sectionLabel(title, frame, true));
  auto *num = sectionLabel(value, frame);
  num->setObjectName(valueObjectName);
  num->setFont(PaleoTheme::monoFont(PaleoTheme::tokens().displayPt));
  layout->addWidget(num);
  layout->addWidget(sectionLabel(detail, frame, true));
  return frame;
}

QWidget *makeHorizonCard(const WorkspaceDashboardHorizonProgress &row, QWidget *parent) {
  auto *frame = sectionCard(parent, QStringLiteral("dashboardHorizonCard"), false);
  frame->setProperty("dashboardHorizon", row.horizon);
  auto *layout = sectionCardLayout(frame);

  auto *header = new QHBoxLayout;
  auto *name = sectionLabel(row.displayName, frame);
  name->setFont(PaleoTheme::monoFont(PaleoTheme::tokens().titlePt));
  header->addWidget(name);
  header->addStretch();
  header->addWidget(
      sectionLabel(ProjectStatisticsPage::tr("古地理图 %1 项").arg(row.existingMaps), frame, true));
  layout->addLayout(header);

  const QStringList names = stageDisplayNames();
  auto *stages = new QGridLayout;
  stages->setSpacing(PaleoTheme::tokens().spacingXs);
  for (int i = 0; i < kStageKeys.size(); ++i) {
    const bool present = row.stagePresent[i];
    auto *pill = PaleoTheme::capsuleLabel(
        names[i] +
            (present ? ProjectStatisticsPage::tr(" · 已有") : ProjectStatisticsPage::tr(" · 未登记")),
        present ? PaleoTheme::CapsuleKind::Success : PaleoTheme::CapsuleKind::Neutral, frame);
    pill->setWordWrap(true);
    pill->setMinimumWidth(0);
    stages->addWidget(pill, i / 2, i % 2);
  }
  layout->addLayout(stages);
  return frame;
}

void clearLayout(QLayout *layout) {
  if (!layout) return;
  while (auto *item = layout->takeAt(0)) {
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

} // namespace

void ProjectStatisticsPage::rebuildMetricCards() {
  while (auto *item = m_metrics->takeAt(0)) delete item;
  for (QWidget *card : m_metricCards) {
    card->hide();
    card->setParent(nullptr);
    card->deleteLater();
  }
  m_metricCards.clear();

  const QLocale locale;
  const bool ready = m_snapshot.catalogReady;
  const auto fmtInt = [&](int v) { return ready ? locale.toString(v) : tr("—"); };

  const QString wellDetail =
      ready ? tr("有坐标 %1 口 · 包络 %2")
                  .arg(locale.toString(m_snapshot.positionedWellCount),
                       m_snapshot.wellEnvelopeKm2 >= 0
                           ? tr("%1 km²").arg(locale.toString(m_snapshot.wellEnvelopeKm2, 'f', 2))
                           : tr("—"))
            : tr("打开工区后显示");
  m_metricCards << makeKpiCard(
      tr("井资料"), tr("%1 口").arg(fmtInt(m_snapshot.wellCount)), wellDetail,
      QStringLiteral("dashboardWells"),
      ready ? std::function<void()>([this] { emit surveyMapRequested(); }) : nullptr,
      m_dashboardContentHost);

  const QString areaValue =
      ready && m_snapshot.surveyAreaKm2 >= 0
          ? tr("%1 km²").arg(locale.toString(m_snapshot.surveyAreaKm2, 'f', 3))
          : tr("未登记边界");
  QString areaDetail = tr("地震测区 %1 个").arg(fmtInt(m_snapshot.seismicSurveyCount));
  if (m_snapshot.project.declaredLayerCount > 0) {
    areaDetail += tr(" · 图层 %1/%2")
                      .arg(m_snapshot.project.instantiatedLayerCount)
                      .arg(m_snapshot.project.declaredLayerCount);
  }
  m_metricCards << makeKpiCard(tr("测区与图层"), areaValue, areaDetail,
                               QStringLiteral("dashboardArea"), m_host.onOpenMainMap,
                               m_dashboardContentHost);

  const QString assetDetail =
      tr("累计版本 %1 个 · %2 类资料")
          .arg(fmtInt(m_snapshot.versionCount), fmtInt(m_snapshot.assetBreakdown.size()));
  m_metricCards << makeKpiCard(tr("资料资产"), tr("%1 项").arg(fmtInt(m_snapshot.assetCount)),
                               assetDetail, QStringLiteral("dashboardAssets"), m_host.onOpenDataGraph,
                               m_dashboardContentHost);

  const int totalAlerts = m_snapshot.healthAlerts.size();
  const QString mapDetail =
      tr("输出 %1 个 · %2")
          .arg(fmtInt(m_snapshot.outputCount),
               totalAlerts > 0 ? tr("待关注 %1 项").arg(totalAlerts) : tr("数据健康"));
  auto healthClick =
      (m_snapshot.errorCount > 0 || m_snapshot.warningCount > 0) && m_host.onOpenErrorHistory
          ? m_host.onOpenErrorHistory
          : m_host.onOpenHealthCheck;
  m_metricCards << makeKpiCard(tr("古地理图与健康"), tr("%1 项").arg(fmtInt(m_snapshot.paleomapCount)),
                               mapDetail, QStringLiteral("dashboardMaps"), healthClick,
                               m_dashboardContentHost);
}

void ProjectStatisticsPage::buildCoverageCard(QWidget *parent) {
  const auto &t = PaleoTheme::tokens();
  m_coverageCard = sectionCard(parent, QStringLiteral("dashboardCoverage"));
  auto *lay = sectionCardLayout(m_coverageCard);

  auto *heading = sectionLabel(tr("成果覆盖与分层位进度"), m_coverageCard);
  PaleoTheme::styleDashboardTitle(heading, false);
  lay->addWidget(heading);
  lay->addWidget(sectionLabel(tr("各环节已登记成果的层位数 / 全部层位数"), m_coverageCard, true));

  auto *rows = new QGridLayout;
  rows->setSpacing(t.spacingSm);
  const QStringList names = stageDisplayNames();
  for (int i = 0; i < kStageKeys.size(); ++i) {
    rows->addWidget(sectionLabel(names[i], m_coverageCard), i, 0);
    auto *bar = new QProgressBar(m_coverageCard);
    bar->setObjectName(QStringLiteral("coverage_") + kStageKeys[i]);
    bar->setAccessibleName(names[i]);
    bar->setRange(0, 1);
    bar->setValue(0);
    bar->setTextVisible(false);
    bar->setFixedHeight(t.spacingSm);
    PaleoTheme::styleDashboardProgressBar(bar);
    rows->addWidget(bar, i, 1);

    auto *count = sectionLabel(QString(), m_coverageCard);
    count->setObjectName(QStringLiteral("count_") + kStageKeys[i]);
    count->setFont(PaleoTheme::monoFont());
    rows->addWidget(count, i, 2);
  }
  rows->setColumnStretch(1, 1);
  lay->addLayout(rows);

  m_horizonsEmptyHint = sectionLabel(
      tr("当前工程尚未登记层序界面或分层位成果，导入层位或井分层后将自动按层位汇总进度。"),
      m_coverageCard, true);
  m_horizonsEmptyHint->setObjectName(QStringLiteral("dashboardHorizonsEmptyHint"));
  lay->addWidget(m_horizonsEmptyHint);

  m_horizons = new QGridLayout;
  m_horizons->setSpacing(t.spacingSm);
  lay->addLayout(m_horizons);

  m_leftLayout->addWidget(m_coverageCard);
}

void ProjectStatisticsPage::updateCoverageAndHorizons() {
  while (auto *item = m_horizons->takeAt(0)) delete item;
  for (QWidget *card : m_horizonCards) {
    card->hide();
    card->setParent(nullptr);
    card->deleteLater();
  }
  m_horizonCards.clear();

  const int totalHorizons = m_snapshot.horizons.size();
  for (const QString &key : kStageKeys) {
    const int count = m_snapshot.stageCounts.value(key, 0);
    if (auto *bar = findChild<QProgressBar *>(QStringLiteral("coverage_") + key)) {
      bar->setMaximum(qMax(1, totalHorizons));
      bar->setValue(count);
      bar->setAccessibleDescription(tr("%1 / %2 个层位已有成果").arg(count).arg(totalHorizons));
    }
    if (auto *lbl = findChild<QLabel *>(QStringLiteral("count_") + key)) {
      lbl->setText(tr("%1 / %2").arg(count).arg(totalHorizons));
    }
  }

  for (const auto &row : m_snapshot.horizons) {
    m_horizonCards << makeHorizonCard(row, m_coverageCard);
  }
  if (m_horizonsEmptyHint) m_horizonsEmptyHint->setVisible(m_horizonCards.isEmpty());
}

void ProjectStatisticsPage::buildAssetsCard(QWidget *parent) {
  m_assetsCard = sectionCard(parent, QStringLiteral("dashboardAssetsCard"));
  auto *lay = sectionCardLayout(m_assetsCard);

  auto *header = new QHBoxLayout;
  auto *title = sectionLabel(tr("工区资产分布与近期资料"), m_assetsCard);
  PaleoTheme::styleDashboardTitle(title, false);
  header->addWidget(title);
  header->addStretch();
  auto *graphBtn = new QPushButton(tr("资料图谱"), m_assetsCard);
  graphBtn->setObjectName(QStringLiteral("dashboardOpenGraphBtn"));
  PaleoTheme::styleCompactBorderedButton(graphBtn);
  connect(graphBtn, &QPushButton::clicked, this, [this] {
    if (m_host.onOpenDataGraph) m_host.onOpenDataGraph();
  });
  header->addWidget(graphBtn);
  lay->addLayout(header);

  m_assetsBody = new QVBoxLayout;
  m_assetsBody->setSpacing(PaleoTheme::tokens().spacingSm);
  lay->addLayout(m_assetsBody);

  m_leftLayout->addWidget(m_assetsCard);
}

void ProjectStatisticsPage::rebuildAssetsSection() {
  clearLayout(m_assetsBody);
  if (auto *graphBtn = findChild<QPushButton *>(QStringLiteral("dashboardOpenGraphBtn"))) {
    graphBtn->setVisible(bool(m_host.onOpenDataGraph));
  }

  if (m_snapshot.assetBreakdown.isEmpty() && m_snapshot.recentAssets.isEmpty()) {
    m_assetsBody->addWidget(
        sectionLabel(tr("暂无已登记资料资产。导入后将自动按类别与最近入库展示。"), m_assetsCard, true));
    return;
  }

  if (!m_snapshot.assetBreakdown.isEmpty()) {
    auto *grid = new QGridLayout;
    grid->setSpacing(PaleoTheme::tokens().spacingXs);
    const int cols = 2;
    for (int i = 0; i < m_snapshot.assetBreakdown.size(); ++i) {
      const auto &st = m_snapshot.assetBreakdown[i];
      auto *pill = PaleoTheme::capsuleLabel(
          tr("%1 · %2").arg(st.label).arg(st.count), PaleoTheme::CapsuleKind::Neutral, m_assetsCard);
      pill->setWordWrap(true);
      pill->setMinimumWidth(0);
      grid->addWidget(pill, i / cols, i % cols);
    }
    m_assetsBody->addLayout(grid);
  }

  if (!m_snapshot.recentAssets.isEmpty()) {
    m_assetsBody->addWidget(sectionLabel(tr("最近登记资料（点击打开预览）"), m_assetsCard, true));
    for (const auto &asset : m_snapshot.recentAssets) {
      const QString caption =
          tr("%1  ·  %2（%3 版%4）")
              .arg(asset.displayName, asset.typeLabel)
              .arg(asset.versionCount)
              .arg(asset.latestStage.isEmpty() ? QString() : tr(" / %1").arg(asset.latestStage));
      auto *btn = new QPushButton(caption, m_assetsCard);
      btn->setObjectName(QStringLiteral("dashboardRecentAsset_") + asset.assetId);
      btn->setEnabled(bool(m_host.onOpenAsset));
      PaleoTheme::styleDashboardActionTile(btn);
      const QString assetId = asset.assetId;
      connect(btn, &QPushButton::clicked, this, [this, assetId] {
        if (m_host.onOpenAsset) m_host.onOpenAsset(assetId);
      });
      m_assetsBody->addWidget(btn);
    }
  }
}

void ProjectStatisticsPage::buildHealthCard(QWidget *parent) {
  m_healthCard = sectionCard(parent, QStringLiteral("dashboardHealthCard"));
  auto *lay = sectionCardLayout(m_healthCard);

  auto *header = new QHBoxLayout;
  auto *title = sectionLabel(tr("数据健康与诊断"), m_healthCard);
  PaleoTheme::styleDashboardTitle(title, false);
  header->addWidget(title);
  header->addStretch();
  m_healthBadge =
      PaleoTheme::capsuleLabel(tr("状态正常"), PaleoTheme::CapsuleKind::Success, m_healthCard);
  m_healthBadge->setObjectName(QStringLiteral("dashboardHealthBadge"));
  header->addWidget(m_healthBadge);
  lay->addLayout(header);

  m_healthBody = new QVBoxLayout;
  m_healthBody->setSpacing(PaleoTheme::tokens().spacingXs);
  lay->addLayout(m_healthBody);

  m_rightLayout->addWidget(m_healthCard);
}

void ProjectStatisticsPage::rebuildHealthSection() {
  clearLayout(m_healthBody);

  const bool hasError = m_snapshot.errorCount > 0;
  const bool hasAlert = !m_snapshot.healthAlerts.isEmpty();
  if (m_healthBadge) {
    if (hasError) {
      m_healthBadge->setText(tr("存在错误 %1").arg(m_snapshot.errorCount));
      PaleoTheme::setCapsuleKind(m_healthBadge, PaleoTheme::CapsuleKind::Error);
    } else if (hasAlert) {
      m_healthBadge->setText(tr("待关注 %1").arg(m_snapshot.healthAlerts.size()));
      PaleoTheme::setCapsuleKind(m_healthBadge, PaleoTheme::CapsuleKind::Warning);
    } else {
      m_healthBadge->setText(tr("状态正常"));
      PaleoTheme::setCapsuleKind(m_healthBadge, PaleoTheme::CapsuleKind::Success);
    }
  }

  if (!hasAlert) {
    m_healthBody->addWidget(sectionLabel(
        tr("目录关联完整，运行期间无错误或告警记录。"), m_healthCard, true));
  } else {
    for (const auto &alert : m_snapshot.healthAlerts) {
      const auto kind = alert.severity == WorkspaceDashboardHealthAlert::Severity::Error
                            ? PaleoTheme::CapsuleKind::Error
                            : PaleoTheme::CapsuleKind::Warning;
      auto *pill = PaleoTheme::capsuleLabel(alert.title, kind, m_healthCard);
      pill->setWordWrap(true);
      pill->setMinimumWidth(0);
      m_healthBody->addWidget(pill);
      if (!alert.detail.isEmpty()) {
        m_healthBody->addWidget(sectionLabel(alert.detail, m_healthCard, true));
      }
    }
  }

  auto *btnRow = new QHBoxLayout;
  btnRow->setSpacing(PaleoTheme::tokens().spacingXs);
  if (m_host.onOpenHealthCheck) {
    auto *healthBtn = new QPushButton(tr("数据体检"), m_healthCard);
    healthBtn->setObjectName(QStringLiteral("dashboardHealthCheckBtn"));
    PaleoTheme::styleCompactBorderedButton(healthBtn);
    connect(healthBtn, &QPushButton::clicked, this, [this] {
      if (m_host.onOpenHealthCheck) m_host.onOpenHealthCheck();
    });
    btnRow->addWidget(healthBtn);
  }
  if (m_host.onOpenErrorHistory) {
    auto *errBtn = new QPushButton(tr("错误历史"), m_healthCard);
    errBtn->setObjectName(QStringLiteral("dashboardErrorHistoryBtn"));
    PaleoTheme::styleCompactBorderedButton(errBtn);
    connect(errBtn, &QPushButton::clicked, this, [this] {
      if (m_host.onOpenErrorHistory) m_host.onOpenErrorHistory();
    });
    btnRow->addWidget(errBtn);
  }
  btnRow->addStretch();
  m_healthBody->addLayout(btnRow);
}

void ProjectStatisticsPage::buildQuickActionsCard(QWidget *parent) {
  m_quickActionsCard = sectionCard(parent, QStringLiteral("dashboardQuickActionsCard"));
  auto *lay = sectionCardLayout(m_quickActionsCard);

  auto *title = sectionLabel(tr("快捷工作流"), m_quickActionsCard);
  PaleoTheme::styleDashboardTitle(title, false);
  lay->addWidget(title);

  auto *grid = new QGridLayout;
  grid->setSpacing(PaleoTheme::tokens().spacingXs);

  struct ActionSpec {
    const char *objName;
    QString label;
    std::function<void(ProjectStatisticsPage *)> invoke;
  };
  const QVector<ActionSpec> specs = {
      {"dashboardQuickImport", tr("导入数据"),
       [](ProjectStatisticsPage *p) { if (p->m_host.onImportData) p->m_host.onImportData(); }},
      {"dashboardQuickMainMap", tr("主地图画布"),
       [](ProjectStatisticsPage *p) { if (p->m_host.onOpenMainMap) p->m_host.onOpenMainMap(); }},
      {"dashboardQuickSurvey", tr("工区全景"),
       [](ProjectStatisticsPage *p) { p->requestSurveyMap(); }},
      {"dashboardQuickGraph", tr("资料图谱"),
       [](ProjectStatisticsPage *p) { if (p->m_host.onOpenDataGraph) p->m_host.onOpenDataGraph(); }},
      {"dashboardQuickOpen", tr("打开工区"),
       [](ProjectStatisticsPage *p) { if (p->m_host.onOpenProject) p->m_host.onOpenProject(); }},
      {"dashboardQuickNew", tr("新建工区"),
       [](ProjectStatisticsPage *p) { if (p->m_host.onNewProject) p->m_host.onNewProject(); }},
  };

  for (int i = 0; i < specs.size(); ++i) {
    auto *btn = new QPushButton(specs[i].label, m_quickActionsCard);
    btn->setObjectName(QString::fromLatin1(specs[i].objName));
    PaleoTheme::styleDashboardActionTile(btn);
    const auto fn = specs[i].invoke;
    connect(btn, &QPushButton::clicked, this, [this, fn] { fn(this); });
    grid->addWidget(btn, i / 2, i % 2);
  }
  lay->addLayout(grid);

  m_rightLayout->addWidget(m_quickActionsCard);
}

void ProjectStatisticsPage::buildWorkspaceCard(QWidget *parent) {
  m_workspaceCard = sectionCard(parent, QStringLiteral("dashboardWorkspaceCard"));
  auto *lay = sectionCardLayout(m_workspaceCard);

  auto *title = sectionLabel(tr("工作区视图与布局预设"), m_workspaceCard);
  PaleoTheme::styleDashboardTitle(title, false);
  lay->addWidget(title);

  m_workspaceBody = new QVBoxLayout;
  m_workspaceBody->setSpacing(PaleoTheme::tokens().spacingXs);
  lay->addLayout(m_workspaceBody);

  m_rightLayout->addWidget(m_workspaceCard);
}

void ProjectStatisticsPage::rebuildWorkspaceSection() {
  clearLayout(m_workspaceBody);

  if (m_snapshot.views.openViewCount > 0) {
    QString summary = tr("已打开 %1 个视图").arg(m_snapshot.views.openViewCount);
    if (!m_snapshot.views.activeViewTitle.isEmpty()) {
      summary += tr(" · 当前焦点：%1").arg(m_snapshot.views.activeViewTitle);
    }
    m_workspaceBody->addWidget(sectionLabel(summary, m_workspaceCard, true));
  } else {
    m_workspaceBody->addWidget(
        sectionLabel(tr("一键切换地质常用分屏布局（支持自由拖拽、拆分与浮动）"), m_workspaceCard, true));
  }

  auto *grid = new QGridLayout;
  grid->setSpacing(PaleoTheme::tokens().spacingXs);
  QList<QPair<QString, QString>> presets = m_host.layoutPresets;
  if (presets.isEmpty()) {
    presets = {
        {QString::fromLatin1(paleo::workspace::WorkspaceLayoutPresetIds::kSingleMap), tr("单图专注")},
        {QString::fromLatin1(paleo::workspace::WorkspaceLayoutPresetIds::kMapDataSplit),
         tr("地图+数据对照")},
        {QString::fromLatin1(paleo::workspace::WorkspaceLayoutPresetIds::kGeologyInterpret),
         tr("综合解释")},
        {QString::fromLatin1(paleo::workspace::WorkspaceLayoutPresetIds::kDataAnalysis),
         tr("数据分析")},
    };
  }
  for (int i = 0; i < presets.size(); ++i) {
    const QString presetId = presets[i].first;
    auto *btn = new QPushButton(presets[i].second, m_workspaceCard);
    btn->setObjectName(QStringLiteral("dashboardPreset_") + presetId);
    btn->setEnabled(bool(m_host.onApplyLayoutPreset));
    PaleoTheme::styleDashboardActionTile(btn);
    connect(btn, &QPushButton::clicked, this, [this, presetId] {
      if (m_host.onApplyLayoutPreset) m_host.onApplyLayoutPreset(presetId);
    });
    grid->addWidget(btn, i / 2, i % 2);
  }
  m_workspaceBody->addLayout(grid);

  if (m_host.onResetLayout) {
    auto *resetBtn = new QPushButton(tr("重置默认布局"), m_workspaceCard);
    resetBtn->setObjectName(QStringLiteral("dashboardResetLayoutBtn"));
    PaleoTheme::styleCompactBorderedButton(resetBtn);
    connect(resetBtn, &QPushButton::clicked, this, [this] {
      if (m_host.onResetLayout) m_host.onResetLayout();
    });
    m_workspaceBody->addWidget(resetBtn, 0, Qt::AlignLeft);
  }

  // 同步快捷工作流按钮可用状态
  const auto setEnabledIf = [&](const char *name, bool enabled) {
    if (auto *btn = findChild<QPushButton *>(QString::fromLatin1(name))) btn->setEnabled(enabled);
  };
  setEnabledIf("dashboardQuickImport",
               bool(m_host.onImportData) && m_snapshot.project.projectOpen && !m_snapshot.project.readOnly);
  setEnabledIf("dashboardQuickMainMap",
               bool(m_host.onOpenMainMap) && m_snapshot.project.projectOpen);
  setEnabledIf("dashboardQuickSurvey", m_snapshot.catalogReady);
  setEnabledIf("dashboardQuickGraph",
               bool(m_host.onOpenDataGraph) && m_snapshot.project.projectOpen);
  setEnabledIf("dashboardQuickOpen", bool(m_host.onOpenProject));
  setEnabledIf("dashboardQuickNew", bool(m_host.onNewProject));
}

void ProjectStatisticsPage::requestSurveyMap() {
  emit surveyMapRequested();
}
