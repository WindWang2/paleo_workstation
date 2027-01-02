// 层：视图
#include "agentseismicdisplayadapter.h"
#include "seismicsection/seismicsection_agentdisplay.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "domain/agentnavigationaccess.h" // sanitizeModelText（路径折叠）
#include "workspacedockdocuments.h"

#include <QCryptographicHash>
#include <QEvent>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <cmath>

// ui/agentseismicdisplayadapter.cpp — L2：Access 的视图侧实现。
//
// 事实源：SeismicSectionDockWidget（画布内容/修订、体与线号表）与它的 Agent
// 显示层 seismic::SeismicSectionAgentDisplay（字段归属、typed 应用、取片导航）。
// 本类只在其上签发句柄与 token：
//   · view_ref = "sv-" + 24 位随机小写 hex（关闭重开即重签）；
//   · content_ref = "sc-" + 24 位随机小写 hex（内容代次变化即重签）；
//   · state_token = SHA256(进程内盐 | view_ref | 内容代次 | 画布显示修订) 前 32 hex
//     ——任何显示变化（含助手自己的应用）都使旧 token 失效；
//   · 修改一律「全量定位 → 前置门 → typed 应用 → 真实读回」，任一前置不符零副作用拒绝。

namespace sd = paleo::agent::seismicdisplay;
using AgentDisplay = seismic::SeismicSectionAgentDisplay;
using Values = AgentDisplay::Values;

