// 层：测试壳
// tst_k2_well_display_views — K2：受管 LAS 文件预览路径的端到端视图验收（任务书
// W2–W5、W7–W9、W11 的视图侧行）。
//
// 真实 DataPreviewTabs + 主干导入的受管 LAS（testdata/project_area/A1.Las，已决
// 到井 A1）+ 真实 WellCompositePanel/Canvas + 生产适配器 AgentWellDisplayAdapter +
// 生产编排器 AgentWellDisplay。没有任何测试注入的句柄/路径/伪造回包：
// view_ref/track_ref/curve_ref/state_token 全部取自工具回执。
//
// 覆盖：list/get 不建页；open→get→轨道/曲线/测深修改→stale token→用户原生手改
// 接管→清除→关闭重开（持久基底不被临时显示污染、旧句柄失效、新代次）；用户先
// 打开的视图可发现可复用；目标错配在任何页面动作前拒绝；外链 SHA 失配只读打开
// 不写 Catalog；切版本遇未保存解释编辑交还用户；非 MD 轴/截断文件如实报告；
// 兄弟来源并集逐曲线区分；异步两段式的截止 pending、迟到完成与关闭收口。
#include "../support/paleo_qtest_qgis_main.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

#include "../k2_well_display_fixture.h"
#include "ui/wellcomposite/editsession.h"

using WellComposite::WellCompositeStore;
#include "qgis/qgisruntime.h"
#include "ui/wellcomposite/wellcompositestore.h"

using namespace k2_fixture;

namespace {

const QString kList = QString::fromLatin1(wd::kViewListTool);
const QString kGet = QString::fromLatin1(wd::kViewGetTool);
const QString kSetTracks = QString::fromLatin1(wd::kSetTracksTool);
const QString kSetCurve = QString::fromLatin1(wd::kSetCurveDisplayTool);
const QString kSetDepth = QString::fromLatin1(wd::kSetDepthViewTool);
const QString kClear = QString::fromLatin1(wd::kClearOverridesTool);

QString json(const QJsonObject &object) {
  return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QJsonObject viewOf(const Outcome &outcome) {
  return outcome.payload().value(QStringLiteral("view")).toObject();
}

QJsonObject trackByCurve(const QJsonObject &view, const QString &curve) {
  for (const QJsonValue &value : view.value(QStringLiteral("tracks")).toArray()) {
    const QJsonObject track = value.toObject();
    for (const QJsonValue &curveValue : track.value(QStringLiteral("curves")).toArray())
      if (curveValue.toObject().value(QStringLiteral("name")).toString() == curve)
        return track;
  }
  return QJsonObject();
}

QJsonObject curveOf(const QJsonObject &track, const QString &name) {
  for (const QJsonValue &value : track.value(QStringLiteral("curves")).toArray())
    if (value.toObject().value(QStringLiteral("name")).toString() == name)
      return value.toObject();
  return QJsonObject();
}

QJsonObject viewEntry(const Outcome &list, const QString &asset) {
  for (const QJsonValue &value : list.payload().value(QStringLiteral("views")).toArray())
    if (value.toObject().value(QStringLiteral("asset_id")).toString() == asset)
      return value.toObject();
  return QJsonObject();
}

QJsonObject base(const QString &viewRef, const QString &token) {
  return {{QStringLiteral("view_ref"), viewRef}, {QStringLiteral("state_token"), token}};
}

// 清掉本测试进程 QSettings 区里「default/<井名>」的会话道配置（Windows 原生格式
// 走注册表，键随测试可执行文件名隔离）：进入用例前清一次（不继承上次运行的
// 残留），离开时再清一次。
struct SessionGuard
{
  QString well;
  explicit SessionGuard(const QString &name) : well(name) {
    WellCompositeStore::clearSessionTracks(QStringLiteral("default"), well);
  }
  ~SessionGuard() { WellCompositeStore::clearSessionTracks(QStringLiteral("default"), well); }
};

// 等待某资产的视图进入指定状态（异步两段式装配）。
bool waitState(ViewsFixture &fixture, const QString &asset, const QString &state, int timeoutMs) {
  for (int elapsed = 0; elapsed < timeoutMs; elapsed += 50) {
    const Outcome list = fixture.call(kList, {});
    if (list.ok() && viewEntry(list, asset).value(QStringLiteral("state")).toString() == state)
      return true;
    QTest::qWait(50);
  }
  return false;
}

} // namespace

class TestK2WellDisplayViews : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase() {
    QVERIFY(qgetenv("QT_QPA_PLATFORM").isEmpty() || qgetenv("QT_QPA_PLATFORM") == "offscreen");
  }

  void listAndGetNeverOpenPages();
  void openGetAdjustUserTakeoverClearCloseReopen();
  void userOpenedViewIsReusableWithoutRebuild();
  void openRejectsMismatchedTargetsBeforeAnyPage();
  void shaMismatchReadOnlyOpenNeverWritesCatalog();
  void versionSwitchWithUnsavedEditsNeedsUser();
  void nonMdAxisAndTruncatedBodyReportRealFacts();
  void siblingSourcesAreDistinguishedPerCurve();
  void asyncDeadlinePendingLateReadyAndCloseCancels();
  void asyncShaWindowRechecksPageFacts();
  void modelTextNeverCarriesHostPaths();
};

void TestK2WellDisplayViews::listAndGetNeverOpenPages()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  DataPreviewTabs *preview = fixture.preview();
  const Outcome list = fixture.call(kList, {});
  QVERIFY2(list.ok(), qPrintable(json(list.payload())));
  QCOMPARE(list.payload().value(QStringLiteral("contract")).toString(), QLatin1String(wd::kContract));
  QCOMPARE(list.payload().value(QStringLiteral("views")).toArray().size(), 0);
  QCOMPARE(list.payload().value(QStringLiteral("total_count")).toInt(), 0);
  QCOMPARE(list.payload().value(QStringLiteral("has_more")).toBool(), false);
  QVERIFY(list.payload().value(QStringLiteral("next_cursor")).isNull());
  QCOMPARE(preview->tabCount(), 0);

  // 未打开/伪造句柄的 get 与修改：如实不可用，不自动打开或聚焦。
  const QString forged = QStringLiteral("wv-0123456789abcdef01234567");
  Outcome outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), forged}});
  QVERIFY(outcome.delivered() && !outcome.ok());
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));
  outcome = fixture.call(kSetDepth, {{QStringLiteral("view_ref"), forged},
                                     {QStringLiteral("state_token"), QString(32, QLatin1Char('a'))},
                                     {QStringLiteral("mode"), QStringLiteral("fit")}});
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), forged},
                                      {QStringLiteral("state_token"), QString(32, QLatin1Char('a'))},
                                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                          {QStringLiteral("track_ref"), QStringLiteral("tk-0123456789abcdef01234567")},
                                          {QStringLiteral("width"), 200.0}}}}});
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));
  outcome = fixture.call(kClear, {{QStringLiteral("view_ref"), forged},
                                  {QStringLiteral("state_token"), QString(32, QLatin1Char('a'))}});
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));
  // 形状非法的句柄在合同层即被拒。
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), QStringLiteral("wv-not-a-handle")}});
  QCOMPARE(outcome.code(), QStringLiteral("invalid_view_ref"));
  QCOMPARE(preview->tabCount(), 0);
}

