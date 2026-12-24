// 层：视图
#include "agentseismic3ddisplayadapter.h"

#include <QCryptographicHash>
#include <QEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>

#include "seismic3d/seismic3dviewpanel.h"
#include "seismic3d/seismic3dviewportwidget_agent.h"
#include "domain/agentnavigationaccess.h"
#include "workspacedockdocuments.h"

namespace s3d = paleo::agent::seismic3ddisplay;

namespace {

QString randomHex(int digits) {
    QString out;
    out.reserve(digits);
    while (out.size() < digits)
        out += QString::number(QRandomGenerator::global()->generate(), 16).rightJustified(8, QLatin1Char('0'));
    return out.left(digits);
}

QString digest(const QByteArray &bytes, int length = 16) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256)
                                   .toHex()
                                   .left(length));
}

QJsonArray stringsToArray(const QStringList &values) {
    QJsonArray out;
    for (const QString &value : values)
        out.append(value);
    return out;
}

QJsonObject okResult(const QJsonObject &facts = {}) {
    QJsonObject out = facts;
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("contract"), QLatin1String(s3d::kContract));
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

QJsonValue finiteOrNull(float value) {
    return std::isfinite(value) ? QJsonValue(double(value)) : QJsonValue(QJsonValue::Null);
}

QString slotName(int slot) {
    return slot == 0 ? QStringLiteral("inline")
                     : (slot == 1 ? QStringLiteral("crossline") : QStringLiteral("time"));
}

QString stateName(const seismic::AgentSeismic3DPanelState &state) {
    if (!state.loaded)
        return QStringLiteral("empty");
    if (!state.sourceBound)
        return QStringLiteral("unbound");
    if (!state.unsupportedReason.isEmpty())
        return QStringLiteral("unsupported");
    return QStringLiteral("ready");
}

QJsonObject cameraJson(const seismic::SeismicCameraController::CameraState &camera) {
    return {{QStringLiteral("frame"), QStringLiteral("normalized_scene")},
            {QStringLiteral("yaw"), double(camera.yaw)},
            {QStringLiteral("pitch"), double(camera.pitch)},
            {QStringLiteral("distance"), double(camera.distance)},
            {QStringLiteral("target"), QJsonObject{{QStringLiteral("x"), double(camera.target.x)},
                                                  {QStringLiteral("y"), double(camera.target.y)},
                                                  {QStringLiteral("z"), double(camera.target.z)}}}};
}

QJsonObject pluginRenderJson(const seismic::AgentSeismic3DPanelState &state,
                             const QString &colorMapId) {
    return {{QStringLiteral("colormap_id"),
             state.customColorMapActive ? QJsonValue(colorMapId) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("colormap_label"), state.colorMap.name()},
            {QStringLiteral("colormap_inverted"), state.colorMap.inverted()},
            {QStringLiteral("value_range"), QJsonObject{{QStringLiteral("minimum"), double(state.rangeMin)},
                                                        {QStringLiteral("maximum"), double(state.rangeMax)}}},
            {QStringLiteral("slice_alpha"), double(state.sliceAlpha)},
            {QStringLiteral("frame_visible"), state.frameVisible},
            {QStringLiteral("transfer_function_enabled"), state.transferActive},
            {QStringLiteral("transfer_function_stops"), state.transferFunction.stops().size()}};
}

} // namespace

AgentSeismic3DDisplayAdapter::AgentSeismic3DDisplayAdapter(
    seismic::Seismic3DViewPanel *panel, QObject *parent)
    : QObject(parent) {
    m_pepper = QUuid::createUuid().toByteArray(QUuid::Id128) +
               QUuid::createUuid().toByteArray(QUuid::Id128);
    registerPanel(panel);
}

AgentSeismic3DDisplayAdapter::~AgentSeismic3DDisplayAdapter() {
    cancelPending();
    qDeleteAll(m_views);
    m_views.clear();
}

QString AgentSeismic3DDisplayAdapter::sanitizeText(const QString &text) {
    static const QRegularExpression windowsPath(QStringLiteral(
        R"((?:[A-Za-z]:[\\/]|\\\\)(?:[^\\/:\x22<>|\n]*?[\\/])*[^\\/\s\x22<>|\n]*)"));
    QString folded = text;
    folded.replace(windowsPath, QStringLiteral("[path]"));
    return paleo::agent::navigation::sanitizeModelText(folded);
}

QString AgentSeismic3DDisplayAdapter::unavailabilityReason(const QString &) const {
    for (View *view : m_views)
        if (view->panel)
            return {};
    return QStringLiteral("seismic3d_display_provider_unavailable");
}

void AgentSeismic3DDisplayAdapter::registerPanel(seismic::Seismic3DViewPanel *panel) {
    if (!panel)
        return;
    for (View *view : std::as_const(m_views))
        if (view->panel == panel)
            return;
    if (m_views.size() >= s3d::kMaxListLimit)
        return;
    auto *view = new View;
    view->panel = panel;
    view->viewRef = QStringLiteral("s3v-") + randomHex(16);
    const auto document = WorkspaceDockDocuments::stateFor(panel);
    view->documentOpen = document.open;
    view->documentGeneration = document.generation;
    view->lastVisible = viewVisible(*view);
    panel->installEventFilter(this);
    hookBridge(*view);
    m_views.append(view);
}

