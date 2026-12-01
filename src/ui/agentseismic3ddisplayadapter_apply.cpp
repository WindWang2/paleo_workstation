// 层：视图
#include "agentseismic3ddisplayadapter.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <algorithm>
#include <cmath>

#include "seismic3d/seismic3dviewpanel.h"
#include "seismic3d/seismic3dviewportwidget_agent.h"

namespace s3d = paleo::agent::seismic3ddisplay;

namespace {

QStringList groupList(const QSet<QString> &groups) {
    QStringList out(groups.begin(), groups.end());
    out.sort();
    return out;
}

QJsonArray arrayOfStrings(const QStringList &values) {
    QJsonArray out;
    for (const QString &value : values)
        out.append(value);
    return out;
}

QJsonObject errorResult(const QString &code, const QString &field = {}) {
    QJsonObject out{{QStringLiteral("ok"), false},
                    {QStringLiteral("contract"), QLatin1String(s3d::kContract)},
                    {QStringLiteral("code"), code}};
    if (!field.isEmpty())
        out.insert(QStringLiteral("field"), field);
    return out;
}

QJsonObject planeVisibilityArray(const seismic::AgentSeismic3DPanelState &state) {
    QJsonArray planes;
    for (int slot = 0; slot < 3; ++slot) {
        const QString name = slot == 0 ? QStringLiteral("inline")
                            : (slot == 1 ? QStringLiteral("crossline") : QStringLiteral("time"));
        const auto &plane = state.planes[slot];
        planes.append(QJsonObject{
            {QStringLiteral("slot"), name},
            {QStringLiteral("visible"), plane.visible},
            {QStringLiteral("cached_index"),
             plane.ready ? QJsonValue(plane.cachedIndex) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("cache_revision"), double(plane.cacheRevision)},
            {QStringLiteral("uploaded"), plane.uploaded},
            {QStringLiteral("paint_used"), plane.paintUsed},
            {QStringLiteral("presented"), plane.presented},
            {QStringLiteral("payload_kind"), plane.payloadKind}});
    }
    return {{QStringLiteral("planes"), planes},
            {QStringLiteral("frame_visible"), state.frameVisible}};
}

} // namespace

QJsonObject AgentSeismic3DDisplayAdapter::setCamera(const QString &viewRef,
                                                     const QString &contentRef,
                                                     const QString &stateToken,
                                                     const QJsonObject &patch,
                                                     const Completion &done) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view);
    if (!view)
        return rejected;
    if (!done)
        return errorResult(QStringLiteral("internal_callback_missing"));
    if (m_pending)
        return errorResult(QStringLiteral("busy"));

    seismic::AgentSeismic3DCameraPatch decoded;
    if (patch.contains(QStringLiteral("preset"))) {
        const QString preset = patch.value(QStringLiteral("preset")).toString();
        static const QStringList names{QStringLiteral("isometric"), QStringLiteral("top"),
                                       QStringLiteral("front"), QStringLiteral("side")};
        const int index = names.indexOf(preset);
        if (index < 0)
            return errorResult(QStringLiteral("invalid_parameter_enum"), QStringLiteral("preset"));
        decoded.preset = index;
    } else if (patch.value(QStringLiteral("fit")).toBool()) {
        decoded.fit = true;
    } else if (patch.contains(QStringLiteral("camera"))) {
        const QJsonObject camera = patch.value(QStringLiteral("camera")).toObject();
        const QJsonObject target = camera.value(QStringLiteral("target")).toObject();
        decoded.hasExplicitState = true;
        decoded.explicitState.yaw = float(camera.value(QStringLiteral("yaw")).toDouble());
        decoded.explicitState.pitch = float(camera.value(QStringLiteral("pitch")).toDouble());
        decoded.explicitState.distance = float(camera.value(QStringLiteral("distance")).toDouble());
        decoded.explicitState.target = glm::vec3(
            float(target.value(QStringLiteral("x")).toDouble()),
            float(target.value(QStringLiteral("y")).toDouble()),
            float(target.value(QStringLiteral("z")).toDouble()));
    } else {
        return errorResult(QStringLiteral("invalid_parameters"));
    }

    const bool alreadyOwned = view->owned.contains(QStringLiteral("camera"));
    if (!alreadyOwned)
        capture(*view, QStringLiteral("camera"));
    const auto applied = view->panel->agentBridge().applyCamera(decoded);
    if (!applied.ok) {
        if (!alreadyOwned)
            eraseOwned(*view, QStringLiteral("camera"), false);
        return errorResult(applied.code);
    }
    if (applied.changed == QStringList{QStringLiteral("unchanged")}) {
        if (!alreadyOwned)
            eraseOwned(*view, QStringLiteral("camera"), false);
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("contract"), QLatin1String(s3d::kContract)},
                           {QStringLiteral("status"), QStringLiteral("unchanged")},
                           {QStringLiteral("applied"), false},
                           {QStringLiteral("presented"), false},
                           {QStringLiteral("state_token"), stateTokenFor(*view)},
                           {QStringLiteral("readback"), cameraFacts(*view)}};
    }
    return beginMutation(*view, QStringLiteral("set_camera"), applied.changed, applied.failedSlots,
                         done, QJsonObject{{QStringLiteral("preset"),
                                            patch.value(QStringLiteral("preset"))},
                                           {QStringLiteral("fit"), decoded.fit},
                                           {QStringLiteral("explicit_camera"),
                                            decoded.hasExplicitState}});
}

