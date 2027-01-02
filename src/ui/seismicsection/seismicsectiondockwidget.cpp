// 层：视图
// 方向 65：剖面 dock 主体 TU——构造/析构（在途任务取消）+ IL/XL/Time 切片
// 导航与异步提取 + 任意线提取。世代号 + 请求号双守卫、QPointer 迟到回调守卫
// 是 seismic-runtime-closure 建立的红线，逐条原样保留（tst_seismic_sectionui）。
#include <QApplication>
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "linkage/viewlinkagehub.h"
#include "ui/host/ipaleoview.h"
#include "ui/seismicsection/inversionpanel.h"
#include "ui/seismicsection/seismicattrpanel.h"

#include <QComboBox>
#include "../paleofiledialog.h"
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QProgressBar>
#include <QSlider>
#include "../notifications/paleonotify.h"
#include <QSpinBox>

#include "ui/seismicsection/seismicpickpanel.h"

#include <QUndoStack>

#include "domain/seismic/sectiongeometry.h"
#include "domain/seismic/sgycoordinatemapper.h"
#include "domain/seismic/sgysectionbuilder.h"
#include "domain/fspathutils.h" // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）
#include "services/seismictaskservice.h"

#include <QEvent>
#include <QLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace seismic {

class SeismicSectionWorkbenchContentView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
    Q_OBJECT
public:
    explicit SeismicSectionWorkbenchContentView(SeismicSectionDockWidget *owner)
        : QWidget(owner), m_owner(owner) {
        setObjectName(QStringLiteral("seismicSectionWorkbenchContent"));
        setProperty("paleo.viewInstanceId", QStringLiteral("seismicSectionDock"));
    }
    ~SeismicSectionWorkbenchContentView() override { setLinkageHub(nullptr); }

    QString viewInstanceId() const override { return QStringLiteral("seismicSectionDock"); }
    QString viewTypeId() const override {
        return QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection);
    }
    QWidget *widget() const override {
        return const_cast<SeismicSectionWorkbenchContentView *>(this);
    }
    paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
    QList<paleo::workspace::DataItemRef> boundItems() const override {
        return m_primaryItem.isValid() ? QList<paleo::workspace::DataItemRef>{m_primaryItem}
                                       : QList<paleo::workspace::DataItemRef>{};
    }
    paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override {
        m_primaryItem = item;
        return paleo::VoidResult::ok({});
    }
    QString title() const override {
        if (!m_owner)
            return {};
        const QString current = m_owner->currentSectionTitle();
        return current.isEmpty() ? m_owner->windowTitle() : current;
    }
    bool isDirty() const override { return m_owner && m_owner->hasUnsavedInterpretation(); }
    bool mayClose() override { return true; }
    paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
    void setLinkageChannel(paleo::workspace::LinkageChannel channel) override {
        m_channel = channel;
        if (m_linkageHub)
            m_linkageHub->setViewChannel(viewInstanceId(), channel);
    }
    paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
    void onLinkageEvent(const paleo::workspace::ViewLinkageEvent &event) override;

    void setLinkageHub(paleo::workspace::ViewLinkageHub *hub);
    // setupUi() 先建本容器后建画布，故画布信号在 dock 构造末尾才接入。
    void attachCanvas(SeismicSectionCanvas *canvas, const QLabel *coordinates);
    void setSectionTitle(const QString &title);
    bool followsMapCursor() const;

signals:
    void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);

private:
    void publishTrace(paleo::workspace::LinkageEventKind kind, int traceIndex, double twtMs,
                      double depthM, double mapX, double mapY);
    bool traceFractionAt(double mapX, double mapY, double *fraction) const;

    QPointer<paleo::workspace::ViewLinkageHub> m_linkageHub;
    SeismicSectionCanvas *m_canvas = nullptr;
    const QLabel *m_coordinates = nullptr;
    paleo::workspace::ViewStatusReadout m_statusReadout;
    QPointer<SeismicSectionDockWidget> m_owner;
    paleo::workspace::DataItemRef m_primaryItem;
    paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::A;
};

void SeismicSectionWorkbenchContentView::setLinkageHub(paleo::workspace::ViewLinkageHub *hub) {
    using paleo::workspace::ViewCapability;
    if (m_linkageHub == hub)
        return;
    if (m_linkageHub)
        m_linkageHub->unregisterView(viewInstanceId());
    m_linkageHub = hub;
    if (m_linkageHub)
        m_linkageHub->registerView(
            viewInstanceId(), m_channel,
            ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                ViewCapability::SupportsStratigraphicContext,
            [this](const paleo::workspace::ViewLinkageEvent &event) { onLinkageEvent(event); });
}

void SeismicSectionWorkbenchContentView::attachCanvas(SeismicSectionCanvas *canvas,
                                                      const QLabel *coordinates) {
    using paleo::workspace::LinkageEventKind;
    m_canvas = canvas;
    m_coordinates = coordinates;
    setSectionTitle(m_owner->currentSectionTitle());
    // 先发布、后更新读数：总线广播会把状态栏改写成通用位置文案，本视图自己的
    // 道号 / 振幅读数须最后落定。
    const auto report = [this](LinkageEventKind kind) {
        return [this, kind](int traceIndex, double twtMs, double depthM, float, double mapX, double mapY) {
            publishTrace(kind, traceIndex, twtMs, depthM, mapX, mapY);
            m_statusReadout.cursorText = m_coordinates->text();
            emit statusReadoutChanged(m_statusReadout);
        };
    };
    connect(canvas, &SeismicSectionCanvas::traceHovered, this, report(LinkageEventKind::SpatialCursor));
    connect(canvas, &SeismicSectionCanvas::traceClicked, this, report(LinkageEventKind::LocationFocus));
    connect(canvas, &SeismicSectionCanvas::traceHoverLeft, this, [this] {
        if (!m_linkageHub)
            return;
        paleo::workspace::ViewLinkageEvent event;
        event.kind = LinkageEventKind::SpatialCursor;
        event.channel = m_channel;
        event.originViewId = viewInstanceId();
        m_linkageHub->publish(event);
        emit statusReadoutChanged(m_statusReadout);
    });
}