namespace {

const QStringList kColorMapNames{
    QStringLiteral("red_white_blue"),    QStringLiteral("grayscale"),
    QStringLiteral("rainbow"),           QStringLiteral("blue_white_red"),
    QStringLiteral("black_white_blue"),  QStringLiteral("red_white_black"),
    QStringLiteral("green_white_magenta"), QStringLiteral("cyan_white_orange")};
const QStringList kDisplayModeNames{QStringLiteral("density"), QStringLiteral("wiggle_va"),
                                     QStringLiteral("mixed")};

QString randomHex(int digits) {
    QByteArray hex;
    while (hex.size() < digits)
        hex += QUuid::createUuid().toByteArray(QUuid::Id128);
    return QString::fromLatin1(hex.left(digits));
}

QJsonObject result(bool ok, const QString &code, const QJsonObject &facts = {}) {
    QJsonObject payload;
    payload.insert(QStringLiteral("ok"), ok);
    payload.insert(QStringLiteral("contract"), QLatin1String(sd::kContract));
    if (!code.isEmpty())
        payload.insert(QStringLiteral("code"), code);
    for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
        payload.insert(it.key(), it.value());
    return payload;
}

QJsonObject fieldFact(const QString &field) {
    return QJsonObject{{QStringLiteral("field"), field}};
}

QJsonArray jsonArray(const QStringList &values) {
    QJsonArray out;
    for (const QString &value : values)
        out.append(value);
    return out;
}

// 阻塞原因/失败机器码 → 模型可读的中文说明（不泄露路径/对象名）。
QString blockerText(const QStringList &tokens) {
    static const QHash<QString, QString> kText{
        {QStringLiteral("time_slice"), QStringLiteral("当前为时间切片模式")},
        {QStringLiteral("arbitrary_line"), QStringLiteral("当前为任意线/井剖面")},
        {QStringLiteral("well_overlay"), QStringLiteral("井叠加显示中")},
        {QStringLiteral("compare"), QStringLiteral("卷帘对比开启中")},
        {QStringLiteral("attr_overlay"), QStringLiteral("属性叠加显示中")},
        {QStringLiteral("zone_overlay"), QStringLiteral("层段叠加显示中")},
        {QStringLiteral("dual_scale"), QStringLiteral("双刻度开启中")},
        {QStringLiteral("depth_unit"), QStringLiteral("参考深度模式开启中")},
        {QStringLiteral("unsaved_interpretation"), QStringLiteral("存在未保存的解释")},
        {QStringLiteral("pick_mode"), QStringLiteral("拾取/断层模式激活中")},
        {QStringLiteral("task_busy"), QStringLiteral("解释/计算/提取任务在途")},
        {QStringLiteral("bookmark_replay"), QStringLiteral("书签视口回放在途")},
        {QStringLiteral("extraction_in_flight"), QStringLiteral("剖面提取在途")},
        {QStringLiteral("no_content"), QStringLiteral("当前无已显示的剖面内容")},
        {QStringLiteral("viewport_not_ready"), QStringLiteral("画布未布局或无数据")},
        {QStringLiteral("window_outside_section"), QStringLiteral("窗口与当前剖面完全不相交")},
        {QStringLiteral("no_volume"), QStringLiteral("未加载地震体")},
        {QStringLiteral("line_not_found"), QStringLiteral("线号不在当前体的真实线号表内")},
        {QStringLiteral("slice_budget_exceeded"), QStringLiteral("该线切片格点超出本次 Agent 取片预算（4,194,304 格）")},
        {QStringLiteral("select_timeout"), QStringLiteral("取片未在期限内就绪")},
        {QStringLiteral("superseded"), QStringLiteral("被更新的导航请求顶替")},
        {QStringLiteral("extraction_failed"), QStringLiteral("剖面提取失败")},
        {QStringLiteral("extraction_refused"), QStringLiteral("剖面提取请求未被执行")},
        {QStringLiteral("volume_changed"), QStringLiteral("已切换地震体")},
        {QStringLiteral("cancelled"), QStringLiteral("请求已取消")},
        {QStringLiteral("view_closed"), QStringLiteral("主剖面视图已关闭")}};
    QStringList parts;
    for (const QString &token : tokens)
        parts << kText.value(token, token);
    return parts.join(QStringLiteral("；"));
}

QString cleanText(const QString &text) {
    return AgentSeismicDisplayAdapter::sanitizeText(text).left(sd::kMaxTextLength);
}

QString orientationOf(bool arbitrary, bool timeSlice, seismic::SgySliceType type) {
    if (timeSlice)
        return QStringLiteral("time_slice");
    if (arbitrary)
        return QStringLiteral("arbitrary");
    return type == seismic::SgySliceType::Inline ? QStringLiteral("inline")
                                                  : QStringLiteral("crossline");
}

QJsonObject displayedJson(const AgentDisplay::Content &content) {
    QJsonObject out;
    if (!content.valid)
        return out;
    out.insert(QStringLiteral("orientation"),
               orientationOf(content.arbitrary, content.timeSlice, content.type));
    if (!content.timeSlice && !content.arbitrary)
        out.insert(QStringLiteral("line_number"), content.lineNumber);
    out.insert(QStringLiteral("traces"), content.traces);
    out.insert(QStringLiteral("samples"), content.samples);
    out.insert(QStringLiteral("sample_interval_ms"), content.sampleIntervalMs);
    out.insert(QStringLiteral("first_sample_ms"), content.firstSampleMs);
    out.insert(QStringLiteral("last_sample_ms"), content.lastSampleMs);
    return out;
}

QJsonObject pendingJson(const AgentDisplay::PendingInfo &pending) {
    if (!pending.active)
        return QJsonObject();
    QJsonObject out;
    out.insert(QStringLiteral("orientation"),
               orientationOf(pending.arbitrary, false, pending.type));
    if (!pending.arbitrary)
        out.insert(QStringLiteral("line_number"), pending.lineNumber);
    out.insert(QStringLiteral("agent_owned"), pending.agentOwned);
    return out;
}

QJsonArray curveJson(const std::vector<seismic::SectionGainNode> &curve) {
    QJsonArray out;
    for (const seismic::SectionGainNode &node : curve) {
        out.append(QJsonObject{{QStringLiteral("twt_ms"), node.twtMs},
                               {QStringLiteral("gain"), node.gain}});
    }
    return out;
}

QJsonObject renderJson(const Values &v) {
    return QJsonObject{{QStringLiteral("color_map"), kColorMapNames.value(v.colorMap)},
                       {QStringLiteral("color_map_inverted"), v.colorMapInverted},
                       {QStringLiteral("display_mode"), kDisplayModeNames.value(v.displayMode)},
                       {QStringLiteral("contrast"), double(v.contrast)},
                       {QStringLiteral("threshold"), double(v.threshold)}};
}

QJsonObject gainJson(const Values &v) {
    return QJsonObject{{QStringLiteral("gain"), double(v.gain)},
                       {QStringLiteral("polarity"), v.polarityInverted},
                       {QStringLiteral("agc_enabled"), v.agcEnabled},
                       {QStringLiteral("agc_window_ms"), v.agcWindowMs},
                       {QStringLiteral("gain_curve"), curveJson(v.gainCurve)}};
}

QJsonObject viewportJson(const Values &v) {
    return QJsonObject{{QStringLiteral("zoom_x"), v.view.zoomX},
                       {QStringLiteral("zoom_y"), v.view.zoomY},
                       {QStringLiteral("pan_x"), v.view.panX},
                       {QStringLiteral("pan_y"), v.view.panY},
                       {QStringLiteral("vertical_exaggeration"), v.verticalExaggeration}};
}

QJsonObject displayJson(const Values &v) {
    QJsonObject render = renderJson(v);
    QJsonObject gain = gainJson(v);
    QJsonObject display = render;
    for (auto it = gain.constBegin(); it != gain.constEnd(); ++it)
        display.insert(it.key(), it.value());
    display.insert(QStringLiteral("viewport"), viewportJson(v));
    return display;
}

QJsonObject sourceJson(const AgentDisplay::SourceBinding &source) {
    QJsonObject out;
    out.insert(QStringLiteral("trust"), source.trust);
    out.insert(QStringLiteral("content_verification"), QStringLiteral("not_verified"));
    if (!source.fileName.isEmpty())
        out.insert(QStringLiteral("file_name"), cleanText(source.fileName));
    if (!source.fileIssue.isEmpty())
        out.insert(QStringLiteral("file_issue"), source.fileIssue);
    return out;
}

// 由应用后的真实 zoom/pan 与逻辑视口反推实际覆盖范围
QJsonObject coverageJson(const seismic::SeismicSectionCanvas *canvas, const Values &v) {
    const QRect vp = canvas->logicalViewport();
    const double t0 = canvas->startSampleMs();
    const double dt = canvas->sampleIntervalMs();
    return QJsonObject{{QStringLiteral("trace_start"), -v.view.panX / v.view.zoomX},
                       {QStringLiteral("trace_end"),
                        (double(vp.width()) - v.view.panX) / v.view.zoomX},
                       {QStringLiteral("twt_top_ms"), t0 + (-v.view.panY / v.view.zoomY) * dt},
                       {QStringLiteral("twt_bottom_ms"),
                        t0 + ((double(vp.height()) - v.view.panY) / v.view.zoomY) * dt},
                       {QStringLiteral("zoom_x"), v.view.zoomX},
                       {QStringLiteral("zoom_y"), v.view.zoomY},
                       {QStringLiteral("pan_x"), v.view.panX},
                       {QStringLiteral("pan_y"), v.view.panY},
                       {QStringLiteral("vertical_exaggeration"), v.verticalExaggeration}};
}

// 原生控件量程（gain 0.1–5、threshold 0–0.9）小于画布真实范围时的如实提示
QJsonArray controlClampWarnings(const QStringList &fields) {
    QJsonArray out;
    for (const QString &field : fields)
        out.append(QStringLiteral("原生 %1 控件量程小于该真实值：控件读数已钳制，画布与回读为真实值")
                       .arg(field));
    return out;
}

QJsonObject blockedResult(const QStringList &tokens) {
    return result(false, QStringLiteral("blocked"),
                  {{QStringLiteral("status"), QStringLiteral("failed")},
                   {QStringLiteral("reason"), tokens.join(QLatin1Char(','))},
                   {QStringLiteral("detail"), blockerText(tokens)}});
}

QString stateOf(const AgentDisplay *agent, const seismic::SeismicSectionCanvas *canvas) {
    if (agent->pending().active)
        return QStringLiteral("loading");
    if (agent->content().valid)
        return QStringLiteral("ready");
    return canvas->noDataReason().isEmpty() ? QStringLiteral("empty") : QStringLiteral("failed");
}

} // namespace

