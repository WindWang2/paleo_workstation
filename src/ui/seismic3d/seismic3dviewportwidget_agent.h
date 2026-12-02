// 层：视图
#pragma once

#include <QtGlobal>
#include <QString>

#include <array>
#include <cstddef>
#include <functional>

#include "seismiccameracontroller.h"
#include "seismicslicerenderer.h"

namespace seismic {

class Seismic3DViewportWidget;

// Plain-C++ observation/control seam for the M5 panel adapter. It deliberately
// reports native facts only: no framebuffer readback, physical-screen claim, or
// equivalence between update(), paintGL(), and a visible Qt frame swap.
class Seismic3DViewportAgentBridge {
public:
    enum class PayloadKind { None, Seismic, Property, Line, Stack };

    struct SlotReceipt {
        PayloadKind payloadKind = PayloadKind::None;
        bool uploadPending = false;
        quint64 pendingContentRevision = 0;
        quint64 pendingCacheRevision = 0;
        bool uploadAttempted = false;
        bool lastUploadOk = false;
        quint64 uploadedContentRevision = 0;
        quint64 uploadedCacheRevision = 0;
        quint64 paintContentRevision = 0;
        quint64 paintCacheRevision = 0;
        quint64 presentedContentRevision = 0;
        quint64 presentedCacheRevision = 0;
    };

    struct Receipt {
        bool glReady = false;
        bool visible = false;
        bool exposed = false;
        quint64 contextGeneration = 0;
        quint64 renderRevision = 0;
        quint64 lastPaintSerial = 0;
        quint64 lastPaintRenderRevision = 0;
        quint64 lastVisibleSwapSerial = 0;
        quint64 lastVisibleSwapRenderRevision = 0;
        bool transferFunctionUploadPending = false;
        bool transferFunctionUploadAttempted = false;
        bool lastTransferFunctionUploadOk = false;
        std::array<SlotReceipt, 3> slotReceipts{};
    };

    class AgentOriginScope {
    public:
        explicit AgentOriginScope(Seismic3DViewportAgentBridge &bridge);
        ~AgentOriginScope();
        AgentOriginScope(const AgentOriginScope &) = delete;
        AgentOriginScope &operator=(const AgentOriginScope &) = delete;

    private:
        Seismic3DViewportAgentBridge *bridge_;
    };

    explicit Seismic3DViewportAgentBridge(Seismic3DViewportWidget *widget);

    [[nodiscard]] Receipt receipt() const;
    quint64 noteRenderRequested();
    void prepareSeismicPayload(SeismicSliceSlot slot, quint64 contentRevision, quint64 cacheRevision);
    void restoreCameraExact(const SeismicCameraController::CameraState &state);
    [[nodiscard]] bool cameraInteractionActive() const;

    void setRenderAdvancedCallback(std::function<void()> callback);
    void setUserCameraCallback(std::function<void()> callback);
    void setUnsupportedCallback(std::function<void(const QString &)> callback);

    [[nodiscard]] AgentOriginScope agentOriginScope();
    void beginAgentOrigin();
    void endAgentOrigin();
    [[nodiscard]] bool agentOriginActive() const { return agentOriginDepth_ > 0; }

    // Split viewport/panel lifecycle hooks. Content invalidation drops pending
    // identities as well as GPU facts; context loss retains them for guarded replay.
    void invalidateContent();
    void invalidatePayload(SeismicSliceSlot slot);
    void reportUnsupported(const QString &reason);
    void prepareTransferFunctionUpload();
    void noteTransferFunctionUploadResult(bool ok);
    void replayPendingSlices();
    void replayPendingProperties();

private:
    friend class Seismic3DViewportWidget;

    struct SlotState {
        SlotReceipt receipt;
        bool hasUploaded = false;
        bool paintValid = false;
        bool presentedValid = false;
        quint64 uploadSerial = 0;
        quint64 paintSerial = 0;
        quint64 paintUploadSerial = 0;
        quint64 paintContextGeneration = 0;
        quint64 paintInvalidationEpoch = 0;
        quint64 presentedPaintSerial = 0;
    };

    static int slotIndex(SeismicSliceSlot slot);
    SlotState *slotState(SeismicSliceSlot slot);
    void ensurePayload(SeismicSliceSlot slot, PayloadKind kind);
    void preparePayload(SeismicSliceSlot slot, PayloadKind kind,
                        quint64 contentRevision, quint64 cacheRevision);
    void noteUploadResult(SeismicSliceSlot slot, PayloadKind kind, bool ok);
    void clearGpuFacts(SlotState &state);
    void onContextDestroyed();
    void onContextInitialized();
    void beginPaint();
    void noteSlicesPainted();
    void endPaint();
    void onFrameSwapped();
    void noteUserCamera();
    void notifyRenderAdvanced();
    [[nodiscard]] bool visibleExposed() const;

    Seismic3DViewportWidget *widget_ = nullptr;
    Receipt receipt_;
    std::array<SlotState, 4> slotStates_{};
    std::function<void()> renderAdvancedCallback_;
    std::function<void()> userCameraCallback_;
    std::function<void(const QString &)> unsupportedCallback_;
    quint64 invalidationEpoch_ = 0;
    quint64 nextUploadSerial_ = 0;
    quint64 paintSerial_ = 0;
    quint64 visibleSwapSerial_ = 0;
    quint64 lastSwapPaintSerial_ = 0;
    quint64 paintContextGeneration_ = 0;
    quint64 paintInvalidationEpoch_ = 0;
    quint64 agentOriginDepth_ = 0;
    bool paintOpen_ = false;
    bool paintVisibleExposed_ = false;
};

} // namespace seismic
