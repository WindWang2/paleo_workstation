// 层：视图
// L2 Agent 显示层（主剖面侧）：字段归属/基线、typed 应用、原生控件同步与 typed
// 取片导航。全部经 SeismicSectionDockWidget 既有原生通道（extractSliceAsync、
// 画布 setter），本文件不新造任何显示能力；与 dock 主体 TU 的耦合只有头里
// 声明的八个一行钩子（安装 1 + 生命周期 6 + 书签 1）。
#include "ui/seismicsection/seismicsection_agentdisplay.h"

#include "ui/seismicsection/seismicsectiondockwidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>

#include "services/agentseismicdisplayaccess.h"
#include "domain/fspathutils.h"

#include <algorithm>
#include <cmath>

namespace seismic {

struct SeismicSectionAgentDisplay::PendingSelect {
    quint64 dockRequest = 0;
    SgySliceType type = SgySliceType::Inline;
    int lineNumber = -1;
    SelectCompletion completion;
    QTimer *deadline = nullptr;
    bool settled = false;
    bool ok = false;
    QString code;
    QString detail;
};

namespace {

bool nearlyEqual(double a, double b) {
    return std::abs(a - b) <= 1e-6 * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

bool curvesEqual(const std::vector<SectionGainNode> &a, const std::vector<SectionGainNode> &b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!nearlyEqual(a[i].twtMs, b[i].twtMs) || !nearlyEqual(a[i].gain, b[i].gain))
            return false;
    }
    return true;
}

void copyFields(SeismicSectionAgentDisplay::Values &dst,
                const SeismicSectionAgentDisplay::Values &src, quint32 mask) {
    using F = SeismicSectionAgentDisplay;
    if (mask & F::FColorMap)
        dst.colorMap = src.colorMap;
    if (mask & F::FColorMapInverted)
        dst.colorMapInverted = src.colorMapInverted;
    if (mask & F::FDisplayMode)
        dst.displayMode = src.displayMode;
    if (mask & F::FContrast)
        dst.contrast = src.contrast;
    if (mask & F::FThreshold)
        dst.threshold = src.threshold;
    if (mask & F::FGain)
        dst.gain = src.gain;
    if (mask & F::FPolarity)
        dst.polarityInverted = src.polarityInverted;
    if (mask & F::FAgcEnabled)
        dst.agcEnabled = src.agcEnabled;
    if (mask & F::FAgcWindowMs)
        dst.agcWindowMs = src.agcWindowMs;
    if (mask & F::FGainCurve)
        dst.gainCurve = src.gainCurve;
    if (mask & F::FViewport) {
        dst.view = src.view;
        dst.verticalExaggeration = src.verticalExaggeration;
    }
}

quint32 diffMask(const SeismicSectionAgentDisplay::Values &a,
                 const SeismicSectionAgentDisplay::Values &b) {
    using F = SeismicSectionAgentDisplay;
    quint32 mask = 0;
    if (a.colorMap != b.colorMap)
        mask |= F::FColorMap;
    if (a.colorMapInverted != b.colorMapInverted)
        mask |= F::FColorMapInverted;
    if (a.displayMode != b.displayMode)
        mask |= F::FDisplayMode;
    if (!nearlyEqual(a.contrast, b.contrast))
        mask |= F::FContrast;
    if (!nearlyEqual(a.threshold, b.threshold))
        mask |= F::FThreshold;
    if (!nearlyEqual(a.gain, b.gain))
        mask |= F::FGain;
    if (a.polarityInverted != b.polarityInverted)
        mask |= F::FPolarity;
    if (a.agcEnabled != b.agcEnabled)
        mask |= F::FAgcEnabled;
    if (a.agcWindowMs != b.agcWindowMs)
        mask |= F::FAgcWindowMs;
    if (!curvesEqual(a.gainCurve, b.gainCurve))
        mask |= F::FGainCurve;
    if (!nearlyEqual(a.view.zoomX, b.view.zoomX) || !nearlyEqual(a.view.zoomY, b.view.zoomY) ||
        !nearlyEqual(a.view.panX, b.view.panX) || !nearlyEqual(a.view.panY, b.view.panY) ||
        !nearlyEqual(a.verticalExaggeration, b.verticalExaggeration))
        mask |= F::FViewport;
    return mask;
}

// 回执一律在下一轮事件循环交付：绝不 dock 原生回调栈内（或 extractSliceAsync
// 调用栈内的同步失败路径上）重入编排层。
void deliverLater(const SeismicSectionAgentDisplay::SelectCompletion &completion, bool ok,
                  const QString &code, const QString &detail) {
    QTimer::singleShot(0, [completion, ok, code, detail] {
        if (completion)
            completion(ok, code, detail);
    });
}

} // namespace