QJsonObject AgentSeismic3DDisplayAdapter::setRender(const QString &viewRef,
                                                     const QString &contentRef,
                                                     const QString &stateToken,
                                                     const QJsonObject &patch,
                                                     const Completion &done) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view);
    if (!view)
        return rejected;
    if (!done)
        return errorResult(QStringLiteral("internal_callback_missing"));
    if (m_pending)
        return errorResult(QStringLiteral("busy"));

    const auto state = view->panel->agentBridge().state();
    seismic::AgentSeismic3DRenderPatch decoded;
    QSet<QString> touched;
    QStringList decodeError;
    if (patch.contains(QStringLiteral("planes"))) {
        for (const QJsonValue &value : patch.value(QStringLiteral("planes")).toArray()) {
            const QJsonObject plane = value.toObject();
            const QString slot = plane.value(QStringLiteral("slot")).toString();
            const int index = slot == QLatin1String("inline") ? 0
                              : (slot == QLatin1String("crossline") ? 1 : 2);
            decoded.planeVisible[index] = plane.value(QStringLiteral("visible")).toBool();
            touched.insert(QStringLiteral("plane:") + slot);
        }
    }
    if (patch.contains(QStringLiteral("frame_visible"))) {
        decoded.frameVisible = patch.value(QStringLiteral("frame_visible")).toBool();
        touched.insert(QStringLiteral("frame"));
    }
    if (patch.contains(QStringLiteral("colormap"))) {
        const QJsonObject colormap = patch.value(QStringLiteral("colormap")).toObject();
        const QString identifier = colormap.value(QStringLiteral("preset")).toString();
        const QStringList presets = seismic::Seismic3DColorMap::presetNames();
        QString name;
        if (identifier.startsWith(QStringLiteral("cmap:"))) {
            bool okIndex = false;
            const int index = identifier.mid(5).toInt(&okIndex);
            if (okIndex && index >= 0 && index < presets.size())
                name = presets.at(index);
        } else if (presets.contains(identifier)) {
            name = identifier;
        }
        if (name.isEmpty())
            decodeError << QStringLiteral("colormap");
        else {
            auto cmap = seismic::Seismic3DColorMap::preset(name);
            cmap.setInverted(colormap.contains(QStringLiteral("invert"))
                                 ? colormap.value(QStringLiteral("invert")).toBool()
                                 : state.colorMap.inverted());
            decoded.colorMap = cmap;
            touched.insert(QStringLiteral("color"));
        }
    }
    if (patch.contains(QStringLiteral("slice_alpha"))) {
        decoded.sliceAlpha = float(patch.value(QStringLiteral("slice_alpha")).toDouble());
        touched.insert(QStringLiteral("alpha"));
    }
    if (patch.contains(QStringLiteral("value_range"))) {
        const QJsonObject range = patch.value(QStringLiteral("value_range")).toObject();
        decoded.rangeMin = float(range.value(QStringLiteral("minimum")).toDouble());
        decoded.rangeMax = float(range.value(QStringLiteral("maximum")).toDouble());
        touched.insert(QStringLiteral("color"));
    }
    if (!decodeError.isEmpty())
        return errorResult(QStringLiteral("invalid_parameter_enum"),
                           decodeError.first());

    QSet<QString> newlyOwned;
    for (const QString &group : touched) {
        if (!view->owned.contains(group)) {
            capture(*view, group);
            newlyOwned.insert(group);
        }
    }
    const auto applied = view->panel->agentBridge().applyRender(decoded);
    if (!applied.ok && applied.changed.isEmpty()) {
        for (const QString &group : newlyOwned)
            eraseOwned(*view, group, false);
        return errorResult(applied.code);
    }
    if (applied.changed == QStringList{QStringLiteral("unchanged")}) {
        for (const QString &group : newlyOwned)
            eraseOwned(*view, group, false);
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("contract"), QLatin1String(s3d::kContract)},
                           {QStringLiteral("status"), QStringLiteral("unchanged")},
                           {QStringLiteral("applied"), false},
                           {QStringLiteral("presented"), false},
                           {QStringLiteral("state_token"), stateTokenFor(*view)},
                           {QStringLiteral("readback"), renderFacts(*view)}};
    }
    QJsonObject requested{{QStringLiteral("colormap_id"),
                           patch.value(QStringLiteral("colormap")).toObject().value(QStringLiteral("preset"))},
                          {QStringLiteral("planes"), patch.value(QStringLiteral("planes"))},
                          {QStringLiteral("frame_visible"), patch.value(QStringLiteral("frame_visible"))},
                          {QStringLiteral("slice_alpha"), patch.value(QStringLiteral("slice_alpha"))},
                          {QStringLiteral("value_range"), patch.value(QStringLiteral("value_range"))}};
    QList<QString> changed = applied.changed;
    return beginMutation(*view, QStringLiteral("set_render"), changed, applied.failedSlots,
                         done, requested);
}