struct AgentSeismicDisplayAdapter::View {
    QPointer<seismic::SeismicSectionDockWidget> dock;
    QPointer<QWidget> content;
    QString viewRef;
    QString contentRef;
    quint64 contentSerial = 0;
    bool lastVisible = false;
    bool documentOpen = false;
    quint64 documentGeneration = 0;
};

AgentSeismicDisplayAdapter::AgentSeismicDisplayAdapter(seismic::SeismicSectionDockWidget *dock,
                                                       QObject *parent)
    : QObject(parent) {
    m_pepper = QUuid::createUuid().toByteArray(QUuid::Id128) +
               QUuid::createUuid().toByteArray(QUuid::Id128);
    registerDock(dock);
}

AgentSeismicDisplayAdapter::~AgentSeismicDisplayAdapter() {
    for (View *view : std::as_const(m_views)) {
        if (view->dock && view->dock->agentDisplay())
            view->dock->agentDisplay()->cancelPending();
        delete view;
    }
}

QString AgentSeismicDisplayAdapter::sanitizeText(const QString &text) {
    // 先折叠 Windows 绝对路径（盘符或 UNC；共享净化只认 POSIX 的前导 '/'），
    // 再交给共享净化处理 POSIX 路径 token。含空格的路径：中间目录段只有在紧随
    // 分隔符时才吞空格（"C:\My Data\x.sgy"），末段到空白为止，不会吞后面的句子。
    //（\x22 = 双引号；不写裸引号以免源码闸误配对）
    static const QRegularExpression windowsPath(QStringLiteral(
        R"((?:[A-Za-z]:[\\/]|\\\\)(?:[^\\/:\x22<>|\n]*?[\\/])*[^\\/\s\x22<>|\n]*)"));
    QString folded = text;
    folded.replace(windowsPath, QStringLiteral("[path]"));
    return paleo::agent::navigation::sanitizeModelText(folded);
}

QString AgentSeismicDisplayAdapter::unavailabilityReason(const QString &) const {
    for (View *view : std::as_const(m_views))
        if (!view->dock.isNull())
            return {};
    return QStringLiteral("seismic_display_provider_unavailable");
}

void AgentSeismicDisplayAdapter::registerDock(seismic::SeismicSectionDockWidget *dock) {
    if (!dock)
        return;
    for (View *view : std::as_const(m_views))
        if (view->dock == dock)
            return;
    if (m_views.size() >= sd::kMaxViews)
        return;
    auto *view = new View;
    view->dock = dock;
    view->content = dock->contentWidget() ? dock->contentWidget() : dock->widget();
    view->viewRef = QStringLiteral("sv-") + randomHex(sd::kHandleHexLength);
    const auto document = WorkspaceDockDocuments::stateFor(view->content);
    view->documentOpen = document.open;
    view->documentGeneration = document.generation;
    view->lastVisible = viewVisible(*view);
    dock->installEventFilter(this);
    if (view->content)
        view->content->installEventFilter(this);
    m_views.append(view);
}

bool AgentSeismicDisplayAdapter::eventFilter(QObject *watched, QEvent *event) {
    const QEvent::Type type = event->type();
    if (type != QEvent::Show && type != QEvent::Hide)
        return QObject::eventFilter(watched, event);
    for (View *view : std::as_const(m_views)) {
        if (view->dock != watched && view->content != watched)
            continue;
        const QPointer<seismic::SeismicSectionDockWidget> dock = view->dock;
        const auto observe = [this, dock] {
            for (View *candidate : std::as_const(m_views)) {
                if (candidate->dock == dock) {
                    observeVisibility(*candidate);
                    break;
                }
            }
        };
        QWidget *stateWidget = view->content ? view->content.data() : qobject_cast<QWidget *>(watched);
        if (!WorkspaceDockDocuments::stateFor(stateWidget).open)
            observe(); // 原生停靠（含提升后释放）：保留每次 Hide/Show 的同步语义
        else
            QTimer::singleShot(0, this, observe); // 中央标签：读取切换后的最终状态
        break;
    }
    return QObject::eventFilter(watched, event);
}

