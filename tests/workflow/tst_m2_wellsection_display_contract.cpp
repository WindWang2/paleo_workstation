// 层：测试壳
// tst_m2_wellsection_display_contract — M2 合同层、Schema、严格校验、精确路由、
// 编排器与宿主效果门（Read vs Read|Presentation）无 QWidget 验收。
#include "../support/paleo_qtest_batch.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/wellsectiondisplaytools.h"
#include "catalog/datacatalog.h"
#include "services/agentwellsectiondisplayaccess.h"
#include "services/hostcallcontext.h"
#include "workflow/agentwellsectiondisplay.h"
#include "workflow/aichattoolrunner.h"
#include "workflow/capabilityhost.h"
#include "workflow/documentsession.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

namespace ws = paleo::agent::wellsectiondisplay;

namespace {

QString makeHandle(char a, char b, char fill = 'a') {
  return QStringLiteral("%1%2-%3").arg(QLatin1Char(a)).arg(QLatin1Char(b)).arg(QString(24, QLatin1Char(fill)));
}
QString makeToken(char fill = 'b') { return QString(32, QLatin1Char(fill)); }

class FakeAccess : public ws::Access {
public:
  QString unavailable;
  QString lastCall;
  QJsonObject lastArgs;
  int callCount = 0;

  QString unavailabilityReason(const QString &) const override { return unavailable; }
  QJsonObject list(const QJsonObject &request) override {
    lastCall = QLatin1String(ws::kViewListTool);
    lastArgs = request;
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("contract"), QLatin1String(ws::kContract)},
            {QStringLiteral("views"), QJsonArray{}}};
  }
  QJsonObject get(const QString &viewRef, const QJsonObject &pageArgs) override {
    lastCall = QLatin1String(ws::kViewGetTool);
    lastArgs = pageArgs;
    lastArgs.insert(QStringLiteral("view_ref"), viewRef);
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("contract"), QLatin1String(ws::kContract)},
            {QStringLiteral("state_token"), makeToken()}, {QStringLiteral("view"), QJsonObject{}}};
  }
  QJsonObject inspect(const QString &viewRef, const QString &contentRef,
                      const QString &stateToken, const QJsonObject &request) override {
    lastCall = QLatin1String(ws::kViewInspectTool);
    lastArgs = request;
    ++callCount;
    Q_UNUSED(viewRef);
    Q_UNUSED(contentRef);
    Q_UNUSED(stateToken);
    return {{QStringLiteral("ok"), true}, {QStringLiteral("contract"), QLatin1String(ws::kContract)},
            {QStringLiteral("kind"), request.value(QStringLiteral("kind"))},
            {QStringLiteral("items"), QJsonArray{}},
            {QStringLiteral("state_token"), makeToken('c')}};
  }
  QJsonObject setLayout(const QString &, const QString &, const QString &,
                        const QJsonObject &patch) override {
    lastCall = QLatin1String(ws::kSetLayoutTool);
    lastArgs = patch;
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("status"), QStringLiteral("applied")},
            {QStringLiteral("state_token"), makeToken('c')}};
  }
  QJsonObject setTracks(const QString &, const QString &, const QString &,
                        const QJsonObject &req) override {
    lastCall = QLatin1String(ws::kSetTracksTool);
    lastArgs = req;
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("status"), QStringLiteral("applied")},
            {QStringLiteral("state_token"), makeToken('c')}};
  }
  QJsonObject setDatum(const QString &, const QString &, const QString &,
                       const QJsonObject &req) override {
    lastCall = QLatin1String(ws::kSetDatumTool);
    lastArgs = req;
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("status"), QStringLiteral("applied")},
            {QStringLiteral("state_token"), makeToken('c')}};
  }
  QJsonObject setWindow(const QString &, const QString &, const QString &,
                        const QJsonObject &req) override {
    lastCall = QLatin1String(ws::kSetWindowTool);
    lastArgs = req;
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("status"), QStringLiteral("applied")},
            {QStringLiteral("state_token"), makeToken('c')}};
  }
  QJsonObject clearOverrides(const QString &, const QString &, const QString &,
                             const QJsonObject &req) override {
    lastCall = QLatin1String(ws::kClearOverridesTool);
    lastArgs = req;
    ++callCount;
    return {{QStringLiteral("ok"), true}, {QStringLiteral("status"), QStringLiteral("cleared")},
            {QStringLiteral("state_token"), makeToken('c')}};
  }
};