SeismicSectionAgentDisplay::SeismicSectionAgentDisplay(SeismicSectionDockWidget *dock)
    : QObject(dock), m_dock(dock) {
}

SeismicSectionAgentDisplay::~SeismicSectionAgentDisplay() {
    // 主剖面先于适配器/编排器销毁时，仍在途的 Agent 取片要有一个终态（否则编排器的
    // 在途登记悬空）：经既有的延迟投递给"cancelled"；适配器已销毁则其守卫静默丢弃。
    for (auto &pending : m_pending) {
        if (pending->deadline)
            pending->deadline->stop();
        if (!pending->settled && pending->completion)
            deliverLater(pending->completion, false, QStringLiteral("cancelled"), QString());
        pending->settled = true;
    }
}

// ---- 钩子安装（额外 connect；不增长 setupUi/setupDisplayBar 既有函数体）----
void SeismicSectionAgentDisplay::installHooks() {
    auto *d = m_dock;
    auto *c = d->m_canvas;
    const auto user = [this](quint32 field) { noteUserField(field); };
    connect(d->m_cboColorMap, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [user](int) { user(FColorMap); });
    connect(d->m_chkInvert, &QCheckBox::toggled, this, [user](bool) { user(FColorMapInverted); });
    connect(d->m_cboDisplayMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [user](int) { user(FDisplayMode); });
    connect(d->m_spinThreshold, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [user](double) { user(FThreshold); });
    connect(d->m_btnPolarity, &QToolButton::toggled, this, [user](bool) { user(FPolarity); });
    connect(d->m_btnAgc, &QToolButton::toggled, this, [user](bool) { user(FAgcEnabled); });
    connect(d->m_spinAgcWindow, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [user](int) { user(FAgcWindowMs); });
    // 滑杆/数字框互为阻断同步：用户只触发其一，两者都算 gain 归用户
    connect(d->m_sliderGain, &QSlider::valueChanged, this, [user](int) { user(FGain); });
    connect(d->m_spinGain, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [user](double) { user(FGain); });
    connect(d->m_spinVExag, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [user](double) { user(FViewport); });
    for (QToolButton *button : {d->m_btnZoomIn, d->m_btnZoomOut, d->m_btnFit, d->m_btnReset})
        connect(button, &QToolButton::clicked, this, [user] { user(FViewport); });
    connect(c, &SeismicSectionCanvas::userViewportTouched, this, [user] { user(FViewport); });
    // 增益曲线对话框：原生处理槽先于本钩子执行且内含模态 exec()——点击时读"之前值"
    // 已是对话框关闭之后。改为按画布曲线与助手最后落盘曲线的漂移判定（取消不没收归属）。
    connect(d->m_btnGainCurve, &QToolButton::clicked, this, [this] {
        QTimer::singleShot(0, this, [this] { syncUserDrift(); });
    });
}

void SeismicSectionAgentDisplay::syncUserDrift() {
    // 没有原生信号可挂的用户编辑路径（增益曲线对话框）：画布曲线 ≠ 助手最后落盘的
    // 曲线即用户接管。适配器在每个工具入口先调用本函数，回执的归属/接管分栏才如实。
    if ((m_owned & FGainCurve) && !curvesEqual(m_appliedGainCurve, m_dock->m_canvas->gainCurve()))
        noteUserField(FGainCurve);
}

void SeismicSectionAgentDisplay::noteUserField(quint32 field) {
    if (m_owned & field)
        m_takenOver |= field; // 曾归助手的字段被用户接管（清除回执如实分栏）
    m_owned &= ~field;
}

// ---- 只读投影 ----
SeismicSectionAgentDisplay::Values SeismicSectionAgentDisplay::currentValues() const {
    const auto *c = m_dock->m_canvas;
    Values v;
    v.colorMap = static_cast<int>(c->colorMap());
    v.colorMapInverted = c->colorMapInverted();
    v.displayMode = static_cast<int>(c->displayMode());
    v.contrast = c->contrast();
    v.threshold = c->amplitudeThreshold();
    v.gain = c->gain();
    v.polarityInverted = c->polarityInverted();
    v.agcEnabled = c->agcEnabled();
    v.agcWindowMs = c->agcWindowMs();
    v.gainCurve = c->gainCurve();
    v.view = c->viewState();
    v.verticalExaggeration = c->verticalExaggeration();
    return v;
}

quint64 SeismicSectionAgentDisplay::displayRevision() const {
    return m_dock->m_canvas->displayRevision();
}

