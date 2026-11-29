// 层：测试壳
// tst_k2_well_display_model — K2：current RAW 的 Data_service 模型预览支路 + 生产
// runner/Host 装配（任务书 W2/W3/W6/W10 与验收矩阵的模型路径、只读工程行）。
//
// 资产按主干生产口径构造（LAS → Data_service → registerAreaWells/Sources），well_log
// 的 current RAW 带 areaModelSourceId，预览走 buildAuxiliaryXmlContent 模型支路——
// 内部 builder 名含 XML 不构成排除理由。工具经生产装配函数
// installAgentWellDisplayAccess 进入真实 AiChatToolRunner + CapabilityHost；调用走
// runner 的 startNext 全链（合同校验 → 效果门 → readiness → 分派 → 最终化）。
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QtTest>

#include <cmath>

#include "app/appcontext.h"
#include "k2_well_display_hostfixture.h"
#include "qgis/qgisruntime.h"
#include "ui/paleomainwindow.h"
#include "ui/wellcomposite/wellcompositestore.h"

using WellComposite::WellCompositeStore;

using namespace k2_fixture;

namespace {

const QString kList = QString::fromLatin1(wd::kViewListTool);
const QString kGet = QString::fromLatin1(wd::kViewGetTool);
const QString kOpen = QString::fromLatin1(wd::kOpenCurveViewTool);
const QStringList kMutationTools{QString::fromLatin1(wd::kSetTracksTool),
                                 QString::fromLatin1(wd::kSetCurveDisplayTool),
                                 QString::fromLatin1(wd::kSetDepthViewTool),
                                 QString::fromLatin1(wd::kClearOverridesTool)};

QString json(const QJsonObject &object) {
  return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QJsonObject viewOf(const QJsonObject &payload) {
  return payload.value(QStringLiteral("view")).toObject();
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

QString sidecarFor(const QString &sourcePath) {
  // 与 WellCompositeStore 同一口径：<源名去扩展名>.wc.json（同目录）。
  QString base = sourcePath;
  const int separator = qMax(base.lastIndexOf(QLatin1Char('/')), base.lastIndexOf(QLatin1Char('\\')));
  const int dot = base.lastIndexOf(QLatin1Char('.'));
  if (dot > separator + 1)
    base.truncate(dot);
  return base + QStringLiteral(".wc.json");
}

QByteArray fileBytes(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class TestK2WellDisplayModel : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase() {
    QVERIFY(qgetenv("QT_QPA_PLATFORM").isEmpty() || qgetenv("QT_QPA_PLATFORM") == "offscreen");
  }

  void modelBackedRawOpensReadyThroughProductionRunner();
  void corruptSidecarIsNotRepairedOnAgentOpen();
  void readOnlyHostKeepsObservationAndGatesDisplayMutation();
  void writableHostAllowsBoundedDisplayMutation();
  void mainWindowAttachAndAppWiringReachTheRealPreviewHost();
};

void TestK2WellDisplayModel::modelBackedRawOpensReadyThroughProductionRunner()
{
  HostFixture fixture;
  QVERIFY2(fixture.open(false), qPrintable(fixture.error));
  // 资产确是模型登记的 current RAW（内部 builder 名含 XML，走的是模型预览支路）。
  const CatalogVersion current = fixture.catalog()->currentVersion(fixture.asset);
  QVERIFY(current.extra.value(QStringLiteral("areaModelSourceId")).toLongLong() > 0);
  QCOMPARE(fixture.soleWell(), fixture.well);
  AiChatToolRunner *runner = fixture.runner();
  QVERIFY(runner);

  // 生产装配后七工具都在模型可见的工具表里（与 I3/I4/J1/J2 的工具共用同一张表；
  // 其他族工具是否暴露取决于各自的 provider，不在此断言）。
  QStringList exposed;
  for (const AiToolSpec &spec : runner->availableTools())
    exposed.append(spec.name);
  for (const QString &name : kMutationTools + QStringList{kList, kGet, kOpen}) {
    QVERIFY2(exposed.contains(name), qPrintable(name));
    const AiChatToolRunner::ToolReadiness readiness = runner->readiness(name);
    QVERIFY2(readiness.ready, qPrintable(name + QStringLiteral(": ") + readiness.code));
  }

  // 打开：真实模型读取装配完成后才 ready。
  QJsonObject payload = fixture.openView();
  QVERIFY2(payload.value(QStringLiteral("ok")).toBool(), qPrintable(json(payload)));
  bool ok = false;
  QCOMPARE(payload.value(QStringLiteral("status")).toString(), QStringLiteral("ready"));
  QCOMPARE(payload.value(QStringLiteral("source_kind")).toString(), QStringLiteral("model_raw"));
  QCOMPARE(payload.value(QStringLiteral("version_id")).toString(), fixture.version());
  const QString viewRef = payload.value(QStringLiteral("view_ref")).toString();
  QVERIFY(!viewRef.isEmpty());

  // get：曲线来源是模型身份，MD 为米。
  payload = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}, &ok);
  QVERIFY2(ok, qPrintable(json(payload)));
  QJsonObject view = viewOf(payload);
  QCOMPARE(view.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
  QCOMPARE(view.value(QStringLiteral("page_version_id")).toString(), fixture.version());
  const QJsonObject depth = view.value(QStringLiteral("depth")).toObject();
  QVERIFY(depth.value(QStringLiteral("data_ready")).toBool());
  QCOMPARE(depth.value(QStringLiteral("axis")).toString(), QStringLiteral("MD"));
  QCOMPARE(view.value(QStringLiteral("provenance")).toObject().value(QStringLiteral("sidecar")).toString(),
           QStringLiteral("normal"));
  QVERIFY(std::abs(depth.value(QStringLiteral("data_top")).toDouble() - 1000.0) < 0.01);
  QVERIFY(std::abs(depth.value(QStringLiteral("data_bottom")).toDouble() - 1199.5) < 0.01);
  const QJsonObject grTrack = trackByCurve(view, QStringLiteral("GR"));
  QVERIFY2(!grTrack.isEmpty(), qPrintable(json(view)));
  const QJsonArray curves = grTrack.value(QStringLiteral("curves")).toArray();
  QCOMPARE(curves.size(), 1);
  const QJsonObject gr = curves.first().toObject();
  QCOMPARE(gr.value(QStringLiteral("source")).toObject().value(QStringLiteral("kind")).toString(),
           QStringLiteral("model"));
  QVERIFY(!gr.value(QStringLiteral("source")).toObject().value(QStringLiteral("model_source_id")).toString().isEmpty());
  const QString token = payload.value(QStringLiteral("state_token")).toString();
  const QString grTrackRef = grTrack.value(QStringLiteral("track_ref")).toString();
  const QString grRef = gr.value(QStringLiteral("curve_ref")).toString();
  const double baseMax = gr.value(QStringLiteral("scale_max")).toDouble();

  // 三个显示修改 + 清除，全部经生产 runner。
  payload = fixture.call(QString::fromLatin1(wd::kSetTracksTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("state_token"), token},
                          {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                              {QStringLiteral("track_ref"), grTrackRef},
                              {QStringLiteral("width"), 222.0},
                              {QStringLiteral("grid_density"), 1}}}}},
                         &ok);
  QVERIFY2(ok, qPrintable(json(payload)));
  QCOMPARE(payload.value(QStringLiteral("status")).toString(), QStringLiteral("applied"));
  QString next = payload.value(QStringLiteral("state_token")).toString();
  payload = fixture.call(QString::fromLatin1(wd::kSetCurveDisplayTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("track_ref"), grTrackRef},
                          {QStringLiteral("curve_ref"), grRef},
                          {QStringLiteral("state_token"), next},
                          {QStringLiteral("scale_min"), 10.0},
                          {QStringLiteral("scale_max"), 120.0}},
                         &ok);
  QVERIFY2(ok, qPrintable(json(payload)));
  next = payload.value(QStringLiteral("state_token")).toString();
  payload = fixture.call(QString::fromLatin1(wd::kSetDepthViewTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("state_token"), next},
                          {QStringLiteral("mode"), QStringLiteral("window")},
                          {QStringLiteral("top"), 1050.0},
                          {QStringLiteral("bottom"), 1100.0}},
                         &ok);
  QVERIFY2(ok, qPrintable(json(payload)));
  QVERIFY(!payload.value(QStringLiteral("clamped")).toBool());
  QVERIFY(std::abs(payload.value(QStringLiteral("actual")).toObject().value(QStringLiteral("top")).toDouble() - 1050.0) < 1e-6);
  next = payload.value(QStringLiteral("state_token")).toString();

  // 用户在原生界面手改同一道宽度：只移交 width；旧 token 失效。
  WellComposite::WellCompositePanel *panel = fixture.panel();
  QVERIFY(panel);
  const QString sessionProject = panel->projectName();
  const QString sessionWell = panel->wellName();
  const int grIndex = trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("index")).toInt();
  panel->canvas()->tracks().at(grIndex)->setWidth(250.0);
  emit panel->canvas()->trackWidthChanged(grIndex);
  payload = fixture.call(QString::fromLatin1(wd::kSetCurveDisplayTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("track_ref"), grTrackRef},
                          {QStringLiteral("curve_ref"), grRef},
                          {QStringLiteral("state_token"), next},
                          {QStringLiteral("color"), QStringLiteral("#00FF00")}},
                         &ok);
  QVERIFY(!ok);
  QCOMPARE(payload.value(QStringLiteral("code")).toString(), QStringLiteral("stale_state_token"));
  payload = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}, &ok);
  QVERIFY(ok);
  view = viewOf(payload);
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), 250.0);
  next = payload.value(QStringLiteral("state_token")).toString();

  // 清除：用户宽度保留，量程/网格/视窗回到用户基底。
  payload = fixture.call(QString::fromLatin1(wd::kClearOverridesTool),
                         {{QStringLiteral("view_ref"), viewRef}, {QStringLiteral("state_token"), next}}, &ok);
  QVERIFY2(ok, qPrintable(json(payload)));
  QCOMPARE(payload.value(QStringLiteral("status")).toString(), QStringLiteral("cleared"));
  QCOMPARE(payload.value(QStringLiteral("taken_over")).toInt(), 1);
  payload = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}, &ok);
  QVERIFY(ok);
  view = viewOf(payload);
  const QJsonObject grTrackAfter = trackByCurve(view, QStringLiteral("GR"));
  QCOMPARE(grTrackAfter.value(QStringLiteral("width")).toDouble(), 250.0);
  QCOMPARE(grTrackAfter.value(QStringLiteral("grid_density")).toInt(), 3);
  QCOMPARE(grTrackAfter.value(QStringLiteral("curves")).toArray().first().toObject()
               .value(QStringLiteral("scale_max")).toDouble(),
           baseMax);
  QCOMPARE(view.value(QStringLiteral("overrides")).toObject().value(QStringLiteral("count")).toInt(), 0);

  // 持久基底：会话道配置里是用户宽度与用户量程（助手临时值不入持久配置）。
  const WellComposite::TrackSpec spec = [&] {
    for (const WellComposite::TrackSpec &candidate : WellCompositeStore::loadSessionTracks(sessionProject, sessionWell))
      if (candidate.curveNames().contains(QStringLiteral("GR")))
        return candidate;
    return WellComposite::TrackSpec();
  }();
  QVERIFY(!spec.isNull());
  QCOMPARE(spec.width, 250.0);
  QCOMPARE(spec.curveOverrides().value(QStringLiteral("GR")).toMap().value(QStringLiteral("max")).toFloat(),
           float(baseMax));
  WellCompositeStore::clearSessionTracks(sessionProject, sessionWell);
}

