// 层：视图
#include "wellsectionpanel.h"

#include "domain/mappinghorizons.h"
#include "linkage/selectioncontext.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"
#include "../seismicsection/seismiccolormap.h"
#include "wellsectiondialogs.h"
#include "../notifications/paleonotify.h"
#include "workflow/wellsectionexport.h"

#include <QActionGroup>
#include <QCursor>
#include <QFileDialog>
#include <QGraphicsScene>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QCryptographicHash>
#include <QVariant>
#include <QSvgGenerator>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <QtNumeric>
#include <cmath>

namespace {
QSettings panelSettings() { return QSettings(QStringLiteral("paleo"),
                                             QStringLiteral("paleo")); }
// 坐标相等：两者皆 NaN 视为相等（无坐标井 x/y 是 NaN，NaN != NaN 恒真）。
bool sameCoord(double a, double b) { return (std::isnan(a) && std::isnan(b)) || a == b; }
} // namespace

WellSectionPanel::WellSectionPanel(SelectionContext *ctx, QWidget *parent)
    : QWidget(parent), m_ctx(ctx)
{
  // 用户设置恢复（读是自由的；写只在用户动作里发生）。
  {
    QSettings s = panelSettings();
    m_themeId = s.value(QStringLiteral("wellSection/theme"),
                        QStringLiteral("classic")).toString();
    m_highlightOn =
        s.value(QStringLiteral("wellSection/highlight"), true).toBool();
    m_seismicOn =
        s.value(QStringLiteral("wellSection/seismic"), false).toBool();
    // 缝内地震色标：-1 = 跟随主题；0..7 = 剖面画布同款预设。
    m_seismicCmap = s.value(QStringLiteral("wellSection/seismicCmap"), -1).toInt();
    if (m_seismicCmap < -1 || m_seismicCmap >= seismic::kSectionColorMapCount)
      m_seismicCmap = -1;
    m_seismicCmapInvert =
        s.value(QStringLiteral("wellSection/seismicCmapInvert"), false).toBool();
    m_faultsOn =
        s.value(QStringLiteral("wellSection/faults"), false).toBool();
    // 分层来源 / 拉平基准 / 道模板 / 深度域 / 井距按工程隔离，见
    // setProjectScope（UIV-D01/UIV-D02）。构造时用默认，避免读全局裸 ast-N。
    m_tpl = wellsection::SectionTemplate::defaults();
  }
  m_st.theme = wellsection::SectionTheme::byId(m_themeId);
  m_st.tpl = m_tpl;
  m_st.datum = m_datum;
  m_st.seismicCmap = m_seismicCmap;
  m_st.seismicCmapInvert = m_seismicCmapInvert;

  m_scene = new QGraphicsScene(this);
  m_scene->setBackgroundBrush(m_st.theme.paper);
  m_view = new wellsectionui::View(&m_st, m_scene, this);
  m_view->setObjectName(QStringLiteral("wellSectionView"));
  m_view->setAccessibleName(tr("连井剖面画布"));
  m_header = new wellsectionui::HeaderWidget(&m_st, this);
  m_header->setObjectName(QStringLiteral("wellSectionHeader"));

  // ---- 工具行（QWidget + HBox，不用 QToolBar::addWidget——销毁序雷区）----
  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("wellSectionToolBar"));
  PaleoTheme::applyThemedStyleSheet(bar, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral(
               "#wellSectionToolBar { background: %1; border-bottom: 1px solid "
               "%2; }")
               .arg(t.surfaceAlt.name(), t.border.name()) +
           PaleoTheme::toolButtonStyleSheet();
  });
  auto *barLay = new QHBoxLayout(bar);
  barLay->setContentsMargins(PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs); // spacing.xs
  barLay->setSpacing(PaleoTheme::tokens().spacingXs);

  const auto mkBtn = [bar, barLay](const char *obj, const char *icon,
                                   const QString &tip) {
    auto *b = new QToolButton(bar);
    b->setObjectName(QLatin1String(obj));
    b->setIcon(PaleoIcons::qgisTheme(QLatin1String(icon)));
    b->setIconSize(PaleoIcons::toolbarSize());
    b->setAutoRaise(true);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    barLay->addWidget(b);
    return b;
  };

  m_wellsBtn = mkBtn("wellSectionWellsButton", "mIconPointLayer.svg",
                     tr("选择连井的井与顺序"));
  m_fromSelBtn = mkBtn("wellSectionFromSelectionButton", "mActionSelect.svg",
                       tr("用地图/图层树选中的井生成剖面（按井位排序）"));
  connect(m_fromSelBtn, &QToolButton::clicked, this,
          [this] { generateFromSelection(); });
  m_tracksBtn = mkBtn("wellSectionTracksButton", "mActionFilterTableFields.svg",
                      tr("设置显示的井道与参与连井的分层"));
  // 解释岩性来源（方向 98）：同井多份解释资产时选择消费版本——枚举/落库
  // /重取都在壳层（catalog 视图不碰），面板只发请求。
  m_lithoBtn = mkBtn("wellSectionLithoSourceButton", "mActionHistory.svg",
                     tr("解释岩性来源（同井多份解释资产时选择消费版本）"));
  connect(m_lithoBtn, &QToolButton::clicked, this, [this] {
    const QString wellId = !m_selectedId.isEmpty()
                               ? m_selectedId
                               : (m_ids.isEmpty() ? QString() : m_ids.first());
    emit lithoSourceEditRequested(wellId);
  });
  // 分层来源（用户要求两套层序可切换）：剖面井集 tops 链接并集喂进来，
  // 菜单懒重建；空选择 = 各井主分层链接。取数/落库归壳层
  // （topsSourceChanged），面板只记选择与写偏好。
  m_topsBtn = mkBtn("wellSectionTopsSourceButton", "mActionShowAllLayers.svg",
                    tr("分层来源（多份分层资产时选择层序）"));
  m_topsBtn->setEnabled(false); // 候选未灌入前不可点
  m_topsMenu = new QMenu(m_topsBtn);
  connect(m_topsMenu, &QMenu::aboutToShow, this, [this] {
    m_topsMenu->clear();
    QAction *def = m_topsMenu->addAction(tr("主分层（默认）"));
    def->setCheckable(true);
    def->setChecked(m_topsSourceId.isEmpty());
    connect(def, &QAction::triggered, this,
            [this] { applyTopsSourceFromMenu(QString()); });
    m_topsMenu->addSeparator();
    for (const TopsSourceChoice &c : m_topsChoices)
    {
      QAction *a = m_topsMenu->addAction(c.label);
      a->setCheckable(true);
      a->setChecked(m_topsSourceId == c.assetId);
      connect(a, &QAction::triggered, this,
              [this, id = c.assetId] { applyTopsSourceFromMenu(id); });
    }
  });
  m_topsBtn->setMenu(m_topsMenu);
  m_topsBtn->setPopupMode(QToolButton::InstantPopup);
  m_themeBtn = mkBtn("wellSectionThemeButton", "propertyicons/symbology.svg",
                     tr("剖面显示主题与高亮"));
  m_flattenBtn = mkBtn("wellSectionFlattenButton", "mActionAlignTop.svg",
                       tr("基准面与深度域：井深 / 海拔 / 拉平 / 垂深（TVD）"));
  m_seismicBtn = mkBtn("wellSectionSeismicButton", "mIconRasterLayer.svg",
                       tr("井间叠加地震剖面（按时深关系自适应缩放）"));
  setupSeismicControls(bar);
  m_faultBtn = mkBtn("wellSectionFaultButton", "mIconLineLayer.svg",
                     tr("断层投绘（断面与剖面井径求交）"));
  m_faultBtn->setCheckable(true);
  // 恢复的开/关态落到按钮上（信号用 clicked——setChecked 不触发）。
  if (m_seismicOn)
  {
    m_st.seismicOn = true;
    m_st.gapPx = qBound(m_st.minGap(), m_st.gapPx, m_st.maxGap());
  }
  m_fenceBtn = mkBtn("wellSectionFenceButton", "mActionAddMap.svg",
                    tr("栅状图（多剖面井网，交点井联动）"));
  connect(m_fenceBtn, &QToolButton::clicked, this,
          [this] { emit fenceRequested(); });
  m_fitBtn = mkBtn("wellSectionFitButton", "mActionZoomFullExtent.svg",
                   tr("适应窗口（Ctrl+滚轮纵向缩放，Ctrl+Shift+滚轮调整井间距）"));
  m_exportBtn = mkBtn("wellSectionExportButton", "mActionSaveMapAsImage.svg",
                      tr("导出剖面图（PNG/PDF）"));
  barLay->addStretch(1);
  m_status = new QLabel(bar);
  m_status->setObjectName(QStringLiteral("wellSectionStatus"));
  PaleoTheme::applyThemedStyleSheet(
      m_status, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  barLay->addWidget(m_status);

  // 主题菜单：三套预设单选 + 高亮开关。
  m_themeMenu = new QMenu(m_themeBtn);
  {
    auto *grp = new QActionGroup(m_themeMenu);
    grp->setExclusive(true);
    for (const wellsection::SectionTheme &t : wellsection::SectionTheme::presets())
    {
      QAction *a = m_themeMenu->addAction(t.name);
      a->setObjectName(QStringLiteral("wellSectionTheme_%1").arg(t.id));
      a->setCheckable(true);
      a->setData(t.id);
      grp->addAction(a);
      const QString id = t.id;
      connect(a, &QAction::triggered, this,
              [this, id] { applyThemeFromMenu(id); });
    }
    m_themeMenu->addSeparator();
    m_highlightAct = m_themeMenu->addAction(tr("高亮当前地层"));
    m_highlightAct->setObjectName(QStringLiteral("wellSectionHighlightAction"));
    m_highlightAct->setCheckable(true);
    // 用户点选才写设置（triggered 不响应程序化 setChecked）。
    connect(m_highlightAct, &QAction::triggered, this, [this](bool on) {
      setHighlightEnabled(on);
      panelSettings().setValue(QStringLiteral("wellSection/highlight"), on);
    });
    // 地震色标子菜单：与 2D 剖面画布同一套预设（同名同序）——「跟随主题」
    // 是缺省（灰度/红白蓝按主题定），显式色标即覆盖主题内置值。
    m_themeMenu->addSeparator();
    m_seismicCmapMenu = m_themeMenu->addMenu(tr("地震色标"));
    m_seismicCmapMenu->setObjectName(QStringLiteral("wellSectionCmapMenu"));
    {
      auto *cgrp = new QActionGroup(m_seismicCmapMenu);
      cgrp->setExclusive(true);
      const QStringList names = {
          tr("跟随主题"),
          tr("红白蓝 (双极)"), tr("灰度 (单极)"), tr("彩虹谱 (相图)"),
          tr("蓝白红 (反双极)"), tr("黑-白-蓝 (纸面)"), tr("红-白-黑 (纸面)"),
          tr("绿-白-品红"), tr("青-白-橙")};
      for (int i = 0; i < names.size(); ++i)
      {
        const int cmap = i - 1; // -1 = 跟随主题
        QAction *a = m_seismicCmapMenu->addAction(names.at(i));
        a->setObjectName(QStringLiteral("wellSectionCmap_%1").arg(cmap));
        a->setCheckable(true);
        a->setData(cmap);
        cgrp->addAction(a);
        connect(a, &QAction::triggered, this,
                [this, cmap] { applySeismicCmapFromMenu(cmap); });
      }
      m_seismicCmapMenu->addSeparator();
      m_cmapInvertAct = m_seismicCmapMenu->addAction(tr("反转"));
      m_cmapInvertAct->setObjectName(QStringLiteral("wellSectionCmapInvert"));
      m_cmapInvertAct->setCheckable(true);
      connect(m_cmapInvertAct, &QAction::triggered, this, [this](bool on) {
        setSeismicColorMapInverted(on);
        panelSettings().setValue(
            QStringLiteral("wellSection/seismicCmapInvert"), on);
      });
    }
  }
  m_themeBtn->setMenu(m_themeMenu);
  m_themeBtn->setPopupMode(QToolButton::InstantPopup);

  // 基准面菜单：井深 / 海拔（补心） / 按分层拉平（任一标志层）+ 垂深域
  // 开关（与基准面正交：TVD×井深=垂深，TVD×海拔=海拔垂深）。模式切换只
  // 改视图偏移/域映射与轴标签，井深数据永不改写（拉平不变量）。
  m_flattenMenu = new QMenu(m_flattenBtn);
  connect(m_flattenMenu, &QMenu::aboutToShow, this, [this] {
    m_flattenMenu->clear();
    const auto addMode = [this](const QString &title,
                                wellsection::DatumMode mode) {
      QAction *a = m_flattenMenu->addAction(title);
      a->setCheckable(true);
      a->setChecked(m_datum.mode == mode);
      connect(a, &QAction::triggered, this, [this, mode] {
        wellsection::Datum d = m_datum;
        d.mode = mode;
        if (mode != wellsection::DatumMode::Flatten)
          d.flattenTop.clear();
        applyDatumFromMenu(d);
      });
      return a;
    };
    addMode(tr("井深（MD）"), wellsection::DatumMode::Depth);
    addMode(tr("海拔（补心基准）"), wellsection::DatumMode::Elevation);
    m_flattenMenu->addSeparator();
    for (const QString &name : wellsection::orderedTopNames(m_st.wells))
    {
      QAction *a = m_flattenMenu->addAction(tr("拉平于 %1").arg(name));
      a->setCheckable(true);
      a->setChecked(m_datum.mode == wellsection::DatumMode::Flatten &&
                    m_datum.flattenTop == name);
      connect(a, &QAction::triggered, this, [this, name] {
        applyDatumFromMenu(
            wellsection::Datum{wellsection::DatumMode::Flatten, name});
      });
    }
    // 深度域开关（aboutToShow 重建，指针不跨 clear 存活——外部按
    // objectName 现查）。
    m_flattenMenu->addSeparator();
    QAction *tvdAct = m_flattenMenu->addAction(tr("垂深（TVD）"));
    tvdAct->setObjectName(QStringLiteral("wellSectionTvdAction"));
    tvdAct->setCheckable(true);
    tvdAct->setChecked(m_domain == wellsection::DepthDomain::TVD);
    tvdAct->setToolTip(
        tr("按井斜轨迹换算真垂深显示；未挂井斜的井按井深绘制并如实标注"
           "「TVD 不可用（无测斜）」，井斜表损坏的井不出几何、不下拽邻居"));
    connect(tvdAct, &QAction::triggered, this, [this](bool on) {
      const wellsection::DepthDomain d = on
                                             ? wellsection::DepthDomain::TVD
                                             : wellsection::DepthDomain::MD;
      setDepthDomain(d);
      writeProjectPref(QStringLiteral("depthDomain"), int(d));
      emit depthDomainChanged(d);
    });
  });
  m_flattenBtn->setMenu(m_flattenMenu);
  m_flattenBtn->setPopupMode(QToolButton::InstantPopup);
  m_flattenBtn->setCheckable(true); // 非井深模式期间按钮呈按下态

  // 井距菜单：等距 / 按井口距离比例（缺坐标井不参与比例轴——固定等距
  // 缝宽，名录进状态行）。
  m_spacingBtn = mkBtn("wellSectionSpacingButton", "mActionDecorationGrid.svg",
                       tr("井距：等距 / 按井口距离比例"));
  m_spacingMenu = new QMenu(m_spacingBtn);
  {
    const auto addSpacing = [this](const QString &title,
                                   wellsection::SpacingMode mode) {
      QAction *a = m_spacingMenu->addAction(title);
      a->setCheckable(true);
      a->setChecked(m_spacing == mode);
      connect(a, &QAction::triggered, this, [this, mode] {
        setSpacingMode(mode);
        writeProjectPref(QStringLiteral("spacing"), int(mode));
        emit spacingModeChanged(mode);
      });
    };
    addSpacing(tr("等距"), wellsection::SpacingMode::Equal);
    addSpacing(tr("按井口距离比例"), wellsection::SpacingMode::Proportional);
  }
  m_spacingBtn->setMenu(m_spacingMenu);
  m_spacingBtn->setPopupMode(QToolButton::InstantPopup);
  m_spacingBtn->setCheckable(true);

  connect(m_wellsBtn, &QToolButton::clicked, this,
          [this] { openWellsDialog(); });
  connect(m_tracksBtn, &QToolButton::clicked, this,
          [this] { openTracksDialog(); });
  // 用户点击才写设置并发起地震请求（clicked 不响应程序化 setChecked）。
  connect(m_seismicBtn, &QToolButton::clicked, this, [this](bool on) {
    m_seismicOn = on;
    m_st.seismicOn = on;
    m_st.gapPx = qBound(m_st.minGap(), m_st.gapPx, m_st.maxGap());
    panelSettings().setValue(QStringLiteral("wellSection/seismic"), on);
    syncGapToolTips();
    applyLayout(); // 地震开时井间距下限变大
    if (on && m_wells.size() >= 2)
      emit seismicRequested();
  });
  // 用户点击才写设置并发起投绘请求（clicked 不响应程序化 setChecked）。
  connect(m_faultBtn, &QToolButton::clicked, this, [this](bool on) {
    m_faultsOn = on;
    m_st.faultsOn = on;
    panelSettings().setValue(QStringLiteral("wellSection/faults"), on);
    syncToolbarState();
    if (on && m_wells.size() >= 2)
      emit faultsRequested();
    else if (!on)
      setFaultTraces({}, QString());
  });
  connect(m_fitBtn, &QToolButton::clicked, this, [this] { fitToView(); });
  connect(m_exportBtn, &QToolButton::clicked, this, [this] {
    const QString path = QFileDialog::getSaveFileName(this, tr("导出剖面图"), QString(),
        tr("PNG 图片 (*.png);;PDF 文档 (*.pdf);;SVG 矢量图 (*.svg);;层位井深表 CSV (*.csv)"));
    if (!path.isEmpty() && !exportTo(path)) // L5.3：导出失败不再静默（旧实现丢弃返回值）
      PaleoNotify::critical(this, tr("导出失败"),
                            tr("写入失败，请检查路径与写入权限：%1").arg(path));
  });

  // ---- 版头 + 视图 + 空态（同格叠加）----
  connect(m_view->horizontalScrollBar(), &QScrollBar::valueChanged, m_header,
          &wellsectionui::HeaderWidget::setScrollOffset);
  connect(m_view, &wellsectionui::View::depthZoomRequested, this,
          [this](double f, double anchorDepth, int vpY) {
            m_autofit = false;
            m_st.pxPerMeter = qBound(0.02, m_st.pxPerMeter * f, 40.0);
            ++m_st.curveVersion;
            applyLayout();
            const double newY =
                (anchorDepth - m_st.window.top) * m_st.pxPerMeter;
            m_view->verticalScrollBar()->setValue(int(newY - vpY));
          });
  connect(m_view, &wellsectionui::View::gapZoomRequested, this,
          [this](double f) {
            m_autofit = false;
            m_st.gapPx = qBound(m_st.minGap(), m_st.gapPx * f,
                                m_st.maxGap());
            applyLayout();
          });
  // resize 里重布局会把 LayoutRequest 递归进 posted 事件投递——refit
  // 挪到事件循环下一拍，且连发 resize 合并成一次（拉伸不抖、不堆重绘）。
  connect(m_view, &wellsectionui::View::viewportResized, this, [this] {
    if (m_refitPending || !m_autofit || m_st.wells.isEmpty())
      return;
    m_refitPending = true;
    QTimer::singleShot(0, this, [this] {
      m_refitPending = false;
      if (m_autofit && !m_st.wells.isEmpty())
        fitToView();
    });
  });
  connect(m_view, &wellsectionui::View::hoverChanged, this,
          [this](const QString &text) {
            m_hoverText = text;
            updateStatus();
          });
  const auto selectAt = [this](int i) {
    if (i < 0 || i >= m_wells.size())
      return;
    m_selectedId = m_wells[i].id;
    m_st.selected = i;
    m_header->update();
    m_view->viewport()->update();
    if (m_ctx)
      m_ctx->setSelection({m_selectedId}, QStringLiteral("wellsection"));
    emit wellClicked(m_selectedId);
  };
  connect(m_view, &wellsectionui::View::columnClicked, this, selectAt);
  connect(m_header, &wellsectionui::HeaderWidget::wellClicked, this, selectAt);
  connect(m_header, &wellsectionui::HeaderWidget::reorderRequested, this,
          [this](int from, int to) { moveWell(from, to); });
  connect(m_header, &wellsectionui::HeaderWidget::removeRequested, this,
          [this](int i) { removeWellAt(i); });

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  lay->addWidget(bar);
  lay->addWidget(m_header);
  auto *cell = new QGridLayout;
  cell->setContentsMargins(0, 0, 0, 0);
  cell->setSpacing(0);
  cell->addWidget(m_view, 0, 0);

  m_empty = new QWidget(this);
  m_empty->setObjectName(QStringLiteral("wellSectionEmpty"));
  PaleoTheme::applyThemedStyleSheet(m_empty, [] {
    return QStringLiteral("#wellSectionEmpty { background: %1; }")
        .arg(PaleoTheme::tokens().surface.name());
  });
  auto *emptyLay = new QVBoxLayout(m_empty);
  auto *emptyLabel = new QLabel(tr("选择两口以上的井，按地层建立连井剖面"),
                                m_empty);
  emptyLabel->setObjectName(QStringLiteral("wellSectionEmptyLabel"));
  emptyLabel->setAlignment(Qt::AlignCenter);
  PaleoTheme::applyThemedStyleSheet(
      emptyLabel, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
  auto *pick = new QPushButton(tr("选择井"), m_empty);
  pick->setObjectName(QStringLiteral("wellSectionEmptyPickButton"));
  connect(pick, &QPushButton::clicked, this, [this] { openWellsDialog(); });
  emptyLay->addStretch(1);
  emptyLay->addWidget(emptyLabel, 0, Qt::AlignHCenter);
  emptyLay->addSpacing(PaleoTheme::tokens().spacingSm);
  emptyLay->addWidget(pick, 0, Qt::AlignHCenter);
  emptyLay->addStretch(1);
  cell->addWidget(m_empty, 0, 0);
  lay->addLayout(cell, 1);

  m_header->setVisible(false);

  if (m_ctx)
  {
    connect(m_ctx, &SelectionContext::selectionChanged, this,
            [this](const QStringList &ids, const QString &origin) {
              if (origin != QLatin1String("wellsection"))
                updateSelection(ids, origin);
            });
    connect(m_ctx, &SelectionContext::activeHorizonChanged, this,
            [this](const QString &) {
              updateHighlight();
              ensureActiveIntervalVisible();
            });
  }
  syncToolbarState();
  updateStatus();
}

void WellSectionPanel::setWellChoices(const QVector<WellChoice> &choices)
{
  m_choices = choices;
  if(auto *dialog=findChild<WellSectionWellsDialog*>())dialog->setWellChoices(choices);
}
void WellSectionPanel::setMnemonicChoices(const QStringList &mnemonics)
{
  m_mnemonicChoices = mnemonics;
}

void WellSectionPanel::setWellIds(const QStringList &ids)
{
  // 程序化恢复：发数据请求但不发 wellIdsChanged（持久化只记用户改动）。
  notifyAgentContentChange({}); m_ids = ids;
  m_wells.clear();
  clearStrip();
  rebuildFiltered();
  rebuildItems();
  emit dataRequested(m_ids, m_tpl.mnemonics());
}

void WellSectionPanel::setSection(const QVector<wellsection::Well> &wells)
{
  // 缓存身份含井序、井口坐标、时深可用性和时间基准。
  // 同基准的校正平移、井斜和曲线仅影响绘制，保留已有原始波形。
  bool keepStrip = m_wells.size() == wells.size() && wells.size() >= 2 &&
                   m_st.strip.gaps.size() == wells.size() - 1;
  if (keepStrip)
    for (int i = 0; i < wells.size(); ++i) {
      const wellsection::Well &o = m_wells.at(i);
      const wellsection::Well &n = wells.at(i);
      if (o.id != n.id || !sameCoord(o.x, n.x) || !sameCoord(o.y, n.y) ||
          bool(o.timeDepth)!=bool(n.timeDepth) || o.correlationRevision!=n.correlationRevision ||
          (o.timeDepth&&n.timeDepth&&o.timeDepth->timeReference!=n.timeDepth->timeReference)) {
        keepStrip = false;
        break;
      }
    }
  notifyAgentContentChange(wells); m_wells = wells;
  m_ids.clear();
  for (const auto &w : m_wells)
    m_ids << w.id;
  if (!keepStrip)
    clearStrip();
  rebuildFiltered();
  rebuildItems();
  m_empty->setVisible(m_wells.isEmpty() && !m_busy);
  m_header->setVisible(!m_wells.isEmpty());
  updateHighlight();
  updateStatus();
  if (m_autofit)
    fitToView();
  else
    applyLayout();
  syncToolbarState();
  if (m_seismicOn && m_wells.size() >= 2 && !keepStrip)
    emit seismicRequested();
  if (m_faultsOn && m_wells.size() >= 2)
    emit faultsRequested();
}

void WellSectionPanel::setSeismicStrip(const wellsection::SeismicStrip &strip)
{
  if (strip.gaps.size() != m_wells.size() - 1)
    return; // 与当前井集不符 → 丢弃
  notifyAgentStripChange(strip); m_st.strip = strip;
  rebuildFiltered();applyLayout();updateHorizonOverlayStatus();
  ++m_st.stripVersion;
  syncGapToolTips();
  for (auto *g : m_gapItems)
    g->update();
  m_view->viewport()->update();
}

void WellSectionPanel::setSeismicAvailable(bool available,
                                           const QString &reason)
{
  m_seismicAvailable = available;
  m_seismicReason = reason;
  syncToolbarState();
}

void WellSectionPanel::setLithoSourceButtonVisible(bool visible)
{
  if (m_lithoBtn)
    m_lithoBtn->setVisible(visible);
}

void WellSectionPanel::selectWell(const QString &wellId)
{
  if (wellId.isEmpty() || !m_ids.contains(wellId))
    return;
  m_selectedId = wellId;
  m_st.selected = -1;
  for (int i = 0; i < m_st.wells.size(); ++i)
    if (m_st.wells[i].id == wellId)
      m_st.selected = i;
  m_header->update();
  m_view->viewport()->update();
}

void WellSectionPanel::setBusy(bool busy)
{
  m_busy = busy; notifyAgentDisplayStateChanged();
  m_empty->setVisible(m_wells.isEmpty() && !m_busy);
  updateStatus();
}

void WellSectionPanel::setWarnings(const QStringList &warnings)
{
  m_warnings = warnings;
  updateStatus();
}

void WellSectionPanel::setSectionTemplate(const wellsection::SectionTemplate &t)
{
  const bool mnemonicsChanged = t.mnemonics() != m_tpl.mnemonics();
  m_tpl = t; notifyAgentTemplate(t);
  rebuildFiltered();
  applyLayout();
  m_header->update();
  if (mnemonicsChanged)
    emit dataRequested(m_ids, m_tpl.mnemonics());
}

void WellSectionPanel::setThemeId(const QString &id)
{
  notifyAgentUserIntent(1u << 0); m_themeId = wellsection::SectionTheme::byId(id).id;
  m_st.theme = wellsection::SectionTheme::byId(m_themeId);
  m_scene->setBackgroundBrush(m_st.theme.paper);
  applyLayout();
  m_header->update();
  syncToolbarState();
}

void WellSectionPanel::setHighlightEnabled(bool on)
{
  m_highlightOn = on;
  if (m_highlightAct)
  {
    const QSignalBlocker b(m_highlightAct); // 程序化同步不发 triggered
    m_highlightAct->setChecked(on);
  }
  updateHighlight();
  updateStatus();
}

void WellSectionPanel::setSeismicColorMap(int cmap)
{
  cmap = qBound(-1, cmap, seismic::kSectionColorMapCount - 1);
  if (m_seismicCmap == cmap)
    return;
  m_seismicCmap = cmap;
  m_st.seismicCmap = cmap;
  m_scene->update(); // 缝图缓存键含色标——重绘即重建 LUT，不碰布局
  syncToolbarState();
}

void WellSectionPanel::setSeismicColorMapInverted(bool inverted)
{
  if (m_seismicCmapInvert == inverted)
    return;
  m_seismicCmapInvert = inverted;
  m_st.seismicCmapInvert = inverted;
  m_scene->update();
  syncToolbarState();
}

void WellSectionPanel::setSeismicEnabled(bool on)
{
  if (m_seismicOn == on)
    return;
  m_seismicOn = on;
  m_st.seismicOn = on; notifyAgentDisplayStateChanged();
  if (m_seismicBtn)
  {
    const QSignalBlocker b(m_seismicBtn); // 程序化同步不发 clicked
    m_seismicBtn->setChecked(on);
  }
  m_st.gapPx = qBound(m_st.minGap(), m_st.gapPx, m_st.maxGap());
  syncGapToolTips();
  applyLayout();
  if (on && m_wells.size() >= 2)
    emit seismicRequested();
}

void WellSectionPanel::setFaultsEnabled(bool on)
{
  if (m_faultsOn == on)
    return;
  m_faultsOn = on;
  m_st.faultsOn = on; notifyAgentDisplayStateChanged();
  if (m_faultBtn)
  {
    const QSignalBlocker b(m_faultBtn); // 程序化同步不发 clicked
    m_faultBtn->setChecked(on);
  }
  syncToolbarState(); // 设置持久化只在按钮 clicked（用户路径）
  if (on && m_wells.size() >= 2)
    emit faultsRequested();
  else if (!on)
    setFaultTraces({}, QString());
}

void WellSectionPanel::setFaultTraces(
    const QVector<wellsection::FaultTrace> &traces, const QString &status)
{
  m_st.faultTraces = traces;
  m_faultStatus = status; notifyAgentDisplayStateChanged();
  if (m_faultItem)
    m_faultItem->update();
  syncToolbarState();
}

void WellSectionPanel::setFaultsAvailable(bool available, const QString &reason)
{
  m_faultsAvailable = available;
  m_faultsReason = reason;
  syncToolbarState();
}

void WellSectionPanel::setFlattenTop(const QString &top)
{
  setDatum(top.isEmpty()
               ? wellsection::Datum{wellsection::DatumMode::Depth, QString()}
               : wellsection::Datum{wellsection::DatumMode::Flatten, top});
}

void WellSectionPanel::setDatum(const wellsection::Datum &d)
{
  wellsection::Datum nd = d;
  if (nd.mode == wellsection::DatumMode::Flatten && nd.flattenTop.isEmpty())
    nd.mode = wellsection::DatumMode::Depth; // 空 flattenTop 视作井深
  notifyAgentUserIntent(1u << 4); if (nd == m_datum)
    return;
  m_datum = nd; notifyAgentDisplayStateChanged();
  rebuildFiltered();
  applyLayout();
  if (m_autofit)
    fitToView();
  syncToolbarState();
}

void WellSectionPanel::applyDatumFromMenu(const wellsection::Datum &d)
{
  setDatum(d);
  writeProjectPref(QStringLiteral("datumMode"), int(m_datum.mode));
  writeProjectPref(QStringLiteral("datumTop"), m_datum.flattenTop);
}

void WellSectionPanel::setSpacingMode(wellsection::SpacingMode mode)
{
  notifyAgentUserIntent(1u << 1); if (m_spacing == mode)
    return;
  m_spacing = mode;
  rebuildGapWidths();
  if (m_autofit)
    fitToView();
  else
    applyLayout();
  syncToolbarState();
  updateStatus(); // 未定位井名录随模式进状态行
}

void WellSectionPanel::setDepthDomain(wellsection::DepthDomain domain)
{
  if (m_domain == domain)
    return;
  notifyAgentStructuralChange(); m_domain = domain;
  rebuildFiltered();
  applyLayout();
  if (m_autofit)
    fitToView();
  syncToolbarState();
  // 域切换作废在途代：重发数据请求（壳层 → workflow 新世代，旧结果按
  // currentGeneration 丢弃）。地震缝是 TWT 域数据、井集未变——保留现缝
  // 平滑过渡（位图缓存随 layoutVersion 失效重算；新数据到达后 setSection
  // 照常按需重提）。
  if (!m_ids.isEmpty())
    emit dataRequested(m_ids, m_tpl.mnemonics());
}

void WellSectionPanel::setLinkOverrides(
    const QVector<wellsection::LinkOverride> &overrides)
{
  m_linkOverrides = overrides;
  m_st.linkOverrides = overrides; notifyAgentDisplayStateChanged();
  for (auto *g : m_gapItems)
    g->update();
}

// 井对 id 定位目标缝（菜单动作经 id 间接寻址——重建后仍指对缝）。
void WellSectionPanel::toggleLinkForPair(const QString &aId,
                                         const QString &bId,
                                         const QString &topName, bool connect)
{
  for (int i = 0; i + 1 < m_st.wells.size(); ++i)
    if ((m_st.wells[i].id == aId && m_st.wells[i + 1].id == bId) ||
        (m_st.wells[i].id == bId && m_st.wells[i + 1].id == aId))
    {
      toggleLink(i, topName, connect);
      return;
    }
}

void WellSectionPanel::toggleLink(int gap, const QString &topName,
                                  bool connect)
{
  if (gap < 0 || gap + 1 >= m_st.wells.size() || topName.isEmpty())
    return;
  const QString a = m_st.wells[gap].id;
  const QString b = m_st.wells[gap + 1].id;
  const wellsection::LinkOverride key =
      wellsection::makeLinkOverride(a, b, topName, connect);
  // upsert：同键替换（保留向量序稳定，便于 round-trip 对比）。
  bool replaced = false;
  for (wellsection::LinkOverride &o : m_linkOverrides)
    if (o.leftWellId == key.leftWellId && o.rightWellId == key.rightWellId &&
        o.topName == key.topName)
    {
      o.connected = key.connected;
      replaced = true;
      break;
    }
  if (!replaced)
    m_linkOverrides.push_back(key);
  m_st.linkOverrides = m_linkOverrides; notifyAgentDisplayStateChanged();
  for (auto *g : m_gapItems)
    g->update();
  emit linkOverridesChanged(m_linkOverrides);
}

void WellSectionPanel::rebuildGapWidths()
{
  m_st.gapWidths =
      m_spacing == wellsection::SpacingMode::Proportional
          ? wellsection::gapWidthsFor(m_st.wells, m_spacing,
                                      (m_st.wells.size() - 1) * m_st.gapPx,
                                      m_st.minGap(), m_st.maxGap())
          : QVector<double>();
}

QString WellSectionPanel::topsCsv() const
{
  return wellsection::topsTable(m_st.wells, m_datum, m_domain).csv();
}

void WellSectionPanel::fitToView()
{
  const auto agentGuard = makeAgentInternalGuard(); m_autofit = true;
  // 拟合口径用「无滚动条视口」+显式扣条：AsNeeded 滚动条本身吃视口——
  // 按带条视口铺排会让内容恰好卡在条界上，条显隐↔resize↔refit 自激
  // 闪动（4 井内容宽≈视口宽时恒发）。条是否常驻可由布局确定推出：
  // 宽溢出 → 横条常驻吃高；高恒被拟合拉满 → 竖条永不出。据此一次算清，
  // 同一尺寸下每趟 refit 得同一布局 → 收敛不动点，不再闪动。
  const QSize vp = m_view->maximumViewportSize();
  const int vw = vp.width();
  const int n = m_st.wells.size();
  if (n >= 2 && vw > 0)
  {
    const double g =
        (vw - 2.0 * m_st.margin - n * m_st.columnWidth()) / (n - 1);
    m_st.gapPx = qBound(m_st.minGap(), g, m_st.maxGap());
  }
  rebuildGapWidths(); // 逐缝宽落定（applyLayout 内会再算一次，幂等）
  int vh = vp.height();
  // 隐藏面板视口是退化尺寸（如 100x30），条永不上屏——扣条只会让
  // ppm 无谓缩水；仅在可见时按溢出预测扣条高。
  if (m_view->isVisible() && m_st.sceneWidth() > vw + 0.5)
  {
    // 横向条必出 → 纵向视口实高要扣条高，否则拟合后竖条必现、再激一轮。
    vh -= m_view->horizontalScrollBar()->sizeHint().height();
  }
  const double span = m_st.window.base - m_st.window.top;
  const double ppm = (vh > 4 && span > 0) ? vh / span : m_st.pxPerMeter;
  if (ppm != m_st.pxPerMeter)
  {
    m_st.pxPerMeter = ppm;
    ++m_st.curveVersion; // 曲线几何变了才重建路径——只拉宽不动路径
  }
  applyLayout();
  // 双条自锁逃逸：若拟合结果表明内容已可全收（无条口径），而条仍在场，
  // 则两「条」互为对方的存在依据（竖条在场→宽缩→横条要留→高缩→竖条
  // 要留），旧按视口拟合的口径正是在此边界自激闪动。强制摘条一拍让
  // 视图按无条视口重算；确实需要时 AsNeeded 会立刻补回、不再互锁。
  if ((m_view->horizontalScrollBar()->isVisible() ||
       m_view->verticalScrollBar()->isVisible()) &&
      m_st.sceneWidth() <= vp.width() + 0.5 &&
      m_st.sceneHeight() <= vp.height() + 0.5)
  {
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  }
  m_view->verticalScrollBar()->setValue(0);
  m_view->horizontalScrollBar()->setValue(0);
}

QImage WellSectionPanel::renderImage(double scale) const
{
  const double w = m_st.sceneWidth();
  const double bodyH = m_st.sceneHeight();
  const double headerH = m_header ? m_header->headerHeight()
                                  : wellsectionui::HeaderWidget::kHeight;
  const double h = headerH + bodyH;
  QImage img(qMax(1, int(std::ceil(w * scale))),
             qMax(1, int(std::ceil(h * scale))),
             QImage::Format_ARGB32_Premultiplied);
  img.fill(m_st.theme.paper);
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  p.scale(scale, scale);
  m_header->paintContents(&p, 0.0);
  m_scene->render(&p, QRectF(0, headerH, w, bodyH), QRectF(0, 0, w, bodyH));
  return img;
}

bool WellSectionPanel::exportTo(const QString &path) const
{
  if (path.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive))
  {
    // 层位井深表：MD 值不随基准面模式变（拉平不变量），模式只进表头标记。
    // #729：原子整写（旁写 + commit）经功能层收口，写失败不毁同名旧文件。
    return wellsection::exportTopsCsv(path, topsCsv());
  }
  if (path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))
  {
    QSvgGenerator gen;
    gen.setFileName(path);
    const double w = m_st.sceneWidth();
    const double headerH = m_header ? m_header->headerHeight()
                                    : wellsectionui::HeaderWidget::kHeight;
    const double h = headerH + m_st.sceneHeight();
    gen.setSize(QSize(qMax(1, int(std::ceil(w))), qMax(1, int(std::ceil(h)))));
    gen.setViewBox(QRect(0, 0, int(w), int(h)));
    gen.setTitle(tr("连井剖面"));
    QPainter p(&gen);
    if (!p.isActive())
      return false;
    p.setRenderHint(QPainter::Antialiasing);
    m_header->paintContents(&p, 0.0);
    m_scene->render(&p, QRectF(0, headerH, w, m_st.sceneHeight()),
                    QRectF(0, 0, w, m_st.sceneHeight()));
    if (!p.isActive() || !p.end()) return false;
    return true;
  }
  if (path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
  {
    const double w = m_st.sceneWidth();
    const double headerH = m_header ? m_header->headerHeight()
                                    : wellsectionui::HeaderWidget::kHeight;
    const double h = headerH + m_st.sceneHeight();
    QPdfWriter writer(path);
    writer.setResolution(96); // 1 图素 = 1/96 in → 页按图幅定制
    writer.setPageSize(QPageSize(QSizeF(w * 72.0 / 96.0, h * 72.0 / 96.0),
                                 QPageSize::Point));
    QPainter p(&writer);
    if (!p.isActive())
      return false;
    p.setRenderHint(QPainter::Antialiasing);
    m_header->paintContents(&p, 0.0);
    m_scene->render(&p, QRectF(0, headerH, w, m_st.sceneHeight()),
                    QRectF(0, 0, w, m_st.sceneHeight()));
    return p.isActive() && p.end();
  }
  return renderImage(1.0).save(path);
}

