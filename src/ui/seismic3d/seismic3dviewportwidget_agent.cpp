// 层：视图
#include "seismic3dviewportwidget_agent.h"

#include <QOpenGLWidget>
#include <QWindow>

#include <algorithm>
#include <cmath>

#include "seismic3dviewportwidget.h"

namespace seismic {

SgySliceImage bakePropertyRgba(const SgySliceImage &image);

Seismic3DViewportAgentBridge &Seismic3DViewportWidget::agentBridge() {
    if (!agentBridge_)
        agentBridge_ = std::make_unique<Seismic3DViewportAgentBridge>(this);
    return *agentBridge_;
}

const Seismic3DViewportAgentBridge &Seismic3DViewportWidget::agentBridge() const {
    return const_cast<Seismic3DViewportWidget *>(this)->agentBridge();
}

Seismic3DViewportAgentBridge::Seismic3DViewportAgentBridge(Seismic3DViewportWidget *widget)
    : widget_(widget) {
    QObject::connect(widget_, &QOpenGLWidget::frameSwapped, widget_,
                     [this] { onFrameSwapped(); });
}

Seismic3DViewportAgentBridge::AgentOriginScope::AgentOriginScope(
    Seismic3DViewportAgentBridge &bridge)
    : bridge_(&bridge) {
    bridge_->beginAgentOrigin();
}

Seismic3DViewportAgentBridge::AgentOriginScope::~AgentOriginScope() {
    if (bridge_)
        bridge_->endAgentOrigin();
}

Seismic3DViewportAgentBridge::Receipt Seismic3DViewportAgentBridge::receipt() const {
    Receipt out = receipt_;
    out.visible = widget_->isVisible();
    out.exposed = visibleExposed();
    for (int i = 0; i < 3; ++i)
        out.slotReceipts[i] = slotStates_[i].receipt;
    return out;
}

bool Seismic3DViewportAgentBridge::visibleExposed() const {
    const QWidget *topLevel = widget_->window();
    const QWindow *window = topLevel ? topLevel->windowHandle() : nullptr;
    return widget_->isVisible() && window && window->isExposed();
}

int Seismic3DViewportAgentBridge::slotIndex(SeismicSliceSlot slot) {
    return slot == SeismicSliceSlot::Line ? 3 : int(slot) % 3;
}

Seismic3DViewportAgentBridge::SlotState *Seismic3DViewportAgentBridge::slotState(
    SeismicSliceSlot slot) {
    const int index = slotIndex(slot);
    return index >= 0 && index < int(slotStates_.size()) ? &slotStates_[index] : nullptr;
}

void Seismic3DViewportAgentBridge::ensurePayload(SeismicSliceSlot slot, PayloadKind kind) {
    SlotState *state = slotState(slot);
    if (!state)
        return;
    if (state->receipt.payloadKind != kind) {
        clearGpuFacts(*state);
        state->receipt.payloadKind = kind;
    }
}

void Seismic3DViewportAgentBridge::preparePayload(SeismicSliceSlot slot, PayloadKind kind,
                                                  quint64 contentRevision,
                                                  quint64 cacheRevision) {
    SlotState *state = slotState(slot);
    if (!state)
        return;
    ensurePayload(slot, kind);
    state->receipt.pendingContentRevision = contentRevision;
    state->receipt.pendingCacheRevision = cacheRevision;
    state->receipt.uploadPending = true;
    state->receipt.uploadAttempted = false;
    state->receipt.lastUploadOk = false;
}

void Seismic3DViewportAgentBridge::clearGpuFacts(SlotState &state) {
    state.receipt.uploadedContentRevision = 0;
    state.receipt.uploadedCacheRevision = 0;
    state.receipt.paintContentRevision = 0;
    state.receipt.paintCacheRevision = 0;
    state.receipt.presentedContentRevision = 0;
    state.receipt.presentedCacheRevision = 0;
    state.hasUploaded = false;
    state.paintValid = false;
    state.presentedValid = false;
    state.uploadSerial = 0;
    state.paintUploadSerial = 0;
    state.presentedPaintSerial = 0;
}

void Seismic3DViewportAgentBridge::invalidateContent() {
    ++invalidationEpoch_;
    for (SlotState &state : slotStates_) {
        state = {};
        state.receipt.uploadPending = false;
        state.receipt.payloadKind = PayloadKind::None;
    }
    receipt_.transferFunctionUploadPending = false;
    receipt_.transferFunctionUploadAttempted = false;
    receipt_.lastTransferFunctionUploadOk = false;
    notifyRenderAdvanced();
}

void Seismic3DViewportAgentBridge::invalidatePayload(SeismicSliceSlot slot) {
    SlotState *state = slotState(slot);
    if (!state)
        return;
    clearGpuFacts(*state);
    state->receipt.uploadPending = false;
    state->receipt.payloadKind = PayloadKind::None;
}

void Seismic3DViewportAgentBridge::reportUnsupported(const QString &reason) {
    if (unsupportedCallback_)
        unsupportedCallback_(reason);
}

quint64 Seismic3DViewportAgentBridge::noteRenderRequested() {
    ++receipt_.renderRevision;
    widget_->update();
    return receipt_.renderRevision;
}

void Seismic3DViewportAgentBridge::prepareSeismicPayload(SeismicSliceSlot slot,
                                                          quint64 contentRevision,
                                                          quint64 cacheRevision) {
    preparePayload(slot, PayloadKind::Seismic, contentRevision, cacheRevision);
}

void Seismic3DViewportAgentBridge::noteUploadResult(SeismicSliceSlot slot, PayloadKind kind,
                                                     bool ok) {
    SlotState *state = slotState(slot);
    if (!state)
        return;
    ensurePayload(slot, kind);
    state->receipt.uploadPending = false;
    state->receipt.uploadAttempted = true;
    state->receipt.lastUploadOk = ok;
    if (!ok || state->receipt.pendingCacheRevision == 0) {
        clearGpuFacts(*state);
        return;
    }
    state->uploadSerial = ++nextUploadSerial_;
    state->receipt.uploadedContentRevision = state->receipt.pendingContentRevision;
    state->receipt.uploadedCacheRevision = state->receipt.pendingCacheRevision;
    state->hasUploaded = true;
    state->paintValid = false;
    state->paintUploadSerial = 0;
    state->receipt.paintContentRevision = 0;
    state->receipt.paintCacheRevision = 0;
    state->presentedValid = false;
    state->receipt.presentedContentRevision = 0;
    state->receipt.presentedCacheRevision = 0;
}

void Seismic3DViewportAgentBridge::restoreCameraExact(
    const SeismicCameraController::CameraState &state) {
    beginAgentOrigin();
    widget_->camera_.setExactNativeState(state);
    widget_->initialFitDone_ = true;
    endAgentOrigin();
    noteRenderRequested();
}

bool Seismic3DViewportAgentBridge::cameraInteractionActive() const {
    return widget_->inertiaTimer_.isActive() ||
           widget_->dragMode_ == Seismic3DViewportWidget::DragMode::Rotate ||
           widget_->dragMode_ == Seismic3DViewportWidget::DragMode::Pan;
}

void Seismic3DViewportAgentBridge::setRenderAdvancedCallback(std::function<void()> callback) {
    renderAdvancedCallback_ = std::move(callback);
}

void Seismic3DViewportAgentBridge::setUserCameraCallback(std::function<void()> callback) {
    userCameraCallback_ = std::move(callback);
}

void Seismic3DViewportAgentBridge::setUnsupportedCallback(
    std::function<void(const QString &)> callback) {
    unsupportedCallback_ = std::move(callback);
}

Seismic3DViewportAgentBridge::AgentOriginScope
Seismic3DViewportAgentBridge::agentOriginScope() {
    return AgentOriginScope(*this);
}

void Seismic3DViewportAgentBridge::beginAgentOrigin() {
    ++agentOriginDepth_;
}

void Seismic3DViewportAgentBridge::endAgentOrigin() {
    if (agentOriginDepth_ > 0)
        --agentOriginDepth_;
}

void Seismic3DViewportAgentBridge::noteUserCamera() {
    if (agentOriginActive())
        return;
    if (userCameraCallback_)
        userCameraCallback_();
    ++receipt_.renderRevision;
}

void Seismic3DViewportAgentBridge::prepareTransferFunctionUpload() {
    receipt_.transferFunctionUploadPending = true;
    receipt_.transferFunctionUploadAttempted = false;
    receipt_.lastTransferFunctionUploadOk = false;
}

void Seismic3DViewportAgentBridge::noteTransferFunctionUploadResult(bool ok) {
    receipt_.transferFunctionUploadPending = false;
    receipt_.transferFunctionUploadAttempted = true;
    receipt_.lastTransferFunctionUploadOk = ok;
}

void Seismic3DViewportAgentBridge::replayPendingSlices() {
    if (widget_->pendingSlices_.empty() || !widget_->volume_)
        return;
    for (const auto &[slot, pending] : widget_->pendingSlices_) {
        ensurePayload(slot, PayloadKind::Seismic);
        const bool ok = widget_->sliceRenderer_.UpdateSlice(
            widget_, pending.slot, *widget_->volume_, pending.type, pending.index, pending.image);
        noteUploadResult(slot, PayloadKind::Seismic, ok);
    }
    widget_->pendingSlices_.clear();
}

void Seismic3DViewportAgentBridge::replayPendingProperties() {
    for (const auto &pending : widget_->pendingProperty_) {
        const SgySliceImage baked = bakePropertyRgba(pending.image);
        ensurePayload(pending.slot, PayloadKind::Property);
        if (pending.stack) {
            if (widget_->sliceRenderer_.UpdatePropertyStackLayer(
                    widget_, pending.stackLayer, pending.axes, pending.index, baked))
                widget_->sliceRenderer_.SetStackVisible(true);
        } else {
            const bool ok = widget_->sliceRenderer_.UpdatePropertySlice(
                widget_, pending.slot, pending.axes, pending.type, pending.index, baked);
            noteUploadResult(pending.slot, PayloadKind::Property, ok);
        }
    }
    widget_->pendingProperty_.clear();
}

void Seismic3DViewportAgentBridge::onContextDestroyed() {
    ++invalidationEpoch_;
    receipt_.glReady = false;
    receipt_.lastPaintSerial = 0;
    receipt_.lastPaintRenderRevision = 0;
    receipt_.lastVisibleSwapSerial = 0;
    receipt_.lastVisibleSwapRenderRevision = 0;
    for (SlotState &state : slotStates_) {
        const bool hadUpload = state.hasUploaded;
        clearGpuFacts(state);
        state.receipt.uploadPending = hadUpload || state.receipt.pendingCacheRevision != 0;
        state.receipt.lastUploadOk = false;
    }
    if (receipt_.transferFunctionUploadAttempted)
        receipt_.transferFunctionUploadPending = true;
    notifyRenderAdvanced();
}

void Seismic3DViewportAgentBridge::onContextInitialized() {
    ++receipt_.contextGeneration;
    receipt_.glReady = true;
    paintContextGeneration_ = receipt_.contextGeneration;
    notifyRenderAdvanced();
}

void Seismic3DViewportAgentBridge::beginPaint() {
    if (!receipt_.glReady)
        return;
    paintOpen_ = true;
    ++paintSerial_;
    receipt_.lastPaintSerial = paintSerial_;
    receipt_.lastPaintRenderRevision = receipt_.renderRevision;
    paintContextGeneration_ = receipt_.contextGeneration;
    paintInvalidationEpoch_ = invalidationEpoch_;
    paintVisibleExposed_ = visibleExposed();
}

void Seismic3DViewportAgentBridge::noteSlicesPainted() {
    if (!paintOpen_ || paintInvalidationEpoch_ != invalidationEpoch_)
        return;
    for (int index = 0; index < 3; ++index) {
        SlotState &state = slotStates_[index];
        if (!state.hasUploaded || state.uploadSerial == 0 ||
            !widget_->sliceRenderer_.IsSlotVisible(static_cast<SeismicSliceSlot>(index)) ||
            !widget_->sliceRenderer_.IsSlotReady(static_cast<SeismicSliceSlot>(index)))
            continue;
        state.paintValid = true;
        state.paintSerial = paintSerial_;
        state.paintUploadSerial = state.uploadSerial;
        state.paintContextGeneration = paintContextGeneration_;
        state.paintInvalidationEpoch = paintInvalidationEpoch_;
        state.receipt.paintContentRevision = state.receipt.uploadedContentRevision;
        state.receipt.paintCacheRevision = state.receipt.uploadedCacheRevision;
    }
    // Line slot has no per-plane receipt; upload/paint facts remain internal only.
}

void Seismic3DViewportAgentBridge::endPaint() {
    if (!paintOpen_)
        return;
    paintOpen_ = false;
    notifyRenderAdvanced();
}

void Seismic3DViewportAgentBridge::onFrameSwapped() {
    if (!receipt_.glReady || receipt_.lastPaintSerial == 0 ||
        lastSwapPaintSerial_ == receipt_.lastPaintSerial)
        return;
    lastSwapPaintSerial_ = receipt_.lastPaintSerial;
    if (!widget_->isVisible() || !visibleExposed())
        return;
    ++visibleSwapSerial_;
    receipt_.lastVisibleSwapSerial = visibleSwapSerial_;
    receipt_.lastVisibleSwapRenderRevision = receipt_.lastPaintRenderRevision;
    for (SlotState &state : slotStates_) {
        if (!state.paintValid || state.paintUploadSerial == 0 ||
            state.paintContextGeneration != receipt_.contextGeneration ||
            state.paintInvalidationEpoch != invalidationEpoch_ ||
            (state.presentedValid && state.presentedPaintSerial >= state.paintSerial))
            continue;
        state.presentedValid = true;
        state.presentedPaintSerial = state.paintSerial;
        state.receipt.presentedContentRevision = state.receipt.paintContentRevision;
        state.receipt.presentedCacheRevision = state.receipt.paintCacheRevision;
    }
    notifyRenderAdvanced();
}

void Seismic3DViewportAgentBridge::notifyRenderAdvanced() {
    if (renderAdvancedCallback_)
        renderAdvancedCallback_();
}

} // namespace seismic