void SeismicSectionWorkbenchContentView::setSectionTitle(const QString &title) {
    m_statusReadout.primaryMetrics = title;
    m_statusReadout.cursorText.clear(); // 换线后旧光标读数不再属于当前剖面
    emit statusReadoutChanged(m_statusReadout);
}

bool SeismicSectionWorkbenchContentView::followsMapCursor() const {
    if (!m_linkageHub || !m_canvas)
        return false;
    const auto &coords = m_canvas->mapCoords();
    return std::any_of(coords.begin(), coords.end(), [](const glm::dvec2 &p) {
        return std::isfinite(p.x) && std::isfinite(p.y);
    });
}

void SeismicSectionWorkbenchContentView::publishTrace(paleo::workspace::LinkageEventKind kind,
                                                      int traceIndex, double twtMs, double depthM,
                                                      double mapX, double mapY) {
    // 时间切片上报的 mapX/mapY 是 XL/IL 线号，不是地理坐标；无坐标的道也没有位置可发布。
    if (!m_linkageHub || m_canvas->orientation() == SectionOrientation::TimeSlice ||
        !std::isfinite(mapX) || !std::isfinite(mapY))
        return;
    paleo::workspace::ViewLinkageEvent event;
    event.kind = kind;
    event.channel = m_channel;
    event.originViewId = viewInstanceId();
    event.cursorVisible = true;
    event.worldX = mapX;
    event.worldY = mapY;
    event.traceFraction = double(traceIndex) / std::max(1, m_canvas->traceCount() - 1);
    event.twtMs = twtMs;
    event.hasTwtMs = std::isfinite(twtMs);
    event.mdMeters = depthM;
    event.hasMdMeters = std::isfinite(depthM);
    m_linkageHub->publishThrottled(event, 16);
}

bool SeismicSectionWorkbenchContentView::traceFractionAt(double mapX, double mapY,
                                                         double *fraction) const {
    const auto &coords = m_canvas->mapCoords();
    double best = 500.0; // 离测线超过 500 m 的图上位置不投影到剖面
    int nearest = -1;
    for (int i = 0; i < int(coords.size()); ++i) {
        const double distance = std::hypot(coords[i].x - mapX, coords[i].y - mapY);
        if (distance <= best) {
            best = distance;
            nearest = i;
        }
    }
    if (nearest < 0)
        return false;
    *fraction = double(nearest) / std::max(1, m_canvas->traceCount() - 1);
    return true;
}

void SeismicSectionWorkbenchContentView::onLinkageEvent(
    const paleo::workspace::ViewLinkageEvent &event) {
    using paleo::workspace::LinkageEventKind;
    if (!m_canvas || event.originViewId == viewInstanceId())
        return;
    if (event.kind == LinkageEventKind::StratigraphicContext) {
        if (const QString horizon = event.activeHorizon.trimmed(); !horizon.isEmpty()) {
            m_statusReadout.modeBadge = horizon;
            emit statusReadoutChanged(m_statusReadout);
        }
        return;
    }
    const bool focus = event.kind == LinkageEventKind::LocationFocus;
    if ((!focus && event.kind != LinkageEventKind::SpatialCursor) ||
        m_channel == paleo::workspace::LinkageChannel::None || event.channel != m_channel ||
        !followsMapCursor())
        return;
    double fraction = 0.0;
    if ((!focus && !event.cursorVisible) || !traceFractionAt(event.worldX, event.worldY, &fraction))
        m_canvas->setMapSyncCursor(false, 0.0);
    else if (focus)
        m_canvas->centerOnTraceFrac(fraction, event.hasTwtMs ? event.twtMs : qQNaN());
    else
        m_canvas->setMapSyncCursor(true, fraction);
}

QWidget *SeismicSectionDockWidget::createWorkbenchContentWidget() {
    auto *view = new SeismicSectionWorkbenchContentView(this);
    m_contentWidget = view;
    return view;
}

void SeismicSectionDockWidget::setLinkageHub(paleo::workspace::ViewLinkageHub *hub) {
    if (auto *view = qobject_cast<SeismicSectionWorkbenchContentView *>(m_contentWidget.data()))
        view->setLinkageHub(hub);
}

bool SeismicSectionDockWidget::followsMapCursorViaHub() const {
    const auto *view = qobject_cast<SeismicSectionWorkbenchContentView *>(m_contentWidget.data());
    return view && view->followsMapCursor();
}

void SeismicSectionDockWidget::setEmbeddedStatusBarVisible(bool visible) {
    m_embeddedStatusBarVisible = visible;
    m_lblCoordinates->setVisible(visible);
    // 坐标标签隐藏后不再有伸缩项占位，进度条仍靠右。
    m_statusBarRow->layout()->setAlignment(m_progressBar, Qt::AlignRight);
    syncStatusBarRow();
}

void SeismicSectionDockWidget::syncStatusBarRow() {
    m_statusBarRow->setVisible(m_embeddedStatusBarVisible || !m_progressBar->isHidden());
}

bool SeismicSectionDockWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_progressBar &&
        (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent))
        syncStatusBarRow();
    return QDockWidget::eventFilter(watched, event);
}

SeismicSectionDockWidget::SeismicSectionDockWidget(QWidget *parent)
    : SeismicSectionDockWidget(tr("地震剖面 / 井震综合"), parent)
{
}