void AgentSeismicDisplayAdapter::syncViews() {
    for (int i = m_views.size() - 1; i >= 0; --i)
        if (m_views.at(i)->dock.isNull())
            delete m_views.takeAt(i);
}

AgentSeismicDisplayAdapter::View *AgentSeismicDisplayAdapter::viewByRef(const QString &viewRef) {
    for (View *view : std::as_const(m_views))
        if (view->viewRef == viewRef)
            return view;
    return nullptr;
}

bool AgentSeismicDisplayAdapter::viewVisible(const View &view) const
{
    if (!view.dock)
        return false;
    if (view.content)
        return WorkspaceDockDocuments::stateFor(view.content).visible;
    return view.dock->isVisible();
}

void AgentSeismicDisplayAdapter::observeVisibility(View &view) {
    if (!view.dock)
        return;
    const auto document = WorkspaceDockDocuments::stateFor(view.content);
    const bool lifetimeChanged = document.generation != view.documentGeneration ||
                                 document.open != view.documentOpen;
    const bool native = !document.open;
    // 关闭重开或中央文档释放 = 新视图实例；普通中央标签隐藏只更新可见事实。
    if (lifetimeChanged || (native && document.visible && !view.lastVisible)) {
        view.viewRef = QStringLiteral("sv-") + randomHex(sd::kHandleHexLength);
        view.contentRef.clear();
        view.contentSerial = 0;
    }
    view.lastVisible = document.visible;
    view.documentOpen = document.open;
    view.documentGeneration = document.generation;
}

QString AgentSeismicDisplayAdapter::contentRefFor(View &view) {
    AgentDisplay *agent = view.dock->agentDisplay();
    if (!agent->content().valid) {
        view.contentRef.clear();
        view.contentSerial = 0;
        return {};
    }
    if (view.contentRef.isEmpty() || view.contentSerial != agent->contentSerial()) {
        view.contentSerial = agent->contentSerial();
        view.contentRef = QStringLiteral("sc-") + randomHex(sd::kHandleHexLength);
    }
    return view.contentRef;
}

QString AgentSeismicDisplayAdapter::tokenFor(View &view) const {
    AgentDisplay *agent = view.dock->agentDisplay();
    const QByteArray source = m_pepper + '|' + view.viewRef.toUtf8() + '|' +
                              QByteArray::number(agent->contentSerial()) + '|' +
                              QByteArray::number(agent->displayRevision());
    return QString::fromLatin1(QCryptographicHash::hash(source, QCryptographicHash::Sha256)
                                   .toHex()
                                   .left(sd::kStateTokenHexLength));
}

QString AgentSeismicDisplayAdapter::presentationOf(View &view) const {
    return viewVisible(view) ? QStringLiteral("pending") : QStringLiteral("hidden");
}

QJsonObject AgentSeismicDisplayAdapter::precheck(const QString &viewRef, const QString &contentRef,
                                                 const QString &stateToken, View *&view,
                                                 bool checkContent, bool requireToken) {
    view = nullptr;
    syncViews();
    View *found = viewByRef(viewRef);
    if (!found)
        return result(false, QStringLiteral("invalid_view_ref"), fieldFact(QStringLiteral("view_ref")));
    observeVisibility(*found);
    if (found->dock->agentDisplay())
        found->dock->agentDisplay()->syncUserDrift(); // 无原生信号的用户编辑先折算成接管
    if (found->viewRef != viewRef)
        return result(false, QStringLiteral("invalid_view_ref"), fieldFact(QStringLiteral("view_ref")));
    // 先内容后代次：内容换了（用户导航/换体）报 invalid_content_ref，比 state_stale 更能说明原因；
    // 同一内容上显示状态变了才报 state_stale。
    // 内容先于代次（见下）；token 必须与当前一致——不因空串短路（合同层已保证必填，
    // 这里是第二道防线）。只读 get 不接受 token，不比较。
    if (checkContent) {
        const QString current = contentRefFor(*found);
        if (current.isEmpty())
            return result(false, QStringLiteral("no_content"),
                          {{QStringLiteral("status"), QStringLiteral("empty")}});
        if (current != contentRef)
            return result(false, QStringLiteral("invalid_content_ref"),
                          fieldFact(QStringLiteral("content_ref")));
    }
    if (requireToken && tokenFor(*found) != stateToken)
        return result(false, QStringLiteral("state_stale"), fieldFact(QStringLiteral("state_token")));
    view = found;
    return {};
}

// ---- 查询：list / get ----

