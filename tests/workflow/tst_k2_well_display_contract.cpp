// 层：测试壳
// tst_k2_well_display_contract — K2：七个井曲线视图显示原子的合同层（任务书
// W1/W10 的纯合同行）。
//
// 覆盖：工具表精确七名与效果/曝光/契约常量、入参 schema（additionalProperties
// 关闭、tracks 条目形状）、嵌套参数严格校验的机器码、精确名称分派（不吞 I4
// paleo.open_well_view 与任何前缀变体）、编排器对受信 catalog 的目标解析（唯一
// 已决井/版本归属/受管 LAS 或模型来源边界）、provider 缺位、同步工具透传，以及
// 打开的有限截止、迟到/重复回调丢弃、取消与顶替。视图侧行为（真实面板/真实
// DataPreviewTabs）在 tst_k2_well_display_panel / _views / _model / _pi 覆盖；
// 这里用记录调用的 Fake Access 证明「拒绝发生在任何视图动作之前」。
#include "../support/paleo_qtest_batch.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

#include "ai/chat/domaintools.h"
#include "ai/chat/welldisplaytools.h"
#include "catalog/datacatalog.h"
#include "metadata/paleoprojectstore.h"
#include "services/agentwelldisplayaccess.h"
#include "../k2_well_display_outcome.h"
#include "workflow/agentwelldisplay.h"

namespace wd = paleo::agent::welldisplay;

using k2_fixture::Outcome;
using k2_fixture::request;
using k2_fixture::runDisplay;
using k2_fixture::waitDelivered;

namespace {

QJsonObject result(bool ok, const QString &code, QJsonObject facts = QJsonObject()) {
  QJsonObject payload{{QStringLiteral("ok"), ok}, {QStringLiteral("contract"), QLatin1String(wd::kContract)}};
  if (!code.isEmpty())
    payload.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    payload.insert(it.key(), it.value());
  return payload;
}

// 记录调用的假视图访问：不碰任何 QWidget。
class FakeAccess : public QObject, public wd::Access
{
public:
  QString unavailableReason;
  QStringList calls;
  QString openMode = QStringLiteral("hold"); // hold | sync | reject
  int openCalls = 0;
  int cancelOpenCalls = 0; // 编排层 cancel 是否到达视图访问层
  QString openedAsset, openedVersion, openedWell;
  Completion held;
  QVector<Completion> heldAll; // 每次打开的回调（验证迟到/串台回调按代次丢弃）
  QJsonObject nextResult = result(true, QString(), {{QStringLiteral("tag"), QStringLiteral("fake")}});

  QString unavailabilityReason(const QString &name, bool *catalogRequired) const override {
    if (catalogRequired)
      *catalogRequired = name == QLatin1String(wd::kOpenCurveViewTool);
    return unavailableReason;
  }
  QJsonObject list(const QJsonObject &) override {
    calls.append(QStringLiteral("list"));
    return nextResult;
  }
  QJsonObject get(const QString &viewRef) override {
    calls.append(QStringLiteral("get:") + viewRef);
    return nextResult;
  }
  QJsonObject open(const QString &assetId, const QString &versionId, const QString &wellId,
                   const Completion &done) override {
    ++openCalls;
    openedAsset = assetId;
    openedVersion = versionId;
    openedWell = wellId;
    if (openMode == QLatin1String("reject"))
      return result(false, QStringLiteral("preview_unavailable"), {{QStringLiteral("status"), QStringLiteral("failed")}});
    if (openMode == QLatin1String("sync")) {
      done(result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")},
                                    {QStringLiteral("view_ref"), QStringLiteral("wv-0123456789abcdef01234567")},
                                    {QStringLiteral("generation"), 7}}));
      return {};
    }
    held = done;
    heldAll.append(done);
    return {};
  }
  QJsonObject setTracks(const QString &viewRef, const QString &token, const QJsonArray &) override {
    calls.append(QStringLiteral("set_tracks:") + viewRef + QLatin1Char(':') + token);
    return nextResult;
  }
  QJsonObject setCurveDisplay(const QString &, const QString &trackRef, const QString &curveRef,
                              const QString &, const QJsonObject &) override {
    calls.append(QStringLiteral("set_curve_display:") + trackRef + QLatin1Char(':') + curveRef);
    return nextResult;
  }
  QJsonObject setDepthView(const QString &, const QString &, const QJsonObject &) override {
    calls.append(QStringLiteral("set_depth_view"));
    return nextResult;
  }
  QJsonObject clearOverrides(const QString &, const QString &) override {
    calls.append(QStringLiteral("clear_overrides"));
    return nextResult;
  }
  void cancelOpen() override { ++cancelOpenCalls; }
  void complete(const QJsonObject &facts) {
    const Completion done = held;
    held = nullptr;
    if (done)
      done(facts);
  }
  void completeAt(int index, const QJsonObject &facts) {
    if (index >= 0 && index < heldAll.size() && heldAll.at(index))
      heldAll.at(index)(facts);
  }
};


const QString kValidView = QStringLiteral("wv-0123456789abcdef01234567");
const QString kValidTrack = QStringLiteral("tk-0123456789abcdef01234567");
const QString kValidCurve = QStringLiteral("cv-0123456789abcdef01234567");
const QString kValidToken = QStringLiteral("0123456789abcdef0123456789abcdef");

