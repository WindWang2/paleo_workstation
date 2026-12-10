// 层：视图
#pragma once

#include <QJsonObject>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "seismic3dcolormap.h"
#include "seismic3dtf.h"
#include "seismiccameracontroller.h"
#include "domain/seismic/sgyvolume.h"

namespace seismic {

class Seismic3DViewPanel;
struct SeismicHorizonGrid;

quint64 agentHorizonVertexCount(const std::vector<SeismicHorizonGrid> &grids);

struct AgentSeismic3DSourceBinding {
    QString documentId;
    quint64 projectSession = 0;
    quint64 hostLoadGeneration = 0;
    QString assetId;
    QString versionId;
    const SgyVolume *volumeIdentity = nullptr;
};

struct AgentSeismic3DPlaneState {
    quint64 contentRevision = 0;
    quint64 cacheRevision = 0;
    int requestedIndex = 0;
    int cachedIndex = -1;
    int width = 0;
    int height = 0;
    int lodAtDispatch = 0;
    bool provisional = false;
    bool ready = false;
    bool visible = false;
    bool extracting = false;
    QString payloadKind = QStringLiteral("none");
    bool uploadPending = false;
    bool uploaded = false;
    bool paintUsed = false;
    bool presented = false;
    quint64 valuesBytes = 0;
    quint64 rgbaBytes = 0;
};

struct AgentSeismic3DHorizonState {
    int index = 0;
    QString name;
    bool visible = false;
    bool effectivelyVisible = false;
    quint64 vertexCount = 0;
};

struct AgentSeismic3DPanelState {
    const SgyVolume *volumeIdentity = nullptr;
    bool loaded = false;
    bool sourceBound = false;
    bool visible = false;
    bool glReady = false;
    bool fallbackActive = false;
    bool busy = false;
    QString backend = QStringLiteral("unready");
    QString provenance = QStringLiteral("unbound");
    QString unsupportedReason;
    AgentSeismic3DSourceBinding source;
    quint64 contentRevision = 0;
    quint64 stateRevision = 0;
    quint64 overlayGeneration = 0;
    quint64 renderRevision = 0;
    quint64 contextGeneration = 0;
    SeismicCameraController::CameraState camera;
    Seismic3DColorMap colorMap;
    bool customColorMapActive = false;
    float sliceAlpha = 1.0f;
    float rangeMin = 0.0f;
    float rangeMax = 1.0f;
    Seismic3DTransferFunction transferFunction;
    bool transferActive = false;
    std::array<bool, 3> planeVisible{};
    bool frameVisible = false;
    bool horizonsVisible = false;
    bool wellsVisible = false;
    bool wellLabelsVisible = false;
    std::array<AgentSeismic3DPlaneState, 3> planes{};
    QVector<AgentSeismic3DHorizonState> horizons;
    QStringList wellNames;
    int wellCount = 0;
    quint64 horizonVertexCount = 0;
    quint64 trajectoryPointCount = 0;
};

struct AgentSeismic3DCachePoint {
    int row = 0;
    int column = 0;
    float value = 0.0f;
    bool dataValid = false;
    std::array<unsigned char, 4> cachedPayloadRgba{};
};

struct AgentSeismic3DApplyResult {
    bool ok = false;
    QString code;
    QStringList changed;
    QStringList failedSlots;
    bool uploadPending = false;
    qint64 estimatedBytes = 0;
};

struct AgentSeismic3DCameraPatch {
    int preset = -1; // SeismicCameraController::PresetView; negative = absent
    bool fit = false;
    bool hasExplicitState = false;
    SeismicCameraController::CameraState explicitState;
};

struct AgentSeismic3DRenderPatch {
    std::array<std::optional<bool>, 3> planeVisible;
    std::optional<bool> frameVisible;
    std::optional<Seismic3DColorMap> colorMap;
    std::optional<float> sliceAlpha;
    std::optional<float> rangeMin;
    std::optional<float> rangeMax;
};

struct AgentSeismic3DTransferPatch {
    enum class Action { Enable, Disable, Replace };
    Action action = Action::Disable;
    Seismic3DTransferFunction transferFunction;
};

struct AgentSeismic3DOverlayPatch {
    QVector<QPair<int, bool>> horizonVisibility;
    std::optional<bool> horizonsVisible;
    std::optional<bool> wellsVisible;
    std::optional<bool> wellLabelsVisible;
};

class AgentSeismic3DPanelBridge {
public:
    explicit AgentSeismic3DPanelBridge(Seismic3DViewPanel *panel);