QString WellSectionPanel::highlightedFormation() const
{
  if (m_st.activeTop.isEmpty())
    return QString();
  for (const auto &w : m_st.wells)
    if (std::isfinite(w.topMd(m_st.activeTop)))
      return m_st.activeTop;
  return QString();
}

bool WellSectionPanel::isWellSelected(const QString &id) const
{
  return !id.isEmpty() && m_selectedId == id;
}

qreal WellSectionPanel::topLineY(const QString &wellId,
                                 const QString &top) const
{
  for (int i = 0; i < m_st.wells.size(); ++i)
    if (m_st.wells[i].id == wellId)
    {
      const double md = m_st.wells[i].topMd(top);
      return std::isfinite(md) ? m_st.yForMd(i, md) : qQNaN();
    }
  return qQNaN();
}

QString WellSectionPanel::gapReason(int gap) const
{
  return (gap >= 0 && gap < m_st.strip.gaps.size())
             ? m_st.strip.gaps[gap].reason
             : QString();
}

QString WellSectionPanel::statusText() const
{
  return m_status ? m_status->text() : QString();
}

QString WellSectionPanel::depthCaption() const
{
  return m_header ? m_header->depthCaptionText() : QString();
}

QString WellSectionPanel::headerBadgeText(const QString &wellId) const
{
  for (const wellsection::Well &w : m_st.wells)
    if (w.id == wellId)
      return wellsectionui::tvdBadgeText(w, m_domain);
  return QString();
}