SeismicSectionDockWidget::SeismicSectionDockWidget(const QString &title, QWidget *parent)
    : QDockWidget(title, parent)
{
    setObjectName(QStringLiteral("seismicSectionDock"));
    setAllowedAreas(Qt::AllDockWidgetAreas);
    setupUi();
    m_progressBar->installEventFilter(this);
    static_cast<SeismicSectionWorkbenchContentView *>(m_contentWidget.data())
        ->attachCanvas(m_canvas, m_lblCoordinates);
    agentDisplayInstall(); // L2：Agent 显示接缝（构造即装配）
    // A-W1（#974）：不再自建私有 PaleoTaskService/SeismicTaskService——
    // 服务经 setTaskService 由装配注入（attachSections 在主窗拿到注入时先于
    // 早退注入，#973）。未注入时提取入口如实给出「服务未注入」，不静默回退到私有池。
}

// 迟到回调由 QPointer 守卫兜底（无 UAF）；这里取消是为归还并发闸——
// 注入共享服务时（app 装配），排队/在途读取不随 dock 析构消失，
// 不主动取消会占住 ≤4 闸直到读完。
SeismicSectionDockWidget::~SeismicSectionDockWidget() {
    // QUndoStack can emit indexChanged while QWidget destroys its children.
    if (m_undoStack)
        disconnect(m_undoStack, nullptr, this, nullptr);
    if (m_sliceTask) {
        m_sliceTask->requestCancel();
        m_sliceTask.clear();
    }
    if (m_compareTask) {
        m_compareTask->requestCancel();
        m_compareTask.clear();
    }
    if (m_trackTask) {
        m_trackTask->requestCancel();
        m_trackTask.clear();
    }
    if (m_attrTask) {
        m_attrTask->requestCancel();
        m_attrTask.clear();
    }
    if (m_attrPreviewTask) {
        m_attrPreviewTask->requestCancel();
        m_attrPreviewTask.clear();
    }
    if (m_propTask) {
        m_propTask->requestCancel();
        m_propTask.clear();
    }
    if (m_invTask) {
        m_invTask->requestCancel();
        m_invTask.clear();
    }
    if (m_wellTraceTask) {
        m_wellTraceTask->requestCancel();
        m_wellTraceTask.clear();
    }
    if (m_extraction)
        m_extraction->requestCancel();
}

QString SeismicSectionDockWidget::currentSectionTitle() const {
    return m_lblTitle ? m_lblTitle->text() : QString();
}

QString SeismicSectionDockWidget::currentSourcePath() const {
    return (m_volume && m_volume->IsLoaded()) ? paleo::fromFsPath(m_volume->Path()) : QString();
}

void SeismicSectionDockWidget::clearRoute() {
  if(m_extraction && m_extraction->running()){
    ++m_generation;
    m_extraction->requestCancel();
    m_extraction.clear();
    m_progressBar->hide();
  }
  m_route.clear();
  m_distances.clear();
}
void SeismicSectionDockWidget::invalidateInterpretation() {
  ++m_generation;
  if(m_extraction){m_extraction->requestCancel();m_extraction.clear();m_progressBar->hide();}
  m_canvas->setHorizonOverlays({});
  setCandidateWells({});
}

void SeismicSectionDockWidget::setVolume(std::shared_ptr<const SgyVolume> volume) {
  // #1390：会话落盘失败的拾取在换体前必须有出路——保存/放弃/取消三选一
  //（取消 = 不换体，拾取与旧体都保留）；offscreen 无 seam 保持无头放行旧行为。
  // 程序化清空（volume==nullptr，工程关闭/切换的 resetProjectScopedState）
  // 已由 maybeSaveProjectChain→resolveInterpretationEdits 问过，不再二次弹框。
  if (volume && m_interpretationUnsaved &&
      (m_volumeSwitchAsk || QApplication::platformName() != QStringLiteral("offscreen"))) {
    const QString title = tr("地震解释尚未保存");
    const QString text = tr("剖面拾取未能写入磁盘。切换地震体前是否重试保存？");
    const int choice = m_volumeSwitchAsk
        ? m_volumeSwitchAsk(title, text)
        : int(PaleoNotify::askSaveDiscard(this, PaleoNotify::AskIcon::Warning,
                                          title, text, tr("保存"), tr("放弃"), tr("取消")));
    if (choice == int(PaleoNotify::SaveChoice::Cancel))
      return;
    if (choice == int(PaleoNotify::SaveChoice::Save)) {
      QString err;
      if (!saveInterpretationSession(&err)) {
        PaleoNotify::warning(this, tr("会话保存失败"),
                             err.isEmpty() ? tr("解释拾取仍未写入，地震体未切换。") : err);
        return;
      }
    }
  }
  if (m_extraction)
    m_extraction->requestCancel();
  // 切体即作废在途属性体 3D 预览（旧体属性预览不得灌进新体 3D 视口）
  if (m_attrPreviewTask) {
    m_attrPreviewTask->requestCancel();
    m_attrPreviewTask.clear();
  }
  ++m_attrPreviewGen;
  // 切片/卷帘在途任务一并取消并摘牌：切体后旧体的读取不再占并发闸，
  // 迟到的结果由世代号+任务身份双重守卫丢弃（不出错、不闪旧图）。
  if (m_sliceTask) {
    m_sliceTask->requestCancel();
    m_sliceTask.clear();
  }
  if (m_compareTask) {
    m_compareTask->requestCancel();
    m_compareTask.clear();
  }
  // 换体后旧体的书签/定位重放视口作废（迟到重放会套错新体几何）
  m_hasPendingViewReplay = false;
  // #285：换体即换解释会话（m_session 重置、落另一个 .seispicks.json，pick id
  // 两会话都从 1 起）——旧体攒下的 undo 命令全部作废，不清栈的话一条
  // Ctrl+Z 就把 A 体的拾取写进 B 体会话并自动落盘；在途追踪/传播/反演
  // 一并协作取消，迟到回调由会话身份守卫丢弃（track TU）。
  if (m_undoStack)
    m_undoStack->clear();
  cancelPendingInterpretation();
  if (m_invTask) {
    m_invTask->requestCancel();
    m_invTask.clear();
    // #371：换体即作废在飞反演——bump 世代让迟到 finished 静默丢弃（旧体
    // 产物不得登记进新体目录），面板忙态当场复位（finished 因 m_invTask
    // 已空不会进 showResult，不复位则运行按钮永远禁用）。
    ++m_invGeneration;
    if (m_invPanel)
      m_invPanel->setBusy(false);
  }
  m_sliceIndex = -1; // 去抖键随体身份作废（同号线也不再等价）
  ++m_generation;
  m_lastAttrResult = {};
  m_lastAttrParams = {};
  m_lastAttrSourcePath.clear();
  if (m_attrPanel)
    m_attrPanel->clearResult();
  m_route.clear();
  m_distances.clear();
  // finding-155：换体即作废旧体的剖面身份与追踪原料——不清的话，新体首条
  // 剖面提取完成前的窗口内，追踪会拿旧体切片当种子写进新体会话落盘，断层
  // 也能挂到旧体任意线身份上（SectionRef/任意线点串同源作废）。
  m_lastPathPoints.clear();
  m_lastSlice = SgySliceImage{};
  m_canvas->setSectionRef(SectionRef{});
  m_canvas->clearData();
  agentDisplayOnVolumeChanged(); // L2
  m_canvas->setWells({});
  m_progressBar->hide();
  m_volume = volume;
  agentDisplayOnVolumeInstalled(); // L2
  if (!m_volume || !m_volume->IsLoaded()) {
    m_sliceGroup->setEnabled(false);
    return;
  }
  // goal/attr-volume：时间切片采样位范围随体回填（缺省中位采样）。
  if (m_attrPanel)
    m_attrPanel->setVolumeSampleRange(m_volume->SampleCount());

    m_sliceGroup->setEnabled(true);
    loadBookmarksFromSettings(); // D2.12：体身份确定后才有 settings 键
    // D4.8：会话锚定到 SEG-Y 伴生文件（存在即自动恢复）
    m_session = SeismicInterpretationSession{};
    m_interpretationUnsaved = false;
    m_session.sourceSgyPath = paleo::fromFsPath(m_volume->Path());
    SeismicTaskService::loadSession(m_session.sourceSgyPath, m_session, nullptr);
    refreshInterpretationOverlay();
    // 任意线（模式 3）保持待编辑态，不强制重提剖面（wave/sections）
    if (m_cboSectionMode->currentIndex() != 3)
        onSectionModeChanged(m_cboSectionMode->currentIndex());
}