void TestK2WellDisplayViews::openGetAdjustUserTakeoverClearCloseReopen()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  DataPreviewTabs *preview = fixture.preview();
  const QString sessionWell = fixture.wellName(fixture.ids.las);
  SessionGuard sessionGuard(sessionWell);

  // ---- 打开：真实装配完成后才 ready，返回本代次的 view_ref ----
  const Outcome opened = fixture.openView(fixture.ids.las);
  QVERIFY2(opened.ok(), qPrintable(json(opened.payload())));
  QCOMPARE(opened.status(), QStringLiteral("ready"));
  const QString viewRef = opened.payload().value(QStringLiteral("view_ref")).toString();
  QCOMPARE(viewRef.size(), 3 + wd::kHandleHexLength);
  QVERIFY(viewRef.startsWith(QStringLiteral("wv-")));
  QCOMPARE(opened.payload().value(QStringLiteral("asset_id")).toString(), fixture.ids.las);
  QCOMPARE(opened.payload().value(QStringLiteral("version_id")).toString(), fixture.version(fixture.ids.las));
  QCOMPARE(opened.payload().value(QStringLiteral("well_id")).toString(), fixture.soleWell(fixture.ids.las));
  QCOMPARE(opened.payload().value(QStringLiteral("source_kind")).toString(), QStringLiteral("file_las"));
  QCOMPARE(opened.payload().value(QStringLiteral("page_open")).toBool(), true);
  QCOMPARE(opened.payload().value(QStringLiteral("page_focused")).toBool(), true);
  QVERIFY(opened.payload().value(QStringLiteral("generation")).toInt() >= 1);
  const int oldGeneration = opened.payload().value(QStringLiteral("generation")).toInt();
  QCOMPARE(preview->tabCount(), 1);

  // ---- get：轨道/曲线句柄、真实 MD 覆盖、来源 ----
  Outcome outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  const QString token0 = outcome.payload().value(QStringLiteral("state_token")).toString();
  QCOMPARE(token0.size(), wd::kStateTokenHexLength);
  QJsonObject view = viewOf(outcome);
  QCOMPARE(view.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
  QCOMPARE(view.value(QStringLiteral("page_version_id")).toString(), fixture.version(fixture.ids.las));
  const QJsonObject depth = view.value(QStringLiteral("depth")).toObject();
  QCOMPARE(depth.value(QStringLiteral("axis")).toString(), QStringLiteral("MD"));
  QCOMPARE(depth.value(QStringLiteral("unit")).toString(), QStringLiteral("m"));
  QVERIFY(depth.value(QStringLiteral("data_ready")).toBool());
  QVERIFY2(std::abs(depth.value(QStringLiteral("data_top")).toDouble() - 252.575) < 0.01,
           qPrintable(json(depth))); // 首行真实样本（LAS STRT .m）
  // 末行真实样本：夹具 LAS 头注写 STOP=2200.075，数据体却只有 2000 行——覆盖
  // 取自实际样本，不采信头注。
  QVERIFY2(std::abs(depth.value(QStringLiteral("data_bottom")).toDouble() - 502.45) < 0.01,
           qPrintable(json(depth)));
  const double baseVisibleTop = depth.value(QStringLiteral("visible_top")).toDouble();
  const double baseVisibleBottom = depth.value(QStringLiteral("visible_bottom")).toDouble();
  const QJsonArray tracks = view.value(QStringLiteral("tracks")).toArray();
  QVERIFY(tracks.size() >= 3);
  QSet<QString> trackRefs;
  bool sawProtected = false;
  for (const QJsonValue &value : tracks) {
    const QJsonObject track = value.toObject();
    QVERIFY(!trackRefs.contains(track.value(QStringLiteral("track_ref")).toString())); // 同标题道句柄仍唯一
    trackRefs.insert(track.value(QStringLiteral("track_ref")).toString());
    if (!track.value(QStringLiteral("configurable")).toBool()) {
      sawProtected = true; // 深度标尺道等保留在状态里并给出原因
      QVERIFY(!track.value(QStringLiteral("reason")).toString().isEmpty());
    }
  }
  QVERIFY(sawProtected);
  QVERIFY(!view.value(QStringLiteral("tracks_truncated")).toBool());
  QVERIFY(!view.value(QStringLiteral("curves_truncated")).toBool()); // 曲线回执有界（未截断如实标记）
  QJsonObject grTrack = trackByCurve(view, QStringLiteral("GR"));
  QJsonObject denTrack = trackByCurve(view, QStringLiteral("DEN"));
  QVERIFY2(!grTrack.isEmpty() && !denTrack.isEmpty(), qPrintable(json(view)));
  QVERIFY(grTrack.value(QStringLiteral("configurable")).toBool());
  const QJsonObject gr = curveOf(grTrack, QStringLiteral("GR"));
  QVERIFY(gr.value(QStringLiteral("curve_ref")).toString().startsWith(QStringLiteral("cv-")));
  QCOMPARE(gr.value(QStringLiteral("unit")).toString(), QString()); // 夹具 ~C 行未声明单位：如实为空，不补猜
  QCOMPARE(gr.value(QStringLiteral("source")).toObject().value(QStringLiteral("kind")).toString(),
           QStringLiteral("file"));
  QCOMPARE(gr.value(QStringLiteral("source")).toObject().value(QStringLiteral("source_version_id")).toString(),
           fixture.version(fixture.ids.las));
  QVERIFY(gr.value(QStringLiteral("data_max")).isDouble());
  const QString grTrackRef = grTrack.value(QStringLiteral("track_ref")).toString();
  const QString denTrackRef = denTrack.value(QStringLiteral("track_ref")).toString();
  const QString grRef = gr.value(QStringLiteral("curve_ref")).toString();
  const double grBaseMax = gr.value(QStringLiteral("scale_max")).toDouble();
  const int grIndex0 = grTrack.value(QStringLiteral("index")).toInt();
  const int denIndex0 = denTrack.value(QStringLiteral("index")).toInt();
  QVERIFY(!gr.value(QStringLiteral("line_style")).toString().isEmpty());

  // ---- set_tracks：宽度 + 有限顺序（目标道互换槽位，其余道不动）----
  outcome = fixture.call(kSetTracks,
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("state_token"), token0},
                          {QStringLiteral("tracks"), QJsonArray{
                              QJsonObject{{QStringLiteral("track_ref"), grTrackRef},
                                          {QStringLiteral("width"), 234.0},
                                          {QStringLiteral("order"), 2}},
                              QJsonObject{{QStringLiteral("track_ref"), denTrackRef},
                                          {QStringLiteral("order"), 1}}}}});
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  QCOMPARE(outcome.status(), QStringLiteral("applied"));
  const QJsonArray changed = outcome.payload().value(QStringLiteral("changed")).toArray();
  QVERIFY(changed.contains(grTrackRef + QStringLiteral(".width")));
  QVERIFY(changed.contains(denTrackRef + QStringLiteral(".order")));
  const QString token1 = outcome.payload().value(QStringLiteral("state_token")).toString();
  QVERIFY(token1 != token0);
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  grTrack = trackByCurve(view, QStringLiteral("GR"));
  denTrack = trackByCurve(view, QStringLiteral("DEN"));
  QCOMPARE(grTrack.value(QStringLiteral("width")).toDouble(), 234.0);
  const int grIndex1 = grTrack.value(QStringLiteral("index")).toInt();
  const int denIndex1 = denTrack.value(QStringLiteral("index")).toInt();
  QVERIFY(denIndex1 < grIndex1);
  QCOMPARE(qMin(grIndex1, denIndex1), qMin(grIndex0, denIndex0));
  QCOMPARE(qMax(grIndex1, denIndex1), qMax(grIndex0, denIndex0));
  // 排序后原 track_ref 仍指向各自实例：只改 DEN 道宽度，GR 道不受影响。
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef},
                                     {QStringLiteral("state_token"), token1},
                                     {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                         {QStringLiteral("track_ref"), denTrackRef},
                                         {QStringLiteral("width"), 208.0}}}}});
  QVERIFY(outcome.ok());
  const QString token2 = outcome.payload().value(QStringLiteral("state_token")).toString();
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  QCOMPARE(trackByCurve(view, QStringLiteral("DEN")).value(QStringLiteral("width")).toDouble(), 208.0);
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 234.0);

  // ---- set_curve_display：量程，真实回读 ----
  outcome = fixture.call(kSetCurve, {{QStringLiteral("view_ref"), viewRef},
                                     {QStringLiteral("track_ref"), grTrackRef},
                                     {QStringLiteral("curve_ref"), grRef},
                                     {QStringLiteral("state_token"), token2},
                                     {QStringLiteral("scale_min"), 0.0},
                                     {QStringLiteral("scale_max"), 150.0}});
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  QVERIFY(outcome.payload().value(QStringLiteral("changed")).toArray().contains(QStringLiteral("scale_max")));
  QCOMPARE(outcome.payload().value(QStringLiteral("readback")).toObject()
               .value(QStringLiteral("curve")).toObject()
               .value(QStringLiteral("scale_max")).toDouble(),
           150.0);
  const QString token3 = outcome.payload().value(QStringLiteral("state_token")).toString();

  // ---- set_depth_view：显式 MD 窗口（米，落在真实数据范围内），真实回读 ----
  outcome = fixture.call(kSetDepth, {{QStringLiteral("view_ref"), viewRef},
                                     {QStringLiteral("state_token"), token3},
                                     {QStringLiteral("mode"), QStringLiteral("window")},
                                     {QStringLiteral("top"), 300.0},
                                     {QStringLiteral("bottom"), 400.0}});
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  QCOMPARE(outcome.payload().value(QStringLiteral("clamped")).toBool(), false);
  QVERIFY(outcome.payload().value(QStringLiteral("viewport_ready")).toBool());
  QVERIFY(std::abs(outcome.payload().value(QStringLiteral("actual")).toObject().value(QStringLiteral("top")).toDouble() - 300.0) < 1e-6);
  QVERIFY(std::abs(outcome.payload().value(QStringLiteral("actual")).toObject().value(QStringLiteral("bottom")).toDouble() - 400.0) < 1e-6);
  const QString token4 = outcome.payload().value(QStringLiteral("state_token")).toString();
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  // GR width / order / DEN width / scale_min / scale_max / depth
  QCOMPARE(view.value(QStringLiteral("overrides")).toObject().value(QStringLiteral("count")).toInt(), 6);
  QVERIFY(view.value(QStringLiteral("overrides")).toObject().value(QStringLiteral("depth_view")).toBool());
  QVERIFY(std::abs(view.value(QStringLiteral("depth")).toObject().value(QStringLiteral("visible_top")).toDouble() - 300.0) < 1e-6);

  // ---- stale token：零显示变更 ----
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef},
                                      {QStringLiteral("state_token"), token0},
                                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                          {QStringLiteral("track_ref"), grTrackRef},
                                          {QStringLiteral("width"), 999.0}}}}});
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.code(), QStringLiteral("stale_state_token"));
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 234.0);
  // 伪造 token / 伪造曲线句柄：同样拒绝且不改动显示。
  outcome = fixture.call(kSetCurve, {{QStringLiteral("view_ref"), viewRef},
                                     {QStringLiteral("track_ref"), grTrackRef},
                                     {QStringLiteral("curve_ref"), QStringLiteral("cv-0123456789abcdef01234567")},
                                     {QStringLiteral("state_token"), token4},
                                     {QStringLiteral("scale_min"), 1.0}});
  QCOMPARE(outcome.code(), QStringLiteral("unknown_curve_ref"));
  // 跨视图/越界的修改预检：重复轨道引用整体拒绝。
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef},
                                      {QStringLiteral("state_token"), token4},
                                      {QStringLiteral("tracks"), QJsonArray{
                                          QJsonObject{{QStringLiteral("track_ref"), grTrackRef},
                                                      {QStringLiteral("width"), 201.0}},
                                          QJsonObject{{QStringLiteral("track_ref"), grTrackRef},
                                                      {QStringLiteral("width"), 202.0}}}}});
  QCOMPARE(outcome.code(), QStringLiteral("duplicate_track_ref"));
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 234.0);

  // ---- 用户在原生界面手改同一道宽度：只移交 width，旧 token 失效 ----
  WellComposite::WellCompositePanel *panel = fixture.panelOf(fixture.ids.las);
  QVERIFY(panel);
  const int grIndex = trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("index")).toInt();
  panel->canvas()->tracks().at(grIndex)->setWidth(250.0);
  emit panel->canvas()->trackWidthChanged(grIndex);
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY(outcome.ok());
  QVERIFY(outcome.payload().value(QStringLiteral("state_token")).toString() != token4);
  view = viewOf(outcome);
  const QString token5 = outcome.payload().value(QStringLiteral("state_token")).toString();
  const QJsonObject grTrackNow = trackByCurve(view, QStringLiteral("GR"));
  QCOMPARE(grTrackNow.value(QStringLiteral("width")).toDouble(), 250.0);
  QVERIFY(!grTrackNow.value(QStringLiteral("agent_fields")).toArray().contains(QStringLiteral("width")));
  // 旧 token 的修改零变更。
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef},
                                      {QStringLiteral("state_token"), token4},
                                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                          {QStringLiteral("track_ref"), denTrackRef},
                                          {QStringLiteral("width"), 300.0}}}}});
  QCOMPARE(outcome.code(), QStringLiteral("stale_state_token"));

  // ---- 清除：只撤仍归助手所有的覆盖，用户值保留 ----
  outcome = fixture.call(kClear, {{QStringLiteral("view_ref"), viewRef},
                                  {QStringLiteral("state_token"), token5}});
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  QCOMPARE(outcome.status(), QStringLiteral("cleared"));
  QCOMPARE(outcome.payload().value(QStringLiteral("taken_over")).toInt(), 1);
  QVERIFY(outcome.payload().value(QStringLiteral("cleared")).toObject().value(QStringLiteral("depth_view")).toBool());
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 250.0); // 用户值
  QCOMPARE(curveOf(trackByCurve(view, QStringLiteral("GR")), QStringLiteral("GR")).value(QStringLiteral("scale_max")).toDouble(), grBaseMax);
  QCOMPARE(trackByCurve(view, QStringLiteral("DEN")).value(QStringLiteral("index")).toInt(), denIndex0); // 基底顺序
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("index")).toInt(), grIndex0);
  QVERIFY(std::abs(view.value(QStringLiteral("depth")).toObject().value(QStringLiteral("visible_top")).toDouble() - baseVisibleTop) < 1e-6);
  QVERIFY(std::abs(view.value(QStringLiteral("depth")).toObject().value(QStringLiteral("visible_bottom")).toDouble() - baseVisibleBottom) < 1e-6);
  QCOMPARE(view.value(QStringLiteral("overrides")).toObject().value(QStringLiteral("count")).toInt(), 0);
  const QString token6 = outcome.payload().value(QStringLiteral("state_token")).toString();

  // ---- 持久基底：会话道配置里是用户宽度与用户量程，不含助手的临时值 ----
  const QList<WellComposite::TrackSpec> specs =
      WellCompositeStore::loadSessionTracks(QStringLiteral("default"), sessionWell);
  const WellComposite::TrackSpec grSpec = [&specs] {
    for (const WellComposite::TrackSpec &spec : specs)
      if (spec.curveNames().contains(QStringLiteral("GR")))
        return spec;
    return WellComposite::TrackSpec();
  }();
  QVERIFY(!grSpec.isNull());
  QCOMPARE(grSpec.width, 250.0);
  QCOMPARE(grSpec.curveOverrides().value(QStringLiteral("GR")).toMap().value(QStringLiteral("max")).toFloat(),
           float(grBaseMax));

  // ---- 关闭：list 不重开，旧句柄失效 ----
  QVERIFY(preview->closeAssetTab(fixture.ids.las));
  outcome = fixture.call(kList, {});
  QVERIFY(outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("views")).toArray().size(), 0);
  QCOMPARE(preview->tabCount(), 0);
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef},
                                      {QStringLiteral("state_token"), token6},
                                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                          {QStringLiteral("track_ref"), grTrackRef},
                                          {QStringLiteral("width"), 180.0}}}}});
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));

  // ---- 重开：新代次、新句柄；用户值恢复，助手临时值不复活 ----
  const Outcome reopened = fixture.openView(fixture.ids.las);
  QVERIFY2(reopened.ok(), qPrintable(json(reopened.payload())));
  const QString viewRef2 = reopened.payload().value(QStringLiteral("view_ref")).toString();
  QVERIFY(viewRef2 != viewRef);
  QVERIFY(reopened.payload().value(QStringLiteral("generation")).toInt() > oldGeneration);
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef2}});
  QVERIFY(outcome.ok());
  view = viewOf(outcome);
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 250.0);
  QCOMPARE(curveOf(trackByCurve(view, QStringLiteral("GR")), QStringLiteral("GR")).value(QStringLiteral("scale_max")).toDouble(), grBaseMax);
  QCOMPARE(view.value(QStringLiteral("overrides")).toObject().value(QStringLiteral("count")).toInt(), 0);
  // 旧轨道/曲线句柄不能跨代次使用。
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef2},
                                      {QStringLiteral("state_token"), outcome.payload().value(QStringLiteral("state_token"))},
                                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                          {QStringLiteral("track_ref"), grTrackRef},
                                          {QStringLiteral("width"), 190.0}}}}});
  QCOMPARE(outcome.code(), QStringLiteral("unknown_track_ref"));
}