QJsonObject openArgs(const QString &asset, const QString &version, const QString &well) {
  return {{QStringLiteral("asset_id"), asset}, {QStringLiteral("version_id"), version},
          {QStringLiteral("well_id"), well}};
}

// 真实目录（临时工程，无 QGIS/GUI）：资产/版本/井/链接按受信宿主口径登记。
struct CatalogFixture {
  QTemporaryDir tmp;
  PaleoProjectStore store;
  DataCatalog catalog;
  QString project = tmp.filePath(QStringLiteral("project"));
  QString meta = project + QStringLiteral("/project.sqlite");
  QString error, wellA, wellB;
  bool open() {
    if (!QDir().mkpath(project))
      return false;
    store.setProjectPaths(project + QStringLiteral("/project.qgz"), project + QStringLiteral("/project.gpkg"), meta);
    if (!catalog.open(project, &error))
      return false;
    // 同名井：名称相同，业务 ID 不同——目标解析只认 ID。
    wellA = addWell(QStringLiteral("ent-well-a"), QStringLiteral("SAME-WELL"));
    wellB = addWell(QStringLiteral("ent-well-b"), QStringLiteral("SAME-WELL"));
    return !wellA.isEmpty();
  }
  QString addWell(const QString &id, const QString &name) {
    CatalogEntity entity;
    entity.id = id;
    entity.entityType = QStringLiteral("well");
    entity.name = name;
    return catalog.addEntity(entity, &error) ? id : QString();
  }
  QString addLog(const QString &id, const QString &fileName, bool templateFlag, qlonglong modelSource) {
    CatalogAsset asset;
    asset.id = id;
    asset.type = QStringLiteral("well_log");
    asset.format = QStringLiteral("las");
    asset.displayName = fileName;
    if (!catalog.addAsset(asset, &error))
      return {};
    CatalogVersion version;
    version.id = id + QStringLiteral("-v1");
    version.assetId = id;
    version.stage = QStringLiteral("RAW");
    version.managed = true;
    version.fileName = fileName;
    version.path = QStringLiteral("RAW/") + id + QStringLiteral("/") + version.id + QLatin1Char('/') + fileName;
    if (templateFlag)
      version.extra.insert(QStringLiteral("logCompositeTemplate"), true);
    if (modelSource > 0)
      version.extra.insert(QStringLiteral("areaModelSourceId"), modelSource);
    return catalog.addVersion(version, &error) ? version.id : QString();
  }
  bool link(const QString &asset, const QString &well, bool unresolved = false) {
    EntityAssetLink item;
    item.entityType = QStringLiteral("well");
    item.entityId = well;
    item.assetId = asset;
    item.role = QStringLiteral("well_log");
    item.unresolved = unresolved;
    return catalog.addLink(item, &error);
  }
};

} // namespace

class TestK2WellDisplayContract : public QObject
{
  Q_OBJECT

private slots:
  void toolRegistryExposesExactSevenNames();
  void schemaClosesUnknownKeysAndShapesTrackPatches();
  void strictValidationGivesMachineCodes();
  void dispatchRoutesExactNamesOnly();
  void providerMissingAndReasonsPassThrough();
  void syncToolsPassThroughWithoutCatalog();
  void openResolvesTargetAgainstTrustedCatalog();
  void openDeadlinePendingAndLateCallbacksDropped();
  void openCancelAndSupersedeDeliverOnce();
  void scaleLimitsOutsideFloatRangeAreRejected();
};

void TestK2WellDisplayContract::toolRegistryExposesExactSevenNames()
{
  const QStringList readTools{QString::fromLatin1(wd::kViewListTool), QString::fromLatin1(wd::kViewGetTool),
                              QString::fromLatin1(wd::kOpenCurveViewTool)};
  const QStringList mutationTools{QString::fromLatin1(wd::kSetTracksTool),
                                  QString::fromLatin1(wd::kSetCurveDisplayTool),
                                  QString::fromLatin1(wd::kSetDepthViewTool),
                                  QString::fromLatin1(wd::kClearOverridesTool)};
  QStringList names;
  for (const AiToolSpec &spec : builtinAiToolSpecs())
    names.append(spec.name);
  for (const QString &name : readTools + mutationTools) {
    QVERIFY2(names.count(name) == 1, qPrintable(name)); // 无重名、恰一次登记
    const AiToolSpec spec = aiToolSpec(name);
    QCOMPARE(spec.name, name);
    QVERIFY(!spec.requiresLocalOrt && !spec.legacyAdapter);
    QCOMPARE(spec.exposure, CapabilityExposure::Callable);
    QVERIFY(spec.resultSchemaJson.contains(QLatin1String(wd::kContract)));
    QCOMPARE(spec.effects, unsigned(readTools.contains(name)
                                        ? paleo::host::Read
                                        : paleo::host::Read | paleo::host::Presentation));
    QCOMPARE(spec.effectsForArguments({}), spec.effects); // 效果不随实参放宽
    QVERIFY(wd::isWellDisplayTool(name));
    QCOMPARE(wd::isWellDisplayMutationTool(name), mutationTools.contains(name));
    QCOMPARE(spec.toJsonSchema().value(QStringLiteral("additionalProperties")).toBool(false), false);
    // 失败回执可带的事实字段在结果 schema 里声明（additionalProperties:false 下不得缺）。
    const QJsonObject resultSchema =
        QJsonDocument::fromJson(spec.resultSchemaJson.toUtf8()).object();
    QCOMPARE(resultSchema.value(QStringLiteral("additionalProperties")).toBool(false), false);
    for (const char *key : {"status", "detail", "reason", "field"})
      QVERIFY2(resultSchema.value(QStringLiteral("properties")).toObject().contains(QLatin1String(key)), key);
  }
  // I4 的井资料打开入口仍在且与 K2 打开入口互为独立工具。
  QVERIFY(names.contains(QStringLiteral("paleo.open_well_view")));
  QVERIFY(!wd::isWellDisplayTool(QStringLiteral("paleo.open_well_view")));
  QVERIFY(!wd::isWellDisplayTool(QStringLiteral("paleo.well_view")));
  QVERIFY(!wd::isWellDisplayTool(QStringLiteral("paleo.well_view_set")));
}

