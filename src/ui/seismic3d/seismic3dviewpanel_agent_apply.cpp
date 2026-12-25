// 层：视图
#include "seismic3dviewpanel_agent.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>

#include <algorithm>
#include <cmath>

#include "seismic3dviewpanel.h"
#include "seismic3dviewportwidget_agent.h"

namespace seismic {
namespace {

class DepthGuard {
public:
    explicit DepthGuard(int &depth) : depth_(depth) { ++depth_; }
    ~DepthGuard() { --depth_; }
private:
    int &depth_;
};

QString slotName(int slot) {
    return slot == 0 ? QStringLiteral("inline")
                     : (slot == 1 ? QStringLiteral("crossline") : QStringLiteral("time"));
}

SeismicSliceSlot slotAt(int slot) {
    return slot == 0 ? SeismicSliceSlot::Inline
                     : (slot == 1 ? SeismicSliceSlot::Crossline : SeismicSliceSlot::Time);
}

} // namespace

AgentSeismic3DApplyResult AgentSeismic3DPanelBridge::applyCamera(
    const AgentSeismic3DCameraPatch &patch) {
    AgentSeismic3DApplyResult out;
    QString code = modificationBlocker(QStringLiteral("camera"), {}, &out.estimatedBytes);
    if (!code.isEmpty()) {
        out.code = code;
        return out;
    }
    if (patch.preset < 0 && !patch.fit && !patch.hasExplicitState) {
        out.code = QStringLiteral("empty_patch");
        return out;
    }
    DepthGuard guard(agentApplyDepth_);
    auto viewportScope = panel_->viewport_->agentBridge().agentOriginScope();
    const auto before = panel_->viewport_->camera().state();
    if (patch.preset >= 0) {
        panel_->viewport_->setPresetView(
            static_cast<SeismicCameraController::PresetView>(patch.preset));
        out.changed << QStringLiteral("preset");
    } else if (patch.fit) {
        panel_->viewport_->fitToBounds();
        out.changed << QStringLiteral("fit");
    } else {
        panel_->viewport_->camera().setState(patch.explicitState);
        panel_->viewport_->update();
        out.changed << QStringLiteral("camera_state");
    }
    panel_->viewport_->agentBridge().noteRenderRequested();
    const auto after = panel_->viewport_->camera().state();
    const auto differs = [](const SeismicCameraController::CameraState &a,
                            const SeismicCameraController::CameraState &b) {
        return a.yaw != b.yaw || a.pitch != b.pitch || a.distance != b.distance ||
               a.target != b.target;
    };
    if (!differs(before, after)) {
        out.changed.clear();
        out.changed << QStringLiteral("unchanged");
    }
    noteStateChanged();
    out.ok = true;
    return out;
}

AgentSeismic3DApplyResult AgentSeismic3DPanelBridge::applyRender(
    const AgentSeismic3DRenderPatch &patch) {
    AgentSeismic3DApplyResult out;
    const auto stateValue = state();
    const bool colorPatch = patch.colorMap.has_value() || patch.rangeMin.has_value() ||
                            patch.rangeMax.has_value();
    const bool planePatch = std::any_of(patch.planeVisible.begin(), patch.planeVisible.end(),
                                        [](const auto &v) { return v.has_value(); });
    const bool framePatch = patch.frameVisible.has_value();
    const bool alphaPatch = patch.sliceAlpha.has_value();
    if (stateValue.fallbackActive && (planePatch || framePatch || alphaPatch)) {
        out.code = QStringLiteral("unsupported_fallback_effect");
        return out;
    }
    QString code = modificationBlocker(QStringLiteral("render"), {}, &out.estimatedBytes);
    if (!code.isEmpty()) {
        out.code = code;
        return out;
    }
    if (!colorPatch && !planePatch && !framePatch && !alphaPatch) {
        out.code = QStringLiteral("empty_patch");
        return out;
    }
    if (colorPatch && stateValue.transferActive) {
        out.code = QStringLiteral("colormap_requires_transfer_disabled");
        return out;
    }
    const bool rangePatch = patch.rangeMin.has_value() || patch.rangeMax.has_value();
    if (rangePatch && !stateValue.customColorMapActive && !patch.colorMap.has_value()) {
        out.code = QStringLiteral("range_requires_explicit_colormap");
        return out;
    }
    if (alphaPatch && (!std::isfinite(*patch.sliceAlpha) || *patch.sliceAlpha < 0.05f ||
                       *patch.sliceAlpha > 1.0f)) {
        out.code = QStringLiteral("slice_alpha_out_of_range");
        return out;
    }
    if (rangePatch) {
        const float minimum = patch.rangeMin.value_or(stateValue.rangeMin);
        const float maximum = patch.rangeMax.value_or(stateValue.rangeMax);
        if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum < 0.0f ||
            maximum > 1.0f || minimum > maximum) {
            out.code = QStringLiteral("value_range_invalid");
            return out;
        }
    }
    if (patch.colorMap && patch.colorMap->stops().size() < 2) {
        out.code = QStringLiteral("invalid_colormap");
        return out;
    }