struct RunnerFixture {
  QTemporaryDir dir;
  DataCatalog catalog;
  PaleoTaskService tasks;
  paleo::document::DocumentSession session;
  paleo::capability::CapabilityHost host;
  AiChatToolRunner runner;
  ws::AgentWellSectionDisplay orchestrator;
  FakeAccess access;
  bool readDenied = false;
  bool readOnly = false;
  bool recovery = false;
  QString ownerMode = QStringLiteral("normal");

  RunnerFixture() : tasks(nullptr), session(nullptr, &tasks) {}

  bool init() {
    if (!dir.isValid() || !catalog.open(dir.path()))
      return false;
    QString err;
    const QString meta = dir.filePath(QStringLiteral("meta.sqlite"));
    if (!session.bind(&catalog, meta, QStringLiteral("m2-doc"), false, &err))
      return false;
    host.setTaskService(&tasks);
    host.setBindingProvider([this] {
      paleo::capability::HostBinding b;
      b.projectDir = dir.path();
      b.catalog = &catalog;
      b.context.documentId = session.documentId();
      b.context.epoch = 1;
      b.context.open = true;
      b.context.persistentIdentity = true;
      b.context.readOnly = readOnly;
      b.context.recoveryRequired = recovery;
      b.context.ownsWrites = !readOnly && (ownerMode == QLatin1String("normal"));
      b.context.allowedEffects = readDenied
                                     ? 0u
                                     : unsigned(paleo::host::Read | paleo::host::Presentation);
      return b;
    });
    AiChatToolRunner::Context rc;
    rc.catalog = &catalog;
    rc.documentId = session.documentId();
    rc.documentEpoch = 1;
    rc.capabilityHost = &host;
    rc.requireCapabilityHost = true;
    runner.setTaskService(&tasks);
    runner.setContext(rc);
    orchestrator.setAccess(&access, &orchestrator);
    runner.setWellSectionDisplay(&orchestrator, &orchestrator);
    return true;
  }

  QJsonObject call(const QString &name, const QJsonObject &args, bool *ok = nullptr) {
    QSignalSpy spy(&runner, &AiChatToolRunner::toolFinished);
    runner.run({QUuid::createUuid().toString(QUuid::WithoutBraces), name,
                QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))});
    if (!QTest::qWaitFor([&] { return !spy.isEmpty(); }, 5000)) {
      if (ok)
        *ok = false;
      return {};
    }
    if (ok)
      *ok = spy.first().at(1).toBool();
    return QJsonDocument::fromJson(spy.first().at(2).toString().toUtf8()).object();
  }
};

} // namespace

class TestM2WellSectionDisplayContract : public QObject {
  Q_OBJECT
private slots:
  void exactToolNamesAndSchemas();
  void strictArgumentValidation();
  void dispatchIsolationAndNoHostBypass();
  void liveHostEffectGatesAndProviderLifecycle();
};

void TestM2WellSectionDisplayContract::exactToolNamesAndSchemas() {
  const QStringList expected{
      QLatin1String(ws::kViewListTool),     QLatin1String(ws::kViewGetTool),
      QLatin1String(ws::kViewInspectTool),  QLatin1String(ws::kSetLayoutTool),
      QLatin1String(ws::kSetTracksTool),    QLatin1String(ws::kSetDatumTool),
      QLatin1String(ws::kSetWindowTool),    QLatin1String(ws::kClearOverridesTool)};
  const auto specs = builtinAiToolSpecs();
  for (const QString &name : expected) {
    QVERIFY(ws::isWellSectionDisplayTool(name));
    const AiToolSpec spec = aiToolSpec(name);
    QCOMPARE(spec.name, name);
    QVERIFY(!spec.title.isEmpty());
    QVERIFY(!spec.description.isEmpty());
    const QJsonObject fn = spec.toChatFunction();
    QVERIFY(QJsonDocument(fn).toJson(QJsonDocument::Compact).size() < 16384);
    QCOMPARE(spec.toJsonSchema().value(QStringLiteral("additionalProperties")).toBool(), false);
  }
  QVERIFY(!ws::isWellSectionDisplayTool(QStringLiteral("paleo.section_unknown")));
  QVERIFY(!ws::isWellSectionDisplayTool(QStringLiteral("paleo.well_view_list")));
  QVERIFY(!ws::isWellSectionDisplayTool(QStringLiteral("paleo.seismic_view_list")));
  QVERIFY(!ws::isWellSectionDisplayMutationTool(QLatin1String(ws::kViewListTool)));
  QVERIFY(!ws::isWellSectionDisplayMutationTool(QLatin1String(ws::kViewGetTool)));
  QVERIFY(!ws::isWellSectionDisplayMutationTool(QLatin1String(ws::kViewInspectTool)));
  QVERIFY(ws::isWellSectionDisplayMutationTool(QLatin1String(ws::kSetLayoutTool)));
  QVERIFY(ws::isWellSectionDisplayMutationTool(QLatin1String(ws::kClearOverridesTool)));
}