void TestK2WellDisplayContract::schemaClosesUnknownKeysAndShapesTrackPatches()
{
  const AiToolSpec setTracks = aiToolSpec(QString::fromLatin1(wd::kSetTracksTool));
  const QJsonObject schema = setTracks.toJsonSchema();
  QCOMPARE(schema.value(QStringLiteral("required")).toArray().size(), 3);
  const QJsonObject tracks = schema.value(QStringLiteral("properties")).toObject()
                                 .value(QStringLiteral("tracks")).toObject();
  QCOMPARE(tracks.value(QStringLiteral("type")).toString(), QStringLiteral("array"));
  QCOMPARE(tracks.value(QStringLiteral("maxItems")).toInt(), wd::kMaxPatches);
  const QJsonObject item = tracks.value(QStringLiteral("items")).toObject();
  QCOMPARE(item.value(QStringLiteral("additionalProperties")).toBool(true), false);
  QCOMPARE(item.value(QStringLiteral("required")).toArray(),
           (QJsonArray{QStringLiteral("track_ref")}));
  QCOMPARE(item.value(QStringLiteral("properties")).toObject().size(), 6);
  // 描述与校验同一词表：深度单位枚举进 schema。
  const AiToolSpec depth = aiToolSpec(QString::fromLatin1(wd::kSetDepthViewTool));
  const QJsonObject properties = depth.toJsonSchema().value(QStringLiteral("properties")).toObject();
  QCOMPARE(properties.value(QStringLiteral("unit")).toObject().value(QStringLiteral("enum")).toArray(),
           (QJsonArray{QStringLiteral("m"), QStringLiteral("ft")}));
  QCOMPARE(properties.value(QStringLiteral("mode")).toObject().value(QStringLiteral("enum")).toArray(),
           (QJsonArray{QStringLiteral("window"), QStringLiteral("fit")}));
  // 自授权限键不在任何 K2 工具的入参表里。
  for (const QString &name : {QString::fromLatin1(wd::kViewListTool), QString::fromLatin1(wd::kViewGetTool),
                              QString::fromLatin1(wd::kOpenCurveViewTool), QString::fromLatin1(wd::kSetTracksTool),
                              QString::fromLatin1(wd::kSetCurveDisplayTool), QString::fromLatin1(wd::kSetDepthViewTool),
                              QString::fromLatin1(wd::kClearOverridesTool)}) {
    const QStringList keys = aiToolSpec(name).toJsonSchema().value(QStringLiteral("properties")).toObject().keys();
    for (const char *forbidden : {"approved", "actor", "scope", "path", "qss", "script"})
      QVERIFY(!keys.contains(QLatin1String(forbidden)));
  }
}