QJsonObject AgentSeismicDisplayAdapter::list(const QJsonObject &request) {
    syncViews();
    if (m_views.isEmpty())
        return result(false, QStringLiteral("seismic_display_provider_unavailable"));
    for (View *view : std::as_const(m_views))
        if (view->dock) observeVisibility(*view); // 先稳定生命周期，再签列表游标
    QStringList refs;
    for (View *view : std::as_const(m_views))
        refs << view->viewRef;
    const QString digest = QString::fromLatin1(
        QCryptographicHash::hash(refs.join(QLatin1Char(',')).toUtf8(), QCryptographicHash::Sha256)
            .toHex()
            .left(12));
    int pageSize = sd::kMaxPageSize;
    if (request.contains(QStringLiteral("page_size")))
        pageSize = std::clamp(request.value(QStringLiteral("page_size")).toInt(), 1, sd::kMaxPageSize);
    int offset = 0;
    if (request.contains(QStringLiteral("cursor"))) {
        const QString cursor = request.value(QStringLiteral("cursor")).toString();
        const int dot = cursor.indexOf(QLatin1Char('.'));
        bool ok = false;
        offset = dot > 0 ? cursor.mid(dot + 1).toInt(&ok) : 0;
        if (dot <= 0 || cursor.left(dot) != digest || !ok || offset < 0 || offset > m_views.size())
            return result(false, QStringLiteral("stale_cursor"), fieldFact(QStringLiteral("cursor")));
    }
    QJsonArray views;
    const int end = int(std::min<qsizetype>(m_views.size(), qsizetype(offset) + pageSize));
    for (int i = offset; i < end; ++i) {
        View *view = m_views.at(i);
        if (view->dock->agentDisplay())
            view->dock->agentDisplay()->syncUserDrift();
        AgentDisplay *agent = view->dock->agentDisplay();
        const QString contentRef = contentRefFor(*view);
        QJsonObject item{{QStringLiteral("view_ref"), view->viewRef},
                         {QStringLiteral("visible"), view->lastVisible},
                         {QStringLiteral("state"), stateOf(agent, view->dock->canvas())},
                         {QStringLiteral("generation"), double(agent->volumeSerial())},
                         {QStringLiteral("agent_overrides"),
                          int(AgentDisplay::fieldNames(agent->ownedFields()).size())}};
        item.insert(QStringLiteral("content_ref"),
                    contentRef.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(contentRef));
        views.append(item);
    }
    const bool hasMore = end < m_views.size();
    QJsonObject out = result(true, QString(), {{QStringLiteral("views"), views},
                                                {QStringLiteral("has_more"), hasMore},
                                                {QStringLiteral("total_count"), m_views.size()}});
    out.insert(QStringLiteral("next_cursor"),
               hasMore ? QJsonValue(digest + QLatin1Char('.') + QString::number(end))
                       : QJsonValue(QJsonValue::Null));
    return out;
}

QJsonObject AgentSeismicDisplayAdapter::get(const QString &viewRef, const QJsonObject &axisPage) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, QString(), QString(), view, false, false);
    if (!view)
        return rejected;
    AgentDisplay *agent = view->dock->agentDisplay();
    seismic::SeismicSectionDockWidget *dock = view->dock;
    const QString contentRef = contentRefFor(*view);
    const QStringList navigation = agent->navigationBlockers();
    const QStringList viewport = agent->viewportBlockers();
    const QStringList display = agent->displayBlockers();
    const QStringList owned = AgentDisplay::fieldNames(agent->ownedFields());
    QJsonObject v{{QStringLiteral("view_ref"), view->viewRef},
                  {QStringLiteral("visible"), view->lastVisible},
                  {QStringLiteral("state"), stateOf(agent, dock->canvas())},
                  {QStringLiteral("displayed"), displayedJson(agent->content())},
                  {QStringLiteral("pending"), pendingJson(agent->pending())},
                  {QStringLiteral("display"), displayJson(agent->currentValues())},
                  {QStringLiteral("source"), sourceJson(agent->sourceBinding())},
                  {QStringLiteral("viewport_ready"), agent->viewportReady()},
                  {QStringLiteral("allowed"),
                   QJsonObject{{QStringLiteral("select_slice"), navigation.isEmpty()},
                                {QStringLiteral("set_render"), display.isEmpty()},
                                {QStringLiteral("set_gain"), display.isEmpty()},
                                {QStringLiteral("set_viewport"), viewport.isEmpty()},
                                {QStringLiteral("clear_overrides"), true}}},
                  {QStringLiteral("blockers"),
                   QJsonObject{{QStringLiteral("select_slice"), jsonArray(navigation)},
                                {QStringLiteral("set_render"), jsonArray(display)},
                                {QStringLiteral("set_gain"), jsonArray(display)},
                                {QStringLiteral("set_viewport"), jsonArray(viewport)},
                                {QStringLiteral("clear_overrides"), QJsonArray()}}},
                  {QStringLiteral("agent_overrides"),
                   QJsonObject{{QStringLiteral("fields"), jsonArray(owned)},
                                {QStringLiteral("count"), owned.size()}}}};
    v.insert(QStringLiteral("content_ref"),
             contentRef.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(contentRef));

    if (axisPage.contains(QStringLiteral("axis"))) {
        const QString axis = axisPage.value(QStringLiteral("axis")).toString();
        const auto volume = dock->volume();
        if (!volume || !volume->IsLoaded())
            return result(false, QStringLiteral("no_volume"), fieldFact(QStringLiteral("axis")));
        const std::vector<int> lines =
            axis == QLatin1String("inline") ? volume->InlineValues() : volume->XlineValues();
        int pageSize = sd::kDefaultAxisPageSize;
        if (axisPage.contains(QStringLiteral("axis_page_size")))
            pageSize = std::clamp(axisPage.value(QStringLiteral("axis_page_size")).toInt(), 1,
                                  sd::kMaxAxisPageSize);
        // 游标绑定体代次 + 轴：换体/换轴后旧游标如实报 stale
        const QString scope = QString::number(agent->volumeSerial()) + QLatin1Char('.') + axis;
        int offset = 0;
        if (axisPage.contains(QStringLiteral("axis_cursor"))) {
            const QString cursor = axisPage.value(QStringLiteral("axis_cursor")).toString();
            const int dot = cursor.lastIndexOf(QLatin1Char('.'));
            bool ok = false;
            offset = dot > 0 ? cursor.mid(dot + 1).toInt(&ok) : 0;
            if (dot <= 0 || cursor.left(dot) != scope || !ok || offset < 0)
                return result(false, QStringLiteral("stale_cursor"),
                              fieldFact(QStringLiteral("axis_cursor")));
        }
        const int total = int(lines.size());
        const int end = std::min(total, offset + pageSize);
        QJsonArray values;
        for (int i = offset; i < end; ++i)
            values.append(lines.at(std::size_t(i)));
        const bool hasMore = end < total;
        QJsonObject page{{QStringLiteral("axis"), axis},
                         {QStringLiteral("values"), values},
                         {QStringLiteral("total"), total},
                         {QStringLiteral("has_more"), hasMore}};
        page.insert(QStringLiteral("next_cursor"),
                    hasMore ? QJsonValue(scope + QLatin1Char('.') + QString::number(end))
                            : QJsonValue(QJsonValue::Null));
        v.insert(QStringLiteral("axis_candidates"), page);
    }
    return result(true, QString(),
                  {{QStringLiteral("state_token"), tokenFor(*view)}, {QStringLiteral("view"), v}});
}