void AgentSeismic3DDisplayAdapter::hookBridge(View &view) {
    if (view.bridgeHooked || !view.panel)
        return;
    view.bridgeHooked = true;
    auto *bridge = &view.panel->agentBridge();
    View *raw = &view;
    bridge->setUserFieldCallback([this, raw](const QString &group) { onUserField(*raw, group); });
    bridge->setBeforeContentChangeCallback([this, raw] { onBeforeContentChange(*raw); });
    bridge->setBeforePromotionCallback([this, raw] {
        if (raw->owned.contains(QStringLiteral("camera")) &&
            raw->bases.contains(QStringLiteral("camera")))
            raw->panel->agentBridge().restoreGroup(QStringLiteral("camera"),
                                                   raw->bases.value(QStringLiteral("camera")));
        raw->owned.remove(QStringLiteral("camera"));
        raw->bases.remove(QStringLiteral("camera"));
    });
    bridge->setBeforeOverlayChangeCallback([this, raw] { onBeforeOverlayChange(*raw); });
    bridge->setBeforeUnsupportedCallback(
        [this, raw](const QString &reason) { onUnsupported(*raw, reason); });
    bridge->setRenderAdvancedCallback([this, raw] { onBridgeAdvanced(*raw); });
}

bool AgentSeismic3DDisplayAdapter::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() != QEvent::Show && event->type() != QEvent::Hide)
        return QObject::eventFilter(watched, event);
    const QPointer<seismic::Seismic3DViewPanel> panel = qobject_cast<seismic::Seismic3DViewPanel *>(watched);
    if (!panel)
        return QObject::eventFilter(watched, event);
    const auto observe = [this, panel] {
        for (View *view : std::as_const(m_views)) {
            if (view->panel == panel) {
                observeVisibility(*view);
                break;
            }
        }
    };
    if (!WorkspaceDockDocuments::stateFor(panel).open)
        observe(); // 原生停靠（含提升后释放）：保留每次 Hide/Show 的同步语义
    else
        QTimer::singleShot(0, this, observe); // 中央标签：读取切换后的最终状态
    return QObject::eventFilter(watched, event);
}

bool AgentSeismic3DDisplayAdapter::viewVisible(const View &view) const {
    if (!view.panel)
        return false;
    return WorkspaceDockDocuments::stateFor(view.panel).visible;
}

void AgentSeismic3DDisplayAdapter::invalidateLifetime(View &view) {
    if (!view.panel)
        return;
    view.viewRef = QStringLiteral("s3v-") + randomHex(16);
    view.contentRef.clear();
    view.contentSerial = 0;
    view.bases.clear();
    view.owned.clear();
    view.takenOver.clear();
    view.observedStateRevision = view.panel->agentBridge().state().stateRevision;
}

void AgentSeismic3DDisplayAdapter::observeVisibility(View &view) {
    if (!view.panel)
        return;
    const auto document = WorkspaceDockDocuments::stateFor(view.panel);
    const bool lifetimeChanged = document.generation != view.documentGeneration ||
                                 document.open != view.documentOpen;
    const bool native = !document.open;
    if (lifetimeChanged || (native && document.visible && !view.lastVisible)) {
        if (m_pending && m_pending->panel == view.panel)
            finishPending(false, QStringLiteral("hidden"),
                          QStringLiteral("view_hidden_before_presentation"));
        restoreAll(view);
        invalidateLifetime(view);
    } else if (!document.visible && view.lastVisible && native) {
        // 原生停靠面板真的隐藏：沿用失败/还原语义。中央标签隐藏只更新可见事实，
        // 句柄与归属保留；在途 patch 由 pollPending 按 applied/view_hidden 收口。
        if (m_pending && m_pending->panel == view.panel)
            finishPending(false, QStringLiteral("hidden"),
                          QStringLiteral("view_hidden_before_presentation"));
        restoreAll(view);
    }
    view.lastVisible = document.visible;
    view.documentOpen = document.open;
    view.documentGeneration = document.generation;
}

void AgentSeismic3DDisplayAdapter::syncViews() {
    for (int i = m_views.size() - 1; i >= 0; --i) {
        if (m_views.at(i)->panel)
            continue;
        if (m_pending && m_pending->panel == m_views.at(i)->panel)
            abortPending(QStringLiteral("view_closed"));
        delete m_views.takeAt(i);
    }
}

AgentSeismic3DDisplayAdapter::View *AgentSeismic3DDisplayAdapter::viewByRef(
    const QString &viewRef) {
    for (View *view : std::as_const(m_views))
        if (view->panel && view->viewRef == viewRef)
            return view;
    return nullptr;
}

void AgentSeismic3DDisplayAdapter::syncContent(View &view) {
    if (!view.panel)
        return;
    const quint64 revision = view.panel->agentBridge().contentRevision();
    if (revision == view.contentSerial && !view.contentRef.isEmpty())
        return;
    if (revision == 0) {
        view.contentSerial = 0;
        view.contentRef.clear();
        return;
    }
    view.contentSerial = revision;
    view.contentRef = QStringLiteral("s3c-") + randomHex(16);
}

QString AgentSeismic3DDisplayAdapter::contentRefFor(View &view) {
    syncContent(view);
    return view.contentRef;
}