void TestK2WellDisplayContract::strictValidationGivesMachineCodes()
{
  QString field;
  const QString open = QString::fromLatin1(wd::kOpenCurveViewTool);
  // 自授权限键：机器码 + 字段，而不是泛化文案。
  QJsonObject args = openArgs(QStringLiteral("ast-1"), QStringLiteral("ver-1"), QStringLiteral("ent-1"));
  args.insert(QStringLiteral("approved"), true);
  QCOMPARE(wd::validateWellDisplayArguments(open, args, &field), QStringLiteral("unsupported_argument"));
  QCOMPARE(field, QStringLiteral("approved"));
  QCOMPARE(aiToolSpec(open).validateExternalArguments(args, &field), QStringLiteral("unsupported_argument"));
  QCOMPARE(aiToolSpec(open).validateParameters(args), QStringLiteral("unsupported_argument"));

  const QString list = QString::fromLatin1(wd::kViewListTool);
  QCOMPARE(wd::validateWellDisplayArguments(list, {{QStringLiteral("page_size"), 0}}, &field),
           QStringLiteral("argument_out_of_range"));
  QCOMPARE(wd::validateWellDisplayArguments(list, {{QStringLiteral("page_size"), 2.5}}, &field),
           QStringLiteral("invalid_integer_representation"));
  QCOMPARE(field, QStringLiteral("page_size"));
  QVERIFY(wd::validateWellDisplayArguments(list, {{QStringLiteral("page_size"), 8}}).isEmpty());

  const QString get = QString::fromLatin1(wd::kViewGetTool);
  QCOMPARE(wd::validateWellDisplayArguments(get, {{QStringLiteral("view_ref"), QStringLiteral("wv-xyz")}}, &field),
           QStringLiteral("invalid_view_ref"));
  QCOMPARE(wd::validateWellDisplayArguments(get, {{QStringLiteral("view_ref"), kValidTrack}}, &field),
           QStringLiteral("invalid_view_ref"));

  const QString setTracks = QString::fromLatin1(wd::kSetTracksTool);
  const QJsonObject base{{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken}};
  const auto patch = [](QJsonObject fields) {
    fields.insert(QStringLiteral("track_ref"), kValidTrack);
    return fields;
  };
  QCOMPARE(wd::validateWellDisplayArguments(setTracks, {{QStringLiteral("view_ref"), kValidView},
                                                        {QStringLiteral("state_token"), QStringLiteral("short")}},
                                           &field),
           QStringLiteral("invalid_state_token"));
  QCOMPARE(wd::validateWellDisplayArguments(setTracks, base, &field), QStringLiteral("invalid_tracks"));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), QJsonArray{patch(QJsonObject())}}},
               &field),
           QStringLiteral("no_display_field"));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), QJsonArray{patch({{QStringLiteral("width"), 10.0}})}}},
               &field),
           QStringLiteral("argument_out_of_range"));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), QJsonArray{patch({{QStringLiteral("visible"), QStringLiteral("no")}})}}},
               &field),
           QStringLiteral("invalid_boolean_representation"));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), QJsonArray{patch({{QStringLiteral("title"), QStringLiteral("x")}})}}},
               &field),
           QStringLiteral("unsupported_track_field"));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), QJsonArray{patch({{QStringLiteral("width"), 150.0}}),
                                                                 patch({{QStringLiteral("width"), 160.0}})}}},
               &field),
           QStringLiteral("duplicate_track_ref"));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), QJsonArray{patch({{QStringLiteral("grid_density"), 4}})}}},
               &field),
           QStringLiteral("argument_out_of_range"));
  QJsonArray many;
  for (int i = 0; i <= wd::kMaxPatches; ++i)
    many.append(patch({{QStringLiteral("order"), i}}));
  QCOMPARE(wd::validateWellDisplayArguments(
               setTracks, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("state_token"), kValidToken},
                           {QStringLiteral("tracks"), many}},
               &field),
           QStringLiteral("argument_out_of_range"));

  const QString curve = QString::fromLatin1(wd::kSetCurveDisplayTool);
  const QJsonObject curveBase{{QStringLiteral("view_ref"), kValidView},
                              {QStringLiteral("track_ref"), kValidTrack},
                              {QStringLiteral("curve_ref"), kValidCurve},
                              {QStringLiteral("state_token"), kValidToken}};
  QCOMPARE(wd::validateWellDisplayArguments(curve, curveBase, &field),
           QStringLiteral("no_display_field"));
  QCOMPARE(wd::validateWellDisplayArguments(curve, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("track_ref"), kValidTrack},
                                                    {QStringLiteral("curve_ref"), kValidCurve},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("scale_min"), 20.0},
                                                    {QStringLiteral("scale_max"), 10.0}},
                                     &field),
           QStringLiteral("invalid_scale_range"));
  QCOMPARE(wd::validateWellDisplayArguments(curve, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("track_ref"), kValidTrack},
                                                    {QStringLiteral("curve_ref"), kValidCurve},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("logarithmic"), true},
                                                    {QStringLiteral("scale_min"), 0.0}},
                                     &field),
           QStringLiteral("invalid_log_range"));
  QCOMPARE(wd::validateWellDisplayArguments(curve, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("track_ref"), kValidTrack},
                                                    {QStringLiteral("curve_ref"), kValidCurve},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("color"), QStringLiteral("red")}},
                                     &field),
           QStringLiteral("invalid_color"));
  QCOMPARE(wd::validateWellDisplayArguments(curve, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("track_ref"), kValidTrack},
                                                    {QStringLiteral("curve_ref"), kValidCurve},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("line_width"), 9.0}},
                                     &field),
           QStringLiteral("argument_out_of_range"));

  const QString depth = QString::fromLatin1(wd::kSetDepthViewTool);
  QCOMPARE(wd::validateWellDisplayArguments(depth, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("mode"), QStringLiteral("fit")},
                                                    {QStringLiteral("top"), 10.0}},
                                     &field),
           QStringLiteral("unexpected_depth_field"));
  QCOMPARE(wd::validateWellDisplayArguments(depth, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("mode"), QStringLiteral("window")},
                                                    {QStringLiteral("top"), 10.0}},
                                     &field),
           QStringLiteral("missing_required_field"));
  QCOMPARE(wd::validateWellDisplayArguments(depth, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("mode"), QStringLiteral("window")},
                                                    {QStringLiteral("top"), 200.0},
                                                    {QStringLiteral("bottom"), 100.0}},
                                     &field),
           QStringLiteral("depth_window_invalid"));
  QCOMPARE(wd::validateWellDisplayArguments(depth, {{QStringLiteral("view_ref"), kValidView},
                                                    {QStringLiteral("state_token"), kValidToken},
                                                    {QStringLiteral("mode"), QStringLiteral("diagonal")}},
                                     &field),
           QStringLiteral("invalid_depth_mode"));
  QVERIFY(wd::validateWellDisplayArguments(depth, {{QStringLiteral("view_ref"), kValidView},
                                                   {QStringLiteral("state_token"), kValidToken},
                                                   {QStringLiteral("mode"), QStringLiteral("window")},
                                                   {QStringLiteral("top"), 1000.0},
                                                   {QStringLiteral("bottom"), 2000.0},
                                                   {QStringLiteral("unit"), QStringLiteral("ft")},
                                                   {QStringLiteral("display_unit"), QStringLiteral("m")}})
              .isEmpty());
}