QString WellSectionPanel::hoverReadoutTextFor(const QString &wellId,
                                               double md,
                                               const QString &zoneName) const
{
  for (const wellsection::Well &w : m_st.wells)
    if (w.id == wellId)
      return wellsectionui::hoverReadoutText(w, m_domain, md, zoneName);
  return QString();
}

QString WellSectionPanel::lithoTrackCaption(const QString &wellId) const
{
  QString sourceMnemonic;
  for (const auto &tr : m_tpl.tracks)
    if (tr.kind == wellsection::TrackKind::Lithology) {
      sourceMnemonic = tr.sourceMnemonic;
      break;
    }
  for (const wellsection::Well &w : m_st.wells)
    if (w.id == wellId)
      return wellsectionui::lithoTrackCaptionText(w, sourceMnemonic);
  return QString();
}

// ---- 内部 ----
void WellSectionPanel::rebuildFiltered()
{
  m_st.wells = wellsection::filterTops(m_wells, m_tpl);
  wellsection::useSeismicCorrelationTops(m_st.wells,m_st.strip);
  m_st.domain = m_domain;
  m_st.offsets.clear();
  for (const auto &w : m_st.wells)
    m_st.offsets << wellsection::datumOffset(w, m_datum, m_domain);
  m_st.window = wellsection::depthWindow(m_st.wells, m_datum, m_domain);
  m_st.datum = m_datum;
  m_st.linkOverrides = m_linkOverrides;
  m_st.pathFractions = wellsection::wellPathFractions(m_st.wells);
  m_st.faultsOn = m_faultsOn;
  m_st.zoneOrder = wellsection::orderedTopNames(m_st.wells);
  m_st.tpl = m_tpl;
  if(std::any_of(m_st.wells.begin(),m_st.wells.end(),[](const auto &w){return w.correlationTops.has_value();}))
    for(auto &track:m_st.tpl.tracks)if(track.kind==wellsection::TrackKind::Zone)track.title=QObject::tr("地震层位");
  applyAgentTrackProjection(); m_st.seismicOn = m_seismicOn;
  m_st.selected = -1;
  for (int i = 0; i < m_st.wells.size(); ++i)
    if (m_st.wells[i].id == m_selectedId)
      m_st.selected = i;
  ++m_st.curveVersion; // 井集/偏移/窗口可能变 → 曲线路径重建
  ++m_st.imageVersion; // 图片道位图随井集/数据变更失效
  updateHighlight();
}