void TestK2WellDisplayViews::userOpenedViewIsReusableWithoutRebuild()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  DataPreviewTabs *preview = fixture.preview();
  SessionGuard sessionGuard(fixture.wellName(fixture.ids.las));
  // 用户在数据页自行打开（未经助手）。
  preview->openAsset(fixture.ids.las);
  QCOMPARE(preview->tabCount(), 1);
  WellComposite::WellCompositePanel *const userPanel = fixture.panelOf(fixture.ids.las);
  QVERIFY(userPanel);

  // #1170 接上真实任务服务后 openAsset 的 LAS 数据行在任务池异步解析：等真实就绪后再核对原 ready 断言（期望值不变）。
  QTRY_VERIFY_WITH_TIMEOUT(viewEntry(fixture.call(kList, {}), fixture.ids.las)
                               .value(QStringLiteral("state")).toString() == QStringLiteral("ready"), 15000);
  Outcome list = fixture.call(kList, {});
  QVERIFY(list.ok());
  const QJsonObject entry = viewEntry(list, fixture.ids.las);
  QCOMPARE(entry.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
  QCOMPARE(entry.value(QStringLiteral("page_focused")).toBool(), true);
  const QString viewRef = entry.value(QStringLiteral("view_ref")).toString();
  const int generation = entry.value(QStringLiteral("generation")).toInt();

  // 助手打开同目标：复用实际实例（同句柄同代次），不重建、不丢状态。
  Outcome outcome = fixture.openView(fixture.ids.las);
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  QCOMPARE(outcome.payload().value(QStringLiteral("view_ref")).toString(), viewRef);
  QCOMPARE(outcome.payload().value(QStringLiteral("generation")).toInt(), generation);
  QCOMPARE(fixture.panelOf(fixture.ids.las), userPanel);
  QCOMPARE(preview->tabCount(), 1);
  // 调整宽度后再次打开同目标：调整仍在。
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY(outcome.ok());
  QJsonObject view = viewOf(outcome);
  const QString token = outcome.payload().value(QStringLiteral("state_token")).toString();
  const QJsonObject grTrack = trackByCurve(view, QStringLiteral("GR"));
  outcome = fixture.call(kSetTracks, {{QStringLiteral("view_ref"), viewRef},
                                      {QStringLiteral("state_token"), token},
                                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                                          {QStringLiteral("track_ref"), grTrack.value(QStringLiteral("track_ref"))},
                                          {QStringLiteral("width"), 236.0}}}}});
  QVERIFY(outcome.ok());
  outcome = fixture.openView(fixture.ids.las);
  QVERIFY(outcome.ok());
  QCOMPARE(fixture.panelOf(fixture.ids.las), userPanel);
  view = viewOf(fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}));
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 236.0);
  QVERIFY(preview->closeAssetTab(fixture.ids.las));
}