QJsonObject AgentSeismic3DDisplayAdapter::setTransfer(const QString &viewRef,
                                                       const QString &contentRef,
                                                       const QString &stateToken,
                                                       const QJsonObject &patch,
                                                       const Completion &done) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view);
    if (!view)
        return rejected;
    if (!done)
        return errorResult(QStringLiteral("internal_callback_missing"));
    if (m_pending)
        return errorResult(QStringLiteral("busy"));

    const QString action = patch.value(QStringLiteral("action")).toString();
    seismic::AgentSeismic3DTransferPatch decoded;
    if (action == QLatin1String("disable")) {
        decoded.action = seismic::AgentSeismic3DTransferPatch::Action::Disable;
    } else if (action == QLatin1String("enable")) {
        decoded.action = seismic::AgentSeismic3DTransferPatch::Action::Enable;
    } else {
        seismic::Seismic3DTransferFunction transfer;
        if (action == QLatin1String("preset")) {
            const QString identifier = patch.value(QStringLiteral("preset_id")).toString();
            const QStringList presets = seismic::Seismic3DTransferFunction::presetNames();
            QString name;
            if (identifier.startsWith(QStringLiteral("tf:"))) {
                bool okIndex = false;
                const int index = identifier.mid(3).toInt(&okIndex);
                if (okIndex && index >= 0 && index < presets.size())
                    name = presets.at(index);
            } else if (presets.contains(identifier)) {
                name = identifier;
            }
            if (name.isEmpty())
                return errorResult(QStringLiteral("invalid_parameter_enum"),
                                   QStringLiteral("preset_id"));
            transfer = seismic::Seismic3DTransferFunction::preset(name);
        } else {
            QVector<seismic::Seismic3DTfStop> stops;
            for (const QJsonValue &value : patch.value(QStringLiteral("stops")).toArray()) {
                const QJsonObject stop = value.toObject();
                const QJsonArray rgb = stop.value(QStringLiteral("rgb")).toArray();
                seismic::Seismic3DTfStop native;
                native.pos = float(stop.value(QStringLiteral("position")).toDouble());
                native.alpha = float(stop.value(QStringLiteral("alpha")).toDouble());
                native.color = qRgb(rgb.at(0).toInt(), rgb.at(1).toInt(), rgb.at(2).toInt());
                stops.push_back(native);
            }
            transfer.setStops(stops);
        }
        decoded.action = seismic::AgentSeismic3DTransferPatch::Action::Replace;
        decoded.transferFunction = transfer;
    }

    const bool alreadyOwned = view->owned.contains(QStringLiteral("transfer"));
    if (!alreadyOwned)
        capture(*view, QStringLiteral("transfer"));
    const auto applied = view->panel->agentBridge().applyTransfer(decoded);
    if (!applied.ok) {
        if (!alreadyOwned)
            eraseOwned(*view, QStringLiteral("transfer"), false);
        return errorResult(applied.code);
    }
    if (applied.changed == QStringList{QStringLiteral("unchanged")}) {
        if (!alreadyOwned)
            eraseOwned(*view, QStringLiteral("transfer"), false);
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("contract"), QLatin1String(s3d::kContract)},
                           {QStringLiteral("status"), QStringLiteral("unchanged")},
                           {QStringLiteral("applied"), false},
                           {QStringLiteral("presented"), false},
                           {QStringLiteral("state_token"), stateTokenFor(*view)},
                           {QStringLiteral("readback"), renderFacts(*view)}};
    }
    return beginMutation(*view, QStringLiteral("set_transfer"), applied.changed,
                         applied.failedSlots, done,
                         QJsonObject{{QStringLiteral("action"), action},
                                     {QStringLiteral("preset_id"),
                                      patch.value(QStringLiteral("preset_id"))}});
}