void SeismicSectionDockWidget::onSectionModeChanged(int modeIndex) {
    // opt-02：卷帘对比只对 IL/XL 相邻线有意义——切时间切片/任意线时
    // 显式关帘（setChecked(false) 连带 setCompareEnabled(false)），旧实现
    // 只跳过刷新不关帘，B 半幅残留上一条相邻线图像被拉伸进新几何。
    if ((modeIndex == 2 || modeIndex == 3) && m_btnCurtain &&
        m_btnCurtain->isChecked())
        m_btnCurtain->setChecked(false);
    if (modeIndex == 3) {
        if (m_extraction) m_extraction->requestCancel();
        // 任意线顶替切片显示：在途切片/卷帘一并取消摘牌、去抖键作废——
        // 只推世代号不清任务会让切片在途结果被自己的世代号毒化丢弃
        //（3→0 回切时去抖命中一个已注定被丢弃的请求 → 静默空白）。
        if (m_sliceTask) {
            m_sliceTask->requestCancel();
            m_sliceTask.clear();
        }
        if (m_compareTask) {
            m_compareTask->requestCancel();
            m_compareTask.clear();
        }
        m_sliceIndex = -1;
        ++m_generation;
        m_progressBar->hide();
        m_sliceGroup->hide();
        emit setupRequested();
        return;
    }
    if (!m_volume || !m_volume->IsLoaded()) {
        m_sliceGroup->setVisible(modeIndex != 3);
        return;
    }

    m_sliderSlice->blockSignals(true);
    m_spinSlice->blockSignals(true);

    if (modeIndex == 0) { // Inline
        m_sliceGroup->setVisible(true);
        m_lblSliceIndex->setText(tr("纵测线:"));
        m_sliderSlice->setRange(m_volume->InlineMin(), m_volume->InlineMax());
        m_spinSlice->setRange(m_volume->InlineMin(), m_volume->InlineMax());
        const int mid = m_volume->FindNearestInlineValue(
            (m_volume->InlineMin() + m_volume->InlineMax()) / 2.0); // 吸附真实线号
        m_sliderSlice->setValue(mid);
        m_spinSlice->setValue(mid);
        m_lblTimeMs->setVisible(false);
        m_sliderSlice->blockSignals(false);
        m_spinSlice->blockSignals(false);
        extractSliceAsync(SgySliceType::Inline, mid);
    } else if (modeIndex == 1) { // Crossline
        m_sliceGroup->setVisible(true);
        m_lblSliceIndex->setText(tr("横测线:"));
        m_sliderSlice->setRange(m_volume->XlineMin(), m_volume->XlineMax());
        m_spinSlice->setRange(m_volume->XlineMin(), m_volume->XlineMax());
        const int mid = m_volume->FindNearestXlineValue(
            (m_volume->XlineMin() + m_volume->XlineMax()) / 2.0);
        m_sliderSlice->setValue(mid);
        m_spinSlice->setValue(mid);
        m_lblTimeMs->setVisible(false);
        m_sliderSlice->blockSignals(false);
        m_spinSlice->blockSignals(false);
        extractSliceAsync(SgySliceType::Xline, mid);
    } else if (modeIndex == 2) { // Time Slice
        m_sliceGroup->setVisible(true);
        m_lblSliceIndex->setText(tr("时间采样:"));
        m_sliderSlice->setRange(0, m_volume->SampleMax());
        m_spinSlice->setRange(0, m_volume->SampleMax());
        const int mid = m_volume->SampleMax() / 2;
        m_sliderSlice->setValue(mid);
        m_spinSlice->setValue(mid);
        const double ms =
            m_timeOriginMs + mid * (m_volume->SampleIntervalUs() / 1000.0);
        m_lblTimeMs->setText(QStringLiteral("%1 ms").arg(ms, 0, 'f', 1));
        m_lblTimeMs->setVisible(true);
        m_sliderSlice->blockSignals(false);
        m_spinSlice->blockSignals(false);
        extractSliceAsync(SgySliceType::Time, mid);
    } else { // Arbitrary line
        m_sliceGroup->setVisible(false);
        m_sliderSlice->blockSignals(false);
        m_spinSlice->blockSignals(false);
    }
}