quint64 SeismicSectionAgentDisplay::paintRevision() const {
    return m_dock->m_canvas->paintRevision();
}

SeismicSectionAgentDisplay::Content SeismicSectionAgentDisplay::content() const {
    const auto *d = m_dock;
    const auto *c = d->m_canvas;
    Content out;
    if (!m_contentValid || !c->hasData())
        return out;
    out.valid = true;
    out.timeSlice = c->orientation() == SectionOrientation::TimeSlice;
    out.arbitrary = !out.timeSlice && (d->hasRoute() || !d->m_lastPathPoints.empty());
    if (!out.timeSlice && !out.arbitrary) {
        const SectionRef ref = c->sectionRef();
        if (ref.valid) {
            out.type = ref.type;
            out.lineNumber = ref.index;
        } else {
            out.arbitrary = true; // 无线号身份的直接喂图（测试/外部驱动）
        }
    }
    out.traces = c->traceCount();
    out.samples = c->sampleCount();
    out.sampleIntervalMs = c->sampleIntervalMs();
    out.firstSampleMs = c->startSampleMs();
    out.lastSampleMs = out.firstSampleMs + double(std::max(0, out.samples - 1)) * out.sampleIntervalMs;
    return out;
}

SeismicSectionAgentDisplay::PendingInfo SeismicSectionAgentDisplay::pending() const {
    const auto *d = m_dock;
    PendingInfo out;
    if (d->m_sliceTask) {
        out.active = true;
        out.type = d->m_sliceType;
        out.lineNumber = d->m_sliceIndex;
    } else if (d->m_extraction) {
        out.active = true;
        out.arbitrary = true;
    }
    if (out.active && d->m_sliceTask) {
        for (const auto &pending : m_pending) {
            if (!pending->settled && pending->dockRequest == d->m_sliceRequest)
                out.agentOwned = true;
        }
    }
    return out;
}

SeismicSectionAgentDisplay::SourceBinding SeismicSectionAgentDisplay::sourceBinding() const {
    SourceBinding out = m_source;
    if (!out.bound)
        return out;
    const auto volume = m_dock->m_volume;
    if (!volume || !volume->IsLoaded()) {
        out.fileIssue = QStringLiteral("volume_unloaded");
        return out;
    }
    const QString id = m_dock->m_catalogAssetId;
    out.trust = (!id.isEmpty() && id == out.assetId && m_dock->m_catalogVersionId == out.versionId)
                    ? QStringLiteral("catalog_match")
                    : QStringLiteral("host_bound");
    const QFileInfo info(paleo::fromFsPath(volume->Path()));
    if (!info.exists())
        out.fileIssue = QStringLiteral("file_missing");
    else if ((m_sourceSize >= 0 && info.size() != m_sourceSize) ||
             (m_sourceMtime.isValid() && info.lastModified() != m_sourceMtime))
        out.fileIssue = QStringLiteral("file_changed_since_load");
    return out;
}

void SeismicSectionAgentDisplay::bindSource(const QString &assetId, const QString &versionId) {
    m_source.assetId = assetId.left(paleo::agent::seismicdisplay::kMaxTextLength);
    m_source.versionId = versionId.left(paleo::agent::seismicdisplay::kMaxTextLength);
    m_source.bound = !assetId.isEmpty() && !versionId.isEmpty();
}

bool SeismicSectionAgentDisplay::viewportReady() const {
    const auto *c = m_dock->m_canvas;
    const QRect vp = c->logicalViewport();
    return m_contentValid && c->hasData() && c->orientation() == SectionOrientation::Vertical &&
           vp.width() > 1 && vp.height() > 1;
}

QStringList SeismicSectionAgentDisplay::navigationBlockers() const {
    const auto *d = m_dock;
    const auto *c = d->m_canvas;
    QStringList out;
    const int mode = d->m_cboSectionMode->currentIndex();
    if (mode == 2)
        out << QStringLiteral("time_slice");
    if (mode == 3 || d->hasRoute())
        out << QStringLiteral("arbitrary_line");
    if (!c->wells().empty())
        out << QStringLiteral("well_overlay");
    if (c->compareEnabled())
        out << QStringLiteral("compare");
    if (c->hasAttrOverlay())
        out << QStringLiteral("attr_overlay");
    if (c->hasZoneOverlay())
        out << QStringLiteral("zone_overlay");
    if (c->dualScaleEnabled())
        out << QStringLiteral("dual_scale");
    if (c->verticalUnit() == SectionVerticalUnit::DepthMeters)
        out << QStringLiteral("depth_unit");
    if (d->m_interpretationUnsaved)
        out << QStringLiteral("unsaved_interpretation");
    if (c->pickMode() != SectionPickMode::None)
        out << QStringLiteral("pick_mode");
    if (d->m_hasPendingViewReplay && taskBusy())
        out << QStringLiteral("bookmark_replay");
    else if (taskBusy())
        out << QStringLiteral("task_busy");
    return out;
}