void TestK2WellDisplayContract::dispatchRoutesExactNamesOnly()
{
  QCOMPARE(dispatchAiTool(QString::fromLatin1(wd::kViewListTool), {}).status, AiToolDispatchStatus::Routed);
  QCOMPARE(dispatchAiTool(QString::fromLatin1(wd::kViewGetTool), {{QStringLiteral("view_ref"), kValidView}}).status,
           AiToolDispatchStatus::Routed);
  QCOMPARE(dispatchAiTool(QString::fromLatin1(wd::kOpenCurveViewTool),
                          openArgs(QStringLiteral("ast-1"), QStringLiteral("ver-1"), QStringLiteral("ent-1")))
               .status,
           AiToolDispatchStatus::Routed);
  // 前缀变体与任何未登记名不被本族吞掉；兄弟族的工具仍各自可路由。
  for (const char *name : {"paleo.well_view", "paleo.well_view_set", "paleo.well_view_list_v2",
                           "paleo.open_curve_views", "paleo.well_views"})
    QCOMPARE(dispatchAiTool(QLatin1String(name), {}).status, AiToolDispatchStatus::NotFound);
  QCOMPARE(dispatchAiTool(QStringLiteral("paleo.open_well_view"), openArgs(QStringLiteral("w"), QStringLiteral("a"), QStringLiteral("v"))).status,
           AiToolDispatchStatus::Routed);
  QCOMPARE(dispatchAiTool(QStringLiteral("paleo.map_layers"), {}).status, AiToolDispatchStatus::Routed);
  // 实参类型不合格 = Disabled（工具名已知但调用不成），原因进 note。
  const AiToolDispatch invalid = dispatchAiTool(QString::fromLatin1(wd::kViewGetTool),
                                                {{QStringLiteral("view_ref"), 42}});
  QCOMPARE(invalid.status, AiToolDispatchStatus::Disabled);
}

void TestK2WellDisplayContract::providerMissingAndReasonsPassThrough()
{
  paleo::agent::welldisplay::AgentWellDisplay display;
  bool catalogRequired = false;
  QCOMPARE(display.unavailabilityReason(QString::fromLatin1(wd::kViewGetTool), &catalogRequired),
           QStringLiteral("well_display_provider_unavailable"));
  QVERIFY(!catalogRequired);
  QCOMPARE(display.unavailabilityReason(QStringLiteral("paleo.open_well_view")), QStringLiteral("tool_not_found"));
  // 无 owner 的供给按未安装处理（诚实缺位优于悬垂可用性）。
  FakeAccess orphan;
  display.setAccess(&orphan, nullptr);
  QCOMPARE(display.unavailabilityReason(QString::fromLatin1(wd::kViewGetTool)),
           QStringLiteral("well_display_provider_unavailable"));
  FakeAccess access;
  display.setAccess(&access, &access);
  // 只有打开需要工程目录；provider 自身的原因原样透传（readiness 与调用同因）。
  QCOMPARE(display.unavailabilityReason(QString::fromLatin1(wd::kOpenCurveViewTool), &catalogRequired),
           QString());
  QVERIFY(catalogRequired);
  QCOMPARE(display.unavailabilityReason(QString::fromLatin1(wd::kViewGetTool), &catalogRequired), QString());
  QVERIFY(!catalogRequired);
  access.unavailableReason = QStringLiteral("well_display_provider_unavailable");
  QCOMPARE(display.unavailabilityReason(QString::fromLatin1(wd::kViewGetTool)), access.unavailableReason);
  access.unavailableReason.clear();
}