QString AgentSeismic3DDisplayAdapter::stateTokenFor(View &view) const {
    if (!view.panel)
        return {};
    const auto state = view.panel->agentBridge().state();
    const QByteArray source = m_pepper + '|' + view.viewRef.toUtf8() + '|' +
                              view.contentRef.toUtf8() + '|' +
                              QByteArray::number(state.contentRevision) + '|' +
                              QByteArray::number(state.stateRevision);
    return QStringLiteral("s3t-") + digest(source, 24);
}

QString AgentSeismic3DDisplayAdapter::planeRefFor(View &view, int slot) const {
    if (!view.panel || slot < 0 || slot > 2)
        return {};
    const auto state = view.panel->agentBridge().state();
    const auto &plane = state.planes[slot];
    if (!plane.ready || plane.cacheRevision == 0)
        return {};
    const QByteArray source = m_pepper + '|' + view.contentRef.toUtf8() + '|' +
                              QByteArray::number(plane.cacheRevision) + '|' +
                              QByteArray::number(slot);
    return QStringLiteral("s3p-%1-%2").arg(slot).arg(digest(source, 20));
}

QJsonObject AgentSeismic3DDisplayAdapter::precheck(const QString &viewRef,
                                                    const QString &contentRef,
                                                    const QString &stateToken,
                                                    View *&view, bool requireToken,
                                                    bool allowEmptyContent) {
    view = nullptr;
    syncViews();
    View *found = viewByRef(viewRef);
    if (!found)
        return errorResult(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
    if (!found->panel)
        return errorResult(QStringLiteral("view_closed"), QStringLiteral("view_ref"));
    observeVisibility(*found);
    if (found->viewRef != viewRef)
        return errorResult(QStringLiteral("invalid_view_ref"), QStringLiteral("view_ref"));
    syncContent(*found);
    const QString currentContent = found->contentRef;
    if (currentContent.isEmpty() && !allowEmptyContent)
        return errorResult(QStringLiteral("no_content"));
    if (!contentRef.isEmpty() && currentContent != contentRef)
        return errorResult(QStringLiteral("invalid_content_ref"), QStringLiteral("content_ref"));
    if (requireToken && stateTokenFor(*found) != stateToken)
        return errorResult(QStringLiteral("state_stale"), QStringLiteral("state_token"));
    view = found;
    return {};
}

QStringList AgentSeismic3DDisplayAdapter::ownedGroups(View &view) const {
    QStringList out(view.owned.begin(), view.owned.end());
    out.sort();
    return out;
}

void AgentSeismic3DDisplayAdapter::capture(View &view, const QString &group) {
    if (!view.panel || view.owned.contains(group))
        return;
    view.bases.insert(group, view.panel->agentBridge().state());
    view.owned.insert(group);
}

void AgentSeismic3DDisplayAdapter::eraseOwned(View &view, const QString &group,
                                              bool userTakeover) {
    view.owned.remove(group);
    view.bases.remove(group);
    if (userTakeover)
        view.takenOver.insert(group);
}

void AgentSeismic3DDisplayAdapter::restoreGroups(View &view, const QStringList &groups) {
    if (!view.panel)
        return;
    for (const QString &group : groups) {
        if (!view.owned.contains(group) || !view.bases.contains(group))
            continue;
        view.panel->agentBridge().restoreGroup(group, view.bases.value(group));
        view.owned.remove(group);
        view.bases.remove(group);
    }
}

void AgentSeismic3DDisplayAdapter::restoreAll(View &view) {
    restoreGroups(view, ownedGroups(view));
}

void AgentSeismic3DDisplayAdapter::onUserField(View &view, const QString &group) {
    if (m_pending && m_pending->panel == view.panel) {
        const auto related = [&] {
            for (const QString &changed : m_pending->changed) {
                if (changed == group)
                    return true;
                if (group == QLatin1String("camera") &&
                    (changed == QLatin1String("preset") || changed == QLatin1String("fit") ||
                     changed == QLatin1String("camera_state")))
                    return true;
                if (group == QLatin1String("color") &&
                    (changed == QLatin1String("colormap") ||
                     changed == QLatin1String("value_range")))
                    return true;
                if (group == QLatin1String("alpha") &&
                    changed == QLatin1String("slice_alpha"))
                    return true;
                if (group == QLatin1String("transfer") &&
                    changed.startsWith(QLatin1String("transfer")))
                    return true;
            }
            return false;
        }();
        if (related)
            m_pending->userTookOver = true;
    }
    eraseOwned(view, group, true);
}

void AgentSeismic3DDisplayAdapter::onBeforeContentChange(View &view) {
    if (m_pending && m_pending->panel == view.panel)
        finishPending(false, QStringLiteral("stale"), QStringLiteral("content_changed"));
    restoreAll(view);
    view.owned.clear();
    view.bases.clear();
    view.contentSerial = 0;
    view.contentRef.clear();
}

void AgentSeismic3DDisplayAdapter::onBeforeOverlayChange(View &view) {
    QStringList horizonGroups;
    for (const QString &group : ownedGroups(view))
        if (group.startsWith(QStringLiteral("horizon:")))
            horizonGroups << group;
    restoreGroups(view, horizonGroups);
}

void AgentSeismic3DDisplayAdapter::onUnsupported(View &view, const QString &reason) {
    if (reason == QLatin1String("fallback")) {
        QStringList groups;
        for (const QString &group : ownedGroups(view))
            if (group != QLatin1String("color"))
                groups << group;
        restoreGroups(view, groups);
    } else {
        restoreAll(view);
    }
}

void AgentSeismic3DDisplayAdapter::onBridgeAdvanced(View &view) {
    if (!m_pending || m_pending->panel != view.panel)
        return;
    pollPending();
}

QJsonObject AgentSeismic3DDisplayAdapter::list(const QJsonObject &request) {
    syncViews();
    if (m_views.isEmpty())
        return errorResult(QStringLiteral("seismic3d_display_provider_unavailable"));
    for (View *view : std::as_const(m_views))
        if (view->panel) observeVisibility(*view); // 先稳定生命周期，再签列表游标
    QStringList refs;
    for (View *view : std::as_const(m_views))
        refs << view->viewRef;
    const QString cursorDigest = digest(refs.join(QLatin1Char(',')).toUtf8(), 12);
    int offset = 0;
    if (request.contains(QStringLiteral("cursor"))) {
        const QString cursor = request.value(QStringLiteral("cursor")).toString();
        const int dot = cursor.indexOf(QLatin1Char('.'));
        bool numeric = false;
        offset = dot > 0 ? cursor.mid(dot + 1).toInt(&numeric) : -1;
        if (dot <= 0 || cursor.left(dot) != cursorDigest || !numeric || offset < 0 ||
            offset > m_views.size())
            return errorResult(QStringLiteral("stale_cursor"), QStringLiteral("cursor"));
    }
    const int limit = std::clamp(request.value(QStringLiteral("limit")).toInt(s3d::kMaxListLimit),
                                 1, s3d::kMaxListLimit);
    QJsonArray views;
    const int end = int(std::min<qsizetype>(m_views.size(), qsizetype(offset) + limit));
    for (int i = offset; i < end; ++i) {
        View *view = m_views.at(i);
        if (!view->panel)
            continue;
        syncContent(*view);
        const auto state = view->panel->agentBridge().state();
        QJsonObject item{
            {QStringLiteral("view_ref"), view->viewRef},
            {QStringLiteral("visible"), viewVisible(*view)},
            {QStringLiteral("state"), stateName(state)},
            {QStringLiteral("backend"), state.backend},
            {QStringLiteral("loaded"), state.loaded},
            {QStringLiteral("source_bound"), state.sourceBound},
            {QStringLiteral("fallback"), state.fallbackActive},
            {QStringLiteral("busy"), state.busy},
            {QStringLiteral("content_revision"), double(state.contentRevision)},
            {QStringLiteral("agent_overrides"), ownedGroups(*view).size()},
        };
        item.insert(QStringLiteral("content_ref"),
                    view->contentRef.isEmpty() ? QJsonValue(QJsonValue::Null)
                                               : QJsonValue(view->contentRef));
        views.append(item);
    }
    const bool hasMore = end < m_views.size();
    QJsonObject out = okResult({{QStringLiteral("views"), views},
                                {QStringLiteral("has_more"), hasMore},
                                {QStringLiteral("total_count"), m_views.size()}});
    out.insert(QStringLiteral("next_cursor"),
               hasMore ? QJsonValue(cursorDigest + QLatin1Char('.') + QString::number(end))
                       : QJsonValue(QJsonValue::Null));
    return out;
}

QJsonObject AgentSeismic3DDisplayAdapter::sourceFacts(View &view) const {
    const auto state = view.panel->agentBridge().state();
    QJsonObject out{{QStringLiteral("bound"), state.sourceBound},
                    {QStringLiteral("provenance"), state.provenance},
                    {QStringLiteral("limitation"),
                     QStringLiteral("host_load_association_only_no_full_file_reauthentication")},
                    {QStringLiteral("content_ref"), view.contentRef},
                    {QStringLiteral("project_session"), double(state.source.projectSession)},
                    {QStringLiteral("host_load_generation"), double(state.source.hostLoadGeneration)},
                    {QStringLiteral("asset_id"), sanitizeText(state.source.assetId)},
                    {QStringLiteral("version_id"), sanitizeText(state.source.versionId)},
                    {QStringLiteral("document_id"), sanitizeText(state.source.documentId)}};
    return out;
}

QJsonObject AgentSeismic3DDisplayAdapter::planeFacts(View &view, int slot) const {
    if (!view.panel || slot < 0 || slot > 2)
        return {};
    const auto state = view.panel->agentBridge().state();
    const auto &plane = state.planes[slot];
    QJsonObject out{
        {QStringLiteral("plane_ref"),
         plane.ready ? QJsonValue(planeRefFor(view, slot)) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("slot"), slotName(slot)},
        {QStringLiteral("payload_kind"), plane.payloadKind},
        {QStringLiteral("requested"), QJsonObject{{QStringLiteral("index"), plane.requestedIndex}}},
        {QStringLiteral("cache"),
         QJsonObject{{QStringLiteral("ready"), plane.ready},
                     {QStringLiteral("index"), plane.ready ? QJsonValue(plane.cachedIndex) : QJsonValue(QJsonValue::Null)},
                     {QStringLiteral("width"), plane.width},
                     {QStringLiteral("height"), plane.height},
                     {QStringLiteral("lod_at_dispatch"), plane.lodAtDispatch},
                     {QStringLiteral("provisional"), plane.provisional},
                     {QStringLiteral("cache_revision"), double(plane.cacheRevision)},
                     {QStringLiteral("content_revision"), double(plane.contentRevision)},
                     {QStringLiteral("values_bytes"), double(plane.valuesBytes)},
                     {QStringLiteral("rgba_bytes"), double(plane.rgbaBytes)},
                     {QStringLiteral("extracting"), plane.extracting}}},
        {QStringLiteral("visibility"), QJsonObject{{QStringLiteral("visible"), plane.visible}}},
        {QStringLiteral("upload"),
         QJsonObject{{QStringLiteral("pending"), plane.uploadPending},
                     {QStringLiteral("uploaded"), plane.uploaded}}},
        {QStringLiteral("paint_used"), plane.paintUsed},
        {QStringLiteral("presented"), plane.presented},
    };
    return out;
}

QJsonObject AgentSeismic3DDisplayAdapter::renderFacts(View &view) const {
    const auto state = view.panel->agentBridge().state();
    QString colorMapId;
    const QStringList presets = seismic::Seismic3DColorMap::presetNames();
    for (int i = 0; i < presets.size(); ++i)
        if (presets.at(i) == state.colorMap.name())
            colorMapId = QStringLiteral("cmap:%1").arg(i);
    QJsonArray presetArray;
    for (int i = 0; i < presets.size(); ++i)
        presetArray.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("cmap:%1").arg(i)},
                                       {QStringLiteral("label"), presets.at(i)}});
    QJsonObject render = pluginRenderJson(state, colorMapId);
    render.insert(QStringLiteral("colormap_presets"), presetArray);
    QJsonArray transferPresets;
    const QStringList transferNames = seismic::Seismic3DTransferFunction::presetNames();
    for (int i = 0; i < transferNames.size(); ++i)
        transferPresets.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("tf:%1").arg(i)},
                                           {QStringLiteral("label"), transferNames.at(i)}});
    render.insert(QStringLiteral("transfer_presets"), transferPresets);
    render.insert(QStringLiteral("transfer_actions"),
                  stringsToArray(s3d::seismic3DDisplayTransferActions()));
    QJsonArray planes;
    for (int slot = 0; slot < 3; ++slot)
        planes.append(QJsonObject{{QStringLiteral("slot"), slotName(slot)},
                                  {QStringLiteral("visible"), state.planeVisible[slot]}});
    render.insert(QStringLiteral("planes"), planes);
    return render;
}