void TestK2WellDisplayModel::corruptSidecarIsNotRepairedOnAgentOpen()
{
  HostFixture fixture;
  QVERIFY2(fixture.open(false), qPrintable(fixture.error));
  // 先由用户普通打开一次，拿到模型支路实际使用的源路径（sidecar 挂靠点），随后关闭。
  fixture.preview()->openAsset(fixture.asset);
  // 模型支路异步装配：等到真实装配终态再读源路径。
  QTRY_VERIFY_WITH_TIMEOUT(fixture.panel() && fixture.panel()->agentAssembled(), 20000);
  WellComposite::WellCompositePanel *userPanel = fixture.panel();
  QVERIFY2(userPanel, qPrintable(fixture.error));
  const QString sourcePath = userPanel->sourceDataPath();
  QVERIFY2(!sourcePath.isEmpty(), "model-backed preview must attach the source path for its sidecar");
  const QString sidecar = sidecarFor(sourcePath);
  const QString project = userPanel->projectName();
  const QString well = userPanel->wellName();
  QVERIFY(fixture.preview()->closeAssetTab(fixture.asset));
  {
    QFile file(sidecar);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{ not json");
  }
  const QByteArray original = fileBytes(sidecar);
  QVERIFY(!original.isEmpty());

  // 助手打开（Read）：坏 sidecar 只报告，不 .corrupt 备份、不覆盖、不修复。
  WarningSpy spy;
  QJsonObject payload = fixture.openView();
  QVERIFY2(payload.value(QStringLiteral("status")).toString() == QStringLiteral("ready"),
           qPrintable(json(payload)));
  QCOMPARE(spy.count(QStringLiteral("只读打开")), 1); // 原生提示如实说明附属数据损坏且本次未修复
  // 事实进回执：本会话该面板的附属数据改动不会持久化（视图本身照常可用）。
  QJsonObject got = fixture.call(kGet, {{QStringLiteral("view_ref"), payload.value(QStringLiteral("view_ref"))}});
  QVERIFY(got.value(QStringLiteral("ok")).toBool());
  QCOMPARE(viewOf(got).value(QStringLiteral("provenance")).toObject()
               .value(QStringLiteral("sidecar")).toString(),
           QStringLiteral("read_only_corrupt"));
  QVERIFY(!QFileInfo::exists(sidecar + QStringLiteral(".corrupt")));
  QCOMPARE(fileBytes(sidecar), original);
  // 用户随后在本面板做会持久化的修改：如实失败，坏文件保持原样（不回落空库覆盖）。
  WellComposite::WellCompositePanel *panel = fixture.panel();
  QVERIFY(panel);
  panel->addPinAt(1100.0, QStringLiteral("k2-pin"));
  QCOMPARE(spy.count(QStringLiteral("只读打开")), 2);
  QCOMPARE(fileBytes(sidecar), original);
  QVERIFY(!QFileInfo::exists(sidecar + QStringLiteral(".corrupt")));
  QCOMPARE(panel->pins().size(), 1);
  WellCompositeStore::clearSessionTracks(project, well);
}

void TestK2WellDisplayModel::readOnlyHostKeepsObservationAndGatesDisplayMutation()
{
  HostFixture fixture;
  QVERIFY2(fixture.open(/*readOnly=*/true), qPrintable(fixture.error));
  AiChatToolRunner *runner = fixture.runner();
  // readiness：观察/打开恒 Read 可用；显示修改受 Presentation 门约束，不因临时而放宽。
  for (const QString &name : QStringList{kList, kGet, kOpen}) {
    const AiChatToolRunner::ToolReadiness readiness = runner->readiness(name);
    QVERIFY2(readiness.ready, qPrintable(name + QStringLiteral(": ") + readiness.code));
    QCOMPARE(readiness.effects, unsigned(paleo::host::Read));
  }
  for (const QString &name : kMutationTools) {
    const AiChatToolRunner::ToolReadiness readiness = runner->readiness(name);
    QVERIFY(!readiness.ready);
    QCOMPARE(readiness.code, QStringLiteral("project_read_only"));
    QCOMPARE(readiness.effects, unsigned(paleo::host::Read | paleo::host::Presentation));
  }
  QStringList exposed;
  for (const AiToolSpec &spec : runner->availableTools())
    exposed.append(spec.name);
  for (const QString &name : QStringList{kList, kGet, kOpen})
    QVERIFY(exposed.contains(name));
  for (const QString &name : kMutationTools)
    QVERIFY(!exposed.contains(name));

  // 实际调用：只读工程里观察与打开可用；显示修改被同一道门拒绝且零显示变更。
  QJsonObject payload = fixture.openView();
  QVERIFY2(payload.value(QStringLiteral("ok")).toBool(), qPrintable(json(payload)));
  bool ok = false;
  QCOMPARE(payload.value(QStringLiteral("status")).toString(), QStringLiteral("ready"));
  const QString viewRef = payload.value(QStringLiteral("view_ref")).toString();
  payload = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}, &ok);
  QVERIFY(ok);
  QJsonObject view = viewOf(payload);
  const QString token = payload.value(QStringLiteral("state_token")).toString();
  const QJsonObject grTrack = trackByCurve(view, QStringLiteral("GR"));
  const double baseWidth = grTrack.value(QStringLiteral("width")).toDouble();
  const int baseDensity = grTrack.value(QStringLiteral("grid_density")).toInt();
  payload = fixture.call(QString::fromLatin1(wd::kSetTracksTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("state_token"), token},
                          {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                              {QStringLiteral("track_ref"), grTrack.value(QStringLiteral("track_ref"))},
                              {QStringLiteral("width"), 234.0},
                              {QStringLiteral("grid_density"), 1}}}}},
                         &ok);
  QVERIFY(!ok);
  QCOMPARE(payload.value(QStringLiteral("code")).toString(), QStringLiteral("project_read_only"));
  payload = fixture.call(QString::fromLatin1(wd::kSetDepthViewTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("state_token"), token},
                          {QStringLiteral("mode"), QStringLiteral("fit")}},
                         &ok);
  QVERIFY(!ok);
  QCOMPARE(payload.value(QStringLiteral("code")).toString(), QStringLiteral("project_read_only"));
  payload = fixture.call(QString::fromLatin1(wd::kClearOverridesTool),
                         {{QStringLiteral("view_ref"), viewRef}, {QStringLiteral("state_token"), token}}, &ok);
  QVERIFY(!ok);
  QCOMPARE(payload.value(QStringLiteral("code")).toString(), QStringLiteral("project_read_only"));
  payload = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}, &ok);
  QVERIFY(ok);
  view = viewOf(payload);
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("width")).toDouble(), baseWidth);
  QCOMPARE(trackByCurve(view, QStringLiteral("GR")).value(QStringLiteral("grid_density")).toInt(), baseDensity);
  QCOMPARE(view.value(QStringLiteral("overrides")).toObject().value(QStringLiteral("count")).toInt(), 0);
  QCOMPARE(payload.value(QStringLiteral("state_token")).toString(), token); // 显示未变，token 不变
  if (WellComposite::WellCompositePanel *panel = fixture.panel())
    WellCompositeStore::clearSessionTracks(panel->projectName(), panel->wellName());
}

