// 层：视图
#include "seismic3dviewpanel_agent.h"

#include <QJsonArray>
#include <QMenu>
#include <QToolButton>

#include <cmath>
#include <limits>

#include "seismic3dviewpanel.h"
#include "seismic3dviewportwidget_agent.h"

namespace seismic {
namespace {

constexpr quint64 kMaxCells = 4194304;
constexpr qint64 kMaxWorkingBytes = 128LL * 1024 * 1024;
constexpr int kMaxHorizons = 64;
constexpr int kMaxWells = 256;
constexpr quint64 kMaxHorizonVertices = 262144;
constexpr quint64 kMaxTrajectoryPoints = 131072;

int slotOf(SeismicSliceSlot slot) {
    return static_cast<int>(slot) % 3;
}

SeismicSliceSlot slotAt(int slot) {
    return slot == 0 ? SeismicSliceSlot::Inline
                     : (slot == 1 ? SeismicSliceSlot::Crossline : SeismicSliceSlot::Time);
}

QString payloadKindName(Seismic3DViewportAgentBridge::PayloadKind kind) {
    switch (kind) {
    case Seismic3DViewportAgentBridge::PayloadKind::Seismic:
        return QStringLiteral("seismic");
    case Seismic3DViewportAgentBridge::PayloadKind::Property:
        return QStringLiteral("property");
    case Seismic3DViewportAgentBridge::PayloadKind::Line:
        return QStringLiteral("line");
    case Seismic3DViewportAgentBridge::PayloadKind::Stack:
        return QStringLiteral("stack");
    case Seismic3DViewportAgentBridge::PayloadKind::None:
        break;
    }
    return QStringLiteral("none");
}

} // namespace

quint64 agentHorizonVertexCount(const std::vector<SeismicHorizonGrid> &grids) {
    quint64 count = 0;
    for (const auto &grid : grids) {
        const quint64 vertices = quint64(std::max(0, grid.inlineCount)) *
                                 quint64(std::max(0, grid.xlineCount));
        if (vertices > std::numeric_limits<quint64>::max() - count)
            return std::numeric_limits<quint64>::max();
        count += vertices;
    }
    return count;
}

Seismic3DViewPanel::~Seismic3DViewPanel() = default;

AgentSeismic3DPanelBridge &Seismic3DViewPanel::agentBridge() {
    if (!agentBridge_)
        agentBridge_ = std::make_unique<AgentSeismic3DPanelBridge>(this);
    return *agentBridge_;
}

const AgentSeismic3DPanelBridge &Seismic3DViewPanel::agentBridge() const {
    return const_cast<Seismic3DViewPanel *>(this)->agentBridge();
}

AgentSeismic3DPanelBridge::AgentSeismic3DPanelBridge(Seismic3DViewPanel *panel)
    : panel_(panel) {
    auto &viewport = panel_->viewport_->agentBridge();
    viewport.setUserCameraCallback([this] { noteUserField(QStringLiteral("camera")); });
    viewport.setUnsupportedCallback([this](const QString &reason) { beforeUnsupportedMode(reason); });
    viewport.setRenderAdvancedCallback([this] {
        if (renderAdvancedCallback_)
            renderAdvancedCallback_();
    });
}

AgentSeismic3DPanelState AgentSeismic3DPanelBridge::state() const {
    AgentSeismic3DPanelState out;
    const auto volume = panel_->volume();
    out.volumeIdentity = volume.get();
    out.loaded = volume && volume->IsLoaded();
    out.source = source_;
    out.sourceBound = sourceBound_ && out.loaded && source_.volumeIdentity == volume.get();
    out.provenance = out.sourceBound
        ? QStringLiteral("host_load_association_without_full_file_reauthentication")
        : QStringLiteral("unbound");
    out.visible = panel_->isVisible();
    out.fallbackActive = panel_->fallbackActive_;
    const auto receipt = panel_->viewport_->agentBridge().receipt();
    const auto fallbackReceipt = panel_->fallback_ ? panel_->fallback_->receipt()
                                                   : Seismic3DFallbackWidget::Receipt{};
    out.glReady = receipt.glReady;
    out.backend = out.fallbackActive ? QStringLiteral("cpu_fallback")
                                     : (out.glReady ? QStringLiteral("gl") : QStringLiteral("unready"));
    out.contentRevision = contentRevision_;
    out.stateRevision = stateRevision_;
    out.overlayGeneration = overlayGeneration_;
    if (out.fallbackActive && panel_->fallback_) {
        const auto fallbackReceipt = panel_->fallback_->receipt();
        out.renderRevision = fallbackReceipt.renderRevision;
    } else {
        out.renderRevision = receipt.renderRevision;
    }
    out.contextGeneration = receipt.contextGeneration;
    out.camera = panel_->viewport_->camera().state();
    out.colorMap = panel_->cmap_;
    out.customColorMapActive = panel_->customCmapActive_;
    out.sliceAlpha = panel_->alpha_;
    out.rangeMin = panel_->rangeMinFrac_;
    out.rangeMax = panel_->rangeMaxFrac_;
    out.transferFunction = panel_->tf_;
    out.transferActive = panel_->tfActive_;
    out.frameVisible = panel_->viewport_->isFrameVisible();
    out.horizonsVisible = panel_->viewport_->areHorizonsVisible();
    out.wellsVisible = panel_->wellsVisible_;
    out.wellLabelsVisible = panel_->viewport_->wellLabelsVisible();
    out.wellCount = int(panel_->lastWells_.size());
    for (const auto &well : panel_->lastWells_)
        out.wellNames << well.name;
    out.horizonVertexCount = horizonVertexCount_;
    out.trajectoryPointCount = trajectoryPointCount_;
    out.unsupportedReason = complexModeReason();
    out.busy = panel_->inlineExtracting_ || panel_->crosslineExtracting_ || panel_->timeExtracting_ ||
               panel_->lodSwitchInFlight_ || panel_->isSweepRunning() ||
               panel_->viewport_->isSectionPickMode() ||
               panel_->viewport_->agentBridge().cameraInteractionActive();

    const std::array<int, 3> requested{panel_->currentInline(), panel_->currentCrossline(),
                                       panel_->currentTimeSample()};
    const std::array<bool, 3> extracting{panel_->inlineExtracting_, panel_->crosslineExtracting_,
                                         panel_->timeExtracting_};
    for (int i = 0; i < 3; ++i) {
        const auto slot = slotAt(i);
        auto &plane = out.planes[i];
        const auto &meta = cacheMeta_[i];
        const auto &image = panel_->cachedSlices_[i];
        plane.contentRevision = meta.contentRevision;
        plane.cacheRevision = meta.cacheRevision;
        plane.requestedIndex = requested[i];
        plane.cachedIndex = meta.cachedIndex;
        plane.lodAtDispatch = meta.lodAtDispatch;
        plane.provisional = meta.provisional;
        plane.ready = panel_->cachedReady_[i] && meta.cacheRevision != 0;
        plane.width = plane.ready ? image.width : 0;
        plane.height = plane.ready ? image.height : 0;
        plane.valuesBytes = plane.ready ? quint64(image.values.size() * sizeof(float)) : 0;
        plane.rgbaBytes = plane.ready ? quint64(image.rgba.size()) : 0;
        plane.extracting = extracting[i];
        plane.visible = panel_->viewport_->isSlotVisible(slot);
        if (out.fallbackActive) {
            const auto &fallbackSlot = fallbackReceipt.sliceReceipts[i];
            plane.payloadKind = fallbackSlot.imageSet ? QStringLiteral("seismic")
                                                       : QStringLiteral("none");
            plane.uploadPending = false;
            plane.uploaded = fallbackSlot.imageSet &&
                             fallbackSlot.contentRevision == meta.contentRevision &&
                             fallbackSlot.cacheRevision == meta.cacheRevision;
            plane.paintUsed = plane.uploaded && fallbackSlot.painted;
            plane.presented = plane.uploaded && fallbackSlot.presented;
            out.planeVisible[i] = plane.visible;
            continue;
        }
        plane.payloadKind = payloadKindName(receipt.slotReceipts[i].payloadKind);
        plane.uploadPending = receipt.slotReceipts[i].uploadPending;
        const auto &uploaded = receipt.slotReceipts[i];
        plane.uploaded = uploaded.uploadedCacheRevision == meta.cacheRevision &&
                         uploaded.uploadedContentRevision == meta.contentRevision && meta.cacheRevision != 0;
        plane.paintUsed = uploaded.paintCacheRevision == meta.cacheRevision &&
                          uploaded.paintContentRevision == meta.contentRevision && meta.cacheRevision != 0;
        plane.presented = uploaded.presentedCacheRevision == meta.cacheRevision &&
                          uploaded.presentedContentRevision == meta.contentRevision && meta.cacheRevision != 0;
        out.planeVisible[i] = plane.visible;
    }

    const int horizonCount = panel_->viewport_->horizonCount();
    out.horizons.reserve(horizonCount);
    for (int i = 0; i < horizonCount; ++i) {
        const bool itemVisible = panel_->viewport_->isHorizonVisible(i);
        out.horizons.push_back({i, panel_->overlayHorizonNames_.value(i), itemVisible,
                                itemVisible && out.horizonsVisible, 0});
    }
    return out;
}

QString AgentSeismic3DPanelBridge::complexModeReason() const {
    if (panel_->stackMode_ || panel_->stackExtracting_ ||
        std::any_of(panel_->cachedStackReady_.begin(), panel_->cachedStackReady_.end(), [](bool v) { return v; }))
        return QStringLiteral("unsupported_stack_content");
    if (panel_->cachedLineReady_ || panel_->viewport_->isLineSectionReady())
        return QStringLiteral("unsupported_line_content");
    if (panel_->viewport_->hasPendingPropertySlice())
        return QStringLiteral("unsupported_property_content");
    if (panel_->viewport_->hasSecondaryVolume())
        return QStringLiteral("unsupported_secondary_volume");
    if (panel_->viewport_->faultSceneTriangleCount() > 0)
        return QStringLiteral("unsupported_fault_content");
    if (panel_->viewport_->isSectionPickMode())
        return QStringLiteral("busy_section_pick");
    if (panel_->isSweepRunning())
        return QStringLiteral("busy_sweep");
    const auto receipt = panel_->viewport_->agentBridge().receipt();
    for (const auto &slot : receipt.slotReceipts) {
        const QString kind = payloadKindName(slot.payloadKind);
        if (kind == QStringLiteral("property") || kind == QStringLiteral("line") ||
            kind == QStringLiteral("stack"))
            return QStringLiteral("unsupported_property_or_complex_payload");
    }
    return {};
}

QString AgentSeismic3DPanelBridge::cacheSupportReason() const {
    const auto current = state();
    if (!current.loaded)
        return QStringLiteral("no_content");
    if (!current.sourceBound)
        return QStringLiteral("source_unbound");
    for (const auto &plane : current.planes) {
        if (!plane.ready || plane.width <= 0 || plane.height <= 0 ||
            plane.valuesBytes != quint64(plane.width) * quint64(plane.height) * sizeof(float))
            return QStringLiteral("cache_not_ready");
    }
    return {};
}

qint64 AgentSeismic3DPanelBridge::estimateCost(const QString &family, const QJsonObject &) const {
    quint64 cells = 0;
    for (const auto &meta : cacheMeta_) {
        const int slot = int(&meta - cacheMeta_.data());
        if (meta.cacheRevision && panel_->cachedReady_[slot])
            cells += quint64(panel_->cachedSlices_[slot].values.size());
    }
    if (cells > kMaxCells)
        return -1;
    const quint64 bytesPerCell = family == QStringLiteral("transfer") ? 22 : 24;
    const quint64 lut = family == QStringLiteral("transfer") ? 1024 : 0;
    if (cells > quint64((kMaxWorkingBytes - qint64(lut)) / bytesPerCell))
        return -2;
    return qint64(cells * bytesPerCell + lut);
}

QString AgentSeismic3DPanelBridge::modificationBlocker(const QString &family,
                                                        const QJsonObject &patch,
                                                        qint64 *estimatedBytes) const {
    Q_UNUSED(patch);
    const auto current = state();
    if (current.busy)
        return QStringLiteral("busy_native_interaction");
    const QString cacheReason = cacheSupportReason();
    if (!cacheReason.isEmpty())
        return cacheReason;
    const QString complexReason = complexModeReason();
    if (!complexReason.isEmpty())
        return complexReason;
    if (current.fallbackActive && family != QStringLiteral("render"))
        return QStringLiteral("unsupported_fallback_effect");
    if (!current.fallbackActive && !current.glReady)
        return QStringLiteral("gl_not_ready");
    if (current.horizons.size() > kMaxHorizons)
        return QStringLiteral("unsupported_horizon_count");
    if (current.wellCount > kMaxWells)
        return QStringLiteral("unsupported_well_count");
    if (current.horizonVertexCount > kMaxHorizonVertices)
        return QStringLiteral("unsupported_horizon_vertices");
    if (current.trajectoryPointCount > kMaxTrajectoryPoints)
        return QStringLiteral("unsupported_trajectory_points");
    const qint64 cost = estimateCost(family, patch);
    if (cost == -1)
        return QStringLiteral("budget_cells_exceeded");
    if (cost == -2)
        return QStringLiteral("budget_bytes_exceeded");
    if (estimatedBytes)
        *estimatedBytes = cost;
    return {};
}

bool AgentSeismic3DPanelBridge::readCachePoints(int slot, quint64 contentRevision,
                                                 quint64 cacheRevision, const QVector<QPoint> &points,
                                                 QVector<AgentSeismic3DCachePoint> *out, QString *code) const {
    if (!out || slot < 0 || slot > 2)
        return false;
    const auto current = state();
    if (!current.sourceBound) {
        if (code) *code = QStringLiteral("source_unbound");
        return false;
    }
    const auto &meta = cacheMeta_[slot];
    if (meta.contentRevision != contentRevision || meta.cacheRevision != cacheRevision ||
        meta.contentRevision != contentRevision_) {
        if (code) *code = QStringLiteral("stale_plane_ref");
        return false;
    }
    const auto &image = panel_->cachedSlices_[slot];
    const quint64 cells = quint64(image.width) * quint64(image.height);
    if (!panel_->cachedReady_[slot] || image.width <= 0 || image.height <= 0 ||
        cells != image.values.size()) {
        if (code) *code = QStringLiteral("cache_not_ready");
        return false;
    }
    out->clear();
    out->reserve(points.size());
    for (const QPoint &point : points) {
        if (point.x() < 0 || point.y() < 0 || point.x() >= image.width || point.y() >= image.height) {
            if (code) *code = QStringLiteral("point_out_of_bounds");
            out->clear();
            return false;
        }
        const quint64 offset = quint64(point.y()) * quint64(image.width) + quint64(point.x());
        AgentSeismic3DCachePoint result;
        result.column = point.x();
        result.row = point.y();
        result.value = image.values[offset];
        result.dataValid = std::isfinite(result.value);
        if (image.rgba.size() == cells * 4)
            for (int channel = 0; channel < 4; ++channel)
                result.cachedPayloadRgba[channel] = image.rgba[offset * 4 + channel];
        out->push_back(result);
    }
    return true;
}

quint64 AgentSeismic3DPanelBridge::cacheRevisionAt(int slot) const {
    return slot >= 0 && slot < 3 ? cacheMeta_[slot].cacheRevision : 0;
}

void AgentSeismic3DPanelBridge::bindSource(const AgentSeismic3DSourceBinding &binding) {
    const auto volume = panel_->volume();
    sourceBound_ = volume && volume->IsLoaded() && binding.volumeIdentity == volume.get();
    source_ = sourceBound_ ? binding : AgentSeismic3DSourceBinding{};
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::beforeVolumeChange() {
    if (beforeContentChangeCallback_)
        beforeContentChangeCallback_();
    sourceBound_ = false;
    source_ = {};
    ++contentRevision_;
    ++overlayGeneration_;
    cacheMeta_.fill({});
    horizonVertexCount_ = 0;
    trajectoryPointCount_ = 0;
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::beforePromotionCameraCapture() {
    if (beforePromotionCallback_)
        beforePromotionCallback_();
}

void AgentSeismic3DPanelBridge::restorePromotedCamera(
    const SeismicCameraController::CameraState &stateValue) {
    panel_->viewport_->agentBridge().restoreCameraExact(stateValue);
}

quint64 AgentSeismic3DPanelBridge::noteCacheAdopted(int slot, int cachedIndex,
                                                     int lodAtDispatch, bool provisional) {
    if (slot < 0 || slot > 2)
        return 0;
    auto &meta = cacheMeta_[slot];
    meta.contentRevision = contentRevision_;
    meta.cacheRevision = ++nextCacheRevision_;
    meta.cachedIndex = cachedIndex;
    meta.lodAtDispatch = lodAtDispatch;
    meta.provisional = provisional;
    noteStateChanged();
    panel_->viewport_->agentBridge().prepareSeismicPayload(slotAt(slot), meta.contentRevision,
                                                           meta.cacheRevision);
    return meta.cacheRevision;
}

void AgentSeismic3DPanelBridge::noteRequestedChanged() {
    noteStateChanged();
}

bool AgentSeismic3DPanelBridge::userSetHorizonVisibleAt(int index, bool visible) {
    // #989：horizonVisibilityChanged 是面板信号——桥只落实状态（视口/菜单/
    // agent 记账）并回报是否落实，不替面板伪发；面板在 setHorizonVisibleAt 自己发出。
    if (index < 0 || index >= panel_->overlayHorizonNames_.size())
        return false;
    noteUserField(QStringLiteral("horizon:%1").arg(index));
    panel_->viewport_->setHorizonVisible(index, visible);
    panel_->rebuildOverlayMenu();
    return true;
}

void AgentSeismic3DPanelBridge::noteUserField(const QString &group) {
    if (!agentApplying() && userFieldCallback_)
        userFieldCallback_(group);
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::beforeOverlayDatasetChange() {
    if (beforeOverlayChangeCallback_)
        beforeOverlayChangeCallback_();
    ++overlayGeneration_;
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::noteOverlayDatasetChanged(quint64 vertexCount) {
    horizonVertexCount_ = vertexCount;
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::noteWellsDatasetChanged() {
    quint64 count = 0;
    for (const auto &well : panel_->lastWells_) {
        if (well.trajectory.size() > std::numeric_limits<quint64>::max() - count) {
            count = std::numeric_limits<quint64>::max();
            break;
        }
        count += quint64(well.trajectory.size());
    }
    trajectoryPointCount_ = count;
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::beforeUnsupportedMode(const QString &reason) {
    if (beforeUnsupportedCallback_)
        beforeUnsupportedCallback_(reason);
    noteStateChanged();
}

void AgentSeismic3DPanelBridge::noteFallbackActivated() {
    if (panel_->fallback_) {
        panel_->fallback_->prepareContent(contentRevision_);
        panel_->fallback_->setRenderAdvancedCallback([this] {
            if (renderAdvancedCallback_)
                renderAdvancedCallback_();
        });
    }
    noteStateChanged();
    if (renderAdvancedCallback_)
        renderAdvancedCallback_();
}

void AgentSeismic3DPanelBridge::setUserFieldCallback(std::function<void(const QString &)> callback) {
    userFieldCallback_ = std::move(callback);
}

void AgentSeismic3DPanelBridge::setBeforeContentChangeCallback(std::function<void()> callback) {
    beforeContentChangeCallback_ = std::move(callback);
}

void AgentSeismic3DPanelBridge::setBeforePromotionCallback(std::function<void()> callback) {
    beforePromotionCallback_ = std::move(callback);
}

void AgentSeismic3DPanelBridge::setBeforeOverlayChangeCallback(std::function<void()> callback) {
    beforeOverlayChangeCallback_ = std::move(callback);
}

void AgentSeismic3DPanelBridge::setBeforeUnsupportedCallback(
    std::function<void(const QString &)> callback) {
    beforeUnsupportedCallback_ = std::move(callback);
}

void AgentSeismic3DPanelBridge::setRenderAdvancedCallback(std::function<void()> callback) {
    renderAdvancedCallback_ = std::move(callback);
}

void AgentSeismic3DPanelBridge::noteStateChanged() {
    ++stateRevision_;
}

void Seismic3DViewPanel::rebuildOverlayMenu() {
    if (!overlayMenu_)
        return;
    overlayMenu_->clear();
    const auto addCheck = [this](const QString &label, bool checked, auto slot) {
        QAction *a = overlayMenu_->addAction(label);
        a->setCheckable(true);
        a->setChecked(checked);
        connect(a, &QAction::toggled, this, slot);
    };
    addCheck(tr("工区包围盒"), isFrameVisibleFromHost(), [this](bool on) {
        setFrameVisibleFromHost(on);
    });
    addCheck(tr("纵测线 (IL)"), isSliceVisibleFromHost(SeismicSliceSlot::Inline), [this](bool on) {
        setSliceVisibleFromHost(SeismicSliceSlot::Inline, on);
    });
    addCheck(tr("横测线 (XL)"), isSliceVisibleFromHost(SeismicSliceSlot::Crossline), [this](bool on) {
        setSliceVisibleFromHost(SeismicSliceSlot::Crossline, on);
    });
    addCheck(tr("时间切片 (Z)"), isSliceVisibleFromHost(SeismicSliceSlot::Time), [this](bool on) {
        setSliceVisibleFromHost(SeismicSliceSlot::Time, on);
    });
    overlayMenu_->addSeparator();
    addCheck(tr("井轨迹"), wellsVisible_, [this](bool on) {
        agentBridge().noteUserField(QStringLiteral("wells"));
        wellsVisible_ = on;
        viewport_->setWells(on ? lastWells_ : std::vector<Seismic3DWell>{});
        emit wellVisibilityChanged(on);
    });
    addCheck(tr("井名标注"), viewport_ && viewport_->wellLabelsVisible(), [this](bool on) {
        agentBridge().noteUserField(QStringLiteral("well_labels"));
        viewport_->setWellLabelsVisible(on);
    });
    if (!overlayHorizonNames_.isEmpty()) {
        overlayMenu_->addSeparator();
        const QStringList names = overlayHorizonNames_;
        for (int i = 0; i < names.size(); ++i) {
            addCheck(names.at(i), viewport_ && viewport_->isHorizonVisible(i), [this, i](bool on) {
                agentBridge().noteUserField(QStringLiteral("horizon:%1").arg(i));
                if (i < overlayHorizonNames_.size())
                    viewport_->setHorizonVisible(i, on);
                emit horizonVisibilityChanged(overlayHorizonNames_.value(i), on);
            });
        }
    }
}

} // namespace seismic