void WellSectionPanel::rebuildItems()
{
  // 井集变化才重建项；布局参数变化只走 relayout。
  for (auto *it : m_colItems)
    delete it;
  for (auto *it : m_gapItems)
    delete it;
  delete m_faultItem;
  m_faultItem = nullptr;
  m_colItems.clear();
  m_gapItems.clear();
  for (int i = 0; i < m_st.wells.size(); ++i)
  {
    auto *col = new wellsectionui::ColumnItem(&m_st, i);
    // 图片锚双击 → 意图信号出壳（编辑锚深对话框；视图不碰 catalog）。
    col->setImageActivateCallback(
        [this](const QString &wellId, const wellsection::ImageAnchor &a) {
          emit imageAnchorEditRequested(wellId, a.assetId, a.md);
        });
    m_scene->addItem(col);
    m_colItems << col;
    if (i + 1 < m_st.wells.size())
    {
      auto *gap = new wellsectionui::GapItem(&m_st, i);
      gap->setZValue(-1); // 缝内容不压列框
      // 连线拾取回调（item 非 QObject）：hover 提示进状态行、右键菜单
      // 走面板的改接路径（信号 + 持久化钩子在面板侧）。
      gap->setLinkHoverCallback(
          [this](const QString &text) {
            m_hoverText = text;
            updateStatus();
          });
      gap->setLinkMenuCallback([this](int gapIndex, const QString &top,
                                      bool connected) {
        // 菜单动作捕获井对 id（非缝号）——非模态 popup 到触发之间若发生
        // 重建，按 id 重定位目标缝，不误改别缝。
        const QString aId = m_st.wells.value(gapIndex).id;
        const QString bId = m_st.wells.value(gapIndex + 1).id;
        auto *menu = new QMenu(this);
        menu->setObjectName(QStringLiteral("wellSectionLinkMenu"));
        QAction *act = menu->addAction(
            connected ? tr("断开 %1 连线").arg(top)
                      : tr("重连 %1 连线").arg(top));
        connect(act, &QAction::triggered, this,
                [this, aId, bId, top, connected] {
                  toggleLinkForPair(aId, bId, top, !connected);
                });
        menu->setAttribute(Qt::WA_DeleteOnClose);
        // 非模态 popup（不嵌事件循环——exec 期间 rebuildItems 可能删除
        // 本 GapItem，回到已析构栈帧是 UB）。
        menu->popup(QCursor::pos());
      });
      m_scene->addItem(gap);
      m_gapItems << gap;
    }
  }
  if (!m_st.wells.isEmpty())
  {
    m_faultItem = new wellsectionui::FaultOverlayItem(&m_st);
    m_scene->addItem(m_faultItem);
  }
  applyLayout();
}