void SeismicSectionDockWidget::onSliceSliderChanged(int value) {
    if (!m_volume || !m_volume->IsLoaded())
        return;

    const int mode = m_cboSectionMode->currentIndex();
    if (mode == 0) {
        // 吸附到真实测线号（测网步长>1 时滑杆中点/拖动值可能不存在）
        const int snapped = m_volume->FindNearestInlineValue(value);
        if (snapped != value) {
            m_sliderSlice->setValue(snapped); // 重发 valueChanged，spin 同步后本函数再入
            return;
        }
        extractSliceAsync(SgySliceType::Inline, value);
    } else if (mode == 1) {
        const int snapped = m_volume->FindNearestXlineValue(value);
        if (snapped != value) {
            m_sliderSlice->setValue(snapped);
            return;
        }
        extractSliceAsync(SgySliceType::Xline, value);
    } else if (mode == 2) {
      const double ms =
          m_timeOriginMs + value * (m_volume->SampleIntervalUs() / 1000.0);
      m_lblTimeMs->setText(QStringLiteral("%1 ms").arg(ms, 0, 'f', 1));
      extractSliceAsync(SgySliceType::Time, value);
    }
}

void SeismicSectionDockWidget::setSectionMode(int modeIndex) {
    if (m_cboSectionMode && m_cboSectionMode->currentIndex() != modeIndex) {
        m_cboSectionMode->setCurrentIndex(modeIndex);
    } else if (m_volume && m_volume->IsLoaded()) {
        onSectionModeChanged(modeIndex);
    }
}