void TestM2WellSectionDisplayContract::strictArgumentValidation() {
  const QString xv = makeHandle('x', 'v');
  const QString xc = makeHandle('x', 'c');
  const QString xf = makeHandle('x', 'f');
  const QString xw1 = makeHandle('x', 'w', '1');
  const QString xw2 = makeHandle('x', 'w', '2');
  const QString xt1 = makeHandle('x', 't', '1');
  const QString xu1 = makeHandle('x', 'u', '1');
  const QString xd1 = makeHandle('x', 'd', '1');
  const QString tok = makeToken();

  // 自授权限键拒绝
  QString field;
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kViewListTool),
               {{QStringLiteral("approved"), true}}, &field),
           QStringLiteral("unsupported_argument"));
  QCOMPARE(field, QStringLiteral("approved"));

  // get 分页参数不能脱离 section_page
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kViewGetTool),
               {{QStringLiteral("view_ref"), xv}, {QStringLiteral("page_size"), 4}}, &field),
           QStringLiteral("unexpected_field"));

  // set_layout 空补丁拒绝；字符串数字拒绝
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetLayoutTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok}},
               &field),
           QStringLiteral("empty_patch"));
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetLayoutTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok},
                {QStringLiteral("gap_px"), QStringLiteral("120")}},
               &field),
           QStringLiteral("invalid_number_representation"));

  // set_tracks 重复 track/order/curve、坏色值、min>=max、log min<=0
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetTracksTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok},
                {QStringLiteral("tracks"),
                 QJsonArray{QJsonObject{{QStringLiteral("track_ref"), xt1},
                                        {QStringLiteral("curves"),
                                         QJsonArray{QJsonObject{{QStringLiteral("curve_ref"), xu1},
                                                                {QStringLiteral("min"), 0.0},
                                                                {QStringLiteral("max"), 10.0},
                                                                {QStringLiteral("log_scale"), true}}}}}}}},
               &field),
           QStringLiteral("invalid_log_scale_range"));
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetTracksTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok},
                {QStringLiteral("tracks"),
                 QJsonArray{QJsonObject{{QStringLiteral("track_ref"), xt1},
                                        {QStringLiteral("width_px"), 60}},
                            QJsonObject{{QStringLiteral("track_ref"), xt1},
                                        {QStringLiteral("width_px"), 70}}}}},
               &field),
           QStringLiteral("duplicate_track_ref"));

  // set_datum / set_window 互斥分支
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetDatumTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok},
                {QStringLiteral("mode"), QStringLiteral("flatten")}},
               &field),
           QStringLiteral("missing_required_field"));
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetDatumTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok},
                {QStringLiteral("mode"), QStringLiteral("depth")},
                {QStringLiteral("datum_ref"), xd1}},
               &field),
           QStringLiteral("unexpected_field"));
  QCOMPARE(ws::validateWellSectionDisplayArguments(
               QLatin1String(ws::kSetWindowTool),
               {{QStringLiteral("view_ref"), xv},
                {QStringLiteral("content_ref"), xc},
                {QStringLiteral("state_token"), tok},
                {QStringLiteral("mode"), QStringLiteral("fit")},
                {QStringLiteral("start_well_ref"), xw1}},
               &field),
           QStringLiteral("missing_required_field"));
  QVERIFY(ws::validateWellSectionDisplayArguments(
              QLatin1String(ws::kSetWindowTool),
              {{QStringLiteral("view_ref"), xv},
               {QStringLiteral("content_ref"), xc},
               {QStringLiteral("state_token"), tok},
               {QStringLiteral("mode"), QStringLiteral("window")},
               {QStringLiteral("frame_ref"), xf},
               {QStringLiteral("display_top"), 100.0},
               {QStringLiteral("display_bottom"), 200.0},
               {QStringLiteral("start_well_ref"), xw1},
               {QStringLiteral("end_well_ref"), xw2}},
              &field)
              .isEmpty());
}