void WellSectionPanel::syncGapToolTips()
{
  // 缝 tooltip 随状态变（缝无效原因），paint 里不改 item 状态。
  for (int i = 0; i < m_gapItems.size(); ++i)
  {
    const wellsection::SeismicGap *g =
        i < m_st.strip.gaps.size() ? &m_st.strip.gaps[i] : nullptr;
    m_gapItems[i]->setToolTip(
        (m_st.seismicOn && g && !g->valid()) ? g->reason : QString());
  }
}

void WellSectionPanel::applyLayout()
{
  rebuildGapWidths(); // gapPx/井集/间距模式可能变 → 逐缝宽重算
  ++m_st.layoutVersion;
  for (auto *it : m_colItems)
    it->relayout();
  for (auto *it : m_gapItems)
    it->relayout();
  if (m_faultItem)
    m_faultItem->relayout();
  const QRectF r(0, 0, m_st.sceneWidth(), m_st.sceneHeight());
  if (m_scene->sceneRect() != r)
    m_scene->setSceneRect(r);
  syncGapToolTips();
  if (m_header)
    m_header->relayout(); // 道宽/模板可能改题注行数 → 动态版头高
}

void WellSectionPanel::updateStatus()
{
  if (!m_status)
    return;
  if (m_busy)
  {
    m_status->setText(tr("正在读取测井…"));
    m_status->setToolTip(QString());
  }
  else if (!m_hoverText.isEmpty())
    m_status->setText(m_hoverText);
  else if (!m_warnings.isEmpty())
  {
    m_status->setText(tr("%1 条提示").arg(m_warnings.size()));
    m_status->setToolTip(m_warnings.join(QLatin1Char('\n')));
  }
  else if (m_wells.isEmpty())
  {
    m_status->setText(QString());
    m_status->setToolTip(QString());
  }
  else
  {
    // 井集非空（含单井）：单井给连接提示；井距/高亮附注有 ≥2 井守卫，
    // 基准面/TVD 名录随井集走（含单井——单井 TVD 域同样如实点名无测斜/
    // 坏表井，R1-3 L5：名录不再圈在 ≥2 井分支内）。
    QString s = m_wells.size() == 1
                    ? tr("再选一口井即可连井")
                    : tr("%1 口井").arg(m_wells.size());
    if (m_datum.mode == wellsection::DatumMode::Elevation)
      s += tr(" · 海拔基准");
    else if (m_datum.mode == wellsection::DatumMode::Flatten)
      s += tr(" · 拉平于 %1").arg(m_datum.flattenTop);
    if (m_domain == wellsection::DepthDomain::TVD)
    {
      // 诚实面：坏表井不出几何（不下拽邻居——深度窗按可用井取并），无测斜
      // 井按 MD 绘制但如实点名；两类原因措辞区分。
      QStringList broken, noSurvey;
      for (const auto &w : m_st.wells)
      {
        if (w.tvdStatus() == wellsection::TvdStatus::BrokenSurvey)
          broken << w.name;
        else if (w.tvdStatus() == wellsection::TvdStatus::NoSurvey)
          noSurvey << w.name;
      }
      if (!broken.isEmpty())
        s += tr(" · TVD 不可换算（井斜表损坏）：%1").arg(broken.join(u'、'));
      if (!noSurvey.isEmpty())
        s += tr(" · TVD 不可用（无测斜，按井深绘制）：%1")
                 .arg(noSurvey.join(u'、'));
      if (broken.isEmpty() && noSurvey.isEmpty())
        s += tr(" · TVD 域");
    }
    if (m_wells.size() >= 2 &&
        m_spacing == wellsection::SpacingMode::Proportional)
    {
      const QStringList unpos =
          wellsection::unpositionedWellNames(m_st.wells, m_spacing);
      if (!unpos.isEmpty())
        s += tr(" · 未定位井 %1（不参与比例井距）").arg(unpos.join(u'、'));
    }
    if (m_wells.size() >= 2 && !highlightedFormation().isEmpty())
    {
      s += tr(" · 高亮 %1").arg(m_st.activeTop);
      if (!m_st.baseTop.isEmpty())
        s += QStringLiteral("–%1").arg(m_st.baseTop);
    }
    m_status->setText(s);
    m_status->setToolTip(QString());
  }
}