// 在途任务（切片/任意线/卷帘/井旁道/解释计算/属性预览）
bool SeismicSectionAgentDisplay::taskBusy() const {
    const auto *d = m_dock;
    return d->m_sliceTask || d->m_extraction || d->m_compareTask || d->m_wellTraceTask ||
           d->m_trackTask || d->m_propTask || d->m_invTask || d->m_attrTask ||
           d->m_attrPreviewTask;
}

QStringList SeismicSectionAgentDisplay::viewportBlockers() const {
    const auto *d = m_dock;
    const auto *c = d->m_canvas;
    QStringList out;
    if (c->orientation() == SectionOrientation::TimeSlice || d->m_cboSectionMode->currentIndex() == 2)
        out << QStringLiteral("time_slice");
    if (c->dualScaleEnabled())
        out << QStringLiteral("dual_scale");
    if (c->verticalUnit() == SectionVerticalUnit::DepthMeters)
        out << QStringLiteral("depth_unit");
    if (d->m_sliceTask || d->m_extraction)
        out << QStringLiteral("extraction_in_flight");
    return out;
}

QStringList SeismicSectionAgentDisplay::displayBlockers() const {
    const auto *d = m_dock;
    QStringList out;
    if (!content().valid)
        out << QStringLiteral("no_content");
    if (d->m_sliceTask || d->m_extraction)
        out << QStringLiteral("extraction_in_flight");
    return out;
}

QStringList SeismicSectionAgentDisplay::fieldNames(quint32 fields) {
    QStringList out;
    const struct {
        quint32 bit;
        const char *name;
    } table[] = {
        {FColorMap, "color_map"},         {FColorMapInverted, "color_map_inverted"},
        {FDisplayMode, "display_mode"},   {FContrast, "contrast"},
        {FThreshold, "threshold"},        {FGain, "gain"},
        {FPolarity, "polarity"},          {FAgcEnabled, "agc_enabled"},
        {FAgcWindowMs, "agc_window_ms"},   {FGainCurve, "gain_curve"},
        {FViewport, "viewport"},
    };
    for (const auto &entry : table)
        if (fields & entry.bit)
            out << QLatin1String(entry.name);
    return out;
}

// ---- 原生控件同步：落到画布真实读回值；信号阻断，不二次触发原生 setter ----
QStringList SeismicSectionAgentDisplay::syncWidgets(const Values &values) {
    auto *d = m_dock;
    QStringList clamped;
    const QSignalBlocker b1(d->m_cboColorMap), b2(d->m_chkInvert), b3(d->m_cboDisplayMode),
        b4(d->m_spinThreshold), b5(d->m_btnPolarity), b6(d->m_btnAgc), b7(d->m_spinAgcWindow),
        b8(d->m_sliderGain), b9(d->m_spinGain), b10(d->m_spinVExag);
    d->m_cboColorMap->setCurrentIndex(values.colorMap);
    d->m_chkInvert->setChecked(values.colorMapInverted);
    d->m_cboDisplayMode->setCurrentIndex(values.displayMode);
    d->m_spinThreshold->setValue(values.threshold);
    if (values.threshold > d->m_spinThreshold->maximum() + 1e-9)
        clamped << QStringLiteral("threshold");
    d->m_btnPolarity->setChecked(values.polarityInverted);
    d->m_btnAgc->setChecked(values.agcEnabled);
    d->m_spinAgcWindow->setValue(values.agcWindowMs);
    d->m_spinAgcWindow->setEnabled(values.agcEnabled);
    d->m_spinGain->setValue(values.gain);
    d->m_sliderGain->setValue(qRound(values.gain * 100.0));
    if (values.gain < d->m_spinGain->minimum() - 1e-9 ||
        values.gain > d->m_spinGain->maximum() + 1e-9)
        clamped << QStringLiteral("gain");
    d->m_spinVExag->setValue(values.verticalExaggeration);
    return clamped;
}