void SeismicSectionDockWidget::extractSliceAsync(SgySliceType type, int index) {
    // L2：Agent 取片的 per-request 读取限额在入口一次性消费——此后的任何早退
    //（无体/未注入服务/同型同号去抖）都不会把限额泄漏给下一次用户请求。
    DataPlaneReadLimit sliceLimit; // 命名空间级结构（seismictaskservice.h）
    sliceLimit.maxValues = m_nextSliceLimit;
    m_nextSliceLimit = 0;
    if (!m_volume || !m_volume->IsLoaded())
        return;
    if (!m_taskService) {
        if (m_canvas)
            m_canvas->setNoDataReason(tr("地震任务服务未注入"));
        return; // A-W1：不建私有兜底池，如实给不可用原因
    }

    // 切片顶替任意线显示：取消其在途任务——迟到的任意线结果不再覆盖已
    // 应用的切片（旧实现无此守卫，属真实缺陷）。世代号在去抖判定之后才
    // 推进：重复请求走早退，不能毒化它本想去重的那个在途任务。
    if (m_extraction) {
        m_extraction->requestCancel();
        m_extraction.clear();
    }

    // 同型同号同层级在途时去抖（滑杆吸附重入 / slider 与 spin 双发同值）。
    const bool wantSecondary = (type != SgySliceType::Time) &&
                               m_secondaryHorizonToggle &&
                               m_secondaryHorizonToggle->isChecked();
    if (m_sliceTask && m_sliceType == type && m_sliceIndex == index &&
        m_sliceIncludeSecondary == wantSecondary)
        return;
    if (m_sliceType != type || m_sliceIndex != index)
        m_secondaryFetchAttempted = false;
    m_sliceIncludeSecondary = wantSecondary;
    if (wantSecondary)
        m_secondaryFetchAttempted = true;
    // 走到这里必然是顶替或新请求：推进世代号作废被取消的任意线迟到回调，
    // 再顶替旧切片在途（协作取消——worker 逐线检查点退出，不再占并发闸）。
    // 先摘牌再启新：服务的立即失败路径会同步回调，此时请求号守卫以
    // 「计数已推进」放行如实报错。
    ++m_generation;
    if (m_sliceTask) {
        m_sliceTask->requestCancel();
        m_sliceTask.clear();
    }
    m_sliceType = type;
    m_sliceIndex = index;
    // #224：换线即清属性叠加——同体同尺寸的相邻线几何全等，画布按尺寸
    // 清叠加的防线挡不住旧线属性图残留。opt-02：层段（zone）叠加同款
    // 论证成立（属性建模烘焙在 mid-inline 那一刀，换线即错线显示）。
    m_canvas->clearAttrOverlay();
    m_canvas->clearZoneOverlay();m_canvas->setHorizonOverlays({});

    // 常规 IL/XL/Time 切换：丢弃任意线旧状态（route/井叠加），
    // hasRoute() 复归 false（wave/sections 语义）。
    m_route.clear();
    m_distances.clear();
    m_lastPathPoints.clear(); // 断层剖面身份随之失效（goal/fault-interpretation）
    m_canvas->setWells({});
    const double origin = m_timeOriginMs;

    QString title;
    if (type == SgySliceType::Inline) {
        title = tr("纵测线剖面 IL %1").arg(index);
    } else if (type == SgySliceType::Xline) {
        title = tr("横测线剖面 XL %1").arg(index);
    } else {
        const double ms = origin + index * (m_volume->SampleIntervalUs() / 1000.0);
        title = tr("水平时间切片 TWT %1 ms").arg(ms, 0, 'f', 1);
    }
    setLineTitle(title);

    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setVisible(true);

    // 体快照（SgyVolume 拷贝廉价：索引经 shared_ptr 不可变共享，服务通道
    // 只走 const 面）。经 SeismicTaskService：≤4 并发闸 + 协作取消 +
    // 切片 LRU + 引擎 Auto 后端（sf3c 工作区热切换后自动吃随机访问红利）。
    auto vol = std::make_shared<SgyVolume>(*m_volume);
    const auto generation = m_generation;
    const auto request = ++m_sliceRequest;
    agentDisplayOnSliceRequest(type, index, request); // L2
    QPointer<SeismicSectionDockWidget> guard(this);

    PaleoTask *rawTask = m_taskService->startDataPlane(
        paleo::fromFsPath(vol->Path()), type, index,
        [guard, generation, request, vol, type, index, title](
            bool ok, std::shared_ptr<const SgySliceImage> image,const SeismicNativeInfo& axis, const QString &error) {
            // 双重守卫：世代号（切体/重开）+ 请求号（被更新的切片请求
            // 顶替）。被顶替/取消的旧任务静默丢弃——cancelled 不是失败，
            // 不弹误导错误、不覆盖新请求已应用的画面。
            if (!guard || guard->m_generation != generation || guard->m_sliceRequest != request)
                return;
            guard->m_sliceTask.clear();
            guard->m_progressBar->setVisible(false);
            const double origin=axis.firstTimeMs;
            if(ok){guard->m_timeOriginMs=origin;guard->m_canvas->setProperty("seismicSourceCrs",axis.coordinateSystem);}

            if (!ok) {
                // D2.14：原因态——画布显示可读原因而非空白
                guard->setLineTitle(guard->tr("切片提取失败: %1").arg(error));
                guard->m_canvas->clearData();
                guard->m_canvas->setNoDataReason(guard->tr("剖面不可用\n%1").arg(error));
                // 失败态作废剖面身份与追踪原料：追踪/传播不得在旧测线上执行
                guard->m_lastSlice = SgySliceImage{};
                guard->m_canvas->setSectionRef(SectionRef{});
                guard->refreshInterpretationOverlay();
                guard->agentDisplayOnContentFailed(request, error); // L2
                // 书签/定位的重放视口随失败提取作废——不污染后续成功切片
                guard->m_hasPendingViewReplay = false;
                guard->notifySectionExtractionFinished(false, error);
                return;
            }
            if (!image || image->width <= 0 || image->height <= 0 || image->values.empty()) {
                // D2.14：空数据原因态（如无有效道的线号）
                guard->setLineTitle(title);
                guard->m_canvas->clearData();
                guard->m_canvas->setNoDataReason(
                    guard->tr("%1\n该线无有效地震道（工区覆盖范围外）").arg(title));
                guard->m_lastSlice = SgySliceImage{};
                guard->m_canvas->setSectionRef(SectionRef{});
                guard->refreshInterpretationOverlay();
                guard->agentDisplayOnContentFailed(request, guard->tr("空切片")); // L2
                guard->m_hasPendingViewReplay = false;
                guard->notifySectionExtractionFinished(false, guard->tr("空切片"));
                return;
            }

            guard->setLineTitle(title);
            if (guard->m_btnCurtain && guard->m_btnCurtain->isChecked())
                guard->updateCompareSlice(); // D2.10：当前线变了，相邻线 B 图同步
            if (type == SgySliceType::Time) {
                const double ms = origin + index * axis.sampleIntervalMs;
                guard->setLineTitle(guard->tr("水平时间切片 TWT %1 ms").arg(ms,0,'f',1));
                guard->m_lblTimeMs->setText(guard->tr("%1 ms").arg(ms,0,'f',1));
                guard->agentDisplayBeforeContentReplace(); // L2（时间片同样是换内容）
                guard->m_canvas->setTimeSliceData(*image, ms, vol->InlineMin(),
                                                  vol->InlineMax(), vol->XlineMin(),
                                                  vol->XlineMax());
            } else {
                const float dtMs = float(axis.sampleIntervalMs);
                guard->agentDisplayBeforeContentReplace(); // L2
                guard->m_canvas->setSectionData(*image, dtMs, origin,axis.columnDistancesM,axis.columnCoordinates);
                guard->m_canvas->setHorizonOverlays(axis.horizons);
            }
            // D4：剖面身份 + 最近切片（拾取解析/追踪原料）
            {
                SectionRef ref;
                ref.valid = true;
                ref.type = type;
                ref.index = index;
                if (type == SgySliceType::Inline)
                    ref.colMin = vol->XlineMin(), ref.colMax = vol->XlineMax(),
                    ref.colLines = vol->XlineValues();
                else if (type == SgySliceType::Xline)
                    ref.colMin = vol->InlineMin(), ref.colMax = vol->InlineMax(),
                    ref.colLines = vol->InlineValues();
                else
                    ref.colMin = vol->XlineMin(), ref.colMax = vol->XlineMax();
                // 列轴长度与切片列数不符（理论上不会）→ 不用轴表，避免错位映射。
                if (!ref.colLines.empty() && int(ref.colLines.size()) != image->width)
                    ref.colLines.clear();
                ref.t0Ms = origin; // #146：剖面时间原点（记录延迟）
                guard->m_canvas->setSectionRef(ref);
                if (type != SgySliceType::Time)
                    guard->m_lastSlice = *image;
            }
            // D2.12 书签/定位重放：换线触发的重提取刚把视口 fitToWindow
            // 复位——暂存的目标视口此刻重放（一次即清，不污染后续切片）。
            if (guard->m_hasPendingViewReplay) {
                guard->m_canvas->setViewState(guard->m_pendingViewReplay);
                guard->m_hasPendingViewReplay = false;
            }
            guard->agentDisplayOnContentLoaded(request); // L2
            guard->refreshInterpretationOverlay();
            guard->notifySectionExtractionFinished(true, QString());
        }, sliceLimit.maxValues > 0 ? &sliceLimit : nullptr, wantSecondary);
    m_sliceTask = rawTask;

    // 进度条由任务字节进度驱动（quiet 任务照常 reportBytes；直读后端逐线
    // 上报、引擎后端完成时一次上报）。按请求号守卫：被顶替的旧任务其
    // changed() 连接仍存活到任务终态，无守卫会把旧线的百分比写进新请求
    // 的进度条（fast sweep 时可见回跳）。
    if (rawTask) {
        QPointer<PaleoTask> progressTask = rawTask;
        connect(rawTask, &PaleoTask::changed, this, [this, progressTask, request]() {
            if (!progressTask || m_sliceRequest != request)
                return;
            if (progressTask->bytesTotal() > 0)
                m_progressBar->setValue(std::max(0, progressTask->percent()));
        });
    }
}