void WellSectionPanel::updateSelection(const QStringList &ids,
                                       const QString &)
{
  QString pick;
  for (const QString &id : ids)
    if (m_ids.contains(id))
    {
      pick = id;
      break;
    }
  m_selectedId = pick;
  m_st.selected = -1;
  for (int i = 0; i < m_st.wells.size(); ++i)
    if (m_st.wells[i].id == pick)
      m_st.selected = i;
  m_header->update();
  m_view->viewport()->update();
}

void WellSectionPanel::updateHighlight()
{
  const QString active =
      (m_highlightOn && m_ctx) ? m_ctx->activeHorizon() : QString();
  m_st.activeTop = active;
  m_st.baseTop = active.isEmpty() ? QString() : baseHorizonFor(active);
  for (auto *it : m_colItems)
    it->update();
  for (auto *it : m_gapItems)
    it->update();
  m_view->viewport()->update();
  updateStatus(); // 状态行带「高亮 X–Y」
}

void WellSectionPanel::clearStrip()
{
  m_st.strip = wellsection::SeismicStrip();
  ++m_st.stripVersion;
}

void WellSectionPanel::moveWell(int from, int to)
{
  if (from < 0 || from >= m_wells.size() || to < 0 || to >= m_wells.size() ||
      from == to)
    return;
  notifyAgentStructuralChange(); m_wells.move(from, to);
  m_ids.move(from, to);
  clearStrip();
  rebuildFiltered();
  applyLayout(); // 井集数量未变：不重建项
  emit wellIdsChanged(m_ids);
  if (m_seismicOn && m_wells.size() >= 2)
    emit seismicRequested();
  // 井径变了：旧投绘的 along 映射已失真——先清后按需重求。
  if (m_faultsOn) {
    setFaultTraces({}, QString());
    if (m_wells.size() >= 2)
      emit faultsRequested();
  }
}