    DepthGuard guard(agentApplyDepth_);
    auto viewportScope = panel_->viewport_->agentBridge().agentOriginScope();
    if (patch.colorMap) {
        panel_->cmap_ = *patch.colorMap;
        panel_->customCmapActive_ = true;
        out.changed << QStringLiteral("colormap");
    }
    if (patch.rangeMin)
        panel_->rangeMinFrac_ = *patch.rangeMin;
    if (patch.rangeMax)
        panel_->rangeMaxFrac_ = *patch.rangeMax;
    if (rangePatch)
        out.changed << QStringLiteral("value_range");
    if (alphaPatch) {
        panel_->alpha_ = std::clamp(*patch.sliceAlpha, 0.05f, 1.0f);
        panel_->viewport_->setSliceAlpha(panel_->alpha_);
        out.changed << QStringLiteral("slice_alpha");
    }
    for (int slot = 0; slot < 3; ++slot) {
        if (!patch.planeVisible[slot])
            continue;
        panel_->viewport_->setSlotVisible(slotAt(slot), *patch.planeVisible[slot]);
        out.changed << QStringLiteral("plane:") + slotName(slot);
    }
    if (framePatch) {
        panel_->viewport_->setFrameVisible(*patch.frameVisible);
        out.changed << QStringLiteral("frame");
    }
    if (colorPatch) {
        for (int slot = 0; slot < 3; ++slot) {
            if (!panel_->cachedReady_[slot])
                continue;
            if (!panel_->recolorizeSlice(slotAt(slot)))
                out.failedSlots << slotName(slot);
        }
    }
    const auto receipt = panel_->viewport_->agentBridge().receipt();
    out.uploadPending = std::any_of(receipt.slotReceipts.begin(), receipt.slotReceipts.end(),
                                    [](const auto &slot) { return slot.uploadPending; });
    panel_->viewport_->agentBridge().noteRenderRequested();
    syncControls();
    noteStateChanged();
    out.ok = out.failedSlots.isEmpty();
    if (!out.ok)
        out.code = QStringLiteral("gpu_upload_failed");
    return out;
}

AgentSeismic3DApplyResult AgentSeismic3DPanelBridge::applyTransfer(
    const AgentSeismic3DTransferPatch &patch) {
    AgentSeismic3DApplyResult out;
    const auto stateValue = state();
    if (stateValue.fallbackActive) {
        out.code = QStringLiteral("unsupported_fallback_tf");
        return out;
    }
    QString code = modificationBlocker(QStringLiteral("transfer"), {}, &out.estimatedBytes);
    if (!code.isEmpty()) {
        out.code = code;
        return out;
    }
    if (patch.action == AgentSeismic3DTransferPatch::Action::Replace &&
        patch.transferFunction.stops().size() < 2) {
        out.code = QStringLiteral("invalid_transfer_function");
        return out;
    }
    DepthGuard guard(agentApplyDepth_);
    auto viewportScope = panel_->viewport_->agentBridge().agentOriginScope();
    const bool wasActive = panel_->tfActive_;
    if (patch.action == AgentSeismic3DTransferPatch::Action::Disable) {
        if (!wasActive) {
            out.ok = true;
            out.changed << QStringLiteral("unchanged");
            return out;
        }
        panel_->tfActive_ = false;
    } else {
        if (patch.action == AgentSeismic3DTransferPatch::Action::Replace) {
            panel_->tf_ = patch.transferFunction;
            out.changed << QStringLiteral("transfer_stops");
        }
        panel_->tfActive_ = true;
        out.changed << QStringLiteral("transfer_enabled");
    }
    const bool uploadOk = panel_->applyTransferFunction();
    if (!uploadOk)
        out.failedSlots << QStringLiteral("all");
    panel_->viewport_->agentBridge().noteRenderRequested();
    syncControls();
    noteStateChanged();
    out.ok = uploadOk;
    if (!uploadOk)
        out.code = QStringLiteral("gpu_upload_failed");
    return out;
}

