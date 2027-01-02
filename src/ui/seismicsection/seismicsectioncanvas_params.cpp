// 层：视图
// 方向 65：画布显示参数与叠加数据入口 TU——D2.3 阈值/极性、D2.4 AGC/增益曲线、
// D2.5 双刻度、D2.7 纵向拉伸、D2.8 色标反转，以及 D4 解释与 D5.3/D5.4/D5.7 的
// 叠加 setter（画布只画不存，模型归 dock）。
#include "ui/seismicsection/seismicsectioncanvas.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace seismic {

// ---- D2.8 反转 ----
void SeismicSectionCanvas::setColorMapInverted(bool inverted) {
    if (m_cmapInverted != inverted) {
        touchDisplay();
        m_cmapInverted = inverted;
        rebuildColorLut();
        rebuildImage();
        rebuildAttrImage();
        if (!m_zoneOverlay.values.empty())
            rebuildZoneImage();
        // 与 setColorMap 同款：卷帘 B 图随 LUT 反转重烘（setGain 同款）。
        if (m_compareEnabled && !m_compareSlice.values.empty())
            setCompareData(m_compareSlice, m_compareLabel);
        update();
    }
}

// ---- D2.2 显示三模 ----
void SeismicSectionCanvas::setDisplayMode(SectionDisplayMode mode) {
    if (m_displayMode != mode) {
        touchDisplay();
        m_displayMode = mode;
        update();
    }
}

// ---- D2.3 密度阈值（低于阈值*absMax 的振幅按 0 显示）----
void SeismicSectionCanvas::setAmplitudeThreshold(float threshold) {
    const float clamped = std::clamp(threshold, 0.0f, 0.95f);
    if (std::abs(m_threshold - clamped) > 1e-3f) {
        touchDisplay();
        m_threshold = clamped;
        rebuildImage();
        update();
    }
}

// ---- D2.3 极性反转 ----
void SeismicSectionCanvas::setPolarityInverted(bool inverted) {
    if (m_polarityInverted != inverted) {
        touchDisplay();
        m_polarityInverted = inverted;
        rebuildDisplayValues();
        rebuildImage();
        // 卷帘 B 图按同款极性重烘（D2.10 对比两半必须同配方；AGC/增益曲线
        // B 侧不消费——既有口径，参数变化无需重烘）。
        if (m_compareEnabled && !m_compareSlice.values.empty())
            setCompareData(m_compareSlice, m_compareLabel);
        update();
    }
}

// ---- D2.4 AGC：滑动窗 RMS 归一 ----
void SeismicSectionCanvas::setAgcEnabled(bool enabled, int windowMs) {
    const int clampedWin = std::clamp(windowMs, 20, 5000);
    if (m_agcEnabled != enabled || m_agcWindowMs != clampedWin) {
        touchDisplay();
        m_agcEnabled = enabled;
        m_agcWindowMs = clampedWin;
        rebuildDisplayValues();
        rebuildImage();
        update();
    }
}

// ---- D2.4 手动增益曲线 ----
void SeismicSectionCanvas::setGainCurve(const std::vector<SectionGainNode> &nodes) {
    touchDisplay();
    m_gainCurve.clear();
    m_gainCurve.reserve(nodes.size());
    // 非有限节点丢弃（与 applyGainBatch 的 isfinite 拒绝同口径）：NaN 进
    // std::sort 会破坏严格弱序，gainAtTwt 也会被静默污染。
    for (const SectionGainNode &node : nodes)
        if (std::isfinite(node.twtMs) && std::isfinite(node.gain))
            m_gainCurve.push_back(node);
    std::sort(m_gainCurve.begin(), m_gainCurve.end(),
              [](const SectionGainNode &a, const SectionGainNode &b) { return a.twtMs < b.twtMs; });
    // 清空曲线同样是状态变更——旧实现只在非空时重建，清空后屏幕保持旧
    // 曲线渲染。重建先走显示缓冲（增益即作用于它），再出图。
    rebuildDisplayValues();
    rebuildImage();
    update();
}