void WellSectionPanel::removeWellAt(int index)
{
  if (index < 0 || index >= m_wells.size())
    return;
  notifyAgentStructuralChange(); m_wells.removeAt(index);
  m_ids.removeAt(index);
  clearStrip();
  rebuildFiltered();
  rebuildItems();
  m_empty->setVisible(m_wells.isEmpty() && !m_busy);
  m_header->setVisible(!m_wells.isEmpty());
  updateStatus();
  emit wellIdsChanged(m_ids);
  if (m_seismicOn && m_wells.size() >= 2)
    emit seismicRequested();
  if (m_faultsOn) {
    setFaultTraces({}, QString());
    if (m_wells.size() >= 2)
      emit faultsRequested();
  }
}

void WellSectionPanel::openWellsDialog()
{
  WellSectionWellsDialog dlg(m_choices,m_ids,m_ctx?m_ctx->selectedIds():QStringList(),this);
  connect(&dlg,&WellSectionWellsDialog::timeDepthSettingsRequested,this,&WellSectionPanel::timeDepthSettingsRequested);

  if (dlg.exec() != QDialog::Accepted)
    return;
  const QStringList ids = dlg.selectedIds();
  if (ids == m_ids)
    return;
  notifyAgentStructuralChange(); m_ids = ids;
  m_wells.clear();
  clearStrip();
  rebuildFiltered();
  rebuildItems();
  emit wellIdsChanged(m_ids);
  emit dataRequested(m_ids, m_tpl.mnemonics());
}

QStringList WellSectionPanel::generateFromSelection()
{
  if (!m_ctx)
    return {};
  const QStringList selected = m_ctx->selectedIds();
  // 平面/树选中 ∩ 可选井（保选择序）。
  QStringList usable;
  for (const QString &id : selected) {
    for (const auto &c : m_choices)
      if (c.id == id) {
        usable << id;
        break;
      }
  }
  if (usable.size() < 2)
    return {}; // 一口井不成剖面（用户可手选）
  // 井位 PCA 序（缺坐标保选序排末）。
  QVector<wellsection::Well> positioned;
  for (const auto &c : m_choices)
    if (c.hasCoordinates) {
      wellsection::Well w;
      w.id = c.id;
      w.x = c.x;
      w.y = c.y;
      positioned << w;
    }
  const QStringList ordered =
      wellsection::orderWellsByPosition(usable, positioned);
  if (ordered == m_ids)
    return ordered;
  notifyAgentStructuralChange(); m_ids = ordered;
  m_wells.clear();
  clearStrip();
  rebuildFiltered();
  rebuildItems();
  emit wellIdsChanged(m_ids);
  emit dataRequested(m_ids, m_tpl.mnemonics());
  return ordered;
}

void WellSectionPanel::openTracksDialog()
{
  WellSectionTracksDialog dlg(effectiveSectionTemplateForDialog(), m_mnemonicChoices, this);
  dlg.setTopNames(wellsection::orderedTopNames(m_wells));
  if (dlg.exec() != QDialog::Accepted)
    return;
  applyTemplateFromDialog(dlg.result());
}

void WellSectionPanel::applyThemeFromMenu(const QString &id)
{
  setThemeId(id);
  panelSettings().setValue(QStringLiteral("wellSection/theme"), m_themeId);
}

void WellSectionPanel::applySeismicCmapFromMenu(int cmap)
{
  setSeismicColorMap(cmap);
  panelSettings().setValue(QStringLiteral("wellSection/seismicCmap"),
                         m_seismicCmap);
}


QString WellSectionPanel::projectPreferenceKey(const QString &projectKey,
                                               const QString &name)
{
  if (projectKey.isEmpty() || name.isEmpty())
    return QString();
  const QString digest = QString::fromLatin1(
      QCryptographicHash::hash(projectKey.toUtf8(), QCryptographicHash::Sha1)
          .toHex());
  return QStringLiteral("wellSection/project/%1/%2").arg(digest, name);
}

QString WellSectionPanel::scopedProjectKey(const QString &name) const
{
  return projectPreferenceKey(m_projectKey, name);
}

