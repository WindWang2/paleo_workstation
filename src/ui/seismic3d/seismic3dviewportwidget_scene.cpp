// 层：视图
// Seismic3DViewportWidget 场景内容设置器：叠层/传递函数/井/断层/层位/次级体（file-budget 拆分）

#include "seismic3dviewportwidget.h"
#include "seismic3dcolormap.h"
#include <QKeyEvent>
#include <QPainter>
#include "../paleotheme_tokens.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <glm/ext/matrix_projection.hpp>
#include <limits>
#include <glm/gtc/matrix_inverse.hpp>

namespace seismic {

void Seismic3DViewportWidget::setStackVisible(bool visible) {
    if (visible)
        agentBridge().reportUnsupported(QStringLiteral("stack_content"));
    sliceRenderer_.SetStackVisible(visible);
    update();
}

bool Seismic3DViewportWidget::isStackVisible() const {
    return sliceRenderer_.IsStackVisible();
}

void Seismic3DViewportWidget::setStackLayerCount(int count) {
    const int clamped = std::clamp(count, 0, SeismicSliceRenderer::kMaxStackLayers);
    if (clamped == stackLayerCount_)
        return;
    // 只显示前 N 层（层序 = 体积分布序）
    for (int i = 0; i < SeismicSliceRenderer::kMaxStackLayers; ++i)
        sliceRenderer_.SetStackLayerVisible(i, i < clamped);
    stackLayerCount_ = clamped;
    update();
}

void Seismic3DViewportWidget::setSliceAlpha(float alpha) {
    sliceRenderer_.SetSliceAlpha(alpha);
    agentBridge().noteRenderRequested();
}

// D7.1：LUT 重传（256B）。enable 翻转时切片/堆叠层纹理需按新模式重喂——
// 由面板持有 values 缓存方（cachedSlices_/堆叠缓存）负责，视口只管 LUT。
bool Seismic3DViewportWidget::setTransferFunction(const std::vector<unsigned char> &lutRgba, bool enable) {
    tfLutBytes_ = lutRgba;
    tfActive_ = enable;
    agentBridge().prepareTransferFunctionUpload();
    if (!glInitialized_ || lutRgba.size() != 256 * 4)
        return true;
    makeCurrent();
    const bool ok = sliceRenderer_.SetTransferFunction(this, lutRgba, enable);
    doneCurrent();
    agentBridge().noteTransferFunctionUploadResult(ok);
    update();
    return ok;
}

QImage Seismic3DViewportWidget::grabViewportImage() {
    if (!glInitialized_)
        return QImage();
    return grabFramebuffer();
}

void Seismic3DViewportWidget::setWells(const std::vector<Seismic3DWell> &wells) {
    wellsForLabels_ = wells; // D7.3 标注叠绘原料（无 GL 也更新）
    if (glInitialized_ && volume_ && volume_->IsLoaded()) {
        makeCurrent();
        frameRenderer_.UpdateWells(this, *volume_, wells);
        doneCurrent();
        update();
        wellsPending_ = false;
    } else {
        // GL 未就绪（或体未到）不得静默丢弃：暂存副本，initializeGL /
        // setVolume 就绪后补传（同 horizonsPending_ 契约）
        wellsPending_ = true;
    }
}

// ---- D7.3 层位面 ----
void Seismic3DViewportWidget::setFaultSceneMesh(const FaultSceneMesh &mesh) {
    if (!mesh.positions.empty())
        agentBridge().reportUnsupported(QStringLiteral("fault_content"));
    faultMesh_ = mesh;
    faultRenderer_.setMesh(mesh);
    if (mesh.positions.empty())
        faultFit_ = {};
    if (glInitialized_) {
        makeCurrent();
        faultRenderer_.Update(this, mesh);
        doneCurrent();
        update();
    } else {
        faultMeshPending_ = true;
    }
}

void Seismic3DViewportWidget::clearFaultSceneMesh() {
    setFaultSceneMesh(FaultSceneMesh{});
    faultFit_ = {};
}

int Seismic3DViewportWidget::faultSceneTriangleCount() const {
    return faultRenderer_.triangleCount();
}

void Seismic3DViewportWidget::fitFaultSurfaces(float aspect) {
    const float safeAspect = aspect > 0.f ? aspect : 1.f;
    faultFit_ = fitFaultSceneCamera(camera_, faultMesh_, safeAspect);
}

bool Seismic3DViewportWidget::faultSceneContainsBounds(float aspect) const {
    const float safeAspect = aspect > 0.f ? aspect : 1.f;
    return faultSceneBoundsInsideFrustum(camera_, faultFit_, safeAspect);
}

void Seismic3DViewportWidget::setHorizons(const std::vector<Seismic3DHorizonSurface> &items) {
    horizonItems_ = items;
    if (!volume_ || !volume_->IsLoaded())
        return;
    if (glInitialized_) {
        makeCurrent();
        horizonRenderer_.UpdateHorizons(this, *volume_, horizonItems_);
        doneCurrent();
        update();
    } else {
        horizonsPending_ = true; // initializeGL 补传
    }
}

void Seismic3DViewportWidget::setHorizonVisible(int index, bool visible) {
    if (index >= 0 && index < int(horizonItems_.size()))
        horizonItems_[static_cast<std::size_t>(index)].visible = visible;
    horizonRenderer_.SetHorizonVisible(index, visible);
    update();
}

bool Seismic3DViewportWidget::isHorizonVisible(int index) const {
    if (index < 0 || index >= int(horizonItems_.size()))
        return false;
    return horizonItems_[static_cast<std::size_t>(index)].visible;
}

void Seismic3DViewportWidget::setHorizonsVisible(bool visible) {
    horizonRenderer_.SetVisible(visible);
    update();
}

void Seismic3DViewportWidget::setWellLabelsVisible(bool visible) {
    wellLabelsVisible_ = visible;
    update();
}

void Seismic3DViewportWidget::setSecondaryVolume(std::shared_ptr<const SgyVolume> secondary) {
    if (secondary)
        agentBridge().reportUnsupported(QStringLiteral("secondary_volume"));
    secondaryVolume_ = std::move(secondary);
    if (glInitialized_ && volume_ && volume_->IsLoaded()) {
        makeCurrent();
        frameRenderer_.SetSecondaryVolume(this, *volume_, secondaryVolume_);
        doneCurrent();
        update();
        secondaryPending_ = false;
    } else {
        // 同 setWells：GL/体未就绪时暂存，就绪后补传（次级体轮廓不得静默丢失）
        secondaryPending_ = true;
    }
}

void Seismic3DViewportWidget::setAmplitudeWindow(float clipMin, float clipMax, float gain,
                                                 bool flipPolarity, bool useWindow) {
    sliceRenderer_.SetAmplitudeWindow(clipMin, clipMax, gain, flipPolarity, useWindow);
}

void Seismic3DViewportWidget::setHudVisible(bool visible) {
    if (hudVisible_ == visible)
        return;
    hudVisible_ = visible;
    update();
}

void Seismic3DViewportWidget::setHudColorbarState(const std::vector<QRgb> &lut,
                                                  float clipMin, float clipMax,
                                                  const QString &clipBadge, bool bipolar) {
    hudLut_ = lut;
    hudClipMin_ = clipMin;
    hudClipMax_ = clipMax;
    hudClipBadge_ = clipBadge;
    hudBipolar_ = bipolar;
    update();
}

SgySliceImage Seismic3DViewportWidget::bakePropertyRgbaForViewport(
    const SgySliceImage &image, const PropertyBrickAxes &axes) {
    const std::size_t n = static_cast<std::size_t>(std::max(0, image.width) * std::max(0, image.height));
    lastPropertyAxes_ = axes;
    if (n > 0 && image.values.size() == n) {
        hasPropertyContent_ = true;
        propertyStats_ = SeismicAmplitudeStats::compute({&image.values}, /*bipolar=*/false);
        const auto [lo, hi] = propertyStats_.rangeForMode(AmplitudeClipMode::P99);
        const auto cmap = Seismic3DColorMap::preset(QStringLiteral("彩虹谱"));
        if (!volume_ || !volume_->IsLoaded()) {
            hudLut_ = cmap.buildLut();
            hudClipMin_ = lo;
            hudClipMax_ = hi;
            hudClipBadge_ = QStringLiteral("P99");
            hudBipolar_ = false;
        }
        if (image.rgba.size() != n * 4) {
            SgySliceImage baked = image;
            baked.valueMin = propertyStats_.minVal;
            baked.valueMax = propertyStats_.maxVal;
            cmap.colorizeSlicePhysical(baked, lo, hi, 1.0f, false, 0.0f, 1.0f);
            for (std::size_t i = 0; i < n; ++i)
                if (!std::isfinite(baked.values[i]))
                    baked.rgba[i * 4 + 3] = 0;
            return baked;
        }
    }
    return image;
}

void Seismic3DViewportWidget::renderHudOverlay(QPainter *p, const glm::mat4 &view,
                                               const glm::mat4 &proj) const {
    Seismic3DHudState st;
    st.hudVisible = hudVisible_;
    st.hasSeismic = volume_ && volume_->IsLoaded();
    st.hasProperty = hasPropertyContent_;
    st.hasFault = !faultMesh_.positions.empty();
    st.frameVisible = frameRenderer_.IsVisible();
    if (st.hasSeismic) {
        st.ilMin = volume_->InlineMin();
        st.ilMax = volume_->InlineMax();
        st.xlMin = volume_->XlineMin();
        st.xlMax = volume_->XlineMax();
        st.twtMaxMs = (volume_->SampleIntervalUs() / 1000.0) * std::max(0, volume_->SampleMax());
    } else if (st.hasProperty) {
        st.ilMin = lastPropertyAxes_.jMin;
        st.ilMax = lastPropertyAxes_.jMax;
        st.xlMin = lastPropertyAxes_.iMin;
        st.xlMax = lastPropertyAxes_.iMax;
        st.twtMaxMs = double(std::max(0, lastPropertyAxes_.kMax));
    }
    if (!hudLut_.empty()) {
        st.lut = hudLut_;
    } else if (st.hasSeismic || st.hasProperty) {
        const auto cmap = Seismic3DColorMap::preset(st.hasSeismic ? QStringLiteral("红白蓝")
                                                                  : QStringLiteral("彩虹谱"));
        st.lut = cmap.buildLut();
    }
    st.clipMin = hudClipMin_;
    st.clipMax = hudClipMax_;
    st.clipBadge = hudClipBadge_;
    st.bipolar = hudBipolar_;
    st.colorbarHovered = colorbarHovered_;
    drawSeismic3DHud(p, rect(), view, proj, st);
}

bool Seismic3DViewportWidget::tryHandleTriadClick(const QPointF &pos) {
    if (!hudVisible_ || (!volume_ && !hasPropertyContent_ && faultMesh_.positions.empty()))
        return false;
    const auto preset = hitTestSeismic3DTriad(pos, rect(), camera_.BuildViewMatrix());
    if (!preset)
        return false;
    setPresetView(*preset);
    return true;
}

void Seismic3DViewportWidget::updateColorbarHover(const QPointF &pos) {
    if (!hudVisible_ || width() >= 540 || (!volume_ && !hasPropertyContent_) ||
        !faultMesh_.positions.empty()) {
        if (colorbarHovered_) {
            colorbarHovered_ = false;
            update();
        }
        return;
    }
    const QRect hit = seismic3DColorbarHitRect(rect(), colorbarHovered_);
    const bool nowHovered = hit.contains(pos.toPoint());
    if (nowHovered != colorbarHovered_) {
        colorbarHovered_ = nowHovered;
        update();
    }
}

} // namespace seismic
