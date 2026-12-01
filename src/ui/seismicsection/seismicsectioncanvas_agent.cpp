// 层：视图
// L2 Agent 显示原子：画布 typed 批量应用。一次 patch 恰一次显示缓冲/纹理重建
// （逐字段 setter 在多字段 patch 中会重复重建；此处合并判定后统一重建，重建
// 步骤与既有 setter 链逐步等价）。实现在独立 TU——不增长 _params.cpp 既有函数体。
#include "ui/seismicsection/seismicsectioncanvas.h"

#include <algorithm>
#include <cmath>

namespace seismic {

namespace {

// 与既有 setter 的判定容差一致（setGain/setContrast 1e-4，setAmplitudeThreshold 1e-3）
constexpr float kFloatTolerance = 1e-4f;
constexpr int kMaxBatchGainCurveNodes = 32;

bool gainCurvesEqual(const std::vector<SectionGainNode> &a,
                     const std::vector<SectionGainNode> &b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].twtMs != b[i].twtMs || std::abs(a[i].gain - b[i].gain) > kFloatTolerance)
            return false;
    }
    return true;
}

} // namespace

// ---- 批量重建（render 组与 gain 组共用；setCompareData 内部 update，幂等）----
void SeismicSectionCanvas::rebuildDisplayBatch() {
    rebuildImage();
    rebuildAttrImage();
    if (!m_zoneOverlay.values.empty())
        rebuildZoneImage();
    // 卷帘 B 图按同款参数重烘（参数变了帘右不得陈旧）
    if (m_compareEnabled && !m_compareSlice.values.empty())
        setCompareData(m_compareSlice, m_compareLabel);
    update();
}

// ---- render 组：色标/反转/显示模式/对比度/阈值 ----
bool SeismicSectionCanvas::applyRenderBatch(int colorMap, bool colorMapInverted, int displayMode,
                                            float contrast, float threshold, bool deferRebuild) {
    // 外部已按工具层真实范围校验；此处是画布自守（越界 = 零变更）
    if (colorMap < 0 || colorMap >= kSectionColorMapCount)
        return false;
    if (displayMode < static_cast<int>(SectionDisplayMode::Density) ||
        displayMode > static_cast<int>(SectionDisplayMode::Mixed))
        return false;
    if (!std::isfinite(contrast) || contrast < 0.2f || contrast > 5.0f)
        return false;
    if (!std::isfinite(threshold) || threshold < 0.0f || threshold > 0.95f)
        return false;

    const auto cmap = static_cast<SectionColorMapType>(colorMap);
    const auto mode = static_cast<SectionDisplayMode>(displayMode);
    const bool lutChanged = (m_colorMap != cmap) || (m_cmapInverted != colorMapInverted);
    const bool changed = lutChanged || m_displayMode != mode ||
                         std::abs(m_contrast - contrast) > kFloatTolerance ||
                         std::abs(m_threshold - threshold) > 1e-3f;
    if (!changed)
        return true; // 与现状一致：零变更、不推进修订

    m_colorMap = cmap;
    m_cmapInverted = colorMapInverted;
    m_displayMode = mode;
    m_contrast = contrast;
    m_threshold = threshold;
    touchDisplay();
    if (lutChanged)
        rebuildColorLut(); // 色标条/卷帘 B 图即时依赖 LUT，不可延迟
    if (!deferRebuild)
        rebuildDisplayBatch();
    return true;
}

// ---- gain 组：增益/极性/AGC/增益曲线 ----
bool SeismicSectionCanvas::applyGainBatch(float gain, bool polarityInverted, bool agcEnabled,
                                          int agcWindowMs,
                                          const std::vector<SectionGainNode> &gainCurve,
                                          bool deferRebuild) {
    if (!std::isfinite(gain) || gain < 0.05f || gain > 20.0f)
        return false;
    if (agcWindowMs < 20 || agcWindowMs > 5000)
        return false;
    if (gainCurve.size() > static_cast<std::size_t>(kMaxBatchGainCurveNodes))
        return false;
    for (const SectionGainNode &node : gainCurve) {
        if (!std::isfinite(node.twtMs) || !std::isfinite(node.gain) ||
            node.gain < 0.01 || node.gain > 100.0)
            return false;
    }

    std::vector<SectionGainNode> sortedCurve = gainCurve;
    std::sort(sortedCurve.begin(), sortedCurve.end(),
              [](const SectionGainNode &a, const SectionGainNode &b) {
                  return a.twtMs < b.twtMs;
              });

    const bool curveChanged = !gainCurvesEqual(m_gainCurve, sortedCurve);
    const bool valuesChanged = curveChanged || (m_polarityInverted != polarityInverted) ||
                               (m_agcEnabled != agcEnabled) ||
                               (m_agcWindowMs != agcWindowMs);
    const bool changed = valuesChanged || std::abs(m_gain - gain) > kFloatTolerance;
    if (!changed)
        return true;

    m_gain = gain;
    m_polarityInverted = polarityInverted;
    m_agcEnabled = agcEnabled;
    m_agcWindowMs = agcWindowMs;
    if (curveChanged)
        m_gainCurve = sortedCurve;
    touchDisplay();
    if (!deferRebuild) {
        if (valuesChanged)
            rebuildDisplayValues();
        rebuildDisplayBatch();
    }
    return true;
}

// ---- 视窗组：zoom/pan/纵向拉伸单次提交 ----
void SeismicSectionCanvas::applyViewportBatch(double zoomX, double zoomY, double panX, double panY,
                                              double verticalExaggeration, bool nativeRange) {
    if (!std::isfinite(zoomX) || !std::isfinite(zoomY) || !std::isfinite(panX) ||
        !std::isfinite(panY) || !std::isfinite(verticalExaggeration))
        return;
    const double nextZoomX = nativeRange ? zoomX : std::clamp(zoomX, 0.12, 64.0);
    const double nextZoomY = nativeRange ? zoomY : std::clamp(zoomY, 0.12, 64.0);
    const double nextVExag = std::clamp(verticalExaggeration, 0.1, 20.0);
    if (std::abs(m_zoomX - nextZoomX) <= 1e-12 && std::abs(m_zoomY - nextZoomY) <= 1e-12 &&
        std::abs(m_panX - panX) <= 1e-12 && std::abs(m_panY - panY) <= 1e-12 &&
        std::abs(m_vExag - nextVExag) <= 1e-9)
        return;
    m_zoomX = nextZoomX;
    m_zoomY = nextZoomY;
    m_panX = panX;
    m_panY = panY;
    m_vExag = nextVExag;
    touchDisplay();
    emit zoomChanged(m_zoomX);
    update();
}

} // namespace seismic