AgentSeismic3DApplyResult AgentSeismic3DPanelBridge::applyOverlays(
    const AgentSeismic3DOverlayPatch &patch) {
    AgentSeismic3DApplyResult out;
    QString code = modificationBlocker(QStringLiteral("overlays"), {}, &out.estimatedBytes);
    if (!code.isEmpty()) {
        out.code = code;
        return out;
    }
    if (patch.horizonVisibility.isEmpty() && !patch.horizonsVisible &&
        !patch.wellsVisible && !patch.wellLabelsVisible) {
        out.code = QStringLiteral("empty_patch");
        return out;
    }
    const int horizonCount = panel_->viewport_->horizonCount();
    for (const auto &[index, visible] : patch.horizonVisibility) {
        if (index < 0 || index >= horizonCount) {
            out.code = QStringLiteral("invalid_horizon_ref");
            return out;
        }
    }
    DepthGuard guard(agentApplyDepth_);
    for (const auto &[index, visible] : patch.horizonVisibility) {
        panel_->viewport_->setHorizonVisible(index, visible);
        out.changed << QStringLiteral("horizon:%1").arg(index);
    }
    if (patch.horizonsVisible) {
        panel_->viewport_->setHorizonsVisible(*patch.horizonsVisible);
        out.changed << QStringLiteral("horizons_global");
    }
    if (patch.wellsVisible) {
        panel_->wellsVisible_ = *patch.wellsVisible;
        panel_->viewport_->setWells(panel_->wellsVisible_
                                        ? panel_->lastWells_
                                        : std::vector<Seismic3DWell>{});
        out.changed << QStringLiteral("wells");
    }
    if (patch.wellLabelsVisible) {
        panel_->viewport_->setWellLabelsVisible(*patch.wellLabelsVisible);
        out.changed << QStringLiteral("well_labels");
    }
    panel_->rebuildOverlayMenu();
    panel_->viewport_->agentBridge().noteRenderRequested();
    noteStateChanged();
    out.ok = true;
    return out;
}