QJsonObject AgentSeismic3DDisplayAdapter::cameraFacts(View &view) const {
    const auto state = view.panel->agentBridge().state();
    QJsonArray presets;
    for (const QString &preset : s3d::seismic3DDisplayCameraPresets())
        presets.append(preset);
    QJsonObject out = cameraJson(state.camera);
    out.insert(QStringLiteral("presets"), presets);
    out.insert(QStringLiteral("interaction_active"),
               view.panel->viewport() &&
                   view.panel->viewport()->agentBridge().cameraInteractionActive());
    return out;
}

QJsonObject AgentSeismic3DDisplayAdapter::capabilitiesFacts(View &view) const {
    const auto state = view.panel->agentBridge().state();
    const QStringList blockers = state.busy ? QStringList{QStringLiteral("busy_native_interaction")}
                                            : QStringList{};
    bool cellsOk = true;
    qint64 cells = 0;
    for (const auto &plane : state.planes) {
        cells += qint64(plane.width) * qint64(plane.height);
    }
    cellsOk = cells <= s3d::kMaxCachePixels;
    const QStringList supportedMutations =
        state.fallbackActive
            ? QStringList{QStringLiteral("colormap"), QStringLiteral("invert"),
                          QStringLiteral("value_range"), QStringLiteral("clear_overrides")}
            : QStringList{QStringLiteral("camera"), QStringLiteral("render"),
                          QStringLiteral("transfer_function"), QStringLiteral("overlays"),
                          QStringLiteral("clear_overrides")};
    return {{QStringLiteral("supported_domain"),
             state.fallbackActive
                 ? QStringLiteral("loaded_main_3d_cpu_fallback")
                 : QStringLiteral("loaded_main_3d_normal_slices_with_three_valid_caches")},
            {QStringLiteral("query"), true},
            {QStringLiteral("inspect"), state.sourceBound},
            {QStringLiteral("modify"),
             state.loaded && state.sourceBound && state.unsupportedReason.isEmpty() &&
                 blockers.isEmpty() && cellsOk &&
                 (state.glReady || state.fallbackActive)},
            {QStringLiteral("supported_mutations"), stringsToArray(supportedMutations)},
            {QStringLiteral("backend"), state.backend},
            {QStringLiteral("busy"), state.busy},
            {QStringLiteral("blockers"), stringsToArray(state.unsupportedReason.isEmpty()
                                                             ? blockers
                                                             : QStringList{state.unsupportedReason})},
            {QStringLiteral("limits"),
             QJsonObject{{QStringLiteral("cache_pixels"), double(s3d::kMaxCachePixels)},
                         {QStringLiteral("workset_bytes"), double(s3d::kMaxWorksetBytes)},
                         {QStringLiteral("points_per_request"), s3d::kMaxInspectPoints},
                         {QStringLiteral("horizons"), s3d::kMaxHorizons},
                         {QStringLiteral("wells"), s3d::kMaxWells},
                         {QStringLiteral("mesh_vertices"), s3d::kMaxMeshVertices},
                         {QStringLiteral("trajectory_points"), s3d::kMaxTrajectoryPoints}}},
            {QStringLiteral("cost"), QJsonObject{{QStringLiteral("cache_cells"), double(cells)},
                                                  {QStringLiteral("within_cell_budget"), cellsOk}}},
            {QStringLiteral("excluded"),
             stringsToArray({QStringLiteral("volume_load"), QStringLiteral("slice_navigation"),
                             QStringLiteral("lod_switch"), QStringLiteral("stack_line_secondary_fault_modify"),
                             QStringLiteral("screenshot_export"), QStringLiteral("scientific_interpretation")})}};
}