void TestK2WellDisplayContract::syncToolsPassThroughWithoutCatalog()
{
  FakeAccess access;
  paleo::agent::welldisplay::AgentWellDisplay display;
  display.setAccess(&access, &access);
  const QString list = QString::fromLatin1(wd::kViewListTool);
  const QString get = QString::fromLatin1(wd::kViewGetTool);
  const QString setTracks = QString::fromLatin1(wd::kSetTracksTool);
  const QString setCurve = QString::fromLatin1(wd::kSetCurveDisplayTool);
  const QString setDepth = QString::fromLatin1(wd::kSetDepthViewTool);
  const QString clear = QString::fromLatin1(wd::kClearOverridesTool);
  // list/get 与四个修改都不需要工程目录；回执原样透传并带 contract。
  Outcome outcome = runDisplay(display, list, {{QStringLiteral("page_size"), 4}}, nullptr);
  QVERIFY2(outcome.ok(), qPrintable(QJsonDocument(outcome.payload()).toJson(QJsonDocument::Compact)));
  QCOMPARE(outcome.payload().value(QStringLiteral("contract")).toString(), QLatin1String(wd::kContract));
  QCOMPARE(outcome.payload().value(QStringLiteral("tag")).toString(), QStringLiteral("fake"));
  QVERIFY(runDisplay(display, get, {{QStringLiteral("view_ref"), kValidView}}, nullptr).ok());
  const QJsonObject base{{QStringLiteral("view_ref"), kValidView},
                         {QStringLiteral("state_token"), kValidToken}};
  QJsonObject tracksArgs = base;
  tracksArgs.insert(QStringLiteral("tracks"), QJsonArray{QJsonObject{{QStringLiteral("track_ref"), kValidTrack},
                                                                     {QStringLiteral("width"), 200.0}}});
  QVERIFY(runDisplay(display, setTracks, tracksArgs, nullptr).ok());
  QJsonObject curveArgs = base;
  curveArgs.insert(QStringLiteral("track_ref"), kValidTrack);
  curveArgs.insert(QStringLiteral("curve_ref"), kValidCurve);
  curveArgs.insert(QStringLiteral("scale_min"), 5.0);
  QVERIFY(runDisplay(display, setCurve, curveArgs, nullptr).ok());
  QJsonObject depthArgs = base;
  depthArgs.insert(QStringLiteral("mode"), QStringLiteral("fit"));
  QVERIFY(runDisplay(display, setDepth, depthArgs, nullptr).ok());
  QVERIFY(runDisplay(display, clear, base, nullptr).ok());
  const QStringList expectedCalls{QStringLiteral("list"), QStringLiteral("get:") + kValidView,
                                  QStringLiteral("set_tracks:") + kValidView + QLatin1Char(':') + kValidToken,
                                  QStringLiteral("set_curve_display:") + kValidTrack + QLatin1Char(':') + kValidCurve,
                                  QStringLiteral("set_depth_view"), QStringLiteral("clear_overrides")};
  QCOMPARE(access.calls, expectedCalls);
  // 失败回执（如 stale_state_token）同样透传：ok=false 且 code 保留。
  access.nextResult = result(false, QStringLiteral("stale_state_token"));
  outcome = runDisplay(display, clear, base, nullptr);
  QVERIFY(outcome.delivered() && !outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("code")).toString(), QStringLiteral("stale_state_token"));
  // 无效参数：到不了视图层。
  const int before = access.calls.size();
  QJsonObject invalidArgs = base;
  invalidArgs.insert(QStringLiteral("tracks"), QJsonArray{QJsonObject{{QStringLiteral("track_ref"), QStringLiteral("tk-bad")}}});
  outcome = runDisplay(display, setTracks, invalidArgs, nullptr);
  QVERIFY(outcome.delivered() && !outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("code")).toString(), QStringLiteral("invalid_track_ref"));
  QCOMPARE(outcome.payload().value(QStringLiteral("field")).toString(), QStringLiteral("tracks.0.track_ref"));
  QCOMPARE(access.calls.size(), before);
  // 没有打开的工程目录时打开被拒，且不触碰视图层。
  access.nextResult = result(true, QString(), {{QStringLiteral("tag"), QStringLiteral("fake")}});
  outcome = runDisplay(display, QString::fromLatin1(wd::kOpenCurveViewTool),
                       openArgs(QStringLiteral("ast-1"), QStringLiteral("ver-1"), QStringLiteral("ent-1")), nullptr);
  QVERIFY(outcome.delivered() && !outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("code")).toString(), QStringLiteral("catalog_unavailable"));
  QCOMPARE(access.openCalls, 0);
}