// ---- 修改：set_render / set_gain / set_viewport / clear_overrides ----

QJsonObject AgentSeismicDisplayAdapter::setRender(const QString &viewRef,
                                                   const QString &contentRef,
                                                   const QString &stateToken,
                                                   const QJsonObject &patch) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true);
    if (!view)
        return rejected;
    AgentDisplay *agent = view->dock->agentDisplay();
    const QStringList blockers = agent->displayBlockers();
    if (!blockers.isEmpty())
        return blockedResult(blockers);
    Values target = agent->currentValues();
    quint32 fields = 0;
    if (patch.contains(QStringLiteral("color_map"))) {
        const int index = kColorMapNames.indexOf(patch.value(QStringLiteral("color_map")).toString());
        if (index < 0)
            return result(false, QStringLiteral("invalid_parameter_enum"),
                          fieldFact(QStringLiteral("color_map")));
        target.colorMap = index;
        fields |= AgentDisplay::FColorMap;
    }
    if (patch.contains(QStringLiteral("color_map_inverted"))) {
        target.colorMapInverted = patch.value(QStringLiteral("color_map_inverted")).toBool();
        fields |= AgentDisplay::FColorMapInverted;
    }
    if (patch.contains(QStringLiteral("display_mode"))) {
        const int index =
            kDisplayModeNames.indexOf(patch.value(QStringLiteral("display_mode")).toString());
        if (index < 0)
            return result(false, QStringLiteral("invalid_parameter_enum"),
                          fieldFact(QStringLiteral("display_mode")));
        target.displayMode = index;
        fields |= AgentDisplay::FDisplayMode;
    }
    if (patch.contains(QStringLiteral("contrast"))) {
        target.contrast = float(patch.value(QStringLiteral("contrast")).toDouble());
        fields |= AgentDisplay::FContrast;
    }
    if (patch.contains(QStringLiteral("threshold"))) {
        target.threshold = float(patch.value(QStringLiteral("threshold")).toDouble());
        fields |= AgentDisplay::FThreshold;
    }
    const Values previous = agent->currentValues();
    const AgentDisplay::ApplyResult applied = agent->apply(fields, target);
    const QStringList changed = AgentDisplay::fieldNames(applied.changed & fields);
    QJsonObject out{{QStringLiteral("status"),
                     changed.isEmpty() ? QStringLiteral("unchanged") : QStringLiteral("applied")},
                    {QStringLiteral("changed"), jsonArray(changed)},
                    {QStringLiteral("previous"), renderJson(previous)},
                    {QStringLiteral("readback"), renderJson(applied.readback)},
                    {QStringLiteral("presentation"), presentationOf(*view)},
                    {QStringLiteral("warnings"), controlClampWarnings(applied.controlClamped)},
                    {QStringLiteral("state_token"), tokenFor(*view)}};
    return result(true, QString(), out);
}

QJsonObject AgentSeismicDisplayAdapter::setGain(const QString &viewRef, const QString &contentRef,
                                                const QString &stateToken,
                                                const QJsonObject &patch) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true);
    if (!view)
        return rejected;
    AgentDisplay *agent = view->dock->agentDisplay();
    const QStringList blockers = agent->displayBlockers();
    if (!blockers.isEmpty())
        return blockedResult(blockers);
    Values target = agent->currentValues();
    quint32 fields = 0;
    if (patch.contains(QStringLiteral("gain"))) {
        target.gain = float(patch.value(QStringLiteral("gain")).toDouble());
        fields |= AgentDisplay::FGain;
    }
    if (patch.contains(QStringLiteral("polarity"))) {
        target.polarityInverted = patch.value(QStringLiteral("polarity")).toBool();
        fields |= AgentDisplay::FPolarity;
    }
    if (patch.contains(QStringLiteral("agc_enabled"))) {
        target.agcEnabled = patch.value(QStringLiteral("agc_enabled")).toBool();
        fields |= AgentDisplay::FAgcEnabled;
    }
    if (patch.contains(QStringLiteral("agc_window_ms"))) {
        target.agcWindowMs = patch.value(QStringLiteral("agc_window_ms")).toInt();
        fields |= AgentDisplay::FAgcWindowMs;
    }
    if (patch.contains(QStringLiteral("gain_curve"))) {
        target.gainCurve.clear();
        for (const QJsonValue &node : patch.value(QStringLiteral("gain_curve")).toArray()) {
            const QJsonObject n = node.toObject();
            target.gainCurve.push_back(seismic::SectionGainNode{
                n.value(QStringLiteral("twt_ms")).toDouble(),
                n.value(QStringLiteral("gain")).toDouble()});
        }
        fields |= AgentDisplay::FGainCurve;
    }
    const Values previous = agent->currentValues();
    const AgentDisplay::ApplyResult applied = agent->apply(fields, target);
    const QStringList changed = AgentDisplay::fieldNames(applied.changed & fields);
    QJsonObject out{{QStringLiteral("status"),
                     changed.isEmpty() ? QStringLiteral("unchanged") : QStringLiteral("applied")},
                    {QStringLiteral("changed"), jsonArray(changed)},
                    {QStringLiteral("previous"), gainJson(previous)},
                    {QStringLiteral("readback"), gainJson(applied.readback)},
                    {QStringLiteral("presentation"), presentationOf(*view)},
                    {QStringLiteral("warnings"), controlClampWarnings(applied.controlClamped)},
                    {QStringLiteral("state_token"), tokenFor(*view)}};
    return result(true, QString(), out);
}