void WellSectionPanel::writeProjectPref(const QString &name, const QVariant &value)
{
  const QString key = scopedProjectKey(name);
  if (key.isEmpty())
    return; // 无工程作用域：不把 ast-N / 层名写进全局键
  panelSettings().setValue(key, value);
}

void WellSectionPanel::loadProjectPreferences()
{
  QString tops;
  wellsection::Datum datum;
  auto spacing = wellsection::SpacingMode::Equal;
  auto domain = wellsection::DepthDomain::MD;
  wellsection::SectionTemplate tpl = wellsection::SectionTemplate::defaults();
  if (!m_projectKey.isEmpty())
  {
    QSettings s = panelSettings();
    tops = s.value(scopedProjectKey(QStringLiteral("topsSource"))).toString();
    const int mode = s.value(scopedProjectKey(QStringLiteral("datumMode")),
                             int(wellsection::DatumMode::Depth))
                         .toInt();
    datum.mode = mode == int(wellsection::DatumMode::Elevation)
                     ? wellsection::DatumMode::Elevation
                     : (mode == int(wellsection::DatumMode::Flatten)
                            ? wellsection::DatumMode::Flatten
                            : wellsection::DatumMode::Depth);
    if (datum.mode == wellsection::DatumMode::Flatten)
      datum.flattenTop =
          s.value(scopedProjectKey(QStringLiteral("datumTop"))).toString();
    spacing = s.value(scopedProjectKey(QStringLiteral("spacing")),
                      int(wellsection::SpacingMode::Equal))
                      .toInt() == int(wellsection::SpacingMode::Proportional)
                  ? wellsection::SpacingMode::Proportional
                  : wellsection::SpacingMode::Equal;
    domain = s.value(scopedProjectKey(QStringLiteral("depthDomain")),
                     int(wellsection::DepthDomain::MD))
                     .toInt() == int(wellsection::DepthDomain::TVD)
                 ? wellsection::DepthDomain::TVD
                 : wellsection::DepthDomain::MD;
    const QByteArray tj =
        s.value(scopedProjectKey(QStringLiteral("template"))).toByteArray();
    if (!tj.isEmpty())
      tpl = wellsection::SectionTemplate::fromJson(
          QJsonDocument::fromJson(tj).object());
  }
  // 程序化回灌：不发用户改动信号、不写设置（恢复路径）。
  m_topsSourceId = tops;
  if (datum != m_datum)
    setDatum(datum);
  if (spacing != m_spacing)
    setSpacingMode(spacing);
  if (domain != m_domain)
  {
    m_domain = domain;
    rebuildFiltered();
    applyLayout();
    if (m_autofit)
      fitToView();
    syncToolbarState();
  }
  if (tpl.toJson() != m_tpl.toJson())
  {
    m_tpl = tpl;
    rebuildFiltered();
    applyLayout();
    if (m_header)
      m_header->update();
  }
  syncToolbarState();
}

void WellSectionPanel::setProjectScope(const QString &projectKey)
{
  if (m_projectKey == projectKey)
    return;
  m_projectKey = projectKey;
  loadProjectPreferences();
}

void WellSectionPanel::setTopsSourceChoices(
    const QVector<TopsSourceChoice> &choices)
{
  m_topsChoices = choices;
  // 选择失效（资产删链/换工程）→ 回落默认主分层，如实不残留死 id。
  if (!m_topsSourceId.isEmpty())
  {
    bool known = false;
    for (const TopsSourceChoice &c : m_topsChoices)
      if (c.assetId == m_topsSourceId)
        known = true;
    if (!known)
    {
      setTopsSource(QString());
      writeProjectPref(QStringLiteral("topsSource"), QString());
    }
  }
  if (m_topsBtn)
    m_topsBtn->setEnabled(!m_topsChoices.isEmpty());
}

void WellSectionPanel::setTopsSource(const QString &assetId)
{
  m_topsSourceId = assetId; // 程序化：不发信号、不写设置（恢复路径）
}

void WellSectionPanel::applyTopsSourceFromMenu(const QString &assetId)
{
  if (m_topsSourceId == assetId)
    return;
  setTopsSource(assetId);
  writeProjectPref(QStringLiteral("topsSource"), m_topsSourceId);
  emit topsSourceChanged(m_topsSourceId);
}

void WellSectionPanel::applyTemplateFromDialog(
    const wellsection::SectionTemplate &t)
{
  markAgentNextTemplateUserAccepted();
  setSectionTemplate(t);
  writeProjectPref(QStringLiteral("template"),
                   QJsonDocument(m_tpl.toJson()).toJson(QJsonDocument::Compact));
}

void WellSectionPanel::syncToolbarState()
{
  if (m_seismicBtn)
  {
    m_seismicBtn->setEnabled(m_seismicAvailable);
    m_seismicBtn->setToolTip(
        m_seismicAvailable
            ? tr("井间叠加地震剖面（按时深关系自适应缩放）")
            : (m_seismicReason.isEmpty()
                   ? tr("先在「数据管理」导入带坐标的地震体")
                   : m_seismicReason));
    const QSignalBlocker b(m_seismicBtn); // 恢复态同步不触发用户路径
    m_seismicBtn->setChecked(m_seismicOn);
  }
  if (m_faultBtn)
  {
    m_faultBtn->setEnabled(m_faultsAvailable);
    m_faultBtn->setToolTip(
        !m_faultsAvailable
            ? (m_faultsReason.isEmpty() ? tr("工程内无断层解释") : m_faultsReason)
            : (m_faultStatus.isEmpty() || !m_faultsOn
                   ? tr("断层投绘（断面与剖面井径求交）")
                   : m_faultStatus));
    const QSignalBlocker b(m_faultBtn);
    m_faultBtn->setChecked(m_faultsOn);
  }
  if (m_flattenBtn)
    m_flattenBtn->setChecked(m_datum.mode != wellsection::DatumMode::Depth);
  // 垂深域动作随菜单 aboutToShow 重建（clear 会删旧动作）——按 objectName
  // 现查；菜单未开过则无该动作，跳过。
  if (m_flattenMenu)
    for (QAction *a : m_flattenMenu->actions())
      if (a->objectName() == QLatin1String("wellSectionTvdAction"))
      {
        const QSignalBlocker b(a); // 程序化同步不发 triggered
        a->setChecked(m_domain == wellsection::DepthDomain::TVD);
        break;
      }
  if (m_spacingMenu)
    for (QAction *a : m_spacingMenu->actions())
      if (a->isCheckable())
        a->setChecked((a->text() == tr("等距")) ==
                      (m_spacing == wellsection::SpacingMode::Equal));
  if (m_spacingBtn)
    m_spacingBtn->setChecked(
        m_spacing == wellsection::SpacingMode::Proportional);
  if (m_themeMenu)
    for (QAction *a : m_themeMenu->actions())
      if (a->isCheckable() && !a->data().isNull())
        a->setChecked(a->data().toString() == m_themeId);
  if (m_highlightAct)
    m_highlightAct->setChecked(m_highlightOn);
  if (m_seismicCmapMenu)
    for (QAction *a : m_seismicCmapMenu->actions())
      if (a->isCheckable() && !a->data().isNull())
        a->setChecked(a->data().toInt() == m_seismicCmap);
  if (m_cmapInvertAct)
    m_cmapInvertAct->setChecked(m_seismicCmapInvert);
}

void WellSectionPanel::ensureActiveIntervalVisible()
{
  if (m_st.activeTop.isEmpty())
    return;
  for (int i = 0; i < m_st.wells.size(); ++i)
  {
    const auto iv = wellsection::formationInterval(m_st.wells[i],
                                                   m_st.activeTop,
                                                   m_st.baseTop);
    if (!iv.valid())
      continue;
    const double y0 = m_st.yForMd(i, iv.topMd);
    const double y1 = iv.hasBase() ? m_st.yForMd(i, iv.baseMd) : y0;
    const QRectF vis =
        m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
    if (y1 < vis.top() || y0 > vis.bottom())
    {
      const double yMid = (y0 + y1) * 0.5;
      m_view->verticalScrollBar()->setValue(
          int(yMid - m_view->viewport()->height() * 0.5));
    }
    return; // 只看第一口有该层的井
  }
}