AgentSeismic3DApplyResult AgentSeismic3DPanelBridge::restoreGroup(
    const QString &group, const AgentSeismic3DPanelState &base) {
    AgentSeismic3DApplyResult out;
    DepthGuard guard(agentApplyDepth_);
    auto viewportScope = panel_->viewport_->agentBridge().agentOriginScope();
    if (group == QStringLiteral("camera")) {
        panel_->viewport_->agentBridge().restoreCameraExact(base.camera);
        out.changed << group;
    } else if (group == QStringLiteral("color")) {
        panel_->cmap_ = base.colorMap;
        panel_->customCmapActive_ = base.customColorMapActive;
        panel_->rangeMinFrac_ = base.rangeMin;
        panel_->rangeMaxFrac_ = base.rangeMax;
        for (int slot = 0; slot < 3; ++slot)
            if (panel_->cachedReady_[slot])
                panel_->recolorizeSlice(slotAt(slot));
        out.changed << group;
    } else if (group == QStringLiteral("alpha")) {
        panel_->alpha_ = base.sliceAlpha;
        panel_->viewport_->setSliceAlpha(panel_->alpha_);
        out.changed << group;
    } else if (group == QStringLiteral("transfer")) {
        panel_->tf_ = base.transferFunction;
        panel_->tfActive_ = base.transferActive;
        if (!panel_->applyTransferFunction())
            out.failedSlots << QStringLiteral("all");
        out.changed << group;
    } else if (group.startsWith(QStringLiteral("plane:"))) {
        const QString name = group.mid(6);
        const int slot = name == QStringLiteral("inline") ? 0
                         : (name == QStringLiteral("crossline") ? 1 : 2);
        const bool visible = base.planeVisible[slot];
        panel_->viewport_->setSlotVisible(slotAt(slot), visible);
        out.changed << group;
    } else if (group == QStringLiteral("frame")) {
        panel_->viewport_->setFrameVisible(base.frameVisible);
        out.changed << group;
    } else if (group.startsWith(QStringLiteral("horizon:"))) {
        bool ok = false;
        const int index = group.mid(8).toInt(&ok);
        if (ok && index >= 0 && index < panel_->viewport_->horizonCount() &&
            index < base.horizons.size() && base.horizons[index].index == index) {
            panel_->viewport_->setHorizonVisible(index, base.horizons[index].visible);
            out.changed << group;
        }
    } else if (group == QStringLiteral("horizons_global")) {
        panel_->viewport_->setHorizonsVisible(base.horizonsVisible);
        out.changed << group;
    } else if (group == QStringLiteral("wells")) {
        panel_->wellsVisible_ = base.wellsVisible;
        panel_->viewport_->setWells(panel_->wellsVisible_
                                        ? panel_->lastWells_
                                        : std::vector<Seismic3DWell>{});
        out.changed << group;
    } else if (group == QStringLiteral("well_labels")) {
        panel_->viewport_->setWellLabelsVisible(base.wellLabelsVisible);
        out.changed << group;
    }
    panel_->rebuildOverlayMenu();
    panel_->viewport_->agentBridge().noteRenderRequested();
    syncControls();
    noteStateChanged();
    out.ok = out.failedSlots.isEmpty();
    return out;
}

void AgentSeismic3DPanelBridge::syncControls() const {
    struct Checked {
        QToolButton *button;
        bool value;
    };
    const std::array<Checked, 5> buttons{{
        {panel_->btnFrame_, panel_->viewport_->isFrameVisible()},
        {panel_->btnInline_, panel_->viewport_->isSlotVisible(SeismicSliceSlot::Inline)},
        {panel_->btnCrossline_, panel_->viewport_->isSlotVisible(SeismicSliceSlot::Crossline)},
        {panel_->btnTime_, panel_->viewport_->isSlotVisible(SeismicSliceSlot::Time)},
        {panel_->btnTf_, panel_->tfActive_},
    }};
    for (const auto &item : buttons) {
        if (!item.button)
            continue;
        const QSignalBlocker blocker(item.button);
        item.button->setChecked(item.value);
    }
    if (panel_->sliderAlpha_) {
        const QSignalBlocker blocker(panel_->sliderAlpha_);
        panel_->sliderAlpha_->setValue(qRound(panel_->alpha_ * 100.0f));
    }
    if (panel_->spinRangeMin_) {
        const QSignalBlocker blocker(panel_->spinRangeMin_);
        panel_->spinRangeMin_->setValue(panel_->rangeMinFrac_);
    }
    if (panel_->spinRangeMax_) {
        const QSignalBlocker blocker(panel_->spinRangeMax_);
        panel_->spinRangeMax_->setValue(panel_->rangeMaxFrac_);
    }
    if (panel_->cboColorMap_) {
        const QSignalBlocker blocker(panel_->cboColorMap_);
        int index = 0; // 默认（引擎）
        if (panel_->customCmapActive_) {
            index = panel_->cboColorMap_->findText(panel_->cmap_.name());
            if (index < 0)
                index = panel_->cboColorMap_->count() - 1; // 自定义…
        }
        panel_->cboColorMap_->setCurrentIndex(index);
        panel_->cboColorMap_->setProperty("paleo.cmapApplied", index);
    }
}

} // namespace seismic