void TestK2WellDisplayViews::openRejectsMismatchedTargetsBeforeAnyPage()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  QCOMPARE(fixture.preview()->tabCount(), 0);
  const QString lasVersion = fixture.version(fixture.ids.las);
  // 错类型资产 / 外资产版本 / 未关联井 / 多余参数：都在任何页面动作前拒绝。
  // 目标三元组先过形状校验，所以井 ID 给真实存在的井（A1.Las 的已决井）。
  Outcome outcome = fixture.openView(fixture.ids.wellHead, QString(), fixture.soleWell(fixture.ids.las));
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.code(), QStringLiteral("unsupported_well_log_type"));
  outcome = fixture.openView(fixture.ids.las, fixture.version(fixture.ids.wellHead));
  QCOMPARE(outcome.code(), QStringLiteral("version_not_in_asset"));
  outcome = fixture.openView(fixture.ids.las, lasVersion, QStringLiteral("ent-k2-not-linked"));
  QCOMPARE(outcome.code(), QStringLiteral("well_not_linked_to_asset"));
  outcome = fixture.call(QString::fromLatin1(wd::kOpenCurveViewTool),
                         {{QStringLiteral("asset_id"), fixture.ids.las},
                          {QStringLiteral("version_id"), lasVersion},
                          {QStringLiteral("well_id"), QString()}});
  QCOMPARE(outcome.code(), QStringLiteral("invalid_target_id"));
  outcome = fixture.call(QString::fromLatin1(wd::kOpenCurveViewTool),
                         {{QStringLiteral("asset_id"), fixture.ids.las},
                          {QStringLiteral("version_id"), lasVersion},
                          {QStringLiteral("well_id"), fixture.soleWell(fixture.ids.las)},
                          {QStringLiteral("approved"), true}});
  QCOMPARE(outcome.code(), QStringLiteral("unsupported_argument"));
  QCOMPARE(fixture.preview()->tabCount(), 0);
  // 未知版本：预览门面如实拒绝，不回落最新版本。
  outcome = fixture.openView(fixture.ids.las, QStringLiteral("ver-k2-missing"));
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.status(), QStringLiteral("failed"));
  QCOMPARE(fixture.preview()->tabCount(), 0);
}