QJsonObject AgentSeismic3DDisplayAdapter::overlayFacts(View &view,
                                                       const QJsonObject &pageRequest,
                                                       QString *errorCode) {
    const auto state = view.panel->agentBridge().state();
    if (pageRequest.value(QStringLiteral("sections")).toArray().size() != 1) {
        *errorCode = QStringLiteral("cursor_requires_single_section");
        return {};
    }
    const QString section =
        pageRequest.value(QStringLiteral("sections")).toArray().first().toString();
    if (section != QLatin1String("horizons") && section != QLatin1String("wells")) {
        *errorCode = QStringLiteral("cursor_requires_single_section");
        return {};
    }
    const int total = section == QLatin1String("horizons") ? state.horizons.size()
                                                           : state.wellNames.size();
    const int limit = std::clamp(pageRequest.value(QStringLiteral("limit")).toInt(s3d::kMaxOverlayLimit),
                                 1, s3d::kMaxOverlayLimit);
    const QString sectionDigest = digest((view.contentRef + '|' + section + '|' +
                                          QString::number(state.overlayGeneration) + '|' +
                                          QString::number(total))
                                             .toUtf8(),
                                         12);
    int offset = 0;
    if (pageRequest.contains(QStringLiteral("cursor"))) {
        const QString cursor = pageRequest.value(QStringLiteral("cursor")).toString();
        const int dot = cursor.indexOf(QLatin1Char('.'));
        bool numeric = false;
        offset = dot > 0 ? cursor.mid(dot + 1).toInt(&numeric) : -1;
        if (dot <= 0 || cursor.left(dot) != sectionDigest || !numeric || offset < 0 ||
            offset > total) {
            *errorCode = QStringLiteral("stale_cursor");
            return {};
        }
    }
    const int end = std::min(total, offset + limit);
    QJsonArray items;
    if (section == QLatin1String("horizons")) {
        for (int i = offset; i < end; ++i) {
            const auto &horizon = state.horizons.at(i);
            const QByteArray source = m_pepper + '|' + view.contentRef.toUtf8() + '|' +
                                      QByteArray::number(state.overlayGeneration) + '|' +
                                      QByteArray::number(i);
            items.append(QJsonObject{
                {QStringLiteral("row_ref"), QStringLiteral("s3h-") + digest(source, 20)},
                {QStringLiteral("index"), i},
                {QStringLiteral("label"), sanitizeText(horizon.name).left(128)},
                {QStringLiteral("visible"), horizon.visible},
                {QStringLiteral("effectively_visible"), horizon.effectivelyVisible}});
        }
    } else {
        for (int i = offset; i < end; ++i)
            items.append(QJsonObject{{QStringLiteral("label"),
                                      sanitizeText(state.wellNames.at(i)).left(128)},
                                     {QStringLiteral("visible"), state.wellsVisible},
                                     {QStringLiteral("labels_visible"), state.wellLabelsVisible}});
    }
    const bool hasMore = end < total;
    QJsonObject page{{QStringLiteral("items"), items},
                     {QStringLiteral("total_count"), total},
                     {QStringLiteral("has_more"), hasMore},
                     {QStringLiteral("global_horizons_visible"), state.horizonsVisible}};
    page.insert(QStringLiteral("next_cursor"),
                hasMore ? QJsonValue(sectionDigest + QLatin1Char('.') + QString::number(end))
                        : QJsonValue(QJsonValue::Null));
    return page;
}

