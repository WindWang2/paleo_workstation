// 层：视图
#include "agentwelldisplayadapter.h"
#include "datapreview/datapreviewtabs.h"
#include "domain/agentnavigationaccess.h"
#include "domain/wellnumeric.h"
#include "wellcomposite/wellcompositeagentdisplay.h"
#include "wellcomposite/wellcompositepanel.h"
#include "wellcomposite/wellcompositetrack.h"

#include <QCryptographicHash>
#include <QHashFunctions>
#include <QJsonArray>
#include <QLabel>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QUuid>
#include <QtAlgorithms>
#include <QtNumeric>

#include <cmath>
#include <limits>
#include <optional>
#include <utility>

// ui/agentwelldisplayadapter.cpp — K2：Access 的视图侧实现。
//
// 事实源：DataPreviewTabs::wellDisplayPages()（真实装配点登记的 page/panel/资产/
// 请求版本/井/代次）。本类只在其上签发句柄与 token：
//   · 句柄 = 两字母前缀 + 24 位随机小写 hex（不含对象地址、路径、数组下标）；
//     同一活对象重复读取返回同一句柄；视图关闭/重建/切版本后旧句柄一律失效。
//   · state_token = 进程内盐 + view_ref + generation + 面板显示修订号的 SHA-256
//     截断；用户或 Agent 的任何显示变化都使其失配（零变更拒绝）。
// 查询（list/get）只读，不打开、不聚焦、不滚动；修改先解析全部句柄再整体委托
// 面板 typed 应用，回执以真实 getter 回读为准。

namespace wd = paleo::agent::welldisplay;