QJsonObject AgentSeismicDisplayAdapter::setViewport(const QString &viewRef,
                                                     const QString &contentRef,
                                                     const QString &stateToken,
                                                     const QJsonObject &request) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true);
    if (!view)
        return rejected;
    AgentDisplay *agent = view->dock->agentDisplay();
    const QStringList blockers = agent->viewportBlockers();
    if (!blockers.isEmpty())
        return blockedResult(blockers);
    const QString mode = request.value(QStringLiteral("mode")).toString();
    const bool fit = mode == QLatin1String("fit");
    Values target;
    bool clamped = false;
    QString clampReason;
    QString rejectCode;
    QJsonObject requested{{QStringLiteral("mode"), mode}};
    if (fit) {
        const double vExag = request.contains(QStringLiteral("vertical_exaggeration"))
                                 ? request.value(QStringLiteral("vertical_exaggeration")).toDouble()
                                 : agent->currentValues().verticalExaggeration;
        requested.insert(QStringLiteral("vertical_exaggeration"), vExag);
        if (!agent->viewportReady())
            return result(false, QStringLiteral("viewport_not_ready"));
        target = agent->fitValues(vExag);
    } else {
        const int traceStart = request.value(QStringLiteral("trace_start")).toInt();
        const int traceEnd = request.value(QStringLiteral("trace_end")).toInt();
        const double twtTop = request.value(QStringLiteral("twt_top_ms")).toDouble();
        const double twtBottom = request.value(QStringLiteral("twt_bottom_ms")).toDouble();
        requested.insert(QStringLiteral("trace_start"), traceStart);
        requested.insert(QStringLiteral("trace_end"), traceEnd);
        requested.insert(QStringLiteral("twt_top_ms"), twtTop);
        requested.insert(QStringLiteral("twt_bottom_ms"), twtBottom);
        if (!agent->windowValues(traceStart, traceEnd, twtTop, twtBottom, &target, &clamped,
                                &clampReason, &rejectCode)) {
            const QStringList tokens{rejectCode};
            return result(false, rejectCode,
                          {{QStringLiteral("status"), QStringLiteral("failed")},
                           {QStringLiteral("reason"), rejectCode},
                           {QStringLiteral("detail"), blockerText(tokens)},
                           {QStringLiteral("viewport_ready"), agent->viewportReady()},
                           {QStringLiteral("mode"), mode}});
        }
    }
    // fit 与原生 fitToWindow 同口径：zoom 不钳（小道数剖面的 zoomX = 宽/道 可远超 64）。
    const AgentDisplay::ApplyResult applied = agent->apply(AgentDisplay::FViewport, target, fit);
    AgentDisplay::Values readback = applied.readback;
    if (fit) {
        // 目标与读回不一致（画布口径变化）时如实报告，不静默；
        // 并按真实 zoomY 反推有效纵向拉伸（名义值仍记在画布上，供用户 fit 回到同一比例）。
        const auto &asked = target.view;
        const auto &got = readback.view;
        const auto same = [](double a, double b) { return std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(b)); };
        if (!same(asked.zoomX, got.zoomX) || !same(asked.zoomY, got.zoomY)) {
            clamped = true;
            clampReason = QStringLiteral("zoom_limit");
        }
        const QRect vp = view->dock->canvas()->logicalViewport();
        const int samples = std::max(1, view->dock->canvas()->sampleCount());
        readback.verticalExaggeration =
            std::clamp(got.zoomY * double(samples) / double(std::max(1, vp.height())), 0.1, 20.0);
    }
    QJsonObject out{{QStringLiteral("status"),
                     (applied.changed & AgentDisplay::FViewport) ? QStringLiteral("applied")
                                                                  : QStringLiteral("unchanged")},
                    {QStringLiteral("mode"), mode},
                    {QStringLiteral("requested"), requested},
                    {QStringLiteral("actual"), coverageJson(view->dock->canvas(), readback)},
                    {QStringLiteral("clamped"), clamped},
                    {QStringLiteral("clamp_reason"), clampReason},
                    {QStringLiteral("viewport_ready"), agent->viewportReady()},
                    {QStringLiteral("presentation"), presentationOf(*view)},
                    {QStringLiteral("state_token"), tokenFor(*view)}};
    return result(true, QString(), out);
}