QJsonObject AgentSeismic3DDisplayAdapter::viewFacts(View &view) const {
    const auto state = view.panel->agentBridge().state();
    quint64 cacheRevision = 0;
    for (const auto &plane : state.planes)
        cacheRevision = std::max(cacheRevision, plane.cacheRevision);
    QJsonObject out{
        {QStringLiteral("view_ref"), view.viewRef},
        {QStringLiteral("state"), stateName(state)},
        {QStringLiteral("backend"), state.backend},
        {QStringLiteral("visible"), viewVisible(view)},
        {QStringLiteral("busy"), state.busy},
        {QStringLiteral("loaded"), state.loaded},
        {QStringLiteral("source_bound"), state.sourceBound},
        {QStringLiteral("unsupported_reason"),
         state.unsupportedReason.isEmpty() ? QJsonValue(QJsonValue::Null)
                                           : QJsonValue(state.unsupportedReason)},
        {QStringLiteral("content_revision"), double(state.contentRevision)},
        {QStringLiteral("cache_revision"), double(cacheRevision)},
        {QStringLiteral("state_revision"), double(state.stateRevision)},
        {QStringLiteral("render_revision"), double(state.renderRevision)},
        {QStringLiteral("context_generation"), double(state.contextGeneration)},
        {QStringLiteral("overlay_generation"), double(state.overlayGeneration)},
        {QStringLiteral("overlay_counts"),
         QJsonObject{{QStringLiteral("horizons"), state.horizons.size()},
                     {QStringLiteral("wells"), state.wellCount}}},
    };
    out.insert(QStringLiteral("content_ref"),
               view.contentRef.isEmpty() ? QJsonValue(QJsonValue::Null)
                                         : QJsonValue(view.contentRef));
    return out;
}