void TestK2WellDisplayViews::shaMismatchReadOnlyOpenNeverWritesCatalog()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  SessionGuard sessionGuard(fixture.wellName(fixture.ids.las));
  DataCatalog *catalog = fixture.catalog();
  const CatalogVersion current = catalog->currentVersion(fixture.ids.las);
  // 外链版本 + 错误指纹：助手只读打开须失败且不写 Catalog（修订号不变）。
  CatalogVersion tampered = current;
  tampered.id = QStringLiteral("ver-k2-tampered");
  tampered.versionNumber = current.versionNumber + 1;
  tampered.managed = false;
  tampered.path = QDir(catalog->projectDir()).filePath(current.path);
  QVERIFY(QFileInfo::exists(tampered.path));
  tampered.sha256 = QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000");
  QVERIFY(catalog->addVersion(tampered));
  const int revisionBefore = catalog->catalogRevision();
  Outcome outcome = fixture.openView(fixture.ids.las, tampered.id);
  QVERIFY2(!outcome.ok(), qPrintable(json(outcome.payload())));
  QCOMPARE(outcome.status(), QStringLiteral("failed"));
  QVERIFY2(outcome.payload().value(QStringLiteral("detail")).toString().contains(QStringLiteral("SHA")),
           qPrintable(outcome.payload().value(QStringLiteral("detail")).toString()));
  QCOMPARE(catalog->catalogRevision(), revisionBefore); // 只读策略：零 Catalog 写
  QCOMPARE(fixture.preview()->tabCount(), 0);
  const Outcome list = fixture.call(kList, {});
  QCOMPARE(list.payload().value(QStringLiteral("views")).toArray().size(), 0);
}