// ---- typed 应用 ----
SeismicSectionAgentDisplay::ApplyResult
SeismicSectionAgentDisplay::apply(quint32 fields, const Values &target, bool viewportNativeRange) {
    ApplyResult out;
    auto *c = m_dock->m_canvas;
    const Values before = currentValues();
    const quint32 newlyOwned = fields & ~m_owned;
    // 新归助手的字段先记基线（= 覆盖前的用户值）
    copyFields(m_baseline, before, newlyOwned);
    m_owned |= fields;

    Values merged = before;
    copyFields(merged, target, fields);
    if (fields & kRenderFields)
        c->applyRenderBatch(merged.colorMap, merged.colorMapInverted, merged.displayMode,
                            merged.contrast, merged.threshold, false);
    if (fields & kGainFields) {
        c->applyGainBatch(merged.gain, merged.polarityInverted, merged.agcEnabled,
                          merged.agcWindowMs, merged.gainCurve, false);
        m_appliedGainCurve = c->gainCurve(); // 用户漂移判定的基准
    }
    if (fields & FViewport)
        c->applyViewportBatch(merged.view.zoomX, merged.view.zoomY, merged.view.panX,
                              merged.view.panY, merged.verticalExaggeration, viewportNativeRange);

    out.readback = currentValues();
    out.changed = diffMask(before, out.readback);
    // 与现状一致的请求值不构成覆盖：不记归属（agent_overrides 不虚增）
    m_owned &= ~(newlyOwned & ~out.changed);
    out.owned = m_owned;
    out.controlClamped = syncWidgets(out.readback);
    return out;
}

QStringList SeismicSectionAgentDisplay::restoreOwned(bool deferRebuild, quint32 *takenOver) {
    if (takenOver)
        *takenOver = m_takenOver;
    m_takenOver = 0;
    const quint32 owned = m_owned;
    if (!owned)
        return {};
    auto *c = m_dock->m_canvas;
    Values target = currentValues();
    copyFields(target, m_baseline, owned);
    if (owned & kRenderFields)
        c->applyRenderBatch(target.colorMap, target.colorMapInverted, target.displayMode,
                            target.contrast, target.threshold, deferRebuild);
    if (owned & kGainFields)
        c->applyGainBatch(target.gain, target.polarityInverted, target.agcEnabled,
                          target.agcWindowMs, target.gainCurve, deferRebuild);
    if ((owned & FViewport) && !deferRebuild)
        // 基线是画布上真实存在过的值：按原生 fit 口径原样写回，不钳（原生 fitToWindow 的
        // zoom 可超 64，经钳制路径"还原"会让用户的视窗回不到原值）。
        c->applyViewportBatch(target.view.zoomX, target.view.zoomY, target.view.panX,
                              target.view.panY, target.verticalExaggeration, true);
    m_owned = 0;
    if (!deferRebuild)
        syncWidgets(currentValues());
    return fieldNames(owned);
}

SeismicSectionAgentDisplay::Values
SeismicSectionAgentDisplay::fitValues(double verticalExaggeration) const {
    const auto *c = m_dock->m_canvas;
    const QRect vp = c->logicalViewport();
    Values v = currentValues();
    v.view.zoomX = double(vp.width()) / double(std::max(1, c->traceCount()));
    v.view.zoomY = double(vp.height()) / double(std::max(1, c->sampleCount())) *
                   verticalExaggeration;
    v.view.panX = 0.0;
    v.view.panY = 0.0;
    v.verticalExaggeration = verticalExaggeration;
    return v;
}

bool SeismicSectionAgentDisplay::windowValues(int traceStart, int traceEnd, double twtTopMs,
                                              double twtBottomMs, Values *out, bool *clamped,
                                              QString *clampReason, QString *rejectCode) const {
    const auto *c = m_dock->m_canvas;
    if (!viewportReady()) {
        *rejectCode = QStringLiteral("viewport_not_ready");
        return false;
    }
    const int traces = c->traceCount();
    const int samples = c->sampleCount();
    const double t0 = c->startSampleMs();
    const double dt = c->sampleIntervalMs();
    const double lastRow = double(std::max(1, samples) - 1);
    const double row0 = (twtTopMs - t0) / dt;
    const double row1 = (twtBottomMs - t0) / dt;
    // 完全不相交/非法：零副作用拒绝（不静默吸附）
    if (traceStart >= traces || row1 <= 0.0 || row0 >= lastRow || !std::isfinite(row0) ||
        !std::isfinite(row1)) {
        *rejectCode = QStringLiteral("window_outside_section");
        return false;
    }
    *clamped = false;
    clampReason->clear();
    const double clampedRow0 = std::max(0.0, row0);
    const double clampedRow1 = std::min(lastRow, row1);
    const int clampedTraceEnd = std::min(traces, traceEnd);
    if (clampedRow0 != row0 || clampedRow1 != row1 || clampedTraceEnd != traceEnd) {
        *clamped = true;
        *clampReason = QStringLiteral("intersected_with_section");
    }
    const QRect vp = c->logicalViewport();
    double zoomX = double(vp.width()) / double(clampedTraceEnd - traceStart);
    double zoomY = double(vp.height()) / (clampedRow1 - clampedRow0);
    const double zoomMin = 0.12;
    const double zoomMax = 64.0;
    if (zoomX < zoomMin || zoomX > zoomMax || zoomY < zoomMin || zoomY > zoomMax) {
        *clamped = true;
        if (clampReason->isEmpty())
            *clampReason = QStringLiteral("zoom_limit");
    }
    zoomX = std::clamp(zoomX, zoomMin, zoomMax);
    zoomY = std::clamp(zoomY, zoomMin, zoomMax);

    Values v = currentValues();
    v.view.zoomX = zoomX;
    v.view.zoomY = zoomY;
    v.view.panX = -double(traceStart) * zoomX;
    v.view.panY = -clampedRow0 * zoomY;
    // 名义纵向拉伸 = 按当前窗口反推（此后用户 fit 回到同一纵向比例）
    v.verticalExaggeration =
        std::clamp(zoomY * double(samples) / double(vp.height()), 0.1, 20.0);
    *out = v;
    return true;
}

