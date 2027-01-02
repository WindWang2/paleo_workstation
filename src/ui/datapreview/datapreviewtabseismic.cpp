// 层：视图
#include "services/seismicworkspacepaths.h"
#include "datapreviewtabs.h"
#include "timeslicereadcontrols.h"
#include "ui/common/fitwidth.h"
#include "datapreviewtabs_internal.h"

// 共享辅助（caption8/qssHex/SectionPanel/CurvePanel 等）来自内部头——
// 与 datapreviewtabs.cpp 用同一 using 引入，语义一致。
using namespace paleo::datapreview_detail;
#include "../paleoviewport.h"
#include "../paleotheme.h" // DESIGN.md token 出口（颜色/字阶/活体样式共用）
#include "../paleoicons.h" // 角落最大化/还原自绘图标
#include "../../domain/seismic/nicestep.h"
#include "../../domain/wellrecords.h"     // WellTopRecord/TimeDepthTable（domain 纯数据）
#include "../../domain/sectiontrace.h"    // SegyTrace/SegySectionGrid（domain 纯数据）
#include "../../services/lasdoctypes.h"              // LasCurve/LasDoc（经 services 门面，PR-3.3 不再直连 io/）
#include "../../domain/fspathutils.h"   // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）
#include "../../services/previewdoc.h"    // 唯一数据门面——解析/解码/SHA/PDF 编排全经它（W1）
#include "../../services/welllogset.h"    // 井曲线并集（综合柱状图；只读 ~C 头）
#include "../../services/paleotask.h" // PaleoTask 进度/取消（地震转码区）
#include "../seismic3d/seismic3dviewpanel.h"
#include "../seismicsection/seismicsectioncanvas.h"
#include "../wellcomposite/wellcompositepanel.h"
#include "../decorations/paleodecorations.h"
#include "previewhistogramwidget.h"
#include "previewmappage.h"
#include "previewmapstates.h"
#include "previewprofilepanel.h"
#include "previewtocpanel.h"
#include "../../qgis/factorcontour.h"
#include "../../qgis/previewrasteranalysis.h"
#include <QButtonGroup>
#include <QTimer>
#include <QSignalBlocker>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFileInfo>
#include <QHeaderView>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include "../notifications/paleonotify.h"
#include <QPainter>
#include <QPointer>
#include <QMouseEvent>
#include <QPdfDocument>
#include <QPdfView>
#include <QPixmap>
#include <QPushButton>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QToolButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QWheelEvent>
#include <cmath>
#include <limits>
#include "datapreviewtabs_internal.h"

// 方向20 轮4：buildContent 的「seismic」分支按资产类型析出到本文件。
// 共享辅助（caption8/qssHex/SectionPanel 等）已由 datapreviewtabs_internal.h 提供。
// 参数全是 buildContent 已算好的量，本函数不重算、不改语义。