void TestK2WellDisplayViews::versionSwitchWithUnsavedEditsNeedsUser()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  DataCatalog *catalog = fixture.catalog();
  SessionGuard sessionGuard(fixture.wellName(fixture.ids.las));
  const CatalogVersion first = catalog->currentVersion(fixture.ids.las);
  const Outcome opened = fixture.openView(fixture.ids.las);
  QVERIFY2(opened.ok(), qPrintable(json(opened.payload())));
  const QString viewRef = opened.payload().value(QStringLiteral("view_ref")).toString();
  WellComposite::WellCompositePanel *const panel = fixture.panelOf(fixture.ids.las);
  QVERIFY(panel && panel->editSession());
  // 用户进入未保存的解释编辑。
  QVERIFY(panel->editSession()->insertMarker(QStringLiteral("K2-MARK"), 1500.0));
  QVERIFY(panel->hasUnsavedDerivedEdits());
  CatalogVersion second = first;
  second.id = QStringLiteral("ver-k2-second");
  second.versionNumber = first.versionNumber + 1;
  QVERIFY(catalog->addVersion(second));

  // 切版本会替换含未保存编辑的页：交还用户处理，不自动保存/丢弃/弹模态确认。
  int modalCount = 0;
  {
    ModalDriver driver;
    const Outcome blocked = fixture.openView(fixture.ids.las, second.id);
    modalCount = driver.closed;
    QVERIFY2(!blocked.ok(), qPrintable(json(blocked.payload())));
    QCOMPARE(blocked.code(), QStringLiteral("unsaved_edits_require_user"));
    QCOMPARE(blocked.status(), QStringLiteral("needs_user"));
    QCOMPARE(blocked.payload().value(QStringLiteral("page_open")).toBool(), true);
  }
  QCOMPARE(modalCount, 0);
  QCOMPARE(fixture.preview()->versionIdAt(0), first.id); // 旧页/旧版本不动
  QCOMPARE(fixture.panelOf(fixture.ids.las), panel);
  QVERIFY(panel->hasUnsavedDerivedEdits());
  // 只读观察仍可用，不接管解释/undo。
  Outcome outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY(outcome.ok());
  QCOMPARE(viewOf(outcome).value(QStringLiteral("state")).toString(), QStringLiteral("ready"));

  // 用户处理完编辑后切换：新代次新句柄，旧句柄失效。
  panel->editSession()->markSaved();
  QVERIFY(!panel->hasUnsavedDerivedEdits());
  outcome = fixture.openView(fixture.ids.las, second.id);
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  const QString viewRef2 = outcome.payload().value(QStringLiteral("view_ref")).toString();
  QVERIFY(viewRef2 != viewRef);
  QCOMPARE(fixture.preview()->versionIdAt(0), second.id);
  QCOMPARE(viewEntry(fixture.call(kList, {}), fixture.ids.las).value(QStringLiteral("version_id")).toString(), second.id);
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QCOMPARE(outcome.code(), QStringLiteral("stale_view_ref"));
}

void TestK2WellDisplayViews::nonMdAxisAndTruncatedBodyReportRealFacts()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  DataCatalog *catalog = fixture.catalog();
  const QVector<CurveColumn> columns{{QStringLiteral("GR"), QStringLiteral("API")},
                                     {QStringLiteral("RHOB"), QStringLiteral("G/CC")}};
  // (1) 只有一份非 MD 测井的井：新井实体；WELL. 与之同名，主干导入即挂已决关联。
  CatalogEntity tvdWell;
  tvdWell.id = QStringLiteral("ent-k2-tvd-well");
  tvdWell.entityType = QStringLiteral("well");
  tvdWell.name = QStringLiteral("K2-TVD-WELL");
  QVERIFY(catalog->addEntity(tvdWell));
  const QString unknown = fixture.importLas(
      lasText(QStringLiteral("K2-TVD-WELL"), QStringLiteral("XX"), 200, 1000.0, 0.1, columns),
      QStringLiteral("k2_unknown_unit.las"));
  QVERIFY2(!unknown.isEmpty(), qPrintable(fixture.error));
  QCOMPARE(fixture.soleWell(unknown), tvdWell.id);

  int modalCount = 0;
  {
    ModalDriver driver;
    const Outcome outcome = fixture.openView(unknown);
    modalCount = driver.closed;
    QVERIFY2(!outcome.ok(), qPrintable(json(outcome.payload())));
    // 页面已开、数据不是 MD：如实 no_md_curves，不利用 0–1000 兜底冒充覆盖。
    QCOMPARE(outcome.status(), QStringLiteral("failed"));
    QCOMPARE(outcome.code(), QStringLiteral("no_md_curves"));
    QCOMPARE(outcome.payload().value(QStringLiteral("page_open")).toBool(), true);
    {
      const QWidget *page = nullptr;
      for (const DataPreviewTabs::WellDisplayPage &entry : fixture.preview()->wellDisplayPages())
        if (entry.assetId == unknown)
          page = entry.page;
      const auto *hint = page ? page->findChild<QLabel *>(QStringLiteral("lasPendingHint")) : nullptr;
      QVERIFY2(!outcome.payload().value(QStringLiteral("warnings")).toArray().isEmpty(),
               qPrintable(QStringLiteral("hint visible=%1 text=%2")
                              .arg(hint && hint->isVisible())
                              .arg(hint ? hint->text() : QStringLiteral("<none>"))));
    }
  }
  QCOMPARE(modalCount, 0);
  const QJsonObject entry = viewEntry(fixture.call(kList, {}), unknown);
  QCOMPARE(entry.value(QStringLiteral("state")).toString(), QStringLiteral("no_md_curves"));
  const QString viewRef = entry.value(QStringLiteral("view_ref")).toString();
  Outcome outcome = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY(outcome.ok());
  QJsonObject view = viewOf(outcome);
  QCOMPARE(view.value(QStringLiteral("state")).toString(), QStringLiteral("no_md_curves"));
  QVERIFY(!view.value(QStringLiteral("depth")).toObject().value(QStringLiteral("data_ready")).toBool());
  const QString token = outcome.payload().value(QStringLiteral("state_token")).toString();
  outcome = fixture.call(kSetDepth, {{QStringLiteral("view_ref"), viewRef},
                                     {QStringLiteral("state_token"), token},
                                     {QStringLiteral("mode"), QStringLiteral("fit")}});
  QCOMPARE(outcome.code(), QStringLiteral("md_axis_unavailable"));

  // (2) 数据体截断（行数少于头注 STOP）：主干 LAS 解析把 fewer-rows 当作更短的
  // 合法测井，整份可解——打开如实就绪，覆盖取自真实样本，不冒充头注范围。
  //（头可解而整份解析失败的文件在导入期即被同一解析器拒收，进不了目录。）
  CatalogEntity shortWell;
  shortWell.id = QStringLiteral("ent-k2-short-well");
  shortWell.entityType = QStringLiteral("well");
  shortWell.name = QStringLiteral("K2-SHORT");
  QVERIFY(catalog->addEntity(shortWell));
  const QString truncated = fixture.importLas(
      lasText(QStringLiteral("K2-SHORT"), QStringLiteral("M"), 400, 1000.0, 0.1, columns, true),
      QStringLiteral("k2_truncated.las"));
  QVERIFY2(!truncated.isEmpty(), qPrintable(fixture.error));
  outcome = fixture.openView(truncated);
  QVERIFY2(outcome.ok(), qPrintable(json(outcome.payload())));
  QCOMPARE(outcome.status(), QStringLiteral("ready"));
  outcome = fixture.call(kGet, {{QStringLiteral("view_ref"),
                                 outcome.payload().value(QStringLiteral("view_ref"))}});
  QVERIFY(outcome.ok());
  const QJsonObject shortDepth = viewOf(outcome).value(QStringLiteral("depth")).toObject();
  QVERIFY2(std::abs(shortDepth.value(QStringLiteral("data_top")).toDouble() - 1000.0) < 0.01,
           qPrintable(json(shortDepth)));
  QVERIFY2(std::abs(shortDepth.value(QStringLiteral("data_bottom")).toDouble() - 1019.9) < 0.01,
           qPrintable(json(shortDepth))); // 200 行真实样本；头注 STOP=1039.9 不采信
}