QJsonObject AgentSeismic3DDisplayAdapter::get(const QString &viewRef,
                                               const QJsonObject &pageRequest) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, {}, {}, view, false, true);
    if (!view)
        return rejected;
    syncContent(*view);
    const auto state = view->panel->agentBridge().state();
    QJsonObject viewJson = viewFacts(*view);
    viewJson.insert(QStringLiteral("source"), sourceFacts(*view));
    QJsonArray planes;
    for (int slot = 0; slot < 3; ++slot)
        planes.append(planeFacts(*view, slot));
    viewJson.insert(QStringLiteral("planes"), planes);
    viewJson.insert(QStringLiteral("render"), renderFacts(*view));
    viewJson.insert(QStringLiteral("camera"), cameraFacts(*view));
    viewJson.insert(QStringLiteral("capabilities"), capabilitiesFacts(*view));
    viewJson.insert(QStringLiteral("overrides"), QJsonObject{
        {QStringLiteral("owned"), stringsToArray(ownedGroups(*view))},
        {QStringLiteral("taken_over"), stringsToArray(QStringList(view->takenOver.begin(),
                                                                 view->takenOver.end()))}});

    QJsonObject sections;
    const QJsonArray requestedSections = pageRequest.value(QStringLiteral("sections")).toArray();
    QJsonValue nextCursor(QJsonValue::Null);
    bool hasMore = false;
    if (!requestedSections.isEmpty()) {
        const bool singleHorizon = requestedSections.size() == 1 &&
                                   requestedSections.first().toString() == QLatin1String("horizons");
        const bool singleWell = requestedSections.size() == 1 &&
                                requestedSections.first().toString() == QLatin1String("wells");
        if (pageRequest.contains(QStringLiteral("cursor")) && !singleHorizon && !singleWell)
            return errorResult(QStringLiteral("cursor_requires_single_section"),
                               QStringLiteral("cursor"));
        for (const QJsonValue &sectionValue : requestedSections) {
            const QString section = sectionValue.toString();
            if (singleHorizon || singleWell) {
                QString overlayError;
                const QJsonObject page = overlayFacts(*view, pageRequest, &overlayError);
                if (!overlayError.isEmpty())
                    return errorResult(overlayError, QStringLiteral("cursor"));
                sections.insert(section, page);
                nextCursor = page.value(QStringLiteral("next_cursor"));
                hasMore = page.value(QStringLiteral("has_more")).toBool();
            } else if (section == QLatin1String("source")) {
                sections.insert(section, sourceFacts(*view));
            } else if (section == QLatin1String("planes")) {
                sections.insert(section, planes);
            } else if (section == QLatin1String("render")) {
                sections.insert(section, renderFacts(*view));
            } else if (section == QLatin1String("camera")) {
                sections.insert(section, cameraFacts(*view));
            } else if (section == QLatin1String("capabilities")) {
                sections.insert(section, capabilitiesFacts(*view));
            } else if (section == QLatin1String("overrides")) {
                sections.insert(section, viewJson.value(QStringLiteral("overrides")));
            } else if (section == QLatin1String("horizons") ||
                       section == QLatin1String("wells")) {
                const QJsonObject pageArgs{{QStringLiteral("sections"),
                                            QJsonArray{section}},
                                           {QStringLiteral("limit"),
                                            pageRequest.value(QStringLiteral("limit"))}};
                QString overlayError;
                const QJsonObject page = overlayFacts(*view, pageArgs, &overlayError);
                if (!overlayError.isEmpty())
                    return errorResult(overlayError);
                sections.insert(section, page);
            }
        }
    }
    QJsonObject out = okResult({{QStringLiteral("view"), viewJson},
                                {QStringLiteral("sections"), sections},
                                {QStringLiteral("has_more"), hasMore},
                                {QStringLiteral("state_token"), stateTokenFor(*view)}});
    out.insert(QStringLiteral("next_cursor"), nextCursor);
    if (QJsonDocument(out).toJson(QJsonDocument::Compact).size() > s3d::kMaxResultJsonBytes)
        return errorResult(QStringLiteral("result_budget_exceeded"));
    return out;
}