QJsonObject AgentSeismicDisplayAdapter::clearOverrides(const QString &viewRef,
                                                        const QString &contentRef,
                                                        const QString &stateToken) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, contentRef, stateToken, view, true);
    if (!view)
        return rejected;
    AgentDisplay *agent = view->dock->agentDisplay();
    // 归还也要走与修改相同的阻塞门：按当前拥有的字段组复核（视窗组 vs 显示组）。
    const quint64 owned = agent->ownedFields();
    if (owned & (AgentDisplay::kRenderFields | AgentDisplay::kGainFields)) {
        QStringList blockers = agent->displayBlockers();
        // 无内容时归还 render/gain 无害且必要（取片失败后用户仍要能收回自己的值）。
        blockers.removeAll(QStringLiteral("no_content"));
        if (!blockers.isEmpty())
            return blockedResult(blockers);
    }
    if (owned & AgentDisplay::FViewport) {
        const QStringList blockers = agent->viewportBlockers();
        if (!blockers.isEmpty())
            return blockedResult(blockers);
    }
    quint32 takenOver = 0;
    const QStringList restored = agent->restoreOwned(false, &takenOver);
    QJsonObject out{{QStringLiteral("status"), restored.isEmpty() ? QStringLiteral("no_change")
                                                                   : QStringLiteral("cleared")},
                    {QStringLiteral("restored"), jsonArray(restored)},
                    {QStringLiteral("taken_over"), jsonArray(AgentDisplay::fieldNames(takenOver))},
                    {QStringLiteral("readback"), displayJson(agent->currentValues())},
                    {QStringLiteral("state_token"), tokenFor(*view)}};
    return result(true, QString(), out);
}

// ---- select_slice：沿主剖面原生取片通道 ----

QJsonObject AgentSeismicDisplayAdapter::selectOutcome(const QString &viewRef, bool ok,
                                                      const QString &code,
                                                      const QString &detail) {
    syncViews();
    View *view = viewByRef(viewRef);
    if (!view)
        return result(false, QStringLiteral("view_closed"), {{QStringLiteral("status"), QStringLiteral("cancelled")}});
    const QString requestedRef = view->viewRef;
    observeVisibility(*view);
    if (view->viewRef != requestedRef)
        return result(false, QStringLiteral("invalid_view_ref"),
                      {{QStringLiteral("status"), QStringLiteral("cancelled")}});
    AgentDisplay *agent = view->dock->agentDisplay();
    QJsonObject facts{{QStringLiteral("view_ref"), view->viewRef},
                       {QStringLiteral("displayed"), displayedJson(agent->content())},
                       {QStringLiteral("pending"), pendingJson(agent->pending())}};
    if (ok) {
        facts.insert(QStringLiteral("status"), code == QLatin1String("unchanged")
                                                  ? QStringLiteral("unchanged")
                                                  : QStringLiteral("ready"));
        facts.insert(QStringLiteral("content_ref"), contentRefFor(*view));
        facts.insert(QStringLiteral("state_token"), tokenFor(*view));
        return result(true, QString(), facts);
    }
    // 超时/被顶替/换体/取消：画面可能仍在后台完成，是用户可见事实而非工具终态
    const bool pendingState = code == QLatin1String("select_timeout") ||
                              code == QLatin1String("superseded") ||
                              code == QLatin1String("volume_changed");
    facts.insert(QStringLiteral("status"), code == QLatin1String("cancelled")
                                               ? QStringLiteral("cancelled")
                                               : pendingState ? QStringLiteral("pending")
                                                              : QStringLiteral("failed"));
    const bool blocked = code == QLatin1String("blocked");
    // 与同步工具 blockedResult 同口径：code=blocked，reason=阻塞令牌表；其余 reason=code。
    facts.insert(QStringLiteral("reason"), blocked ? detail : code);
    facts.insert(QStringLiteral("detail"),
                 blocked ? blockerText(detail.split(QLatin1Char(','), Qt::SkipEmptyParts))
                         : blockerText(QStringList{code}) +
                               (detail.isEmpty() ? QString()
                                                 : QStringLiteral("：") + cleanText(detail)));
    return result(false, code, facts);
}

QJsonObject AgentSeismicDisplayAdapter::selectSlice(const QString &viewRef,
                                                     const QString &stateToken,
                                                     const QString &axis, int lineNumber,
                                                     const Completion &done) {
    View *view = nullptr;
    const QJsonObject rejected = precheck(viewRef, QString(), stateToken, view, false);
    if (!view)
        return rejected;
    AgentDisplay *agent = view->dock->agentDisplay();
    const seismic::SgySliceType type =
        axis == QLatin1String("inline") ? seismic::SgySliceType::Inline : seismic::SgySliceType::Xline;
    const QPointer<AgentSeismicDisplayAdapter> guard(this);
    AgentDisplay::SelectVerdict verdict;
    const bool accepted = agent->selectLine(
        type, lineNumber,
        [guard, viewRef, done](bool ok, const QString &code, const QString &detail) {
            if (!guard || !done)
                return;
            done(guard->selectOutcome(viewRef, ok, code, detail));
        },
        &verdict);
    if (accepted)
        return {}; // 已受理异步（终态经 done 恰一次）
    return selectOutcome(viewRef, verdict.ok, verdict.code, verdict.detail);
}

void AgentSeismicDisplayAdapter::cancelPending() {
    for (View *view : std::as_const(m_views))
        if (view->dock && view->dock->agentDisplay())
            view->dock->agentDisplay()->cancelPending();
}