void TestK2WellDisplayViews::siblingSourcesAreDistinguishedPerCurve()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  SessionGuard sessionGuard(fixture.wellName(fixture.ids.las)); // 不继承其他用例留下的 A1 会话道配置
  const QVector<CurveColumn> columns{{QStringLiteral("NPHI"), QStringLiteral("%")},
                                     {QStringLiteral("RHOB"), QStringLiteral("G/CC")}};
  // 英尺 MD 的第二份 LAS（同井兄弟来源）：按真实轴合同折算为米后与 A1.Las 并集显示。
  const QString feet = fixture.importLas(
      lasText(QStringLiteral("A1"), QStringLiteral("F"), 101, 4000.0, 1.0, columns),
      QStringLiteral("k2_feet.las"));
  QVERIFY2(!feet.isEmpty(), qPrintable(fixture.error));
  const Outcome opened = fixture.openView(feet);
  QVERIFY2(opened.ok(), qPrintable(json(opened.payload())));
  const QString viewRef = opened.payload().value(QStringLiteral("view_ref")).toString();
  const Outcome got = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY(got.ok());
  const QJsonObject view = viewOf(got);
  // 页面锚定版本是请求的版本；逐曲线来源各自给出：兄弟文件不冒充请求版本。
  QCOMPARE(view.value(QStringLiteral("page_version_id")).toString(), fixture.version(feet));
  QCOMPARE(view.value(QStringLiteral("version_id")).toString(), fixture.version(feet));
  bool requested = false, sibling = false, feetCurve = false;
  const double feetTop = 4000.0 * 0.3048;
  for (const QJsonValue &trackValue : view.value(QStringLiteral("tracks")).toArray()) {
    for (const QJsonValue &curveValue : trackValue.toObject().value(QStringLiteral("curves")).toArray()) {
      const QJsonObject curve = curveValue.toObject();
      const QJsonObject source = curve.value(QStringLiteral("source")).toObject();
      if (source.value(QStringLiteral("role")).toString() == QLatin1String("requested")) {
        requested = true;
        QCOMPARE(source.value(QStringLiteral("source_version_id")).toString(), fixture.version(feet));
      }
      if (source.value(QStringLiteral("role")).toString() == QLatin1String("sibling")) {
        sibling = true;
        QCOMPARE(source.value(QStringLiteral("source_version_id")).toString(), fixture.version(fixture.ids.las));
      }
      if (curve.value(QStringLiteral("name")).toString() == QLatin1String("NPHI"))
        feetCurve = true;
    }
  }
  QVERIFY2(requested && sibling && feetCurve, qPrintable(json(view)));
  // 英尺深度折米后的真实覆盖进入数据范围下界（A1.Las 从 252.575 m 起，仍是最小）。
  QVERIFY(std::abs(view.value(QStringLiteral("depth")).toObject().value(QStringLiteral("data_bottom")).toDouble() -
                   (4000.0 + 100.0) * 0.3048) < 0.01);
  QVERIFY(std::abs(feetTop - 1219.2) < 1e-6);
}