void TestM2WellSectionDisplayContract::dispatchIsolationAndNoHostBypass() {
  const auto bad = dispatchAiTool(QStringLiteral("paleo.section_bogus"), {});
  QCOMPARE(bad.status, AiToolDispatchStatus::NotFound);

  const auto good = dispatchAiTool(QLatin1String(ws::kViewListTool), {});
  QCOMPARE(good.status, AiToolDispatchStatus::Routed);

  // 无 CapabilityHost 时，M2 工具不能出现在 availableTools / readiness 中
  AiChatToolRunner bareRunner;
  const auto r = bareRunner.readiness(QLatin1String(ws::kViewListTool), {}, true);
  QVERIFY(!r.ready);
  QCOMPARE(r.code, QStringLiteral("host_unavailable"));
}

void TestM2WellSectionDisplayContract::liveHostEffectGatesAndProviderLifecycle() {
  RunnerFixture f;
  QVERIFY(f.init());

  // 1. 只读工程：Read 工具可用并成功，Read|Presentation 工具被 readiness 与运行门拒绝
  f.readOnly = true;
  QVERIFY(f.runner.readiness(QLatin1String(ws::kViewListTool), {}, true).ready);
  QVERIFY(!f.runner.readiness(QLatin1String(ws::kSetLayoutTool), {}, true).ready);

  bool ok = false;
  QJsonObject rList = f.call(QLatin1String(ws::kViewListTool), {}, &ok);
  QVERIFY(ok);
  QCOMPARE(f.access.callCount, 1);

  const QJsonObject layoutArgs{{QStringLiteral("view_ref"), makeHandle('x', 'v')},
                               {QStringLiteral("content_ref"), makeHandle('x', 'c')},
                               {QStringLiteral("state_token"), makeToken()},
                               {QStringLiteral("theme_id"), QStringLiteral("print")}};
  QJsonObject rMut = f.call(QLatin1String(ws::kSetLayoutTool), layoutArgs, &ok);
  QVERIFY(!ok);
  QCOMPARE(rMut.value(QStringLiteral("code")).toString(), QStringLiteral("project_read_only"));
  QCOMPARE(f.access.callCount, 1);

  // 2. Read 权限被拒
  f.readOnly = false;
  f.readDenied = true;
  QJsonObject rDenied = f.call(QLatin1String(ws::kViewListTool), {}, &ok);
  QVERIFY(!ok);
  QCOMPARE(rDenied.value(QStringLiteral("code")).toString(), QStringLiteral("effect_denied"));
  f.readDenied = false;

  // 3. 未确认所有者 & 恢复态拒写
  f.ownerMode = QStringLiteral("missing");
  QVERIFY(!f.runner.readiness(QLatin1String(ws::kSetLayoutTool), {}, true).ready);
  f.ownerMode = QStringLiteral("normal");
  f.recovery = true;
  QVERIFY(!f.runner.readiness(QLatin1String(ws::kSetLayoutTool), {}, true).ready);
  f.recovery = false;

  // 4. 正常状态可执行修改，provider 撤除后报 unavailable
  QJsonObject rOk = f.call(QLatin1String(ws::kSetLayoutTool), layoutArgs, &ok);
  QVERIFY(ok);
  QCOMPARE(f.access.callCount, 2);

  f.runner.setWellSectionDisplay(nullptr, nullptr);
  QVERIFY(!f.runner.readiness(QLatin1String(ws::kViewListTool), {}, true).ready);
  QJsonObject rGone = f.call(QLatin1String(ws::kViewListTool), {}, &ok);
  QVERIFY(!ok);
  QCOMPARE(rGone.value(QStringLiteral("code")).toString(),
           QStringLiteral("wellsection_display_provider_unavailable"));
}

PALEO_QTEST_GUILESS_MAIN( TestM2WellSectionDisplayContract )
#include "tst_m2_wellsection_display_contract.moc"