float SeismicSectionCanvas::gainAtTwt(double twtMs) const {
    if (m_gainCurve.empty())
        return 1.0f;
    if (twtMs <= m_gainCurve.front().twtMs)
        return static_cast<float>(m_gainCurve.front().gain);
    if (twtMs >= m_gainCurve.back().twtMs)
        return static_cast<float>(m_gainCurve.back().gain);
    for (std::size_t i = 1; i < m_gainCurve.size(); ++i) {
        if (twtMs <= m_gainCurve[i].twtMs) {
            const double t = (twtMs - m_gainCurve[i - 1].twtMs) /
                             std::max(1e-9, m_gainCurve[i].twtMs - m_gainCurve[i - 1].twtMs);
            return static_cast<float>(m_gainCurve[i - 1].gain +
                                      t * (m_gainCurve[i].gain - m_gainCurve[i - 1].gain));
        }
    }
    return 1.0f;
}

// ---- D2.5 双刻度 ----
void SeismicSectionCanvas::setDualScaleEnabled(bool enabled) {
    if (m_dualScale != enabled) {
        m_dualScale = enabled;
        update();
    }
}

// ---- D2.12 书签视口状态 ----
SectionViewState SeismicSectionCanvas::viewState() const {
    return SectionViewState{m_zoomX, m_zoomY, m_panX, m_panY};
}

void SeismicSectionCanvas::setViewState(const SectionViewState &state) {
    // 归还已捕获视窗（书签/定位/重放）：保留原生 fit 缩放，不钳 [0.12,64]
    //（与 applyViewportBatch 的 nativeRange 语义一致）。
    m_zoomX = state.zoomX;
    m_zoomY = state.zoomY;
    m_panX = state.panX;
    m_panY = state.panY;
    touchDisplay();
    emit zoomChanged(m_zoomX);
    update();
}

// ---- D2.7 纵向拉伸系数 ----
void SeismicSectionCanvas::setVerticalExaggeration(double factor) {
    const double clamped = std::clamp(factor, 0.1, 20.0);
    if (std::abs(m_vExag - clamped) > 1e-4) {
        const double ratio = clamped / std::max(1e-6, m_vExag);
        touchDisplay();
        m_vExag = clamped;
        // 以视口中心为锚缩放纵向
        const QRect vp = viewportRect();
        const double centerY = vp.center().y();
        const double timeCenter = pixelToTime(centerY);
        m_zoomY = std::clamp(m_zoomY * ratio, 0.12, 64.0);
        m_panY = centerY - m_topMargin - ((timeCenter - m_t0Ms) / m_dtMs) * m_zoomY;
        update();
    }
}


void SeismicSectionCanvas::setGain(float gain) {
    const float clamped = std::clamp(gain, 0.05f, 20.0f);
    if (std::abs(m_gain - clamped) > 1e-4f) {
        touchDisplay();
        m_gain = clamped;
        rebuildImage();
        // 卷帘 B 图按同款增益重烘（旧实现只重烘 A——参数变了帘右陈旧）。
        if (m_compareEnabled && !m_compareSlice.values.empty())
            setCompareData(m_compareSlice, m_compareLabel);
        update();
    }
}

void SeismicSectionCanvas::setContrast(float contrast) {
    const float clamped = std::clamp(contrast, 0.2f, 5.0f);
    if (std::abs(m_contrast - clamped) > 1e-4f) {
        touchDisplay();
        m_contrast = clamped;
        rebuildImage();
        if (m_compareEnabled && !m_compareSlice.values.empty())
            setCompareData(m_compareSlice, m_compareLabel);
        update();
    }
}

void SeismicSectionCanvas::setVerticalUnit(SectionVerticalUnit unit) {
    if (m_vertUnit != unit) {
        m_vertUnit = unit;
        update();
    }
}

void SeismicSectionCanvas::setShowWells(bool show) {
    if (m_showWells != show) {
        m_showWells = show;
        update();
    }
}