// ---- 原生路径钩子 ----
void SeismicSectionAgentDisplay::onSliceRequest(SgySliceType type, int index, quint64 request) {
    // 新导航到来：旧的未决 Agent 取片已被顶替——如实结案，不等截止
    std::vector<PendingSelect *> stale;
    for (auto &pending : m_pending)
        if (!pending->settled && pending->dockRequest != request)
            stale.push_back(pending.get());
    for (PendingSelect *pending : stale)
        settle(pending, false, QStringLiteral("superseded"), QString());
    if (m_selectIntent && m_selectIntent->type == type && m_selectIntent->lineNumber == index)
        m_selectIntent->dockRequest = request;
}

void SeismicSectionAgentDisplay::beforeContentReplace() {
    // 换内容前归还归助手的 render/gain 字段（延迟重建：紧随的 setSectionData 会按
    // 归还后的参数重建一次）；视窗由原生 fitToWindow 复位，归属随之作废。
    if (m_owned & (kRenderFields | kGainFields)) {
        if (!restoreOwned(true).isEmpty())
            m_widgetSyncPending = true; // 新内容上屏后把控件读数同步到归还后的真实值
    }
    m_owned &= ~FViewport;
    m_takenOver = 0;
    ++m_contentSerial;
    m_contentValid = false;
}

void SeismicSectionAgentDisplay::onContentLoaded(quint64 request) {
    m_contentValid = true;
    if (m_widgetSyncPending) {
        m_widgetSyncPending = false;
        syncWidgets(currentValues());
    }
    std::vector<PendingSelect *> matched;
    for (auto &pending : m_pending)
        if (!pending->settled && pending->dockRequest == request)
            matched.push_back(pending.get());
    // F7-7：同步成功回调发生在 selectLine 把 pending 入 m_pending 之前——
    // 补匹配 m_selectIntent（dockRequest 已由 onSliceRequest 绑定），由
    // selectLine 的 settled 分支同步交付终态。
    if (m_selectIntent && !m_selectIntent->settled &&
        m_selectIntent->dockRequest == request &&
        std::find(matched.begin(), matched.end(), m_selectIntent) == matched.end())
        matched.push_back(m_selectIntent);
    for (PendingSelect *pending : matched)
        settle(pending, true, QStringLiteral("ready"), QString());
}

void SeismicSectionAgentDisplay::onContentFailed(quint64 request, const QString &error) {
    ++m_contentSerial;
    m_contentValid = false;
    m_owned &= ~FViewport;
    m_takenOver = 0;
    std::vector<PendingSelect *> matched;
    for (auto &pending : m_pending)
        if (!pending->settled && pending->dockRequest == request)
            matched.push_back(pending.get());
    // F7-7：同步失败回调（如任务服务未连接）同样在 pending 入 m_pending 前
    // 到达——匹配 m_selectIntent 让 selectLine 立即返回真实 extraction_failed
    // 原因，不再等到 deadline 误报 select_timeout。
    if (m_selectIntent && !m_selectIntent->settled &&
        m_selectIntent->dockRequest == request &&
        std::find(matched.begin(), matched.end(), m_selectIntent) == matched.end())
        matched.push_back(m_selectIntent);
    for (PendingSelect *pending : matched)
        settle(pending, false, QStringLiteral("extraction_failed"), error);
}