QJsonObject AgentSeismic3DDisplayAdapter::setOverlays(const QString &viewRef,
                                                       const QString &contentRef,
                                                       const QString &stateToken,
                                                       const QJsonObject &patch,
                                                       const Completion &done) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view);
    if (!view)
        return rejected;
    if (!done)
        return errorResult(QStringLiteral("internal_callback_missing"));
    if (m_pending)
        return errorResult(QStringLiteral("busy"));
    const auto state = view->panel->agentBridge().state();
    seismic::AgentSeismic3DOverlayPatch decoded;
    QSet<QString> touched;
    if (patch.contains(QStringLiteral("horizons"))) {
        const QJsonArray requests = patch.value(QStringLiteral("horizons")).toArray();
        QSet<int> seen;
        for (const QJsonValue &value : requests) {
            const QJsonObject request = value.toObject();
            const QString rowRef = request.value(QStringLiteral("row_ref")).toString();
            int matched = -1;
            for (int index = 0; index < state.horizons.size(); ++index) {
                const QByteArray source = m_pepper + '|' + view->contentRef.toUtf8() + '|' +
                                          QByteArray::number(state.overlayGeneration) + '|' +
                                          QByteArray::number(index);
                const QString candidate = QStringLiteral("s3h-") + QString::fromLatin1(
                    QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex().left(20));
                if (candidate == rowRef) {
                    matched = index;
                    break;
                }
            }
            if (matched < 0 || seen.contains(matched))
                return errorResult(QStringLiteral("stale_row_ref"), QStringLiteral("horizons"));
            seen.insert(matched);
            decoded.horizonVisibility.append(
                {matched, request.value(QStringLiteral("visible")).toBool()});
            touched.insert(QStringLiteral("horizon:%1").arg(matched));
        }
    }
    if (patch.contains(QStringLiteral("horizons_visible"))) {
        decoded.horizonsVisible = patch.value(QStringLiteral("horizons_visible")).toBool();
        touched.insert(QStringLiteral("horizons_global"));
    }
    if (patch.contains(QStringLiteral("wells_visible"))) {
        decoded.wellsVisible = patch.value(QStringLiteral("wells_visible")).toBool();
        touched.insert(QStringLiteral("wells"));
    }
    if (patch.contains(QStringLiteral("well_labels_visible"))) {
        decoded.wellLabelsVisible = patch.value(QStringLiteral("well_labels_visible")).toBool();
        touched.insert(QStringLiteral("well_labels"));
    }
    QSet<QString> newlyOwned;
    for (const QString &group : touched) {
        if (!view->owned.contains(group)) {
            capture(*view, group);
            newlyOwned.insert(group);
        }
    }
    const auto applied = view->panel->agentBridge().applyOverlays(decoded);
    if (!applied.ok && applied.changed.isEmpty()) {
        for (const QString &group : newlyOwned)
            eraseOwned(*view, group, false);
        return errorResult(applied.code);
    }
    return beginMutation(*view, QStringLiteral("set_overlays"), applied.changed,
                         applied.failedSlots, done,
                         QJsonObject{{QStringLiteral("horizons"),
                                      patch.value(QStringLiteral("horizons"))},
                                     {QStringLiteral("horizons_visible"),
                                      patch.value(QStringLiteral("horizons_visible"))},
                                     {QStringLiteral("wells_visible"),
                                      patch.value(QStringLiteral("wells_visible"))},
                                     {QStringLiteral("well_labels_visible"),
                                      patch.value(QStringLiteral("well_labels_visible"))}});
}