namespace {
void loadModelHorizonSurfaces(seismic::SeismicTaskService *service,const QString &path,
                              QWidget *host,seismic::Seismic3DViewPanel *panel)
{
  if(!service)return;
  const QPointer<seismic::Seismic3DViewPanel> guard(panel);
  const QPointer<PaleoTask> task=service->startDataHorizonSurfaces(path,[guard](bool ok,const auto &names,const auto &grids,const auto &error){
    if(!guard)return;
    if(ok&&!grids.empty())guard->setHorizons(names,grids);
    else if(!ok)guard->showInlineWarning(error);
  });
  QObject::connect(host,&QObject::destroyed,service,[task]{if(task)task->requestCancel();});
}
void loadLegacyHorizonSurfaces(const QString &abs,seismic::Seismic3DViewPanel *panel3d)
{
    seismic::SeismicInterpretationSession session;
    if (seismic::SeismicTaskService::loadSession(abs, session, nullptr) &&
        !session.picks.isEmpty()) {
      QHash<QString, QList<seismic::SeismicPick>> byHorizon;
      for (const seismic::SeismicPick &p : session.picks)
        byHorizon[p.horizonName].append(p);
      QStringList names;
      std::vector<seismic::SeismicHorizonGrid> grids;
      for (auto it = byHorizon.constBegin(); it != byHorizon.constEnd(); ++it) {
        names << (it.key().isEmpty() ? QObject::tr("未命名层位") : it.key());
        grids.push_back(seismic::SeismicTaskService::gridPicks(it.value()));
      }
      if (!grids.empty())
        panel3d->setHorizons(names, grids);
    }
}
QWidget *makeSeismic2DTab(QWidget *parent, SectionPanel *panel, QWidget *bar, QLabel *tieCaption)
{
  auto *page = new QWidget(parent);
  page->setObjectName(QStringLiteral("seismic2DContainer"));
  auto *layout = new QVBoxLayout(page);
  const auto &theme = PaleoTheme::tokens();
  layout->setContentsMargins(theme.spacingXs, theme.spacingXs, theme.spacingXs, theme.spacingXs);
  layout->setSpacing(theme.spacingXs);
  bar->setToolTip(QObject::tr("选择测线方向与线号解码二维地震剖面"));
  layout->addWidget(new PaleoToolRow(bar, page));
  tieCaption->setVisible(!tieCaption->text().isEmpty());
  layout->addWidget(tieCaption);
  layout->addWidget(panel, 1);
  return page;
}

struct TimeSliceSettingsPopup {
  QToolButton *button = nullptr;
  QWidget *panel = nullptr;
  QHBoxLayout *readRow = nullptr;
  QHBoxLayout *transcodeRow = nullptr;
  QVBoxLayout *panelLay = nullptr;
};

TimeSliceSettingsPopup makeTimeSliceSettingsPopup(QWidget *timeBar)
{
  TimeSliceSettingsPopup out;
  const auto &theme = PaleoTheme::tokens();
  out.button = new QToolButton(timeBar);
  out.button->setObjectName(QStringLiteral("btnTimeSliceSettings"));
  out.button->setText(QObject::tr("设置"));
  out.button->setToolTip(QObject::tr("预览分辨率、读取线程数、工作区转码与后端状态"));
  out.button->setPopupMode(QToolButton::InstantPopup);

  auto *menu = new QMenu(timeBar);
  out.panel = new QWidget(menu);
  PaleoTheme::styleSurfaceContainer(out.panel, PaleoTheme::SurfaceRole::Surface);
  out.panelLay = new QVBoxLayout(out.panel);
  out.panelLay->setContentsMargins(theme.spacingSm, theme.spacingSm, theme.spacingSm, theme.spacingSm);
  out.panelLay->setSpacing(theme.spacingXs);

  out.panelLay->addWidget(caption8(QObject::tr("读取与预览"), out.panel));
  out.readRow = new QHBoxLayout();
  out.readRow->setContentsMargins(0, 0, 0, 0);
  out.readRow->setSpacing(theme.spacingXs);
  out.panelLay->addLayout(out.readRow);

  out.panelLay->addWidget(caption8(QObject::tr("工作区转码"), out.panel));
  out.transcodeRow = new QHBoxLayout();
  out.transcodeRow->setContentsMargins(0, 0, 0, 0);
  out.transcodeRow->setSpacing(theme.spacingXs);
  out.panelLay->addLayout(out.transcodeRow);

  auto *wa = new QWidgetAction(menu);
  wa->setDefaultWidget(out.panel);
  menu->addAction(wa);
  out.button->setMenu(menu);
  return out;
}

// 测线号范围：按当前模式取 survey 冻结几何；两轴都缺（无 survey 元数据，
// 导入时未冻结）时放开到 0..1000000。初始建页与模式切换处理器同走这一份
// ——回退曾只写在建页处，切模式后范围塌缩成 [0,0] 把输入锁死。
void applyLineSpinRange(QSpinBox *no, const CatalogEntity &survey, bool isInline)
{
  const double lo = isInline ? survey.inlineMin : survey.xlineMin;
  const double hi = isInline ? survey.inlineMax : survey.xlineMax;
  if (lo == 0.0 && hi == 0.0)
  {
    no->setRange(0, 1000000);
    return;
  }
  no->setRange(static_cast<int>(lo), static_cast<int>(qMax(hi, lo)));
}

void attach3dPopOutButton(QWidget *owner, seismic::Seismic3DViewPanel *panel3d,
                          const QString &assetId)
{
  auto *shotBtn = panel3d->findChild<QToolButton *>(QStringLiteral("btn3dScreenshot"));
  auto *topLay = shotBtn && shotBtn->parentWidget()
      ? qobject_cast<QHBoxLayout *>(shotBtn->parentWidget()->layout())
      : nullptr;
  if (!topLay)
    return;
  auto *btnPopOut = new QToolButton(shotBtn->parentWidget());
  btnPopOut->setObjectName(QStringLiteral("btn3dPopOutToWorkspace"));
  btnPopOut->setText(QObject::tr("独立视口 ↗"));
  btnPopOut->setToolTip(QObject::tr("在主工作区独立三维地震视口中打开，支持自由分屏与多视图联动"));
  btnPopOut->setAutoRaise(true);
  topLay->insertWidget(qMax(0, topLay->count() - 2), btnPopOut);
  QObject::connect(btnPopOut, &QToolButton::clicked, panel3d, [owner, assetId] {
    if (QWidget *win = owner->window()) {
      QMetaObject::invokeMethod(win, "openAssetWithView", Qt::QueuedConnection,
                                Q_ARG(QString, assetId),
                                Q_ARG(QString, QStringLiteral("seismic_3d")));
    }
  });
}

// 转码进度条/取消按钮接线（.sf3c 与 .sf3p 共用同一组控件）。绑定前摘掉上一
// 任务的连接——否则一次取消会同时 requestCancel 两个在途任务，先完成的
// 任务还会把另一任务的进度条与取消入口一并隐藏。可见性按在途任务计数管理
// （active 归零才隐藏）；cancel 只作用于最近一次绑定的任务（bound）。
void bindTranscodeTaskUi(QProgressBar *bar, QToolButton *cancel, PaleoTask *task,
                         const std::shared_ptr<int> &active,
                         const std::shared_ptr<QPointer<PaleoTask>> &bound)
{
  if (!task)
    return;
  if (PaleoTask *prev = bound->data())
  {
    // 只摘 changed→bar 与取消接线；finished 的计数/隐藏回调必须保留，
    // 否则双通道并发时第一路的 active 永不归零（进度条残留）。
    QObject::disconnect(prev, &PaleoTask::changed, bar, nullptr);
    QObject::disconnect(cancel, &QToolButton::clicked, prev, &PaleoTask::requestCancel);
  }
  *bound = task;
  ++(*active);
  bar->setVisible(true);
  bar->setValue(0);
  cancel->setVisible(true);
  const QPointer<PaleoTask> taskGuard(task);
  QObject::connect(task, &PaleoTask::changed, bar, [taskGuard, bar]() {
    if (taskGuard)
      bar->setValue(taskGuard->percent());
  });
  QObject::connect(cancel, &QToolButton::clicked, task, &PaleoTask::requestCancel);
  QObject::connect(task, &PaleoTask::finished, bar, [bar, cancel, active]() {
    if (--(*active) <= 0)
    {
      bar->setVisible(false);
      cancel->setVisible(false);
    }
  });
}
QString backendStatusText(const seismic::SeismicBackendStatus &s, const QString &suffix)
{
  QString name;
  if (s.backendName == QLatin1String("workspace"))
    name = QObject::tr(".sf3c 工作区");
  else if (s.backendName == QLatin1String("paged-workspace"))
    name = QObject::tr(".sf3p 分页工作区");
  else
    name = QObject::tr("直读 SEG-Y");
  QString text = QObject::tr("后端：%1%2").arg(
      name, s.fellBackToDirect ? QObject::tr("（回退直读）") : QString());
  if (s.backendName == QLatin1String("paged-workspace") && !s.quality.isEmpty())
    text += QStringLiteral(" · %1").arg(s.quality);
  if (!suffix.isEmpty())
    text += suffix;
  return text;
}

// 禁用时 tooltip 写原因；可用时保留用法说明（含续跑/重建话术）。
QString transcodeButtonTip(bool paged, bool canTranscode, bool workspaceReady, bool readOnly,
                           const QString &usageOverride = QString())
{
  const QString usage = !usageOverride.isEmpty()
      ? usageOverride
      : (paged
             ? QObject::tr("转码为 .sf3p 分页工作区并构建 L1/L2 金字塔（可续跑）；"
                           "提供瓦片渐进时间片与拖动粗/静止细的渐进 LOD。Auto 后端不自动启用，需显式选择")
             : QObject::tr("将 SEG-Y 转码为 .sf3c 分片工作区（可续跑）；转码后切片与任意剖面走随机访问后端"));
  if (canTranscode && !workspaceReady)
    return usage;
  if (readOnly)
    return QObject::tr("工程只读，不能转码");
  if (!canTranscode)
    return QObject::tr("工作区路径不可用，不能转码");
  return paged ? QObject::tr(".sf3p 分页工作区已就绪，不必再转码")
               : QObject::tr(".sf3c 工作区已就绪，不必再转码");
}

}