void SeismicSectionAgentDisplay::onVolumeChanged() {
    std::vector<PendingSelect *> all;
    for (auto &pending : m_pending)
        all.push_back(pending.get());
    for (PendingSelect *pending : all)
        settle(pending, false, QStringLiteral("volume_changed"), QString());
    if (m_owned)
        restoreOwned(false);
    m_owned = 0;
    m_takenOver = 0;
    ++m_contentSerial;
    ++m_volumeSerial;
    m_contentValid = false;
    m_source = SourceBinding{};
    m_sourceSize = -1;
    m_sourceMtime = QDateTime();
    m_source.fileName.clear();
}

// m_volume 已赋值（装载完成或置空）：记录来源文件的装载时基线，供 file_issue 比对。
void SeismicSectionAgentDisplay::onVolumeInstalled() {
    m_sourceSize = -1;
    m_sourceMtime = QDateTime();
    m_source.fileName.clear();
    const auto volume = m_dock->m_volume;
    if (volume && volume->IsLoaded()) {
        const QFileInfo info(paleo::fromFsPath(volume->Path()));
        if (info.exists()) {
            m_sourceSize = info.size();
            m_sourceMtime = info.lastModified();
            m_source.fileName = info.fileName();
        }
    }
}

// ---- typed 取片 ----
bool SeismicSectionAgentDisplay::selectLine(SgySliceType type, int lineNumber,
                                           const SelectCompletion &done,
                                           SelectVerdict *verdict) {
    const auto reject = [verdict](bool ok, const QString &code, const QString &detail) {
        if (verdict)
            *verdict = SelectVerdict{ok, code, detail};
        return false;
    };
    if (verdict)
        *verdict = SelectVerdict{};
    if (!done)
        return reject(false, QStringLiteral("internal_error"), QString());
    auto *d = m_dock;
    const auto volume = d->m_volume;
    if (!volume || !volume->IsLoaded())
        return reject(false, QStringLiteral("no_volume"), QString());
    if (type != SgySliceType::Inline && type != SgySliceType::Xline)
        return reject(false, QStringLiteral("unsupported_axis"), QString());
    const bool isInline = type == SgySliceType::Inline;
    const std::vector<int> lines = isInline ? volume->InlineValues() : volume->XlineValues();
    if (std::find(lines.begin(), lines.end(), lineNumber) == lines.end())
        return reject(false, QStringLiteral("line_not_found"), QString());
    // 资源准入前置：按当前体真实几何复核格点预算（线号表长度 × 样点数）。超限在
    // 任何显示修改之前零副作用拒绝；服务层 startDataPlane 的 per-request 限额是
    // 几何漂移时的第二道防线。
    {
        const qint64 columns = isInline ? qint64(volume->XlineValues().size())
                                         : qint64(volume->InlineValues().size());
        // 注意 SampleMax() 是最大样点下标（ns-1），格点数要用 SampleCount()。
        const qint64 cells = columns * qint64(volume->SampleCount());
        if (cells > paleo::agent::seismicdisplay::kMaxSliceCells)
            return reject(false, QStringLiteral("slice_budget_exceeded"),
                          QStringLiteral("%1 cells").arg(cells));
    }
    const QStringList blockers = navigationBlockers();
    if (!blockers.isEmpty())
        return reject(false, QStringLiteral("blocked"), blockers.join(QLatin1Char(',')));

    const Content current = content();
    const int modeIndex = isInline ? 0 : 1;
    if (current.valid && !current.arbitrary && !current.timeSlice && current.type == type &&
        current.lineNumber == lineNumber && d->m_cboSectionMode->currentIndex() == modeIndex) {
        return reject(true, QStringLiteral("unchanged"), QString());
    }
    // 无在途请求时陈旧的书签回放位不得套到本次取片（零副作用的 unchanged 不动它）
    d->m_hasPendingViewReplay = false;
    if (d->m_cboSectionMode->currentIndex() != modeIndex) {
        // 落模式位会触发一次中线提取：同样是 Agent 发起，先挂上限额再落位
        //（extractSliceAsync 入口一次性消费，早退也不外溢）。
        d->m_nextSliceLimit = paleo::agent::seismicdisplay::kMaxSliceCells;
        d->setSectionMode(modeIndex); // 下面的显式取片立即顶替
    }
    {
        // 线号落到滑杆/数字框：显式取片才是唯一请求源
        const QSignalBlocker b1(d->m_sliderSlice), b2(d->m_spinSlice);
        d->m_sliderSlice->setValue(lineNumber);
        d->m_spinSlice->setValue(lineNumber);
    }

    auto pending = std::make_unique<PendingSelect>();
    pending->type = type;
    pending->lineNumber = lineNumber;
    pending->completion = done;
    m_selectIntent = pending.get();
    // 资源准入：Agent 取片按独立更小限额准入（格点 ≤ kMaxSliceCells；工作集按每格
    // ≤ 32 B 计 ≤ kMaxSliceWorksetBytes）。去抖早退等未消费时复位，不泄漏给用户请求。
    d->m_nextSliceLimit = paleo::agent::seismicdisplay::kMaxSliceCells;
    d->extractSliceAsync(type, lineNumber);
    d->m_nextSliceLimit = 0;
    m_selectIntent = nullptr;
    if (pending->dockRequest == 0 && d->m_sliceTask && d->m_sliceRequest != 0 &&
        d->m_sliceType == type && d->m_sliceIndex == lineNumber) {
        // 去抖早退：dock 已有同型同号切片在途（典型是上面落模式位触发的中线
        // 提取恰好就是本线）。挂到它的请求号上，由既有完成钩子结案，不另发请求。
        pending->dockRequest = d->m_sliceRequest;
    }
    if (pending->dockRequest == 0) {
        // extractSliceAsync 早退（任务服务未注入等）：画布已给原因态
        return reject(false, QStringLiteral("extraction_refused"), d->m_canvas->noDataReason());
    }
    if (pending->settled) {
        // 服务同步回调（立即失败路径）已在钩子里结案：同步终态
        return reject(pending->ok, pending->code, pending->detail);
    }
    pending->deadline = new QTimer(this);
    pending->deadline->setSingleShot(true);
    connect(pending->deadline, &QTimer::timeout, this,
            [this, raw = pending.get()] { settle(raw, false, QStringLiteral("select_timeout"), QString()); });
    pending->deadline->start(paleo::agent::seismicdisplay::kSelectDeadlineMs);
    m_pending.push_back(std::move(pending));
    return true;
}