void SeismicSectionDockWidget::setSectionData(
    const SgySliceImage &image,
    float sampleIntervalMs,
    double startSampleMs,
    const std::vector<float> &columnDistancesM,
    const std::vector<glm::dvec2> &mapCoords)
{
    m_canvas->setSectionData(image, sampleIntervalMs, startSampleMs, columnDistancesM, mapCoords);
}

void SeismicSectionDockWidget::setWells(const std::vector<SectionWellInfo> &wells) {
    m_canvas->setWells(wells);
}

void SeismicSectionDockWidget::setTimeDepthModel(const TimeDepthModel &model) {
    m_canvas->setTimeDepthModel(model);
}

void SeismicSectionDockWidget::setLineTitle(const QString &title) {
    m_lblTitle->setText(title.isEmpty() ? tr("测线: 未加载") : title);
    if (auto *view = qobject_cast<SeismicSectionWorkbenchContentView *>(m_contentWidget.data()))
        view->setSectionTitle(m_lblTitle->text());
}

void SeismicSectionDockWidget::onZoomChanged(double) {
    // Zoom update
}

void SeismicSectionDockWidget::onTraceHovered(
    int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY)
{
    if (m_canvas->traceCount() <= 0)
        return;

    if (m_canvas->orientation() == SectionOrientation::TimeSlice) {
        m_lblCoordinates->setText(
            tr("横测线 (XL): %1 | 纵测线 (IL): %2 | 时间: %3 ms | 深度: %4 m | 振幅: %5")
                .arg(qRound(mapX))
                .arg(qRound(mapY))
                .arg(twtMs, 0, 'f', 1)
                .arg(depthM, 0, 'f', 1)
                .arg(amplitude, 0, 'f', 4));
        return;
    }

    QString text = tr("道: %1/%2 | TWT: %3 ms | 深度: %4 m | 振幅: %5")
        .arg(traceIndex + 1)
        .arg(m_canvas->traceCount())
        .arg(twtMs, 0, 'f', 1)
        .arg(depthM, 0, 'f', 1)
        .arg(amplitude, 0, 'f', 4);

    if (std::abs(mapX) > 1e-3 || std::abs(mapY) > 1e-3) {
        text += QStringLiteral(" | (X: %1, Y: %2)").arg(mapX, 0, 'f', 1).arg(mapY, 0, 'f', 1);
    }

    m_lblCoordinates->setText(text);
}

void SeismicSectionDockWidget::onExportSnapshot() {
    const QString filePath = PaleoFileDialog::getSaveFileName(
        this, tr("导出剖面图件"), QStringLiteral("seismic_section.png"),
        tr("PNG 图像 (*.png);;JPEG 图像 (*.jpg *.jpeg)"));
    if (filePath.isEmpty())
        return;

    // 导出走画布自带 2× 渲染 API（与复制/打印同口径，D.11）：按 1× 逻辑
    // 尺寸直存会让导出的 PNG 分辨率只有其它路径的一半。JPEG 后缀不走
    // exportPng——该入口固定按 PNG 编码，改后缀会写出名实不符的文件。
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    const bool ok = (suffix == QLatin1String("jpg") ||
                     suffix == QLatin1String("jpeg"))
                        ? m_canvas->grabCanvasImage(2.0).save(filePath)
                        : m_canvas->exportPng(filePath);
    if (ok) {
        PaleoNotify::information(this, tr("导出成功"), tr("剖面图件已成功保存到:\n%1").arg(filePath));
    } else {
        PaleoNotify::critical(this, tr("导出失败"), tr("保存图像文件失败，请检查文件写入权限。"));
    }
}

void SeismicSectionDockWidget::refreshWellOverlay(
    const std::vector<SectionWellInfo> &wells) {
  if (m_route.size() < 2)
    return;
  std::vector<double> distances(m_distances.begin(), m_distances.end());
  // Keep every candidate's offset; buffer changes must not require
  // re-extraction.
  auto projected = SectionWellProjector::ProjectWells(
      m_route, {}, distances, wells, std::numeric_limits<double>::max(),
      m_canvas->timeDepthModel(),m_selectedWellIds);
  projectSectionHorizonTies(projected,m_canvas->horizonOverlays());
  updateWellTrajectories(projected,distances);
  m_canvas->setWells(projected);
}