namespace {

constexpr double kFeetToMetres = 0.3048;

QJsonObject result(bool ok, const QString &code = QString(), QJsonObject facts = QJsonObject()) {
  QJsonObject payload{{QStringLiteral("ok"), ok}, {QStringLiteral("contract"), QLatin1String(wd::kContract)}};
  if (!code.isEmpty())
    payload.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    payload.insert(it.key(), it.value());
  return payload;
}

QString elide(const QString &text) {
  return text.size() > wd::kMaxTextLength ? text.left(wd::kMaxTextLength - 1) + QChar(0x2026) : text;
}

QJsonValue finiteOrNull(double value) {
  return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

// 回执文本净化：先走既有 sanitizeModelText（折叠以 / 开头的路径 token），再补 Windows
// 形态——盘符路径（C:/…、C:\…）与 UNC 路径（\\host\share\…）。宿主绝对路径不进模型回执。
QString sanitizeForModel(const QString &text) {
  static const QRegularExpression windowsPath(
      QStringLiteral(R"rx((?i)(?:[a-z]:[\\/]|\\\\)[^\s\x22<>|*?]+)rx"));
  return paleo::agent::navigation::sanitizeModelText(text).replace(windowsPath,
                                                                   QStringLiteral("[path]"));
}

QJsonArray toJsonArray(const QStringList &items) {
  QJsonArray out;
  for (const QString &item : items)
    out.append(item);
  return out;
}

QString mintHandle(char prefix0, char prefix1) {
  return QString(QLatin1Char(prefix0)) + QLatin1Char(prefix1) + QLatin1Char('-') +
         QUuid::createUuid().toString(QUuid::Id128).left(wd::kHandleHexLength);
}

QString lineStyleName(Qt::PenStyle style) {
  switch (style) {
  case Qt::SolidLine: return QStringLiteral("solid");
  case Qt::DashLine: return QStringLiteral("dash");
  case Qt::DotLine: return QStringLiteral("dot");
  case Qt::DashDotLine: return QStringLiteral("dash_dot");
  case Qt::DashDotDotLine: return QStringLiteral("dash_dot_dot");
  default: return QStringLiteral("unsupported");
  }
}

std::optional<Qt::PenStyle> lineStyleFrom(const QString &name) {
  if (name == QLatin1String("solid")) return Qt::SolidLine;
  if (name == QLatin1String("dash")) return Qt::DashLine;
  if (name == QLatin1String("dot")) return Qt::DotLine;
  if (name == QLatin1String("dash_dot")) return Qt::DashDotLine;
  if (name == QLatin1String("dash_dot_dot")) return Qt::DashDotDotLine;
  return std::nullopt;
}

// 页面上既有的提示/失败面（只读文本，不驱动控件）：装配告警与加载失败原因。
QStringList pageWarnings(QWidget *page) {
  QStringList out;
  if (!page)
    return out;
  for (const char *name : {"lasPendingHint", "xmlPendingHint"}) {
    auto *label = page->findChild<QLabel *>(QLatin1String(name));
    // 按标签自身的显隐判定（同步打开栈里页面还没挂进标签页，isVisible() 不可靠）：
    // 页面逻辑 hide() 过的占位提示不算告警，show() 出来的才算。
    if (!label || label->isHidden())
      continue;
    for (const QString &line : label->text().split(QLatin1Char('\n')))
      if (!line.trimmed().isEmpty() && out.size() < wd::kMaxWarnings)
        out.append(elide(sanitizeForModel(line.trimmed())));
  }
  return out;
}

QString pageFailureText(QWidget *page) {
  if (!page)
    return QString();
  auto *label = page->findChild<QLabel *>(QStringLiteral("stateText"));
  if (!label)
    return QString();
  const QStringList lines = label->text().split(QLatin1Char('\n'));
  return elide(sanitizeForModel(lines.mid(0, qMin(2, lines.size())).join(QLatin1Char(' '))));
}

// 曲线句柄的身份键：轨道句柄 + 曲线指纹（名称/模型来源/日志集/样点数）。
struct CurveKey {
  QString trackRef, name;
  qlonglong modelSourceId = 0, modelLogSetId = 0;
  int sampleCount = 0;
  bool operator==(const CurveKey &) const = default;
};

size_t qHash(const CurveKey &key, size_t seed = 0) {
  return qHashMulti(seed, key.trackRef, key.name, key.modelSourceId, key.modelLogSetId,
                    key.sampleCount);
}

} // namespace

using paleo::agent::welldisplay::Access;

struct AgentWellDisplayAdapter::View {
  QString viewRef, assetId;
  quint64 generation = 0;
  QPointer<QWidget> page;
  QPointer<WellComposite::WellCompositePanel> panel;
  bool wired = false;
  QList<QPair<std::weak_ptr<WellComposite::WellTrack>, QString>> trackRefs;
  QHash<CurveKey, QString> curveRefs;
  QHash<CurveKey, QPair<double, double>> dataRanges; // 每条曲线身份只算一次的数据范围
};

struct AgentWellDisplayAdapter::PendingOpen {
  QString versionId, wellId;
  quint64 serial = 0;
  QString syncStatus, syncCode, syncDetail, wellName, sourceKind;
  QPointer<QWidget> page;
  Access::Completion done;
};

AgentWellDisplayAdapter::AgentWellDisplayAdapter(DataPreviewTabs *preview, QObject *parent)
    : QObject(parent), m_preview(preview) {
  m_pepper = QUuid::createUuid().toByteArray(QUuid::Id128) +
             QUuid::createUuid().toByteArray(QUuid::Id128);
  if (m_preview)
    connect(m_preview.data(), &DataPreviewTabs::wellDisplayChanged, this,
            [this](const QString &assetId) { resolvePending(assetId); });
}

AgentWellDisplayAdapter::~AgentWellDisplayAdapter() {
  qDeleteAll(m_views);
  qDeleteAll(m_pendingOpens);
}

QString AgentWellDisplayAdapter::sanitizeText(const QString &text) {
  return sanitizeForModel(text);
}

QString AgentWellDisplayAdapter::unavailabilityReason(const QString &name,
                                                      bool *catalogRequired) const {
  if (catalogRequired)
    *catalogRequired = name == QLatin1String(wd::kOpenCurveViewTool);
  if (m_preview.isNull())
    return QStringLiteral("well_display_provider_unavailable");
  return {};
}

// ---- 视图表同步（事实源 = DataPreviewTabs 的真实登记）----------------------

void AgentWellDisplayAdapter::syncViews() {
  QSet<QString> live;
  if (!m_preview.isNull()) {
    const QVector<DataPreviewTabs::WellDisplayPage> pages = m_preview->wellDisplayPages();
    for (const DataPreviewTabs::WellDisplayPage &page : pages) {
      View *view = nullptr;
      for (View *candidate : std::as_const(m_views))
        if (candidate->assetId == page.assetId && candidate->generation == page.generation)
          view = candidate;
      if (!view) {
        if (m_views.size() >= wd::kMaxViews)
          continue;
        view = new View;
        view->viewRef = mintHandle('w', 'v');
        view->assetId = page.assetId;
        view->generation = page.generation;
        m_views.insert(view->viewRef, view);
      }
      view->page = page.page;
      view->panel = qobject_cast<WellComposite::WellCompositePanel *>(page.panel);
      live.insert(view->viewRef);
      wire(*view);
    }
  }
  for (auto it = m_views.begin(); it != m_views.end();) {
    if (live.contains(it.key())) {
      ++it;
      continue;
    }
    delete it.value(); // 关闭/重建/切版本：旧句柄随之失效
    it = m_views.erase(it);
  }
}

AgentWellDisplayAdapter::View *AgentWellDisplayAdapter::viewByRef(const QString &viewRef) {
  return m_views.value(viewRef, nullptr);
}

AgentWellDisplayAdapter::View *AgentWellDisplayAdapter::viewByAsset(const QString &assetId) {
  for (View *view : std::as_const(m_views))
    if (view->assetId == assetId)
      return view;
  return nullptr;
}

void AgentWellDisplayAdapter::wire(View &view) {
  if (view.wired || !view.panel)
    return;
  view.wired = true;
  const QString ref = view.viewRef;
  connect(view.panel.data(), &WellComposite::WellCompositePanel::agentAssemblyFinished, this,
          [this, ref](bool) { settle(ref); });
  // 装配失败时页面把面板换成失败面：面板销毁即视图终态。
  connect(view.panel.data(), &QObject::destroyed, this, [this, ref](QObject *) { settle(ref); });
}

void AgentWellDisplayAdapter::settle(const QString &viewRef) {
  syncViews();
  if (View *view = viewByRef(viewRef))
    resolvePending(view->assetId);
}

QString AgentWellDisplayAdapter::stateOf(View &view) const {
  if (!view.panel)
    return QStringLiteral("error");
  if (!view.panel->agentAssembled())
    return QStringLiteral("loading");
  return view.panel->agentMdCoverage().ok ? QStringLiteral("ready") : QStringLiteral("no_md_curves");
}

QString AgentWellDisplayAdapter::tokenFor(View &view) const {
  const quint64 revision = view.panel ? view.panel->agentDisplayRevision() : 0;
  const QByteArray source = m_pepper + '|' + view.viewRef.toUtf8() + '|' +
                            QByteArray::number(view.generation) + '|' + QByteArray::number(revision) +
                            '|' + (view.panel ? '1' : '0');
  return QString::fromLatin1(QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex())
      .left(wd::kStateTokenHexLength);
}

QString AgentWellDisplayAdapter::trackRefFor(View &view,
                                             const std::shared_ptr<WellComposite::WellTrack> &track) {
  for (const auto &entry : view.trackRefs)
    if (entry.first.lock().get() == track.get())
      return entry.second;
  const QString ref = mintHandle('t', 'k');
  view.trackRefs.append({std::weak_ptr<WellComposite::WellTrack>(track), ref});
  return ref;
}

QString AgentWellDisplayAdapter::curveRefFor(View &view, const QString &trackRef,
                                             const WellComposite::CurveData &curve) {
  const CurveKey key{trackRef, curve.name, curve.modelSourceId, curve.modelLogSetId,
                     int(curve.depths.size())};
  const auto it = view.curveRefs.constFind(key);
  if (it != view.curveRefs.constEnd())
    return it.value();
  const QString ref = mintHandle('c', 'v');
  view.curveRefs.insert(key, ref);
  return ref;
}

// ---- 定位与 JSON 投影 ------------------------------------------------------

QJsonObject AgentWellDisplayAdapter::locate(const QString &viewRef, View *&view,
                                            bool requireReady) {
  view = nullptr;
  syncViews();
  View *found = viewByRef(viewRef);
  if (!found || found->page.isNull())
    return result(false, QStringLiteral("stale_view_ref"));
  view = found;
  if (!found->panel)
    return result(false, QStringLiteral("view_not_ready"),
                  {{QStringLiteral("status"), QStringLiteral("error")},
                   {QStringLiteral("detail"), pageFailureText(found->page)}});
  if (!requireReady)
    return {};
  if (!found->panel->agentAssembled())
    return result(false, QStringLiteral("view_not_ready"),
                  {{QStringLiteral("status"), QStringLiteral("loading")}});
  const WellComposite::AgentMdCoverage coverage = found->panel->agentMdCoverage();
  if (!coverage.ok)
    return result(false, QStringLiteral("md_axis_unavailable"),
                  {{QStringLiteral("status"), QStringLiteral("no_md_curves")},
                   {QStringLiteral("reason"), coverage.reason}});
  return {};
}

QJsonObject AgentWellDisplayAdapter::curveJson(View &view, const QString &trackRef,
                                               WellComposite::CurveTrack *track, int curveIndex,
                                               const QHash<QString, QVariantMap> &sources) {
  const WellComposite::CurveData curve = track->curves().at(curveIndex);
  const CurveKey key{trackRef, curve.name, curve.modelSourceId, curve.modelLogSetId,
                     int(curve.depths.size())};
  // 数据范围每条曲线身份只扫一次（样值数组隐式共享；此后显示修改不改样值）。
  if (!view.dataRanges.contains(key)) {
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    for (float value : curve.values)
      if (!paleo::wellnumeric::isNullCurveValue(double(value))) { // 与 wellnumeric 空值口径一致
        low = qMin(low, double(value));
        high = qMax(high, double(value));
      }
    view.dataRanges.insert(key, {low, high});
  }
  const QPair<double, double> range = view.dataRanges.value(key);
  QJsonObject source{{QStringLiteral("kind"), QStringLiteral("unverified")}};
  if (curve.modelSourceId > 0)
    source = QJsonObject{{QStringLiteral("kind"), QStringLiteral("model")},
                         {QStringLiteral("model_source_id"), QString::number(curve.modelSourceId)},
                         {QStringLiteral("model_log_set_id"), QString::number(curve.modelLogSetId)}};
  else if (sources.contains(curve.name))
    source = QJsonObject::fromVariantMap(sources.value(curve.name));
  return QJsonObject{
      {QStringLiteral("curve_ref"), curveRefFor(view, trackRef, curve)},
      {QStringLiteral("name"), elide(curve.name)},
      {QStringLiteral("unit"), elide(curve.unit)},
      {QStringLiteral("scale_min"), finiteOrNull(curve.minScale)},
      {QStringLiteral("scale_max"), finiteOrNull(curve.maxScale)},
      {QStringLiteral("logarithmic"), curve.isLogarithmic},
      {QStringLiteral("color"), curve.color.name()},
      {QStringLiteral("line_style"), lineStyleName(curve.penStyle)},
      {QStringLiteral("line_width"), finiteOrNull(curve.penWidth)},
      {QStringLiteral("sample_count"), int(curve.depths.size())},
      {QStringLiteral("data_min"), finiteOrNull(range.first)},
      {QStringLiteral("data_max"), finiteOrNull(range.second)},
      {QStringLiteral("agent_fields"),
       toJsonArray(view.panel->agentOwnedFields(track, curveIndex))},
      {QStringLiteral("source"), source}};
}

QJsonObject AgentWellDisplayAdapter::trackJson(
    View &view, const std::shared_ptr<WellComposite::WellTrack> &track, int index,
    const QHash<QString, QVariantMap> &sources, bool withCurves, int *curveBudget,
    bool *curvesTruncated) {
  const QString trackRef = trackRefFor(view, track);
  QString reason;
  const bool configurable = view.panel->agentTrackConfigurable(track.get(), &reason);
  auto *curveTrack = dynamic_cast<WellComposite::CurveTrack *>(track.get());
  QJsonObject out{{QStringLiteral("track_ref"), trackRef},
                  {QStringLiteral("index"), index},
                  {QStringLiteral("title"), elide(track->title())},
                  {QStringLiteral("kind"),
                   curveTrack ? QStringLiteral("curve") : QStringLiteral("other")},
                  {QStringLiteral("configurable"), configurable},
                  {QStringLiteral("width"), finiteOrNull(track->width())},
                  {QStringLiteral("visible"), track->isVisible()},
                  {QStringLiteral("agent_fields"),
                   toJsonArray(view.panel->agentOwnedFields(track.get(), -1))}};
  if (!configurable)
    out.insert(QStringLiteral("reason"), reason);
  QJsonArray curves;
  int emitted = 0;
  if (curveTrack) {
    out.insert(QStringLiteral("show_grid"), curveTrack->showGrid());
    out.insert(QStringLiteral("grid_density"), curveTrack->gridDensity());
    // 曲线回执有界：每道上限 + 全视图预算；因上限未返回时如实标记截断。
    if (withCurves)
      for (int i = 0; i < curveTrack->curveCount(); ++i) {
        if (emitted >= wd::kMaxCurvesPerTrack || (curveBudget && *curveBudget <= 0)) {
          if (curvesTruncated)
            *curvesTruncated = true;
          break;
        }
        curves.append(curveJson(view, trackRef, curveTrack, i, sources));
        ++emitted;
        if (curveBudget)
          --*curveBudget;
      }
  }
  out.insert(QStringLiteral("curves"), curves);
  if (withCurves)
    out.insert(QStringLiteral("curves_truncated"),
               curveTrack && curveTrack->curveCount() > emitted);
  return out;
}

// ---- 查询：list / get ------------------------------------------------------

QJsonObject AgentWellDisplayAdapter::list(const QJsonObject &request) {
  if (m_preview.isNull())
    return result(false, QStringLiteral("well_display_provider_unavailable"));
  syncViews();
  QJsonArray items;
  QStringList digest;
  int dropped = 0; // 超出单宿主视图上限而未能登记的页面（如实标记，不静默少报）
  const QVector<DataPreviewTabs::WellDisplayPage> pages = m_preview->wellDisplayPages();
  for (const DataPreviewTabs::WellDisplayPage &page : pages) {
    View *view = viewByAsset(page.assetId);
    if (!view || view->generation != page.generation) {
      ++dropped;
      continue;
    }
    items.append(QJsonObject{{QStringLiteral("view_ref"), view->viewRef},
                             {QStringLiteral("asset_id"), page.assetId},
                             {QStringLiteral("version_id"), page.requestedVersionId},
                             {QStringLiteral("well_id"), page.wellId},
                             {QStringLiteral("well_name"), elide(page.wellName)},
                             {QStringLiteral("generation"), double(page.generation)},
                             {QStringLiteral("state"), stateOf(*view)},
                             {QStringLiteral("source_kind"), page.sourceKind},
                             {QStringLiteral("page_focused"), page.focused},
                             {QStringLiteral("agent_overrides"),
                              view->panel ? view->panel->agentOverrideCount() : 0}});
    digest.append(view->viewRef);
  }
  const QString fingerprint =
      QString::fromLatin1(QCryptographicHash::hash(digest.join(QLatin1Char(',')).toUtf8(),
                                                   QCryptographicHash::Sha256).toHex()).left(16);
  int pageSize = wd::kDefaultPageSize;
  if (request.contains(QStringLiteral("page_size")))
    pageSize = qBound(1, request.value(QStringLiteral("page_size")).toInt(), wd::kMaxPageSize);
  int offset = 0;
  if (request.contains(QStringLiteral("cursor"))) {
    const QStringList parts = request.value(QStringLiteral("cursor")).toString().split(QLatin1Char(':'));
    if (parts.size() != 2 || parts.last() != fingerprint)
      return result(false, QStringLiteral("stale_cursor"));
    bool ok = false;
    offset = parts.first().toInt(&ok);
    if (!ok || offset < 0 || offset > items.size())
      return result(false, QStringLiteral("invalid_cursor"));
  }
  QJsonArray page;
  for (int i = offset; i < items.size() && i < offset + pageSize; ++i)
    page.append(items.at(i));
  const bool hasMore = offset + pageSize < items.size();
  return result(true, QString(),
                QJsonObject{{QStringLiteral("views"), page},
                            {QStringLiteral("has_more"), hasMore},
                            {QStringLiteral("next_cursor"),
                             hasMore ? QJsonValue(QStringLiteral("%1:%2").arg(offset + pageSize).arg(fingerprint))
                                     : QJsonValue(QJsonValue::Null)},
                            {QStringLiteral("total_count"), int(items.size())},
                            {QStringLiteral("truncated"), dropped > 0}});
}

QJsonObject AgentWellDisplayAdapter::get(const QString &viewRef) {
  View *view = nullptr;
  const QJsonObject rejected = locate(viewRef, view, false);
  if (!view)
    return rejected;
  DataPreviewTabs::WellDisplayPage page;
  if (!m_preview.isNull())
    for (const DataPreviewTabs::WellDisplayPage &candidate : m_preview->wellDisplayPages())
      if (candidate.assetId == view->assetId && candidate.generation == view->generation)
        page = candidate;
  QJsonObject viewJson{{QStringLiteral("view_ref"), view->viewRef},
                       {QStringLiteral("generation"), double(view->generation)},
                       {QStringLiteral("state"), stateOf(*view)},
                       {QStringLiteral("asset_id"), view->assetId},
                       {QStringLiteral("version_id"), page.requestedVersionId},
                       {QStringLiteral("page_version_id"), page.pageVersionId},
                       {QStringLiteral("well_id"), page.wellId},
                       {QStringLiteral("well_name"), elide(page.wellName)},
                       {QStringLiteral("source_kind"), page.sourceKind},
                       {QStringLiteral("page_focused"), page.focused}};
  // 附属数据持久化状态：助手只读打开遇到坏 sidecar 且未修复时，本会话该面板的
  // 附属数据改动不会持久化——作为事实回报（不是错误，视图照常可用）。
  QString sidecarState = QStringLiteral("unknown");
  if (view->panel) {
    QString blockedReason;
    sidecarState = view->panel->agentSidecarWriteBlocked(&blockedReason)
                       ? QStringLiteral("read_only_corrupt")
                       : QStringLiteral("normal");
    const WellComposite::AgentMdCoverage coverage = view->panel->agentMdCoverage();
    const WellComposite::WellCompositeCanvas *canvas = view->panel->canvas();
    QJsonObject depth{{QStringLiteral("axis"), QStringLiteral("MD")},
                      {QStringLiteral("unit"), QStringLiteral("m")},
                      {QStringLiteral("display_unit"), view->panel->depthUnitFeet() ? QStringLiteral("ft") : QStringLiteral("m")},
                      {QStringLiteral("data_ready"), coverage.ok},
                      {QStringLiteral("data_top"), finiteOrNull(coverage.ok ? coverage.dataTop : qQNaN())},
                      {QStringLiteral("data_bottom"), finiteOrNull(coverage.ok ? coverage.dataBottom : qQNaN())},
                      {QStringLiteral("view_top"), finiteOrNull(coverage.viewTop)},
                      {QStringLiteral("view_bottom"), finiteOrNull(coverage.viewBottom)},
                      {QStringLiteral("visible_top"), finiteOrNull(canvas->visibleTopDepth())},
                      {QStringLiteral("visible_bottom"), finiteOrNull(canvas->visibleBottomDepth())}};
    if (!coverage.ok)
      depth.insert(QStringLiteral("reason"), coverage.reason);
    viewJson.insert(QStringLiteral("depth"), depth);
    QJsonArray tracks;
    int curveBudget = wd::kMaxCurvesPerView;
    bool curvesTruncated = false;
    const QList<std::shared_ptr<WellComposite::WellTrack>> list = canvas->tracks();
    for (int i = 0; i < list.size() && int(tracks.size()) < wd::kMaxTracksPerView; ++i)
      if (list.at(i))
        tracks.append(trackJson(*view, list.at(i), i, page.sources, true, &curveBudget,
                                &curvesTruncated));
    viewJson.insert(QStringLiteral("tracks"), tracks);
    viewJson.insert(QStringLiteral("tracks_truncated"), list.size() > wd::kMaxTracksPerView);
    viewJson.insert(QStringLiteral("curves_truncated"), curvesTruncated);
    viewJson.insert(QStringLiteral("overrides"),
                    QJsonObject{{QStringLiteral("count"), view->panel->agentOverrideCount()},
                                {QStringLiteral("depth_view"), view->panel->agentOwnsDepthView()}});
  } else
    viewJson.insert(QStringLiteral("detail"), pageFailureText(view->page));
  viewJson.insert(QStringLiteral("provenance"),
                  QJsonObject{{QStringLiteral("page_version_id"), page.pageVersionId},
                              {QStringLiteral("warnings"), toJsonArray(pageWarnings(view->page))},
                              {QStringLiteral("sidecar"), sidecarState}});
  QJsonObject facts;
  facts.insert(QStringLiteral("view"), viewJson);
  facts.insert(QStringLiteral("state_token"), tokenFor(*view));
  return result(true, QString(), facts);
}

// ---- 打开：观察真实装配终态 -------------------------------------------------

void AgentWellDisplayAdapter::resolvePending(const QString &assetId) {
  const auto it = m_pendingOpens.constFind(assetId);
  if (it == m_pendingOpens.constEnd())
    return;
  PendingOpen &pending = *it.value();
  if (pending.syncStatus.isEmpty())
    return; // 打开请求在途（异步 SHA 复验）
  syncViews();
  View *view = viewByAsset(assetId);
  bool ok = false;
  QString status = pending.syncStatus;
  QString code;
  bool pageOpen = !pending.page.isNull();
  // 聚焦是查询时刻的事实，对每种终态都如实回报（needs_user 把页带到前台后应为真）。
  bool pageFocused = false;
  if (!pending.page.isNull() && !m_preview.isNull())
    for (const DataPreviewTabs::WellDisplayPage &entry : m_preview->wellDisplayPages())
      if (entry.page == pending.page)
        pageFocused = entry.focused;
  QString detail = elide(sanitizeForModel(pending.syncDetail));
  QJsonObject facts{{QStringLiteral("asset_id"), assetId},
                    {QStringLiteral("version_id"), pending.versionId},
                    {QStringLiteral("well_id"), pending.wellId}};
  if (status == QLatin1String("opened")) {
    // 目标页已被另一代次/版本的页面顶替或关闭：旧结果不投到新页。
    if (!view || view->page.isNull() || view->page != pending.page) {
      status = QStringLiteral("cancelled");
      code = view ? QStringLiteral("view_superseded") : QStringLiteral("view_closed");
    } else {
      if (!m_preview.isNull())
        for (const DataPreviewTabs::WellDisplayPage &entry : m_preview->wellDisplayPages())
          if (entry.assetId == assetId && entry.generation == view->generation) {
            facts.insert(QStringLiteral("well_name"), elide(entry.wellName));
            facts.insert(QStringLiteral("source_kind"), entry.sourceKind);
          }
      if (!view->panel) {
        status = QStringLiteral("failed");
        code = QStringLiteral("view_load_failed");
        detail = pageFailureText(view->page);
      } else if (!view->panel->agentAssembled())
        return; // 仍在真实装配：继续等待（截止由编排层持有）
      else if (!view->panel->agentMdCoverage().ok) {
        status = QStringLiteral("failed");
        code = QStringLiteral("no_md_curves");
      } else {
        ok = true;
        status = QStringLiteral("ready");
        facts.insert(QStringLiteral("view_ref"), view->viewRef);
        facts.insert(QStringLiteral("generation"), double(view->generation));
      }
    }
  } else
    code = status == QLatin1String("needs_user") ? QStringLiteral("unsaved_edits_require_user")
            : status == QLatin1String("unsupported") ? QStringLiteral("unsupported_well_log_source")
            : status == QLatin1String("cancelled")
                ? (pending.syncCode.isEmpty() ? QStringLiteral("view_closed") : pending.syncCode)
                : QStringLiteral("view_open_failed");
  facts.insert(QStringLiteral("status"), status);
  facts.insert(QStringLiteral("data_state"), ok ? QStringLiteral("ready") : status);
  facts.insert(QStringLiteral("page_open"), pageOpen);
  facts.insert(QStringLiteral("page_focused"), pageFocused);
  facts.insert(QStringLiteral("detail"), detail);
  facts.insert(QStringLiteral("warnings"), toJsonArray(pageWarnings(pending.page)));
  const Access::Completion done = pending.done;
  delete it.value();
  m_pendingOpens.erase(it);
  if (done)
    done(result(ok, code, facts));
}

QJsonObject AgentWellDisplayAdapter::open(const QString &assetId, const QString &versionId,
                                          const QString &wellId, const Completion &done) {
  if (m_preview.isNull()) {
    if (done)
      done(result(false, QStringLiteral("well_display_provider_unavailable"),
                  {{QStringLiteral("status"), QStringLiteral("failed")},
                   {QStringLiteral("page_open"), false}}));
    return {};
  }
  // 同资产已有挂起观察：新的打开顶替旧观察（旧回调一次终态，不产生第二终态）。
  if (PendingOpen *old = m_pendingOpens.take(assetId)) {
    const Access::Completion superseded = old->done;
    delete old;
    if (superseded)
      superseded(result(false, QStringLiteral("view_superseded"),
                        {{QStringLiteral("status"), QStringLiteral("cancelled")},
                         {QStringLiteral("asset_id"), assetId}}));
  }
  // 旧的在途打开（异步 SHA 复验）不得再落到页面上：先在标签侧作废，再发起本次打开。
  m_preview->cancelWellDisplayOpen(assetId);
  auto *pending = new PendingOpen;
  pending->versionId = versionId;
  pending->wellId = wellId;
  pending->serial = ++m_openSerial;
  pending->done = done;
  m_pendingOpens.insert(assetId, pending);
  const QPointer<AgentWellDisplayAdapter> guard(this);
  const quint64 serial = pending->serial;
  // 先挂观察再启动：覆盖无任务服务的同步完成路径与异步装配两条路。
  m_preview->openCurveViewAsync(
      assetId, versionId, wellId,
      [this, guard, assetId, serial](const DataPreviewTabs::WellDisplayOpenFacts &facts) {
        if (!guard)
          return;
        const auto it = m_pendingOpens.find(assetId);
        if (it == m_pendingOpens.end() || it.value()->serial != serial)
          return; // 已被更新的打开顶替
        PendingOpen &target = *it.value();
        target.syncStatus = facts.status;
        target.syncCode = facts.code;
        target.syncDetail = facts.detail;
        target.page = facts.page;
        resolvePending(assetId);
      });
  if (guard)
    resolvePending(assetId);
  return {};
}

void AgentWellDisplayAdapter::cancelOpen() {
  // 编排层作废：标签侧的异步复验回调不再动作；挂起表直接清空（编排层不再期待回执，
  // 晚到的装配事实由后续显式 list/get 回报）。
  if (!m_preview.isNull())
    for (auto it = m_pendingOpens.constBegin(); it != m_pendingOpens.constEnd(); ++it)
      m_preview->cancelWellDisplayOpen(it.key());
  qDeleteAll(m_pendingOpens);
  m_pendingOpens.clear();
}

// ---- 修改：先解析全部句柄，再整体委托面板 typed 应用 -----------------------

QJsonObject AgentWellDisplayAdapter::setTracks(const QString &viewRef, const QString &stateToken,
                                               const QJsonArray &patches) {
  View *view = nullptr;
  const QJsonObject rejected = locate(viewRef, view, true);
  if (!view)
    return rejected;
  if (stateToken != tokenFor(*view))
    return result(false, QStringLiteral("stale_state_token"));
  const QList<std::shared_ptr<WellComposite::WellTrack>> tracks = view->panel->canvas()->tracks();
  QVector<WellComposite::AgentTrackPatchApply> applies;
  QStringList refs;
  for (const QJsonValue &value : patches) {
    const QJsonObject patch = value.toObject();
    std::shared_ptr<WellComposite::WellTrack> track;
    const QString trackRef = patch.value(QStringLiteral("track_ref")).toString();
    for (const auto &entry : view->trackRefs)
      if (entry.second == trackRef)
        track = entry.first.lock();
    bool alive = false;
    for (const auto &candidate : tracks)
      alive = alive || (candidate && candidate.get() == track.get());
    if (!track || !alive)
      return result(false, QStringLiteral("unknown_track_ref"),
                    {{QStringLiteral("field"), QStringLiteral("tracks.track_ref")}});
    WellComposite::AgentTrackPatchApply apply;
    apply.track = track.get();
    if (patch.contains(QStringLiteral("width")))
      apply.patch.width = patch.value(QStringLiteral("width")).toDouble();
    if (patch.contains(QStringLiteral("visible")))
      apply.patch.visible = patch.value(QStringLiteral("visible")).toBool();
    if (patch.contains(QStringLiteral("show_grid")))
      apply.patch.showGrid = patch.value(QStringLiteral("show_grid")).toBool();
    if (patch.contains(QStringLiteral("grid_density")))
      apply.patch.gridDensity = patch.value(QStringLiteral("grid_density")).toInt();
    if (patch.contains(QStringLiteral("order")))
      apply.patch.order = patch.value(QStringLiteral("order")).toInt();
    applies.append(apply);
    refs.append(trackRef);
  }
  const QPointer<AgentWellDisplayAdapter> guard(this);
  QVector<WellComposite::AgentTrackPatch> changed;
  QString code, field;
  const bool applied =
      view->panel->agentApplyTrackPatches(applies, &changed, &code, &field);
  if (!guard)
    return {};
  View *after = viewByRef(viewRef);
  if (!after || !after->panel)
    return result(false, QStringLiteral("stale_view_ref"));
  if (!applied)
    return result(false, code, {{QStringLiteral("field"), field}});
  QJsonArray readback;
  QStringList changedFields;
  const QList<std::shared_ptr<WellComposite::WellTrack>> current = after->panel->canvas()->tracks();
  for (int i = 0; i < applies.size(); ++i) {
    int index = -1;
    for (int k = 0; k < current.size() && index < 0; ++k)
      if (current.at(k) && current.at(k).get() == applies.at(i).track)
        index = k;
    if (index < 0)
      continue;
    const QJsonObject track = trackJson(*after, current.at(index), index, {}, false, nullptr, nullptr);
    readback.append(track);
    const WellComposite::AgentTrackPatch &touched = changed.value(i);
    if (touched.width)
      changedFields.append(refs.at(i) + QStringLiteral(".width"));
    if (touched.visible)
      changedFields.append(refs.at(i) + QStringLiteral(".visible"));
    if (touched.showGrid || touched.gridDensity)
      changedFields.append(refs.at(i) + QStringLiteral(".grid"));
    if (touched.order)
      changedFields.append(refs.at(i) + QStringLiteral(".order"));
  }
  return result(true, QString(),
                QJsonObject{{QStringLiteral("status"), QStringLiteral("applied")},
                            {QStringLiteral("changed"), toJsonArray(changedFields)},
                            {QStringLiteral("readback"), QJsonObject{{QStringLiteral("tracks"), readback}}},
                            {QStringLiteral("state_token"), tokenFor(*after)}});
}

QJsonObject AgentWellDisplayAdapter::setCurveDisplay(const QString &viewRef,
                                                     const QString &trackRef,
                                                     const QString &curveRef,
                                                     const QString &stateToken,
                                                     const QJsonObject &display) {
  View *view = nullptr;
  const QJsonObject rejected = locate(viewRef, view, true);
  if (!view)
    return rejected;
  if (stateToken != tokenFor(*view))
    return result(false, QStringLiteral("stale_state_token"));
  std::shared_ptr<WellComposite::WellTrack> track;
  for (const auto &entry : view->trackRefs)
    if (entry.second == trackRef)
      track = entry.first.lock();
  auto *curveTrack = dynamic_cast<WellComposite::CurveTrack *>(track.get());
  bool alive = false;
  for (const auto &candidate : view->panel->canvas()->tracks())
    alive = alive || (candidate && candidate.get() == track.get());
  if (!curveTrack || !alive)
    return result(false, QStringLiteral("unknown_track_ref"));
  // 曲线句柄按指纹解析：同名曲线只指向签发时的那一条。
  int curveIndex = -1;
  for (auto it = view->curveRefs.constBegin(); it != view->curveRefs.constEnd() && curveIndex < 0; ++it) {
    if (it.key().trackRef != trackRef || it.value() != curveRef)
      continue;
    const QVector<WellComposite::CurveData> curves = curveTrack->curves();
    for (int i = 0; i < curves.size(); ++i)
      if (curves.at(i).name == it.key().name && curves.at(i).modelSourceId == it.key().modelSourceId &&
          curves.at(i).modelLogSetId == it.key().modelLogSetId &&
          int(curves.at(i).depths.size()) == it.key().sampleCount)
        curveIndex = i;
  }
  if (curveIndex < 0)
    return result(false, QStringLiteral("unknown_curve_ref"));
  WellComposite::AgentCurveDisplayPatch patch;
  if (display.contains(QStringLiteral("scale_min")))
    patch.scaleMin = display.value(QStringLiteral("scale_min")).toDouble();
  if (display.contains(QStringLiteral("scale_max")))
    patch.scaleMax = display.value(QStringLiteral("scale_max")).toDouble();
  if (display.contains(QStringLiteral("logarithmic")))
    patch.logarithmic = display.value(QStringLiteral("logarithmic")).toBool();
  if (display.contains(QStringLiteral("color")))
    patch.color = QColor(display.value(QStringLiteral("color")).toString());
  if (display.contains(QStringLiteral("line_style")))
    patch.lineStyle = lineStyleFrom(display.value(QStringLiteral("line_style")).toString());
  if (display.contains(QStringLiteral("line_width")))
    patch.lineWidth = float(display.value(QStringLiteral("line_width")).toDouble());
  const QPointer<AgentWellDisplayAdapter> guard(this);
  QStringList changed;
  QString code;
  const bool applied = view->panel->agentApplyCurveDisplay(track.get(), curveIndex, patch, &changed, &code);
  if (!guard)
    return {};
  View *after = viewByRef(viewRef);
  if (!after || !after->panel)
    return result(false, QStringLiteral("stale_view_ref"));
  if (!applied)
    return result(false, code);
  return result(true, QString(),
                QJsonObject{{QStringLiteral("status"), QStringLiteral("applied")},
                            {QStringLiteral("changed"), toJsonArray(changed)},
                            {QStringLiteral("readback"),
                             QJsonObject{{QStringLiteral("curve"),
                                          curveJson(*after, trackRef, curveTrack, curveIndex, {})}}},
                            {QStringLiteral("state_token"), tokenFor(*after)}});
}

QJsonObject AgentWellDisplayAdapter::setDepthView(const QString &viewRef,
                                                  const QString &stateToken,
                                                  const QJsonObject &request) {
  View *view = nullptr;
  const QJsonObject rejected = locate(viewRef, view, true);
  if (!view)
    return rejected;
  if (stateToken != tokenFor(*view))
    return result(false, QStringLiteral("stale_state_token"));
  const bool fit = request.value(QStringLiteral("mode")).toString() == QLatin1String("fit");
  const double scale =
      request.value(QStringLiteral("unit")).toString() == QLatin1String("ft") ? kFeetToMetres : 1.0;
  WellComposite::AgentDepthViewRequest depth;
  depth.fit = fit;
  depth.top = request.value(QStringLiteral("top")).toDouble() * scale;
  depth.bottom = request.value(QStringLiteral("bottom")).toDouble() * scale;
  if (request.contains(QStringLiteral("display_unit")))
    depth.displayFeet = request.value(QStringLiteral("display_unit")).toString() == QLatin1String("ft");
  const QPointer<AgentWellDisplayAdapter> guard(this);
  WellComposite::AgentDepthView actual;
  QString code;
  const bool applied = view->panel->agentApplyDepthView(depth, &actual, &code);
  if (!guard)
    return {};
  View *after = viewByRef(viewRef);
  if (!after || !after->panel)
    return result(false, QStringLiteral("stale_view_ref"));
  if (!applied)
    return result(false, code);
  const QString unitOut = actual.feet ? QStringLiteral("ft") : QStringLiteral("m");
  return result(true, QString(),
                QJsonObject{{QStringLiteral("mode"), fit ? QStringLiteral("fit") : QStringLiteral("window")},
                            {QStringLiteral("requested"),
                             QJsonObject{{QStringLiteral("top"), finiteOrNull(depth.top)},
                                         {QStringLiteral("bottom"), finiteOrNull(depth.bottom)},
                                         {QStringLiteral("unit"), QStringLiteral("m")}}},
                            {QStringLiteral("actual"),
                             QJsonObject{{QStringLiteral("top"), finiteOrNull(actual.top)},
                                         {QStringLiteral("bottom"), finiteOrNull(actual.bottom)},
                                         {QStringLiteral("unit"), QStringLiteral("m")},
                                         {QStringLiteral("display_unit"), unitOut}}},
                            {QStringLiteral("clamped"), actual.clamped},
                            {QStringLiteral("clamp_reason"), actual.clampReason},
                            {QStringLiteral("viewport_ready"), actual.viewportReady},
                            {QStringLiteral("state_token"), tokenFor(*after)}});
}

QJsonObject AgentWellDisplayAdapter::clearOverrides(const QString &viewRef,
                                                    const QString &stateToken) {
  View *view = nullptr;
  const QJsonObject rejected = locate(viewRef, view, false);
  if (!view)
    return rejected;
  if (stateToken != tokenFor(*view))
    return result(false, QStringLiteral("stale_state_token"));
  const QPointer<AgentWellDisplayAdapter> guard(this);
  WellComposite::AgentClearReport report;
  view->panel->agentClearOverrides(&report);
  if (!guard)
    return {};
  View *after = viewByRef(viewRef);
  if (!after || !after->panel)
    return result(false, QStringLiteral("stale_view_ref"));
  const bool any = !report.trackFields.isEmpty() || !report.curveFields.isEmpty() || report.order ||
                   report.depthView;
  return result(true, QString(),
                QJsonObject{{QStringLiteral("status"),
                             any ? QStringLiteral("cleared") : QStringLiteral("no_change")},
                            {QStringLiteral("cleared"),
                             QJsonObject{{QStringLiteral("track_fields"), toJsonArray(report.trackFields)},
                                         {QStringLiteral("curve_fields"), toJsonArray(report.curveFields)},
                                         {QStringLiteral("order"), report.order},
                                         {QStringLiteral("depth_view"), report.depthView}}},
                            {QStringLiteral("taken_over"), report.takenOver},
                            {QStringLiteral("state_token"), tokenFor(*after)}});
}