void SeismicSectionAgentDisplay::cancelPending() {
    std::vector<PendingSelect *> all;
    for (auto &pending : m_pending)
        all.push_back(pending.get());
    for (PendingSelect *pending : all)
        settle(pending, false, QStringLiteral("cancelled"), QString());
}

// ---- dock 主体 TU 的一行钩子（空指针安全；dock 构造期之前无调用者）----
void SeismicSectionDockWidget::agentDisplayInstall() {
    m_agentDisplay = new SeismicSectionAgentDisplay(this);
    m_agentDisplay->installHooks();
}

void SeismicSectionDockWidget::agentDisplayOnSliceRequest(SgySliceType type, int index,
                                                           quint64 request) {
    if (m_agentDisplay)
        m_agentDisplay->onSliceRequest(type, index, request);
}

void SeismicSectionDockWidget::agentDisplayBeforeContentReplace() {
    if (m_agentDisplay)
        m_agentDisplay->beforeContentReplace();
}

void SeismicSectionDockWidget::agentDisplayOnContentLoaded(quint64 request) {
    if (m_agentDisplay)
        m_agentDisplay->onContentLoaded(request);
}

void SeismicSectionDockWidget::agentDisplayOnContentFailed(quint64 request, const QString &error) {
    if (m_agentDisplay)
        m_agentDisplay->onContentFailed(request, error);
}

void SeismicSectionDockWidget::agentDisplayOnVolumeChanged() {
    if (m_agentDisplay)
        m_agentDisplay->onVolumeChanged();
}

void SeismicSectionDockWidget::agentDisplayOnVolumeInstalled() {
    if (m_agentDisplay)
        m_agentDisplay->onVolumeInstalled();
}

void SeismicSectionDockWidget::agentDisplayOnBookmarkApplied() {
    if (m_agentDisplay)
        m_agentDisplay->noteUserField(SeismicSectionAgentDisplay::FViewport);
}

// ---- 内部 ----
void SeismicSectionAgentDisplay::settle(PendingSelect *pending, bool ok, const QString &code,
                                        const QString &detail) {
    if (!pending || pending->settled)
        return;
    pending->settled = true;
    pending->ok = ok;
    pending->code = code;
    pending->detail = detail;
    if (pending->deadline) {
        pending->deadline->stop();
        pending->deadline->deleteLater(); // 一次取片一个定时器：结案即释放，不随调用次数累积
        pending->deadline = nullptr;
    }
    const auto it = std::find_if(m_pending.begin(), m_pending.end(),
                                [pending](const auto &entry) { return entry.get() == pending; });
    if (it == m_pending.end())
        return; // 仍在 selectLine 调用栈内：由 selectLine 统一交付
    SelectCompletion completion = pending->completion;
    m_pending.erase(it);
    deliverLater(completion, ok, code, detail);
}

} // namespace seismic