void SeismicSectionDockWidget::extractSectionFromVolumeAsync(
    std::shared_ptr<const SgyVolume> volume,
    const std::vector<glm::ivec2> &pathPoints, const QString &lineTitle,
    const std::vector<glm::dvec2> &mapPolyline,
    const std::vector<SectionWellInfo> &candidateWells,const QStringList &selectedWellIds,
    const paleo::document::InterpretationSelection *selection) {
  if (!volume || pathPoints.size() < 2)
    return;
  if (!m_taskService) {
    if (m_canvas)
      m_canvas->setNoDataReason(tr("地震任务服务未注入"));
    return; // A-W1：不建私有兜底池，如实给不可用原因
  }
  if (selectedWellIds.size() >= 2)
    showHorizonConnections();
  if (m_extraction)
    m_extraction->requestCancel();
  // 任意线顶替切片显示：取消在途切片/卷帘任务并作废去抖键——迟到的
  // 切片结果由世代号丢弃，旧体读取不再占并发闸。
  if (m_sliceTask) {
    m_sliceTask->requestCancel();
    m_sliceTask.clear();
  }
  if (m_compareTask) {
    m_compareTask->requestCancel();
    m_compareTask.clear();
  }
  // opt-02：任意线不走 onSectionModeChanged（combo 以 blockSignals 置 3），
  // 卷帘关帘与叠加清理在这里补齐——旧线（IL/XL）的属性/层段叠加按尺寸
  // 匹配可能贴进同宽的任意线剖面（#224 清理只写在切片路径）。
  if (m_btnCurtain && m_btnCurtain->isChecked())
    m_btnCurtain->setChecked(false);
  m_canvas->clearAttrOverlay();
  m_canvas->clearZoneOverlay();m_canvas->setHorizonOverlays({});
  m_sliceIndex = -1;
  const auto generation = ++m_generation;
  m_volume = volume;
  m_candidateWells=candidateWells;
  m_selectedWellIds=selectedWellIds;
  m_route.clear();
  m_distances.clear();
  // goal/fault-interpretation：任意线剖面身份 = 路径点串；同时作废 IL/XL
  // 陈旧 SectionRef（旧实现任意线不设 ref，拾取/断层会误归属上一条线）。
  m_lastPathPoints = pathPoints;
  m_canvas->setSectionRef(SectionRef{});
  m_canvas->setWells({});
  m_cboSectionMode->blockSignals(true);
  m_cboSectionMode->setCurrentIndex(3);
  m_cboSectionMode->blockSignals(false);
  m_sliceGroup->hide();
  setLineTitle(tr("%1 · 提取中…").arg(lineTitle));
  m_progressBar->setRange(0, 0);
  m_progressBar->show();
  SgySectionOptions options;
  options.maxColumns = 2048;
  options.interpolate = false;
  QPointer<SeismicSectionDockWidget> guard(this);
  m_extraction = m_taskService->startSectionExtraction(
      std::make_shared<SgyVolume>(*volume), pathPoints, options,
      [guard, generation, volume, pathPoints, lineTitle, mapPolyline]
       (bool ok, std::shared_ptr<const SgySliceImage> image,
               const SeismicSectionExtractionStats &stats, const QString &error) {
        if (!guard || guard->m_generation != generation)
          return;
        if (guard->m_extraction && !guard->m_extraction->running())
          guard->m_extraction.clear(); // 终态摘牌：Agent taskBusy 不长期为真
        guard->m_progressBar->hide();
        if (!ok) {
          // F7-4：失败分支与切片失败路径对齐——画布清旧图并给可读原因、
          // 回滚预置的任意线身份（m_lastPathPoints/route/distances）避免
          // 失败路径仍被当成剖面身份供拾取、作废书签重放、刷新解释叠加。
          guard->setLineTitle(guard->tr("剖面提取失败：%1").arg(error));
          guard->m_canvas->clearData();
          guard->m_canvas->setNoDataReason(guard->tr("剖面不可用\n%1").arg(error));
          guard->m_lastPathPoints.clear();
          guard->m_route.clear();
          guard->m_distances.clear();
          guard->m_hasPendingViewReplay = false;
          guard->agentDisplayOnContentFailed(0, error); // L2
          guard->refreshInterpretationOverlay();
          guard->notifySectionExtractionFinished(false, error);
          return;
        }
        std::vector<glm::dvec2> route = mapPolyline;
        if (route.size() != pathPoints.size() && volume && volume->Index()) {
          const auto mapper = SgyCoordinateMapper::Fit(*volume->Index());
          if (mapper.valid()) {
            route.clear();
            for (const auto &p : pathPoints) {
              double x = 0.0, y = 0.0;
              if (mapper.MapInlineXline(p.x, p.y, x, y))
                route.push_back({x, y});
            }
          }
        }
        const auto geometry = SectionGeometry::fromColumns(
            pathPoints, route, stats.columnDistances);
        guard->m_route = route;
        guard->m_distances = geometry.distancesM;
        guard->m_timeOriginMs=stats.firstTimeMs;
        guard->m_canvas->setProperty("seismicSourceCrs",QString::fromStdString(stats.coordinateSystem));
        guard->agentDisplayBeforeContentReplace(); // L2
        guard->m_canvas->setSectionData(
            *image, float(stats.sampleIntervalMs), stats.firstTimeMs,
            geometry.distancesM, geometry.coordinates);
        guard->agentDisplayOnContentLoaded(0); // L2
        guard->m_canvas->setHorizonOverlays(stats.horizons);
        guard->setLineTitle(lineTitle);
        // Use the latest calibration even when semantics changed during extraction.
        guard->setCandidateWells(guard->m_candidateWells);
        // 与切片路径同拍刷新解释叠加：剖面身份变了（任意线），
        // FaultSet 棒按新身份重新过滤回显（goal/fault-interpretation）。
        guard->refreshInterpretationOverlay();
        guard->notifySectionExtractionFinished(true, QString());
      },selection);
}

} // namespace seismic

#include "seismicsectiondockwidget.moc"