    AgentSeismic3DPanelState state() const;
    [[nodiscard]] quint64 contentRevision() const { return contentRevision_; }
    [[nodiscard]] quint64 cacheRevisionAt(int slot) const;
    QString modificationBlocker(const QString &family, const QJsonObject &patch,
                                qint64 *estimatedBytes = nullptr) const;
    bool readCachePoints(int slot, quint64 contentRevision, quint64 cacheRevision,
                         const QVector<QPoint> &points, QVector<AgentSeismic3DCachePoint> *out,
                         QString *code) const;

    AgentSeismic3DApplyResult applyCamera(const AgentSeismic3DCameraPatch &patch);
    AgentSeismic3DApplyResult applyRender(const AgentSeismic3DRenderPatch &patch);
    AgentSeismic3DApplyResult applyTransfer(const AgentSeismic3DTransferPatch &patch);
    AgentSeismic3DApplyResult applyOverlays(const AgentSeismic3DOverlayPatch &patch);
    AgentSeismic3DApplyResult restoreGroup(const QString &group,
                                           const AgentSeismic3DPanelState &base);

    void bindSource(const AgentSeismic3DSourceBinding &binding);
    void beforeVolumeChange();
    void beforePromotionCameraCapture();
    void restorePromotedCamera(const SeismicCameraController::CameraState &state);
    quint64 noteCacheAdopted(int slot, int cachedIndex, int lodAtDispatch, bool provisional);
    void noteRequestedChanged();
    void noteUserField(const QString &group);
    bool userSetHorizonVisibleAt(int index, bool visible);
    void beforeOverlayDatasetChange();
    void noteOverlayDatasetChanged(quint64 vertexCount);
    void noteWellsDatasetChanged();
    void beforeUnsupportedMode(const QString &reason);
    void noteFallbackActivated();

    void setUserFieldCallback(std::function<void(const QString &)> callback);
    void setBeforeContentChangeCallback(std::function<void()> callback);
    void setBeforePromotionCallback(std::function<void()> callback);
    void setBeforeOverlayChangeCallback(std::function<void()> callback);
    void setBeforeUnsupportedCallback(std::function<void(const QString &)> callback);
    void setRenderAdvancedCallback(std::function<void()> callback);

private:
    struct CacheMeta {
        quint64 contentRevision = 0;
        quint64 cacheRevision = 0;
        int cachedIndex = -1;
        int lodAtDispatch = 0;
        bool provisional = false;
    };

    QString complexModeReason() const;
    QString cacheSupportReason() const;
    qint64 estimateCost(const QString &family, const QJsonObject &patch) const;
    void noteStateChanged();
    bool agentApplying() const { return agentApplyDepth_ > 0; }
    void syncControls() const;

    Seismic3DViewPanel *panel_ = nullptr;
    AgentSeismic3DSourceBinding source_;
    bool sourceBound_ = false;
    quint64 contentRevision_ = 0;
    quint64 stateRevision_ = 0;
    quint64 overlayGeneration_ = 0;
    quint64 nextCacheRevision_ = 0;
    std::array<CacheMeta, 3> cacheMeta_{};
    quint64 horizonVertexCount_ = 0;
    quint64 trajectoryPointCount_ = 0;
    int agentApplyDepth_ = 0;
    std::function<void(const QString &)> userFieldCallback_;
    std::function<void()> beforeContentChangeCallback_;
    std::function<void()> beforePromotionCallback_;
    std::function<void()> beforeOverlayChangeCallback_;
    std::function<void(const QString &)> beforeUnsupportedCallback_;
    std::function<void()> renderAdvancedCallback_;
};

} // namespace seismic