void TestK2WellDisplayViews::asyncDeadlinePendingLateReadyAndCloseCancels()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(/*async=*/true), qPrintable(fixture.error));
  DataPreviewTabs *preview = fixture.preview();
  const QVector<CurveColumn> columns{{QStringLiteral("GR"), QStringLiteral("API")},
                                     {QStringLiteral("RHOB"), QStringLiteral("G/CC")}};
  // 大文件让数据行解析在任务池里持续一段时间（异步两段式确实在途）。
  const QString big = fixture.importLas(
      lasText(QStringLiteral("A1"), QStringLiteral("M"), 120000, 3000.0, 0.01, columns),
      QStringLiteral("k2_big.las"));
  QVERIFY2(!big.isEmpty(), qPrintable(fixture.error));
  const QString big2 = fixture.importLas(
      lasText(QStringLiteral("A1"), QStringLiteral("M"), 120000, 5000.0, 0.01, columns),
      QStringLiteral("k2_big2.las"));
  QVERIFY(!big2.isEmpty());
  fixture.display.setOpenDeadlineMs(1);
  // 截止先到：如实 pending（页面已开），不把骨架页当成 ready。
  const Outcome pending = fixture.openView(big, QString(), QString(), 8000);
  QVERIFY2(pending.delivered(), "deadline must terminate the open");
  QVERIFY(!pending.ok());
  QCOMPARE(pending.code(), QStringLiteral("open_timeout"));
  QCOMPARE(pending.status(), QStringLiteral("pending"));
  // 晚到的装配只按原生预览生命周期完成；当前事实由显式 list/get 取得。
  QVERIFY2(waitState(fixture, big, QStringLiteral("ready"), 90000), "late assembly must settle ready");
  const QString viewRef = viewEntry(fixture.call(kList, {}), big).value(QStringLiteral("view_ref")).toString();
  QVERIFY(!viewRef.isEmpty());
  const Outcome got = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}});
  QVERIFY(got.ok());
  QCOMPARE(viewOf(got).value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
  fixture.display.setOpenDeadlineMs(wd::kOpenDeadlineMs);

  // 关闭挂起中的页：观察一次终态 cancelled，已开事实如实保留，不投到新页。
  Outcome opening;
  requestAccess(*fixture.adapter, big2, fixture.version(big2), fixture.soleWell(big2), opening);
  QCOMPARE(viewEntry(fixture.call(kList, {}), big2).value(QStringLiteral("state")).toString(),
           QStringLiteral("loading"));
  QVERIFY(preview->closeAssetTab(big2));
  QVERIFY2(waitDelivered(opening, 8000), "closing a pending view must settle the open once");
  QVERIFY(!opening.ok());
  QCOMPARE(opening.status(), QStringLiteral("cancelled"));
  QCOMPARE(opening.code(), QStringLiteral("view_closed"));
  QTest::qWait(50);
  QCOMPARE(opening.deliveries(), 1);
  const Outcome after = fixture.call(kList, {});
  QVERIFY(viewEntry(after, big2).isEmpty());
  QCOMPARE(viewEntry(after, big).value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
}

// ---- B2：异步 SHA 复验窗口内的页面事实 ----------------------------------------
//
// 外链版本的指纹复验在任务池里完成、回调经事件循环投递：发起后、泵事件之前，任何
// 用户动作都确定地落在「复验期间」。回调不得沿用发起时的判定去重建页面。
void TestK2WellDisplayViews::asyncShaWindowRechecksPageFacts()
{
  ViewsFixture fixture;
  QVERIFY2(fixture.open(/*async=*/true), qPrintable(fixture.error));
  DataPreviewTabs *preview = fixture.preview();
  DataCatalog *catalog = fixture.catalog();
  SessionGuard sessionGuard(fixture.wellName(fixture.ids.las));
  const CatalogVersion first = catalog->currentVersion(fixture.ids.las);
  const Outcome opened = fixture.openView(fixture.ids.las);
  QVERIFY2(opened.ok(), qPrintable(json(opened.payload())));
  QVERIFY(!first.sha256.isEmpty()); // 导入时记下的真实指纹
  int serial = 0;
  // 外链版本（同一文件、正确指纹、新版本号）：指纹尚未复验 ⇒ 走异步 SHA 门。
  const auto addVersion = [&] {
    CatalogVersion version = first;
    version.id = QStringLiteral("ver-k2-async-%1").arg(++serial);
    version.versionNumber = first.versionNumber + serial;
    version.managed = false;
    version.path = QDir(catalog->projectDir()).filePath(first.path);
    return QFileInfo::exists(version.path) && catalog->addVersion(version) ? version.id : QString();
  };
  const auto startOpen = [&](const QString &version) {
    Outcome outcome;
    request(fixture.display, QString::fromLatin1(wd::kOpenCurveViewTool),
            {{QStringLiteral("asset_id"), fixture.ids.las},
             {QStringLiteral("version_id"), version},
             {QStringLiteral("well_id"), fixture.soleWell(fixture.ids.las)}},
            catalog, outcome);
    return outcome; // 新版本号的指纹尚未复验：此刻不会同步回执
  };

  // (a) 复验期间用户进入未保存的解释编辑：回调不重建，交还用户——编辑零丢失。
  WellComposite::WellCompositePanel *panel = fixture.panelOf(fixture.ids.las);
  QVERIFY(panel && panel->editSession());
  const QString second = addVersion();
  QVERIFY(!second.isEmpty());
  Outcome outcome = startOpen(second);
  QVERIFY(!outcome.delivered());
  QVERIFY(panel->editSession()->insertMarker(QStringLiteral("K2-MARK"), 1500.0));
  QVERIFY(panel->hasUnsavedDerivedEdits());
  QVERIFY(waitDelivered(outcome, 8000));
  QCOMPARE(outcome.deliveries(), 1);
  QVERIFY2(!outcome.ok(), qPrintable(json(outcome.payload()) + QStringLiteral(" | panelSame=") +
                                     (fixture.panelOf(fixture.ids.las) == panel ? QStringLiteral("yes") : QStringLiteral("no")) +
                                     QStringLiteral(" pageVersion=") + preview->versionIdAt(0)));
  QCOMPARE(outcome.code(), QStringLiteral("unsaved_edits_require_user"));
  QCOMPARE(outcome.status(), QStringLiteral("needs_user"));
  QVERIFY(outcome.payload().value(QStringLiteral("page_focused")).toBool()); // 带到前台让用户处理
  QCOMPARE(preview->versionIdAt(0), first.id);
  QCOMPARE(fixture.panelOf(fixture.ids.las), panel);
  QVERIFY(panel->hasUnsavedDerivedEdits());
  panel->editSession()->markSaved();

  // (b) 复验期间用户关闭目标页：回调不再重开——如实 cancelled。
  const QString third = addVersion();
  outcome = startOpen(third);
  QVERIFY(!outcome.delivered());
  QVERIFY(preview->closeAssetTab(fixture.ids.las));
  QVERIFY(waitDelivered(outcome, 8000));
  QCOMPARE(outcome.deliveries(), 1);
  QCOMPARE(outcome.status(), QStringLiteral("cancelled"));
  QCOMPARE(outcome.code(), QStringLiteral("view_closed"));
  QCOMPARE(outcome.payload().value(QStringLiteral("page_open")).toBool(), false);
  QTest::qWait(100);
  QCOMPARE(preview->tabCount(), 0); // 没有落到新页上

  // (c) 编排层作废：在途打开不再落到页面上，也不回调（cancel = 作废）。
  const QString fourth = addVersion();
  outcome = startOpen(fourth);
  QVERIFY(!outcome.delivered());
  fixture.display.cancel();
  QTest::qWait(300);
  QCOMPARE(preview->tabCount(), 0);
  QCOMPARE(outcome.deliveries(), 0);

  // (d) 更新的打开顶替在途打开：页面落在最后请求的版本，旧观察没有终态。
  const QString fifth = addVersion();
  const QString sixth = addVersion();
  Outcome superseded = startOpen(fifth);
  Outcome latest = startOpen(sixth);
  QVERIFY(waitDelivered(latest, 15000));
  QVERIFY2(latest.ok(), qPrintable(json(latest.payload())));
  QTest::qWait(100);
  QCOMPARE(preview->versionIdAt(0), sixth);
  QCOMPARE(latest.deliveries(), 1);
  QCOMPARE(superseded.deliveries(), 0); // 旧观察已被编排层作废
}

// ---- S3：回执文本不携带宿主绝对路径 -------------------------------------------
void TestK2WellDisplayViews::modelTextNeverCarriesHostPaths()
{
  using Sanitize = AgentWellDisplayAdapter;
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral("读取失败 /home/u/data/A1.las 请检查")),
           QStringLiteral("读取失败 [path] 请检查"));
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral(R"(无法打开 C:/Users/u/p/A1.las)")),
           QStringLiteral("无法打开 [path]"));
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral(R"(无法打开 C:\Users\u\p\A1.las)")),
           QStringLiteral("无法打开 [path]"));
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral(R"(共享 \\srv\share\w\a.las 缺失)")),
           QStringLiteral("共享 [path] 缺失"));
  // 普通文本、相对文件名、「行 列」之类的用法原样保留。
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral("k2_unknown_unit.las：需要明确的 MD 测深")),
           QStringLiteral("k2_unknown_unit.las：需要明确的 MD 测深"));
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral("第 3 行第 2 列")), QStringLiteral("第 3 行第 2 列"));
  QCOMPARE(Sanitize::sanitizeText(QStringLiteral("SHA 256 不匹配")), QStringLiteral("SHA 256 不匹配"));
}

PALEO_QTEST_QGIS_MAIN( TestK2WellDisplayViews )

#include "tst_k2_well_display_views.moc"