void TestK2WellDisplayModel::writableHostAllowsBoundedDisplayMutation()
{
  HostFixture fixture;
  QVERIFY2(fixture.open(false), qPrintable(fixture.error));
  AiChatToolRunner *runner = fixture.runner();
  for (const QString &name : kMutationTools) {
    const AiChatToolRunner::ToolReadiness readiness = runner->readiness(name);
    QVERIFY2(readiness.ready, qPrintable(name + QStringLiteral(": ") + readiness.code));
    QCOMPARE(readiness.effects, unsigned(paleo::host::Read | paleo::host::Presentation));
  }
  QJsonObject payload = fixture.openView();
  QVERIFY2(payload.value(QStringLiteral("ok")).toBool(), qPrintable(json(payload)));
  bool ok = false;
  const QString viewRef = payload.value(QStringLiteral("view_ref")).toString();
  payload = fixture.call(kGet, {{QStringLiteral("view_ref"), viewRef}}, &ok);
  QVERIFY(ok);
  const QJsonObject view = viewOf(payload);
  const QJsonObject grTrack = trackByCurve(view, QStringLiteral("GR"));
  payload = fixture.call(QString::fromLatin1(wd::kSetTracksTool),
                         {{QStringLiteral("view_ref"), viewRef},
                          {QStringLiteral("state_token"), payload.value(QStringLiteral("state_token"))},
                          {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                              {QStringLiteral("track_ref"), grTrack.value(QStringLiteral("track_ref"))},
                              {QStringLiteral("width"), 234.0}}}}},
                         &ok);
  QVERIFY2(ok, qPrintable(json(payload)));
  QCOMPARE(payload.value(QStringLiteral("status")).toString(), QStringLiteral("applied"));
  QCOMPARE(payload.value(QStringLiteral("readback")).toObject().value(QStringLiteral("tracks")).toArray().first().toObject().value(QStringLiteral("width")).toDouble(), 234.0);
  if (WellComposite::WellCompositePanel *panel = fixture.panel())
    WellCompositeStore::clearSessionTracks(panel->projectName(), panel->wellName());
}