QJsonObject AgentSeismic3DDisplayAdapter::clearOverrides(const QString &viewRef,
                                                          const QString &contentRef,
                                                          const QString &stateToken,
                                                          const Completion &done) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view);
    if (!view)
        return rejected;
    if (!done)
        return errorResult(QStringLiteral("internal_callback_missing"));
    if (m_pending)
        return errorResult(QStringLiteral("busy"));
    const QStringList owned = ownedGroups(*view);
    const QStringList takenOver = groupList(view->takenOver);
    if (owned.isEmpty()) {
        view->takenOver.clear();
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("contract"), QLatin1String(s3d::kContract)},
                           {QStringLiteral("status"), QStringLiteral("no_change")},
                           {QStringLiteral("no_change"), true},
                           {QStringLiteral("applied"), false},
                           {QStringLiteral("presented"), false},
                           {QStringLiteral("restored"), arrayOfStrings(QStringList{})},
                           {QStringLiteral("taken_over"), arrayOfStrings(takenOver)},
                           {QStringLiteral("state_token"), stateTokenFor(*view)}};
    }
    restoreAll(*view);
    view->takenOver.clear();
    return beginMutation(*view, QStringLiteral("clear_overrides"), owned, {},
                         done, QJsonObject{{QStringLiteral("taken_over"),
                                            arrayOfStrings(takenOver)}});
}

QJsonObject AgentSeismic3DDisplayAdapter::beginMutation(
    View &view, const QString &operation, const QStringList &changed,
    const QStringList &failedSlots, const Completion &done, const QJsonObject &requested) {
    if (m_pending)
        return errorResult(QStringLiteral("busy"));
    auto *pending = new Pending;
    pending->serial = ++m_sequence;
    pending->panel = view.panel;
    pending->viewRef = view.viewRef;
    pending->contentRef = view.contentRef;
    pending->done = done;
    pending->operation = operation;
    pending->changed = changed;
    pending->failedSlots = failedSlots;
    pending->requested = requested;
    pending->visible = view.panel->isVisible();
    pending->fallback = view.panel->isFallbackActive();
    pending->targetContentRevision = view.panel->agentBridge().contentRevision();
    const auto state = view.panel->agentBridge().state();
    pending->targetStateRevision = state.stateRevision;
    pending->targetRenderRevision = state.renderRevision;
    pending->backend = state.backend;
    pending->targetCacheRevision = 0;
    for (const auto &plane : state.planes)
        pending->targetCacheRevision = std::max(pending->targetCacheRevision,
                                                plane.cacheRevision);
    pending->stateToken = stateTokenFor(view);
    pending->timer = new QTimer(this);
    pending->timer->setInterval(16);
    pending->elapsed.start();
    m_pending = pending;
    connect(pending->timer, &QTimer::timeout, this, [this] { pollPending(); });
    pending->timer->start();
    return {};
}

void AgentSeismic3DDisplayAdapter::pollPending() {
    if (!m_pending)
        return;
    if (!m_pending->panel) {
        abortPending(QStringLiteral("view_closed"));
        return;
    }
    if (m_pending->panel->agentBridge().contentRevision() != m_pending->targetContentRevision) {
        finishPending(false, QStringLiteral("stale"), QStringLiteral("content_changed"));
        return;
    }
    if (m_pending->userTookOver) {
        finishPending(false, QStringLiteral("applied"), QStringLiteral("user_takeover"));
        return;
    }
    if (!m_pending->failedSlots.isEmpty()) {
        finishPending(false, QStringLiteral("applied"), QStringLiteral("gpu_upload_failed"));
        return;
    }
    if (!m_pending->visible || !m_pending->panel->isVisible()) {
        finishPending(false, QStringLiteral("applied"), QStringLiteral("view_hidden"));
        return;
    }
    if (m_pending->fallback) {
        if (m_pending->panel->fallbackWidget()) {
            const auto receipt = m_pending->panel->fallbackWidget()->receipt();
            const bool painted = std::any_of(receipt.sliceReceipts.begin(),
                                             receipt.sliceReceipts.end(),
                                             [&](const auto &slice) {
                                                 return slice.presented &&
                                                        slice.renderRevision >= m_pending->targetRenderRevision;
                                             });
            if (painted) {
                finishPending(true, QStringLiteral("presented"));
                return;
            }
        }
    } else {
        const auto receipt = m_pending->panel->viewport()->agentBridge().receipt();
        if (receipt.lastVisibleSwapRenderRevision >= m_pending->targetRenderRevision &&
            receipt.lastVisibleSwapSerial > 0) {
            finishPending(true, QStringLiteral("presented"));
            return;
        }
    }
    if (m_pending->elapsed.elapsed() >= 2500) {
        finishPending(false, QStringLiteral("applied"),
                      m_pending->fallback ? QStringLiteral("fallback_presentation_pending")
                                          : QStringLiteral("presentation_pending"));
    }
}