void SeismicSectionCanvas::setShowFormationTops(bool show) {
    if (m_showTops != show) {
        m_showTops = show;
        update();
    }
}

void SeismicSectionCanvas::setShowWellCurves(bool show) {
    if (m_showCurves != show) {
        m_showCurves = show;
        update();
    }
}

void SeismicSectionCanvas::setBufferDistanceM(double bufferM) {
    if (std::abs(m_bufferDistanceM - bufferM) > 0.1) {
        m_bufferDistanceM = bufferM;
        for (auto &w : m_wells) {
            w.isWithinBuffer = (std::abs(w.offsetDistanceM) <= m_bufferDistanceM);
            selectSectionHorizonTies(w, m_bufferDistanceM);
        }
        update();
    }
}


// ---- D5.3/D5.4/D5.7 井轨迹 / 合成记录 / 多井开关 ----
void SeismicSectionCanvas::setWellTrajectories(const std::vector<WellTrajectory> &traj) {
    m_wellTrajectories = traj;
    update();
}

void SeismicSectionCanvas::setSyntheticOverlays(const std::vector<SyntheticOverlay> &overlays) {
    m_syntheticOverlays = overlays;
    update();
}

void SeismicSectionCanvas::setMaxVisibleWells(int n) {
    m_maxVisibleWells = std::max(0, n);
    update();
}

// ---- D4 解释：拾取/断层模式 ----
void SeismicSectionCanvas::setPickMode(SectionPickMode mode) {
    if (m_pickMode != mode) {
        m_pickMode = mode;
        m_faultDraft.clear();
        m_zoneDraftActive = false;
        m_draggingMarkerId.clear();
        setCursor(mode == SectionPickMode::None ? Qt::CrossCursor : Qt::PointingHandCursor);
        update();
    }
}

void SeismicSectionCanvas::setPickOverlays(const QList<SeismicPick> &picks,
                                           const QList<SeismicFaultSegment> &faults) {
    m_pickOverlays = picks;
    m_faultOverlays = faults;
    update();
}

void SeismicSectionCanvas::setFaultStickOverlays(
    const QVector<SeismicSectionCanvas::FaultStickDisplay> &sticks) {
    m_faultStickOverlays = sticks;
    update();
}

void SeismicSectionCanvas::setFaultSurfaceCut(
    const SeismicSectionCanvas::FaultSurfaceCutDisplay &cut) {
    m_faultSurfaceCut = cut;
    update();
}

void SeismicSectionCanvas::setPointMarkerOverlays(const QVector<SectionPointMarkerDisplay> &markers) {
    m_pointMarkerOverlays = markers;
    update();
}

void SeismicSectionCanvas::setMapSyncCursor(bool visible, double traceFrac) {
    const double clamped = std::clamp(traceFrac, 0.0, 1.0);
    if (m_mapSyncCursorVisible == visible && (!visible || std::abs(m_mapSyncTraceFrac - clamped) < 1e-5))
        return;
    m_mapSyncCursorVisible = visible;
    m_mapSyncTraceFrac = clamped;
    update();
}

void SeismicSectionCanvas::centerOnTraceFrac(double traceFrac, double twtMs) {
    if (!hasData()) return;
    const QRect vp = viewportRect();
    const double tracePos = std::clamp(traceFrac, 0.0, 1.0) * std::max(1, m_traces - 1);
    m_panX = (vp.width() * 0.5) - tracePos * m_zoomX;
    if (std::isfinite(twtMs) && m_orientation == SectionOrientation::Vertical && m_dtMs > 1e-6f) {
        m_panY = (vp.height() * 0.5) - ((twtMs - m_t0Ms) / m_dtMs) * m_zoomY;
    }
    m_mapSyncCursorVisible = true;
    m_mapSyncTraceFrac = std::clamp(traceFrac, 0.0, 1.0);
    touchDisplay();
    update();
}

} // namespace seismic