void TestK2WellDisplayModel::mainWindowAttachAndAppWiringReachTheRealPreviewHost()
{
  // 真实 PaleoMainWindow + 组装根生产函数 installAgentWellDisplay（与 main.cpp 同一
  // 调用）：主窗侧工厂幂等，再装配不重复建对象；观察经主窗自己的预览标签宿主回答。
  AppContext context(qEnvironmentVariable("QGIS_PREFIX_PATH"));
  QVERIFY2(context.ready(), "AppContext failed to bring up QgisRuntime");
  PaleoMainWindow window(context.canvasCtl(), context.projectSvc(), context.layerSvc(),
                         context.toolSvc(), context.selection());
  AgentWellDisplayAdapter *const adapter = window.attachAgentWellDisplay();
  QVERIFY(adapter);
  QCOMPARE(window.attachAgentWellDisplay(), adapter); // 幂等：同一实例
  AiChatController chat;
  auto *display = installAgentWellDisplay(chat.toolRunner(), &chat, &window);
  QVERIFY(display);
  QCOMPARE(installAgentWellDisplay(chat.toolRunner(), &chat, &window), display);
  QCOMPARE(window.findChildren<AgentWellDisplayAdapter *>().size(), 1);
  QCOMPARE(chat.findChildren<paleo::agent::welldisplay::AgentWellDisplay *>().size(), 1);
  // 主窗的预览标签宿主此刻没有打开任何井曲线视图：list 如实返回空页。
  const Outcome listed = runDisplay(*display, QString::fromLatin1(wd::kViewListTool), QJsonObject(),
                                    nullptr);
  QVERIFY2(listed.delivered() && listed.ok(), qPrintable(json(listed.payload())));
  QCOMPARE(listed.payload().value(QStringLiteral("views")).toArray().size(), 0);
  QCOMPARE(listed.payload().value(QStringLiteral("total_count")).toInt(), 0);
}

int main(int argc, char *argv[])
{
  if (!QgisRuntime::initialize()) {
    qFatal("QgisRuntime::initialize failed");
    return 1;
  }
  TestK2WellDisplayModel test;
  const int rc = QTest::qExec(&test, argc, argv);
  QgisRuntime::shutdown();
  return rc;
}

#include "tst_k2_well_display_model.moc"