QJsonObject AgentSeismic3DDisplayAdapter::inspect(const QJsonObject &request) {
    const QString viewRef = request.value(QStringLiteral("view_ref")).toString();
    const QString contentRef = request.value(QStringLiteral("content_ref")).toString();
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, {}, view, false);
    if (!view)
        return rejected;
    const QString planeRef = request.value(QStringLiteral("plane_ref")).toString();
    int slot = -1;
    for (int candidate = 0; candidate < 3; ++candidate) {
        if (planeRefFor(*view, candidate) == planeRef) {
            slot = candidate;
            break;
        }
    }
    if (slot < 0)
        return errorResult(QStringLiteral("stale_plane_ref"), QStringLiteral("plane_ref"));
    const auto state = view->panel->agentBridge().state();
    if (!state.sourceBound)
        return errorResult(QStringLiteral("source_unbound"));
    QVector<QPoint> points;
    const QJsonArray pointArray = request.value(QStringLiteral("points")).toArray();
    for (const QJsonValue &value : pointArray) {
        const QJsonObject point = value.toObject();
        const double row = point.value(QStringLiteral("row")).toDouble();
        const double column = point.value(QStringLiteral("column")).toDouble();
        if (!std::isfinite(row) || !std::isfinite(column) ||
            row != std::floor(row) || column != std::floor(column) || row < 0 ||
            column < 0 || row > std::numeric_limits<int>::max() ||
            column > std::numeric_limits<int>::max())
            return errorResult(QStringLiteral("point_out_of_bounds"), QStringLiteral("points"));
        points.append(QPoint(int(column), int(row)));
    }
    const QByteArray pointBytes = QJsonDocument(pointArray).toJson(QJsonDocument::Compact);
    const QString requestDigest = digest((view->contentRef + '|' + planeRef + '|' + pointBytes).toUtf8(), 16);
    int offset = 0;
    if (request.contains(QStringLiteral("cursor"))) {
        const QString cursor = request.value(QStringLiteral("cursor")).toString();
        const int dot = cursor.lastIndexOf(QLatin1Char('.'));
        bool numeric = false;
        offset = dot > 0 ? cursor.mid(dot + 1).toInt(&numeric) : -1;
        if (dot <= 0 || cursor.left(dot) != requestDigest || !numeric || offset < 0 ||
            offset > points.size())
            return errorResult(QStringLiteral("stale_cursor"), QStringLiteral("cursor"));
    }
    QVector<seismic::AgentSeismic3DCachePoint> values;
    QString code;
    const auto &plane = state.planes[slot];
    if (!view->panel->agentBridge().readCachePoints(slot, plane.contentRevision,
                                                     plane.cacheRevision, points, &values, &code))
        return errorResult(code);
    const auto pointJson = [](const seismic::AgentSeismic3DCachePoint &value) {
        return QJsonObject{{QStringLiteral("row"), value.row},
                           {QStringLiteral("column"), value.column},
                           {QStringLiteral("data_valid"), value.dataValid},
                           {QStringLiteral("value"), finiteOrNull(value.value)},
                           {QStringLiteral("cached_payload_rgba"),
                            QJsonArray{value.cachedPayloadRgba[0], value.cachedPayloadRgba[1],
                                       value.cachedPayloadRgba[2], value.cachedPayloadRgba[3]}}};
    };
    QJsonObject planeJson{
        {QStringLiteral("plane_ref"), planeRef},
        {QStringLiteral("slot"), slotName(slot)},
        {QStringLiteral("buffer_width"), plane.width},
        {QStringLiteral("buffer_height"), plane.height},
        {QStringLiteral("cache_revision"), double(plane.cacheRevision)},
        {QStringLiteral("content_revision"), double(plane.contentRevision)},
        {QStringLiteral("lod_at_dispatch"), plane.lodAtDispatch},
        {QStringLiteral("provisional"), plane.provisional},
        {QStringLiteral("payload_kind"), plane.payloadKind},
        {QStringLiteral("current_uploaded"), plane.uploaded},
        {QStringLiteral("current_paint_used"), plane.paintUsed},
        {QStringLiteral("current_presented"), plane.presented}};
    QJsonObject pipelineJson{
        {QStringLiteral("cached_values_are_source_for_display"), true},
        {QStringLiteral("cached_payload_rgba_is_not_screen_pixel"), true},
        {QStringLiteral("color_mode"),
         state.transferActive ? QStringLiteral("gpu_transfer_function")
                              : (state.customColorMapActive ? QStringLiteral("cpu_custom_colormap")
                                                            : QStringLiteral("prebaked_rgba"))},
        {QStringLiteral("nan_serialization"), QStringLiteral("json_null_data_invalid")},
        {QStringLiteral("range_crop_active"), state.rangeMin > 0.0f || state.rangeMax < 1.0f},
        {QStringLiteral("screen_color_claimed"), false},
        {QStringLiteral("scale_or_trace_mapping_claimed"), false}};
    int end = points.size();
    QJsonArray outPoints;
    auto build = [&](int last) {
        QJsonArray page;
        for (int i = offset; i < last; ++i)
            page.append(pointJson(values.at(i)));
        return page;
    };
    outPoints = build(end);
    QJsonObject out = okResult(
        {{QStringLiteral("plane"), planeJson},
         {QStringLiteral("points"), outPoints},
         {QStringLiteral("pipeline"), pipelineJson},
         {QStringLiteral("has_more"), false},
         {QStringLiteral("next_cursor"), QJsonValue(QJsonValue::Null)}});
    while (end > offset + 1 &&
           QJsonDocument(out).toJson(QJsonDocument::Compact).size() > s3d::kMaxResultJsonBytes - 128) {
        --end;
        outPoints = build(end);
        out.insert(QStringLiteral("points"), outPoints);
    }
    const bool hasMore = end < points.size();
    out.insert(QStringLiteral("has_more"), hasMore);
    out.insert(QStringLiteral("next_cursor"),
               hasMore ? QJsonValue(requestDigest + QLatin1Char('.') + QString::number(end))
                       : QJsonValue(QJsonValue::Null));
    return out;
}
