// 层：视图
// PR-2.4：自 wellsectionpanel.cpp 析出——构造函数（工具栏/菜单装配）与
// syncToolbarState / ensureActiveIntervalVisible。方法体逐字搬迁。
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
#include "../paleofiledialog.h"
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
  m_toolBar = new QWidget(this); auto *bar = m_toolBar;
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
  m_topsBtn->setEnabled(false); m_topsBtn->setToolTip(tr("尚无其他分层资产"));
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
  PaleoTheme::styleMutedCaption(m_status);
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
    const QString path = PaleoFileDialog::getSaveFileName(this, tr("导出剖面图"), QString(),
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
  PaleoTheme::styleMutedCaption(emptyLabel);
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
    // setChecked 不发 clicked，用户路径不会重入；toggled 留给情境栏镜像。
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