QWidget *DataPreviewTabs::buildSeismicContent(
    CatalogQuery cat, const CatalogAsset &asset, const CatalogVersion &v,
    const QString &abs, const QString &assetId,
    const QVector<EntityAssetLink> &links, QWidget *host, QVBoxLayout *lay)
{
  // survey 几何（导入时冻结）驱动测线选择；只解码选中的一条（§7）。
  QString surveyId;
  for (const EntityAssetLink &l : links)
    if (l.role == QLatin1String("seismic_volume"))
      surveyId = l.entityId;
  const CatalogEntity survey =
      surveyId.isEmpty() ? CatalogEntity() : cat->entityById(surveyId);

  // ---- 标定井：catalog 序第一口有目标层位分层的井 + 主 time_depth 表插值
  // + 初始测线内插——派生量全在数据门面一次算好（§3/阶段 B 口径不变）。----
  const PreviewDocService::TieMarker tie = m_doc->seismicTieMarker(assetId);
  const bool haveTieTop = tie.haveTop;
  const QString tieWellName = tie.wellName;
  const int initialInline = tie.initialInline;

  auto *bar = new QWidget(host);
  auto *barLay = new QHBoxLayout(bar);
  barLay->setContentsMargins(0, 0, 0, 0);
  barLay->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *mode = new QComboBox(bar);
  mode->setObjectName(QStringLiteral("lineMode"));
  mode->setAccessibleName(tr("测线"));
  mode->addItem(tr("纵测线"), QStringLiteral("inline"));
  mode->addItem(tr("横测线"), QStringLiteral("crossline"));
  auto *no = new QSpinBox(bar);
  no->setObjectName(QStringLiteral("lineSpin"));
  no->setAccessibleName(tr("测线号"));
  applyLineSpinRange(no, survey, /*isInline=*/true); // 初始页 = 纵测线
  if (initialInline >= 0)
    no->setValue(initialInline);
  auto *panel = new SectionPanel(host);
  auto *tieCaption = caption8(QString(), host);
  tieCaption->setObjectName(QStringLiteral("tieLabel"));
  if (haveTieTop)
  {
    // 标定写「A1 D61」和时间，或「无时深表」「超出时深表」「时深表无序」之一。
    if (tie.ok)
      tieCaption->setText(
          tr("%1 %2 · %3 ms").arg(tieWellName, tie.horizon).arg(tie.timeMs, 0, 'f', 1));
    else
      tieCaption->setText(
          tr("%1 %2 · %3").arg(tieWellName, tie.horizon, tie.statusText));
  }
  const auto decode = [this, assetId, abs, v, mode, no, panel, tieCaption]() {
    panel->clearImage(); // 换测线先清掉上一张剖面（§4）
    const QString idxTip = tr("正在建立道索引");
    mode->setEnabled(false);
    no->setEnabled(false);
    mode->setToolTip(idxTip);
    no->setToolTip(idxTip);
    const bool isInline = mode->currentData().toString() == QLatin1String("inline");
    const int lineNo = no->value();

    // D1/T23：读者缓存/世代号/协作取消/SHA 复验/下游标过时全在门面——
    // 这里只挂起控件组（结果信号回来按 assetId 找回控件贴图）。
    SectionPending pend;
    pend.panel = panel;
    pend.mode = mode;
    pend.spin = no;
    pend.tieCaption = tieCaption;
    pend.tieText = tieCaption->text();
    pend.expectedIsInline = isInline; pend.expectedLineNo = lineNo; // A-W2 认领键
    const PreviewDocService::TieMarker tieNow = m_doc->seismicTieMarker(assetId);
    pend.hasTie = tieNow.haveTop && tieNow.ok;
    pend.tieMs = tieNow.timeMs;
    m_pendingSection[assetId] = pend;
    m_doc->requestSection(assetId,v.id,abs,v.managed,v.sha256,isInline,lineNo,this,navigationShaPolicy()); // I4：typed 导航栈内按 per-request SHA 策略
  };

  connect(mode, &QComboBox::currentIndexChanged, host, [mode, no, survey, decode]() {
    applyLineSpinRange(no, survey, mode->currentData().toString() == QLatin1String("inline"));
    decode();
  });
  connect(no, &QSpinBox::valueChanged, host, decode);
  decode();
  barLay->addWidget(mode);
  barLay->addWidget(no);
  barLay->addWidget(panel->createDisplayControls(bar));
  if (initialInline >= 0)
    barLay->addWidget(caption8(tr("%1 所在测线").arg(tieWellName), bar)); // §4 旁注
  barLay->addStretch(1);
  auto *modeTabs = new QTabWidget(host);
  modeTabs->setObjectName(QStringLiteral("seismicSubTabs"));
  // 普通页签选中 = 深字 + 加粗（同预览主标签栏范式），不用 primary 蓝字。
  PaleoTheme::applyThemedStyleSheet(modeTabs, [] {
    const PaleoTheme::ThemeTokens &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
        "QTabWidget::pane { border: 1px solid %1; background: %2; }"
        "QTabBar::tab { background: %3; color: %4; padding: {spacing.xs}px {spacing.md}px; border: 1px solid %1; border-bottom: none; }"
        "QTabBar::tab:selected { background: %2; color: %5; font-weight: 600; }"))
        .arg(qssHex(t.border), qssHex(t.surface), qssHex(t.surfaceAlt),
             qssHex(t.textMuted), qssHex(t.text));
  });

  // 1. 二维测线 (2D)
  auto *w2d = makeSeismic2DTab(modeTabs, panel, bar, tieCaption);
  modeTabs->addTab(w2d, tr("二维测线 (2D)"));

  // 2. 三维立体 (3D)
  auto *panel3d = new seismic::Seismic3DViewPanel(modeTabs);
  panel3d->setTimeOriginMs(survey.startTimeMs); panel3d->setProperty("fullPrecisionAfterIndex", true); panel3d->setObjectName(QStringLiteral("seismic3DPanel"));
  attach3dPopOutButton(this, panel3d, assetId);
  modeTabs->addTab(panel3d, tr("三维立体 (3D)"));

  // D3.2：三维切片拖动/剖面条联动 2D——只拨同页 2D 测线控件（控件自己的
  // decode 链换测线）。不开新标签、不切回 2D 子页签。
  connect(panel3d, &seismic::Seismic3DViewPanel::inlineChanged,
          panel3d, [mode, no](int inlineNo) {
    const int want = mode->findData(QStringLiteral("inline"));
    if (want >= 0 && mode->currentIndex() != want)
      mode->setCurrentIndex(want);
    if (no->value() != inlineNo)
      no->setValue(inlineNo);
  });
  connect(panel3d, &seismic::Seismic3DViewPanel::crosslineChanged,
          panel3d, [mode, no](int xlineNo) {
    const int want = mode->findData(QStringLiteral("crossline"));
    if (want >= 0 && mode->currentIndex() != want)
      mode->setCurrentIndex(want);
    if (no->value() != xlineNo)
      no->setValue(xlineNo);
  });

  // ---- 引擎通道状态（先于转码区声明）：两段式体加载 + 显式 .sf3p 通道 ----
  auto sharedVol = std::make_shared<std::shared_ptr<seismic::SgyVolume>>();
  const auto workspace = seismic::workspaceLocations(cat->projectDir(), v.id, abs, &survey);
  const bool canTranscode = !cat->refusesWrites() && !workspace.chunkBase.isEmpty() && !workspace.pagedFile.isEmpty();
  auto sharedPaged = std::make_shared<QString>(workspace.readyPaged);
  auto sharedChunk = std::make_shared<QString>(workspace.readyChunk);
  panel3d->setChunkWorkspace(*sharedChunk);

  // 3. 水平时间切片剖面 (Time Slice)
  auto *wTime = new QWidget(modeTabs);
  wTime->setObjectName(QStringLiteral("seismicTimeSliceContainer"));
  auto *layTime = new QVBoxLayout(wTime);
  layTime->setContentsMargins(PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs);
  layTime->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *timeBar = new QWidget(wTime);
  auto *timeBarLay = new QHBoxLayout(timeBar);
  timeBarLay->setContentsMargins(0, 0, 0, 0);
  timeBarLay->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *lblTimeIndex = new QLabel(tr("时间:"), timeBar);
  {
    QFont f = lblTimeIndex->font();
    f.setPointSize(PaleoTheme::tokens().labelPt);
    lblTimeIndex->setFont(f);
  }
  PaleoTheme::styleMutedCaption(lblTimeIndex);
  timeBarLay->addWidget(lblTimeIndex);

  auto *sliderTime = new QSlider(Qt::Horizontal, timeBar);
  sliderTime->setObjectName(QStringLiteral("timeSliceSlider"));
  paleo::ui::fitWidthAtLeast(sliderTime, 160);
  sliderTime->setMaximumWidth(360);
  timeBarLay->addWidget(sliderTime, 1);

  QFont mono8 = PaleoTheme::monoFont();
  mono8.setPointSize(PaleoTheme::tokens().labelPt);

  auto *spinTime = new QSpinBox(timeBar);
  spinTime->setObjectName(QStringLiteral("timeSliceSpin"));
  spinTime->setFont(mono8);
  paleo::ui::fitWidthAtLeast(spinTime, 64);
  timeBarLay->addWidget(spinTime);

  // 时间读数：mono 数字面 + 正文色（数值读数不是装饰蓝的三许可用途）。
  auto *lblTimeMs = new QLabel(QStringLiteral("0.0 ms"), timeBar);
  lblTimeMs->setObjectName(QStringLiteral("timeSliceMsLabel"));
  lblTimeMs->setFont(mono8);
  PaleoTheme::styleTextRole(lblTimeMs, PaleoTheme::TextRole::Normal);
  lblTimeMs->setFixedWidth(lblTimeMs->fontMetrics().horizontalAdvance(QStringLiteral("99999.9 ms")) + lblTimeMs->fontMetrics().averageCharWidth()); // #881
  timeBarLay->addWidget(lblTimeMs);

  const TimeSliceSettingsPopup timeSettings = makeTimeSliceSettingsPopup(timeBar);
  const auto timeControls = paleo::ui::makeTimeSliceReadControls(timeSettings.panel, timeSettings.readRow);

  // 时间片/转码区按钮统一走一份活体样式（原 8.5pt + 浅色字面量收口）。
  PaleoTheme::applyThemedStyleSheet(timeBar, [] {
    const PaleoTheme::ThemeTokens &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
        "QToolButton { background: transparent; border: 1px solid %1;"
        " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.sm}px; font-size: {typography.label}pt; color: %2; }"
        "QToolButton:hover { background: %3; border-color: %4; }"
        "QToolButton:disabled { color: %4; }"))
        .arg(qssHex(t.border), qssHex(t.text), qssHex(t.surfaceAltRaised),
             qssHex(t.textDisabled));
  });

  auto *btnFitTime = new QToolButton(timeBar);
  btnFitTime->setText(tr("适应窗口"));
  timeBarLay->addWidget(btnFitTime);
  timeBarLay->addWidget(timeSettings.button);

  // 转码区（.sf3c/.sf3p）收进「设置 ▾」弹出面板，进度与取消仅在运行时显示于主栏。
  auto *btnTranscode = new QToolButton(timeSettings.panel);
  btnTranscode->setText(tr("转码工作区 (.sf3c)"));
  btnTranscode->setToolTip(transcodeButtonTip(false, canTranscode, !workspace.readyChunk.isEmpty(), cat->refusesWrites()));
  btnTranscode->setEnabled(canTranscode && workspace.readyChunk.isEmpty());
  // D1.2/D1.6：断点探测——半成品给「继续转码」入口，旧版/损坏给「重建」提示
  if (auto *probeSvc = (m_doc ? m_doc->seismicTaskService() : nullptr))
  {
    const seismic::SeismicWorkspaceProbe wp = probeSvc->probeWorkspace(workspace.chunkBase);
    if (wp.exists && wp.readable && !wp.complete)
    {
      btnTranscode->setEnabled(canTranscode && workspace.readyChunk.isEmpty());
      btnTranscode->setText(tr("继续转码 (.sf3c)"));
      btnTranscode->setToolTip(transcodeButtonTip(false, canTranscode, !workspace.readyChunk.isEmpty(), cat->refusesWrites(),
          tr("检测到未完成的 .sf3c 工作区（%1）。点击继续，已写分片自动跳过").arg(wp.stateText())));
    }
    else if (wp.exists && !wp.readable)
    {
      btnTranscode->setEnabled(canTranscode && workspace.readyChunk.isEmpty());
      btnTranscode->setText(tr("重建工作区 (.sf3c)"));
      btnTranscode->setToolTip(transcodeButtonTip(false, canTranscode, !workspace.readyChunk.isEmpty(), cat->refusesWrites(),
          tr("现有 .sf3c 工作区不可读（%1，格式版本 v%2）。再次转码将自动重建")
              .arg(wp.error.isEmpty() ? tr("格式不支持") : wp.error).arg(wp.formatVersion)));
    }
  }
  timeSettings.transcodeRow->addWidget(btnTranscode);

  auto *btnPagedTranscode = new QToolButton(timeSettings.panel);
  btnPagedTranscode->setObjectName(QStringLiteral("btnPagedTranscode"));
  btnPagedTranscode->setText(tr("转码分页工作区 (.sf3p)"));
  btnPagedTranscode->setToolTip(transcodeButtonTip(true, canTranscode, !workspace.readyPaged.isEmpty(),
                                                   cat->refusesWrites()));
  const QString pagedPathForButtons = workspace.pagedFile;
  btnPagedTranscode->setEnabled(canTranscode && workspace.readyPaged.isEmpty());
  if (auto *probeSvc = (m_doc ? m_doc->seismicTaskService() : nullptr))
  {
    const seismic::SeismicWorkspaceProbe pp = probeSvc->probePagedWorkspace(pagedPathForButtons);
    if (pp.exists && !pp.complete)
    {
      btnPagedTranscode->setEnabled(canTranscode && workspace.readyPaged.isEmpty());
      btnPagedTranscode->setText(tr("继续转码 (.sf3p)"));
      btnPagedTranscode->setToolTip(transcodeButtonTip(true, canTranscode, !workspace.readyPaged.isEmpty(), cat->refusesWrites(),
          tr("检测到未完成的 .sf3p 分页工作区（%1）。点击继续，已完成页自动跳过").arg(pp.stateText())));
    }
  }
  timeSettings.transcodeRow->addWidget(btnPagedTranscode);

  auto *transcodeProgress = new QProgressBar(timeBar);
  transcodeProgress->setObjectName(QStringLiteral("transcodeProgress"));
  transcodeProgress->setFixedWidth(transcodeProgress->fontMetrics().averageCharWidth() * 20); // #881
  transcodeProgress->setRange(0, 100);
  transcodeProgress->setVisible(false);
  timeBarLay->addWidget(transcodeProgress);

  auto *btnCancelTranscode = new QToolButton(timeBar);
  btnCancelTranscode->setObjectName(QStringLiteral("btnCancelTranscode"));
  btnCancelTranscode->setText(tr("取消"));
  btnCancelTranscode->setVisible(false);
  timeBarLay->addWidget(btnCancelTranscode);

  auto *backendLabel = new QLabel(timeSettings.panel);
  backendLabel->setObjectName(QStringLiteral("seismicBackendLabel"));
  backendLabel->setFont(mono8);
  PaleoTheme::styleMutedCaption(backendLabel);
  timeSettings.panelLay->addWidget(backendLabel);

  // 后端状态探测（转码完成后的「热切换」提示；Auto 只认 .sf3c 伴生）
  const auto refreshBackendStatus = [this, abs, backendLabel, sharedChunk, sharedPaged](const QString &suffix = QString()) {
    auto *svc = (m_doc ? m_doc->seismicTaskService() : nullptr);
    if (!svc)
      return;
    const QPointer<QLabel> labelGuard(backendLabel);
    const QString source = !sharedPaged->isEmpty() ? *sharedPaged : (sharedChunk->isEmpty() ? abs : *sharedChunk);
    svc->startBackendProbe(source, [labelGuard, suffix](bool ok, const seismic::SeismicBackendStatus &s, const QString &) {
      if (!labelGuard)
        return;
      if (!ok)
      {
        labelGuard->setText(QObject::tr("后端：探测失败"));
        return;
      }
      labelGuard->setText(backendStatusText(s, suffix));
    });
  };

  // 转码任务的进度条/取消接线（两通道共用同一组控件；实现见匿名命名空间的
  // bindTranscodeTaskUi——绑定前摘旧连接 + 在途任务计数管可见性）。
  const auto activeTasks = std::make_shared<int>(0);
  const auto boundTask = std::make_shared<QPointer<PaleoTask>>();
  const auto bindTranscodeTask = [transcodeProgress, btnCancelTranscode, activeTasks,
                                  boundTask](PaleoTask *task) {
    bindTranscodeTaskUi(transcodeProgress, btnCancelTranscode, task, activeTasks, boundTask);
  };

  connect(btnTranscode, &QToolButton::clicked, host, [this, host, abs, workspace, sharedChunk, panel3d, btnTranscode, bindTranscodeTask, refreshBackendStatus]() {
    if (auto *m = qobject_cast<QMenu *>(btnTranscode->window())) m->close();
    auto *svc = (m_doc ? m_doc->seismicTaskService() : nullptr);
    if (!svc) return;
    // D1.2：点击时重新探测——续跑/新建/重建三种话术
    const seismic::SeismicWorkspaceProbe wp = svc->probeWorkspace(workspace.chunkBase);
    QString questionText;
    if (wp.exists && wp.readable && !wp.complete)
      questionText = tr("检测到未完成的 .sf3c 工作区（%1）。\n继续转码（已写分片自动跳过）？")
                         .arg(wp.stateText());
    else if (wp.exists && !wp.readable)
      questionText = tr("现有 .sf3c 工作区不可读（%1）。\n重新转码将自动重建，继续？")
                         .arg(wp.error.isEmpty() ? tr("格式版本不支持") : wp.error);
    else
      questionText = tr("将 %1 转码为 .sf3c 分片工作区（体积与源文件同量级）。\n"
                        "过程可取消并续跑；完成后切片与任意剖面走随机访问后端。")
                         .arg(QFileInfo(abs).fileName());
    if (!PaleoNotify::ask(host, tr("转码地震工作区"), questionText))
      return;
    if (!workspace.prepareOutput()) { PaleoNotify::warning(host, tr("地震转码"), tr("无法创建工程工作区")); return; }
    btnTranscode->setEnabled(false);
    btnTranscode->setText(tr("转码中…（可取消）"));
    const QPointer<QToolButton> guard(btnTranscode);
    PaleoTask *task = svc->startWorkspaceTranscodeDetailed(
        abs, workspace.chunkBase,
        [guard, refreshBackendStatus, sharedChunk, workspace, panel3d](bool ok, const QString &, const QString &err) {
      if (!guard)
        return;
      if (ok)
      {
        *sharedChunk = workspace.chunkMeta;
        panel3d->setChunkWorkspace(*sharedChunk);
        guard->setText(QObject::tr("工作区已就绪"));
        guard->setEnabled(false);
        refreshBackendStatus(QObject::tr("（已热切换）"));
      }
      else
      {
        // D1.2：取消/失败后若留有半成品，入口变「继续转码」
        guard->setText(QObject::tr("继续转码 (.sf3c)"));
        guard->setEnabled(true);
        if (!err.isEmpty())
          PaleoNotify::warning(guard, QObject::tr("转码未完成"), err);
      }
    },
        [guard](const seismic::SeismicTranscodeReport &report) {
      if (!guard)
        return;
      // D1.4：质量报告挂按钮 tooltip（道数/覆盖率/丢弃率/值域）
      guard->setToolTip(report.ok ? QObject::tr(".sf3c 工作区已就绪，不必再转码") : report.summaryLine());
      if (report.ok)
        PaleoNotify::information(guard, QObject::tr("转码完成"), report.summaryLine());
      else if (report.damagedTraces > 0)
        PaleoNotify::warning(guard, QObject::tr("转码包含坏道"),
                             QObject::tr("损坏源道 %1 条已跳过（NaN 填充），如 %2…")
                                 .arg(report.damagedTraces)
                                 .arg(report.damagedSample.isEmpty() ? QString() : report.damagedSample.first()));
    });
    bindTranscodeTask(task);
  });

  connect(btnPagedTranscode, &QToolButton::clicked, host,
          [this, host, abs, workspace, pagedPathForButtons, btnPagedTranscode, bindTranscodeTask, refreshBackendStatus,
           sharedPaged, panel3d, sharedVol]() {
    if (auto *m = qobject_cast<QMenu *>(btnPagedTranscode->window())) m->close();
    auto *svc = (m_doc ? m_doc->seismicTaskService() : nullptr);
    if (!svc) return;
    // D1.2：点击时重新探测（.partial 半成品 → 续跑话术）
    const seismic::SeismicWorkspaceProbe pp = svc->probePagedWorkspace(pagedPathForButtons);
    QString pagedQuestion;
    if (pp.exists && !pp.complete)
      pagedQuestion = tr("检测到未完成的 .sf3p 分页工作区（%1）。\n继续转码（已完成页自动跳过）？")
                          .arg(pp.stateText());
    else
      pagedQuestion = tr("将 %1 转码为 .sf3p 分页工作区并按体量自适应构建金字塔\n"
                         "（含瓦片渐进时间片与渐进 LOD；体积与源文件同量级）。\n"
                         "过程可取消并续跑。")
                          .arg(QFileInfo(abs).fileName());
    if (!PaleoNotify::ask(host, tr("转码分页工作区"), pagedQuestion))
      return;
    if (!workspace.prepareOutput()) { PaleoNotify::warning(host, tr("地震转码"), tr("无法创建工程工作区")); return; }
    btnPagedTranscode->setEnabled(false);
    btnPagedTranscode->setText(tr("转码中…（可取消）"));
    const QPointer<QToolButton> guard(btnPagedTranscode);
    PaleoTask *task = svc->startPagedTranscodeDetailed(
        abs, pagedPathForButtons, /*buildLod=*/true,
        [guard, refreshBackendStatus, sharedPaged, panel3d, sharedVol,
         pagedPathForButtons](bool ok, const QString &, const QString &err) {
      if (!guard)
        return;
      if (ok)
      {
        guard->setText(QObject::tr("分页工作区已就绪"));
        guard->setEnabled(false);
        // 热切换：启用显式 .sf3p 通道（瓦片时间片 + 3D 渐进 LOD）
        *sharedPaged = pagedPathForButtons;
        if (*sharedVol != nullptr)
          panel3d->setPagedWorkspace(*sharedPaged);
        refreshBackendStatus(QObject::tr("（已热切换）"));
      }
      else
      {
        guard->setText(QObject::tr("继续转码 (.sf3p)"));
        guard->setEnabled(true);
        if (!err.isEmpty())
          PaleoNotify::warning(guard, QObject::tr("分页转码未完成"), err);
      }
    },
        [guard](const seismic::SeismicTranscodeReport &report) {
      if (!guard)
        return;
      guard->setToolTip(report.ok ? QObject::tr(".sf3p 分页工作区已就绪，不必再转码") : report.summaryLine());
      if (report.ok)
        PaleoNotify::information(guard, QObject::tr("分页转码完成"), report.summaryLine());
    });
    bindTranscodeTask(task);
  });
  refreshBackendStatus();

  timeBarLay->addStretch(1);
  layTime->addWidget(new PaleoToolRow(timeBar, wTime));

  auto *timeCanvas = new seismic::SeismicSectionCanvas(wTime);
  timeCanvas->setObjectName(QStringLiteral("timeSliceCanvas"));
  timeCanvas->setColorMap(seismic::SectionColorMapType::RedWhiteBlue);
  timeCanvas->setGain(1.2f);
  timeCanvas->setContrast(1.3f);
  layTime->addWidget(timeCanvas, 1);

  connect(btnFitTime, &QToolButton::clicked, timeCanvas, &seismic::SeismicSectionCanvas::fitToWindow);

  modeTabs->addTab(wTime, tr("水平时间切片 (Time Slice)"));

  // ---- 两段式秒开（主线1）：QuickOpen 秒级预览 → 后台体加载换装 ----
  auto *quickInfo = new QLabel(host);
  quickInfo->setObjectName(QStringLiteral("seismicQuickInfo"));
  quickInfo->setFont(mono8);
  PaleoTheme::styleMutedCaption(quickInfo);
  quickInfo->setVisible(false);

  const QPointer<QLabel> quickInfoGuard(quickInfo);
  const QPointer<seismic::Seismic3DViewPanel> panel3dGuard(panel3d);

  // 体就绪后的统一换装（两段共用；只装一次）
  const auto finishVolumeSetup = [panel3dGuard](const std::shared_ptr<seismic::SgyVolume> &vol) {
    if (!panel3dGuard || !vol)
      return;
    if (panel3dGuard->viewport())
    {
      panel3dGuard->viewport()->setPresetView(seismic::SeismicCameraController::PresetView::Isometric);
      panel3dGuard->viewport()->fitToBounds();
    }


  };

  const auto installVolume = [sharedVol, sharedPaged, panel3dGuard, finishVolumeSetup](
                                 const std::shared_ptr<seismic::SgyVolume> &vol) {
    // #280（UIV-02）：标签页可能已被关闭、3D 面板已销毁——守卫先于一切
    // 解引用，且在写 sharedVol 之前（没地方装的结果不占位）。
    if (!panel3dGuard || !vol || (*sharedVol && !(*sharedVol)->IsRuleBased()))
      return;
    const bool promoted=*sharedVol && panel3dGuard->promoteIndexedVolume(vol);
    *sharedVol = vol;
    if(promoted)return;
    // paged 通道先于 volume：初始三槽切片请求即带 LOD 映射（从最粗层起步）
    if (!sharedPaged->isEmpty())
      panel3dGuard->setPagedWorkspace(*sharedPaged);
    panel3dGuard->setVolume(vol);
    finishVolumeSetup(vol);
  };

  const auto ensureVolumeLoaded = [this, abs, sharedVol, panel3dGuard, quickInfoGuard, installVolume, host]() {
    if (!panel3dGuard || panel3dGuard->property("paleo.volumeLoading").toBool() ||
        (*sharedVol && !(*sharedVol)->IsRuleBased()) || abs.isEmpty() || !QFile::exists(abs))
      return;
    auto *svc = (m_doc ? m_doc->seismicTaskService() : nullptr);
    if (svc)
      panel3dGuard->setTaskService(svc);
    loadModelHorizonSurfaces(svc,abs,host,panel3dGuard);
    loadLegacyHorizonSurfaces(abs,panel3dGuard);

    if (!svc)
    {
      // 无任务服务（小夹具测试环境）：保留同步加载路径
      auto vol = std::make_shared<seismic::SgyVolume>();
      std::string volErr;
      if (vol->Load(paleo::toFsPath(abs), volErr))
        installVolume(vol);
      return;
    }

    // 第一段：QuickOpen 秒级首屏（网格/角点/中央测线真振幅缩略）
    svc->startQuickOpen(abs, 128, [quickInfoGuard, sharedVol, installVolume](bool ok, const seismic::SeismicQuickPreview &p) {
      if (!quickInfoGuard || (*sharedVol && !(*sharedVol)->IsRuleBased()))
        return;
      if (!ok)
      {
        quickInfoGuard->setText(QObject::tr("秒开失败：%1").arg(p.error));
        quickInfoGuard->setVisible(true);
        return;
      }
      QString text;
      if (p.ruleVerified)
      {
        text = QObject::tr("秒开 %1 ms · IL %2–%3 · XL %4–%5 · %6 道 × %7 样点 · 预览 IL %8")
                   .arg(p.totalMs, 0, 'f', 0)
                   .arg(p.inlineMin).arg(p.inlineMax)
                   .arg(p.xlineMin).arg(p.xlineMax)
                   .arg(p.traceCount).arg(p.sampleCount)
                   .arg(p.previewInline);
      }
      else
      {
        text = QObject::tr("秒开 %1 ms · %2").arg(p.totalMs, 0, 'f', 0).arg(p.summary);
      }
      if(p.ruleVerified)text+=QObject::tr(" · 3D 粗预览，后台建立完整索引");
      quickInfoGuard->setText(text);
      quickInfoGuard->setVisible(true);

      // 快速规则快照只用于 3D 浏览；普通 2D 剖面一律由 Data_service 获取。
      if(p.ruleVerified&&p.volume)installVolume(p.volume);
    });

    // 完整道头索引只为已打开的 3D 视图建立。
    panel3dGuard->setProperty("paleo.volumeLoading",true);
    if (PaleoTask *volTask = svc->startVolumeLoad(
            abs, [quickInfoGuard, panel3dGuard, installVolume](
                     bool ok, std::shared_ptr<seismic::SgyVolume> vol, const QString &err) {
              if (panel3dGuard) panel3dGuard->setProperty("paleo.volumeLoading",false);
              if (ok)
              {
                if (panel3dGuard)installVolume(vol);
                if(quickInfoGuard){quickInfoGuard->setText(QObject::tr("索引已就绪 · 三维预览 / 二维完整分辨率"));quickInfoGuard->setVisible(true);}
                return;
              }
              if (quickInfoGuard && !err.isEmpty())
              {
                quickInfoGuard->setText(QObject::tr("体加载失败：%1").arg(err));
                quickInfoGuard->setVisible(true);
              }
            });
        volTask)
    {
      // #280：关标签 → 页销毁即取消在途体加载（大体积不白跑）；任务终态
      // 回收（deleteLater）由 QPointer 兜底。
      const QPointer<PaleoTask> volTaskGuard(volTask);
      QObject::connect(host, &QObject::destroyed, svc, [volTaskGuard] {
        if (volTaskGuard)
          volTaskGuard->requestCancel();
      });
    }
  };

  // 2D 时间片独立查询 Data_service，不等待、不读取 3D 的索引或分页工作区。
  auto *sliceDebounce=new QTimer(host);sliceDebounce->setSingleShot(true);sliceDebounce->setInterval(120);
  auto pendingIdx=std::make_shared<int>(-1);
  auto nativeInfo=std::make_shared<seismic::SeismicNativeInfo>();
  auto nativeRead=std::make_shared<QPointer<PaleoTask>>();
  auto nativeGeneration=std::make_shared<quint64>(0);
  const QPointer<seismic::SeismicSectionCanvas> nativeCanvas(timeCanvas);
  const auto requestTimeSlice=[this,abs,nativeInfo,nativeRead,nativeCanvas,lblTimeMs,pendingIdx,nativeGeneration,modeTabs,timeControls](int index){
    if(!nativeCanvas||modeTabs->currentIndex()!=2||index<0||index>=nativeInfo->sampleCount)return;
    const auto generation=++(*nativeGeneration);
    if(*nativeRead)(*nativeRead)->requestCancel();
    const double ms=nativeInfo->firstTimeMs+index*nativeInfo->sampleIntervalMs;
    lblTimeMs->setText(QStringLiteral("%1 ms").arg(ms,0,'f',1));
    auto* service=m_doc?m_doc->seismicTaskService():nullptr;
    if(!service){nativeCanvas->setNoDataReason(tr("后台地震服务未连接"));return;}connectTiledTileRoute(service);
    const int limit=timeControls.resolution->currentData().toInt();
    registerTiledTarget(nativeCanvas,abs,index,generation);nativeCanvas->beginTimeSliceTiled(limit?qMin(limit,nativeInfo->xlineCount):nativeInfo->xlineCount,limit?qMin(limit,nativeInfo->inlineCount):nativeInfo->inlineCount,ms,nativeInfo->inlineMin,nativeInfo->inlineMax,nativeInfo->xlineMin,nativeInfo->xlineMax);
    const auto apply=[this,nativeCanvas,nativeInfo,pendingIdx,index,ms,nativeGeneration,generation](bool ok,std::shared_ptr<const seismic::SgySliceImage> image,const QString& error){
      if(!nativeCanvas||*pendingIdx!=index||*nativeGeneration!=generation)return;unregisterTiledTarget(nativeCanvas);
      if(!ok||!image){nativeCanvas->clearData();nativeCanvas->setNoDataReason(QObject::tr("时间切片获取失败\n%1").arg(error));return;}nativeCanvas->finishTimeSliceTiled(*image);};
    *nativeRead=service->startDataSlice(abs,seismic::SgySliceType::Time,index,apply,generation,limit,timeControls.workers->currentData().toInt());
  };
  for(auto *choice:{timeControls.resolution,timeControls.workers})connect(choice,&QComboBox::currentIndexChanged,host,[requestTimeSlice,pendingIdx]{requestTimeSlice(*pendingIdx);});
  connect(host,&QObject::destroyed,this,[nativeRead]{if(*nativeRead)(*nativeRead)->requestCancel();});
  connect(sliceDebounce,&QTimer::timeout,host,[pendingIdx,requestTimeSlice]{if(*pendingIdx>=0)requestTimeSlice(*pendingIdx);});
  const auto updateTimeSlice = [pendingIdx, sliceDebounce,modeTabs](int sampleIndex) {
    *pendingIdx = sampleIndex;
    if(modeTabs->currentIndex()==2)sliceDebounce->start();
  };

  connect(sliderTime, &QSlider::valueChanged, host, [spinTime, updateTimeSlice](int val) {
    spinTime->blockSignals(true);
    spinTime->setValue(val);
    spinTime->blockSignals(false);
    updateTimeSlice(val);
  });

  connect(spinTime, QOverload<int>::of(&QSpinBox::valueChanged), host, [sliderTime, updateTimeSlice](int val) {
    sliderTime->blockSignals(true);
    sliderTime->setValue(val);
    sliderTime->blockSignals(false);
    updateTimeSlice(val);
  });

  if(auto* service=m_doc?m_doc->seismicTaskService():nullptr) {
    const QPointer<QSlider> slider(sliderTime);const QPointer<QSpinBox> spin(spinTime);
    const QPointer<PaleoTask> infoTask=service->startDataInfo(abs,[nativeCanvas,nativeInfo,slider,spin,updateTimeSlice](bool ok,const seismic::SeismicNativeInfo& info,const QString& error){
      if(!nativeCanvas||!slider||!spin)return;
      if(!ok){nativeCanvas->setNoDataReason(QObject::tr("地震元数据查询失败\n%1").arg(error));return;}
      *nativeInfo=info;QSignalBlocker a(slider),b(spin);slider->setRange(0,qMax(0,info.sampleCount-1));spin->setRange(0,qMax(0,info.sampleCount-1));
      const int mid=qMax(0,info.sampleCount-1)/2;slider->setValue(mid);spin->setValue(mid);updateTimeSlice(mid);
    });
    connect(host,&QObject::destroyed,service,[infoTask]{if(infoTask)infoTask->requestCancel();});
  }
  connect(modeTabs, &QTabWidget::currentChanged, host, [this,ensureVolumeLoaded, panel3d, timeCanvas, updateTimeSlice, sliderTime,nativeRead,nativeGeneration,sliceDebounce](int idx) {
    if(idx!=2){sliceDebounce->stop();++*nativeGeneration;unregisterTiledTarget(timeCanvas);if(*nativeRead)(*nativeRead)->requestCancel();}
    if (idx == 1)
    {
      ensureVolumeLoaded();
      if (panel3d->viewport())
      {
        panel3d->viewport()->fitToBounds();
        panel3d->viewport()->update();
      }
    }
    else if (idx == 2)
    {
      updateTimeSlice(sliderTime->value());
      QTimer::singleShot(20, timeCanvas, [timeCanvas]() {
        timeCanvas->fitToWindow();
      });
    }
  });

  lay->addWidget(quickInfo);
  lay->addWidget(modeTabs, 1);
  return host;
}