void TestK2WellDisplayContract::openResolvesTargetAgainstTrustedCatalog()
{
  CatalogFixture fixture;
  QVERIFY2(fixture.open(), qPrintable(fixture.error));
  FakeAccess access;
  paleo::agent::welldisplay::AgentWellDisplay display;
  display.setAccess(&access, &access);
  const QString open = QString::fromLatin1(wd::kOpenCurveViewTool);
  const auto tryOpen = [&](const QString &asset, const QString &version, const QString &well) {
    return runDisplay(display, open, openArgs(asset, version, well), &fixture.catalog);
  };
  const QString version = fixture.addLog(QStringLiteral("ast-log"), QStringLiteral("A1.las"), false, 0);
  QVERIFY2(!version.isEmpty(), qPrintable(fixture.error));
  QVERIFY(fixture.link(QStringLiteral("ast-log"), fixture.wellA));
  const QString headVersion = [&fixture] {
    CatalogAsset asset;
    asset.id = QStringLiteral("ast-head");
    asset.type = QStringLiteral("well_head");
    asset.displayName = QStringLiteral("ExportWellHead.dat");
    if (!fixture.catalog.addAsset(asset, &fixture.error))
      return QString();
    CatalogVersion item;
    item.id = QStringLiteral("ver-head");
    item.assetId = asset.id;
    item.stage = QStringLiteral("RAW");
    item.fileName = asset.displayName;
    return fixture.catalog.addVersion(item, &fixture.error) ? item.id : QString();
  }();
  QVERIFY(!headVersion.isEmpty());
  QCOMPARE(tryOpen(QStringLiteral("ast-none"), version, fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("unknown_asset"));
  QCOMPARE(tryOpen(QStringLiteral("ast-head"), headVersion, fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("unsupported_well_log_type"));
  QCOMPARE(tryOpen(QStringLiteral("ast-log"), headVersion, fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("version_not_in_asset"));
  // 未关联 / 未决关联 / 多井 / 井不符 / 井实体不存在：不取首个链接、不按同名井匹配。
  QVERIFY(!fixture.addLog(QStringLiteral("ast-orphan"), QStringLiteral("orphan.las"), false, 0).isEmpty());
  QCOMPARE(tryOpen(QStringLiteral("ast-orphan"), QStringLiteral("ast-orphan-v1"), fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("well_not_linked_to_asset"));
  QVERIFY(!fixture.addLog(QStringLiteral("ast-unresolved"), QStringLiteral("unres.las"), false, 0).isEmpty());
  QVERIFY(fixture.link(QStringLiteral("ast-unresolved"), QString(), true));
  QCOMPARE(tryOpen(QStringLiteral("ast-unresolved"), QStringLiteral("ast-unresolved-v1"), fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("well_not_linked_to_asset"));
  QVERIFY(!fixture.addLog(QStringLiteral("ast-multi"), QStringLiteral("multi.las"), false, 0).isEmpty());
  QVERIFY(fixture.link(QStringLiteral("ast-multi"), fixture.wellA));
  QVERIFY(fixture.link(QStringLiteral("ast-multi"), fixture.wellB));
  QCOMPARE(tryOpen(QStringLiteral("ast-multi"), QStringLiteral("ast-multi-v1"), fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("well_link_not_unique"));
  QCOMPARE(tryOpen(QStringLiteral("ast-log"), version, fixture.wellB).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("well_not_linked_to_asset")); // 同名井不是目标
  QCOMPARE(tryOpen(QStringLiteral("ast-log"), version, QStringLiteral("ent-none")).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("well_not_linked_to_asset"));
  // 来源边界：综合模板资料、非 LAS 且无模型来源的 well_log 不在首版范围。
  QVERIFY(!fixture.addLog(QStringLiteral("ast-template"), QStringLiteral("tpl.xml"), true, 0).isEmpty());
  QVERIFY(fixture.link(QStringLiteral("ast-template"), fixture.wellA));
  QCOMPARE(tryOpen(QStringLiteral("ast-template"), QStringLiteral("ast-template-v1"), fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("unsupported_well_log_source"));
  QVERIFY(!fixture.addLog(QStringLiteral("ast-dlis"), QStringLiteral("x.dlis"), false, 0).isEmpty());
  QVERIFY(fixture.link(QStringLiteral("ast-dlis"), fixture.wellA));
  QCOMPARE(tryOpen(QStringLiteral("ast-dlis"), QStringLiteral("ast-dlis-v1"), fixture.wellA).payload().value(QStringLiteral("code")).toString(),
           QStringLiteral("unsupported_well_log_format"));
  QVERIFY(!fixture.addLog(QStringLiteral("ast-model"), QStringLiteral("m.data"), false, 5).isEmpty());
  QVERIFY(fixture.link(QStringLiteral("ast-model"), fixture.wellA));
  QCOMPARE(access.openCalls, 0); // 全部在任何视图动作之前拒绝

  // 合法目标：受管 LAS 与模型来源各一次；视图层收到的是核实后的精确 ID。
  access.openMode = QStringLiteral("sync");
  for (const QString &asset : {QStringLiteral("ast-log"), QStringLiteral("ast-model")}) {
    const Outcome outcome = tryOpen(asset, asset + QStringLiteral("-v1"), fixture.wellA);
    QVERIFY2(outcome.ok(), qPrintable(QJsonDocument(outcome.payload()).toJson(QJsonDocument::Compact)));
    QCOMPARE(outcome.payload().value(QStringLiteral("status")).toString(), QStringLiteral("ready"));
    QCOMPARE(outcome.payload().value(QStringLiteral("view_ref")).toString(),
             QStringLiteral("wv-0123456789abcdef01234567"));
    QCOMPARE(outcome.payload().value(QStringLiteral("generation")).toInt(), 7);
    QCOMPARE(access.openedAsset, asset);
    QCOMPARE(access.openedVersion, asset + QStringLiteral("-v1"));
    QCOMPARE(access.openedWell, fixture.wellA);
  }
  QCOMPARE(access.openCalls, 2);
  // 视图层同步拒绝：立即终态，不等到截止。
  access.openMode = QStringLiteral("reject");
  display.setOpenDeadlineMs(60);
  Outcome outcome = tryOpen(QStringLiteral("ast-log"), version, fixture.wellA);
  QVERIFY(outcome.delivered() && !outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("code")).toString(), QStringLiteral("preview_unavailable"));
  QTest::qWait(120); // 截止定时器已停：不再有第二终态
}

void TestK2WellDisplayContract::openDeadlinePendingAndLateCallbacksDropped()
{
  CatalogFixture fixture;
  QVERIFY(fixture.open());
  const QString version = fixture.addLog(QStringLiteral("ast-log"), QStringLiteral("A1.las"), false, 0);
  QVERIFY(!version.isEmpty() && fixture.link(QStringLiteral("ast-log"), fixture.wellA));
  FakeAccess access;
  paleo::agent::welldisplay::AgentWellDisplay display;
  display.setAccess(&access, &access);
  display.setOpenDeadlineMs(40);
  Outcome outcome;
  request(display, QString::fromLatin1(wd::kOpenCurveViewTool),
          openArgs(QStringLiteral("ast-log"), version, fixture.wellA), &fixture.catalog, outcome);
  for (int elapsed = 0; elapsed < 3000 && !outcome.delivered(); elapsed += 10)
    QTest::qWait(10);
  QVERIFY(outcome.delivered());
  QVERIFY(!outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("code")).toString(), QStringLiteral("open_timeout"));
  QCOMPARE(outcome.payload().value(QStringLiteral("status")).toString(), QStringLiteral("pending"));
  QCOMPARE(outcome.payload().value(QStringLiteral("contract")).toString(), QLatin1String(wd::kContract));
  // 迟到的装配回执：不产生第二终态（回调内的恰一次断言会抓到）。
  access.completeAt(0, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")},
                                                 {QStringLiteral("view_ref"), kValidView}}));
  QTest::qWait(60);
  QVERIFY(outcome.delivered() && !outcome.ok());
  QCOMPARE(outcome.payload().value(QStringLiteral("code")).toString(), QStringLiteral("open_timeout"));
}

void TestK2WellDisplayContract::openCancelAndSupersedeDeliverOnce()
{
  CatalogFixture fixture;
  QVERIFY(fixture.open());
  const QString version = fixture.addLog(QStringLiteral("ast-log"), QStringLiteral("A1.las"), false, 0);
  QVERIFY(!version.isEmpty() && fixture.link(QStringLiteral("ast-log"), fixture.wellA));
  FakeAccess access;
  paleo::agent::welldisplay::AgentWellDisplay display;
  display.setAccess(&access, &access);
  const QString open = QString::fromLatin1(wd::kOpenCurveViewTool);
  const QJsonObject args = openArgs(QStringLiteral("ast-log"), version, fixture.wellA);
  // 取消：在途打开作废且不回调；迟到回执丢弃。
  Outcome cancelled;
  request(display, open, args, &fixture.catalog, cancelled);
  QTest::qWait(5);
  display.cancel();
  QCOMPARE(access.cancelOpenCalls, 1); // 作废到达视图访问层：页面侧的在途打开一并作废
  access.completeAt(0, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")}}));
  QTest::qWait(20);
  QVERIFY(!cancelled.delivered());
  // 顶替：新打开顶替旧观察——旧回调按代次丢弃，新回调恰一次终态。
  Outcome first, second;
  request(display, open, args, &fixture.catalog, first);
  QTest::qWait(5);
  request(display, open, args, &fixture.catalog, second);
  access.completeAt(1, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")}}));
  QTest::qWait(20);
  QVERIFY(!first.delivered() && !second.delivered()); // 旧观察的回调不再触发
  access.completeAt(2, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")},
                                                 {QStringLiteral("view_ref"), kValidView}}));
  QTest::qWait(20);
  QVERIFY(second.delivered() && second.ok());
  QCOMPARE(second.payload().value(QStringLiteral("view_ref")).toString(), kValidView);
  QVERIFY(!first.delivered());
  access.completeAt(2, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")}}));
  QTest::qWait(20);
  QVERIFY(!first.delivered());
  QVERIFY(second.delivered() && second.ok()); // 重复回调不产生第二终态
  QCOMPARE(access.openCalls, 3);
}


void TestK2WellDisplayContract::scaleLimitsOutsideFloatRangeAreRejected()
{
  // 量程在原生曲线上落成 float：超出 float 范围、或非零值下溢成 0 的输入在合同层即拒。
  const QString setCurve = QString::fromLatin1(wd::kSetCurveDisplayTool);
  const QJsonObject base{{QStringLiteral("view_ref"), kValidView},
                         {QStringLiteral("track_ref"), kValidTrack},
                         {QStringLiteral("curve_ref"), kValidCurve},
                         {QStringLiteral("state_token"), kValidToken}};
  QString field;
  QJsonObject tooLarge = base;
  tooLarge.insert(QStringLiteral("scale_max"), 1e300);
  QCOMPARE(wd::validateWellDisplayArguments(setCurve, tooLarge, &field),
           QStringLiteral("argument_out_of_range"));
  QCOMPARE(field, QStringLiteral("scale_max"));
  QJsonObject underflow = base;
  underflow.insert(QStringLiteral("scale_min"), 1e-50);
  QCOMPARE(wd::validateWellDisplayArguments(setCurve, underflow, &field),
           QStringLiteral("argument_out_of_range"));
  QJsonObject fine = base;
  fine.insert(QStringLiteral("scale_min"), 1e-6);
  QVERIFY(wd::validateWellDisplayArguments(setCurve, fine, &field).isEmpty());
}

PALEO_QTEST_GUILESS_MAIN( TestK2WellDisplayContract )
#include "tst_k2_well_display_contract.moc"