void AgentSeismic3DDisplayAdapter::finishPending(bool presented, const QString &status,
                                                  const QString &reason) {
    if (!m_pending)
        return;
    Pending *pending = m_pending;
    m_pending = nullptr;
    QString effectiveStatus = status;
    if (status == QLatin1String("presented"))
        effectiveStatus = pending->operation == QLatin1String("clear_overrides")
                              ? QStringLiteral("cleared")
                              : QStringLiteral("applied");
    const bool contentStale = status == QLatin1String("stale") ||
                              reason == QLatin1String("content_changed");
    const bool uploadFailed = reason == QLatin1String("gpu_upload_failed");
    const bool failed = contentStale || uploadFailed;
    const bool applied = pending->applied && !contentStale;
    QJsonObject facts;
    facts.insert(QStringLiteral("ok"), !failed);
    facts.insert(QStringLiteral("contract"), QLatin1String(s3d::kContract));
    facts.insert(QStringLiteral("status"), effectiveStatus);
    facts.insert(QStringLiteral("presented"), presented);
    facts.insert(QStringLiteral("accepted"), true);
    facts.insert(QStringLiteral("applied"), applied);
    if (failed)
        facts.insert(QStringLiteral("code"),
                     contentStale ? QStringLiteral("content_changed")
                                  : QStringLiteral("gpu_upload_failed"));
    facts.insert(QStringLiteral("backend"), pending->backend);
    facts.insert(QStringLiteral("content_ref"), pending->contentRef);
    QString token = pending->stateToken;
    if (pending->panel) {
        if (View *view = viewByRef(pending->viewRef))
            token = stateTokenFor(*view);
    }
    facts.insert(QStringLiteral("state_token"), token);
    facts.insert(QStringLiteral("content_revision"), double(pending->targetContentRevision));
    facts.insert(QStringLiteral("cache_revision"), double(pending->targetCacheRevision));
    facts.insert(QStringLiteral("render_revision"), double(pending->targetRenderRevision));
    facts.insert(QStringLiteral("changed"), arrayOfStrings(pending->changed));
    facts.insert(QStringLiteral("failed_slots"), arrayOfStrings(pending->failedSlots));
    facts.insert(QStringLiteral("requested"), pending->requested);
    facts.insert(QStringLiteral("operation"), pending->operation);
    if (!reason.isEmpty())
        facts.insert(QStringLiteral("reason"), reason);
    if (pending->panel)
        facts.insert(QStringLiteral("readback"),
                     planeVisibilityArray(pending->panel->agentBridge().state()));
    Completion done = pending->done;
    if (pending->timer)
        pending->timer->deleteLater();
    delete pending;
    if (done)
        done(facts);
}

void AgentSeismic3DDisplayAdapter::abortPending(const QString &code, const QString &detail) {
    if (!m_pending)
        return;
    Completion done = m_pending->done;
    QJsonObject out = errorResult(code);
    if (!detail.isEmpty())
        out.insert(QStringLiteral("detail"), detail);
    if (m_pending->timer)
        m_pending->timer->deleteLater();
    delete m_pending;
    m_pending = nullptr;
    if (done)
        done(out);
}

void AgentSeismic3DDisplayAdapter::cancelPending() {
    if (!m_pending)
        return;
    if (m_pending->timer)
        m_pending->timer->deleteLater();
    delete m_pending;
    m_pending = nullptr;
}
