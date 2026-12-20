// 层：测试壳
// tst_l2_seismic_display_contract — L2：七个原生地震剖面导航与显示原子的合同层
//（任务书 W1/W10 的纯合同行；不碰任何 QWidget）。
//
// 覆盖：工具表精确七名与效果/契约常量、入参 schema（additionalProperties 关闭、
// gain_curve 条目形状、结果 schema 声明 warnings）、嵌套参数严格校验的机器码、
// 精确名称分派（不吞 I4 paleo.open_seismic_line、I3 paleo.map_layer*、K2
// paleo.well_view_*、K1 paleo.trace_relative_inversion 与任何前缀变体）、provider
// 缺位、同步工具透传、select_slice 的单在途/取消/顶替/同步拒绝、预算常量。
// 视图侧行为在 tst_l2_seismic_display_native / _lifecycle / _pi 覆盖；这里用
// 记录调用的 Fake Access 证明「拒绝发生在任何视图动作之前」。
#include "../support/paleo_qtest_batch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QtTest>

#include <cmath>

#include "ai/chat/domaintools.h"
#include "ai/chat/seismicdisplaytools.h"
#include "../l2_seismic_display_fixture.h"

namespace sd = paleo::agent::seismicdisplay;
using l2_fixture::Outcome;
using l2_fixture::request;
using l2_fixture::tool;
using l2_fixture::waitDelivered;

namespace {

QJsonObject result(bool ok, const QString &code, QJsonObject facts = QJsonObject())
{
    QJsonObject payload{{QStringLiteral("ok"), ok}, {QStringLiteral("contract"), QLatin1String(sd::kContract)}};
    if (!code.isEmpty())
        payload.insert(QStringLiteral("code"), code);
    for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
        payload.insert(it.key(), it.value());
    return payload;
}

const QString kValidView = QStringLiteral("sv-0123456789abcdef01234567");
const QString kValidContent = QStringLiteral("sc-0123456789abcdef01234567");
const QString kValidToken = QStringLiteral("0123456789abcdef0123456789abcdef");

QJsonObject handles()
{
    return {{QStringLiteral("view_ref"), kValidView},
            {QStringLiteral("content_ref"), kValidContent},
            {QStringLiteral("state_token"), kValidToken}};
}

QJsonObject selectArgs(int line = 1003)
{
    return {{QStringLiteral("view_ref"), kValidView},
            {QStringLiteral("state_token"), kValidToken},
            {QStringLiteral("axis"), QStringLiteral("inline")},
            {QStringLiteral("line_number"), line}};
}

QJsonArray nodes(const QVector<QPair<double, double>> &points)
{
    QJsonArray out;
    for (const auto &point : points)
        out.append(QJsonObject{{QStringLiteral("twt_ms"), point.first},
                               {QStringLiteral("gain"), point.second}});
    return out;
}

// 记录调用的假视图访问：不碰任何 QWidget。
class FakeAccess : public QObject, public sd::Access
{
public:
    QString unavailableReason;
    QStringList calls;
    QString selectMode = QStringLiteral("hold"); // hold | sync | reject
    int selectCalls = 0;
    int cancelCalls = 0;
    QString selectedAxis;
    int selectedLine = 0;
    QVector<sd::Access::Completion> held; // 每次 select 的回调（验证迟到/串台回调按代次丢弃）
    QJsonObject nextResult = result(true, QString(), {{QStringLiteral("tag"), QStringLiteral("fake")}});

    QString unavailabilityReason(const QString &) const override { return unavailableReason; }
    QJsonObject list(const QJsonObject &request) override {
        calls.append(QStringLiteral("list:") + QString::number(request.value(QStringLiteral("page_size")).toInt()));
        return nextResult;
    }
    QJsonObject get(const QString &viewRef, const QJsonObject &axisPage) override {
        calls.append(QStringLiteral("get:") + viewRef + QLatin1Char(':') +
                     axisPage.value(QStringLiteral("axis")).toString());
        return nextResult;
    }
    QJsonObject selectSlice(const QString &viewRef, const QString &stateToken, const QString &axis,
                           int lineNumber, const sd::Access::Completion &done) override {
        ++selectCalls;
        selectedAxis = axis;
        selectedLine = lineNumber;
        calls.append(QStringLiteral("select:") + viewRef + QLatin1Char(':') + stateToken + QLatin1Char(':') +
                     axis + QLatin1Char(':') + QString::number(lineNumber));
        if (selectMode == QLatin1String("reject"))
            return result(false, QStringLiteral("line_not_found"),
                          {{QStringLiteral("status"), QStringLiteral("failed")},
                           {QStringLiteral("reason"), QStringLiteral("line_not_found")}});
        if (selectMode == QLatin1String("sync"))
            return result(true, QString(), {{QStringLiteral("status"), QStringLiteral("unchanged")},
                                             {QStringLiteral("content_ref"), kValidContent}});
        held.append(done);
        return {};
    }
    QJsonObject setRender(const QString &viewRef, const QString &contentRef, const QString &stateToken,
                          const QJsonObject &patch) override {
        calls.append(QStringLiteral("set_render:") + viewRef + QLatin1Char(':') + contentRef + QLatin1Char(':') +
                     stateToken + QLatin1Char(':') + QString::fromUtf8(QJsonDocument(patch).toJson(QJsonDocument::Compact)));
        return nextResult;
    }
    QJsonObject setGain(const QString &viewRef, const QString &contentRef, const QString &stateToken,
                         const QJsonObject &patch) override {
        calls.append(QStringLiteral("set_gain:") + viewRef + QLatin1Char(':') + contentRef +
                     QLatin1Char(':') + stateToken + QLatin1Char(':') +
                     QString::fromUtf8(QJsonDocument(patch).toJson(QJsonDocument::Compact)));
        return nextResult;
    }
    QJsonObject setViewport(const QString &, const QString &, const QString &,
                             const QJsonObject &request) override {
        calls.append(QStringLiteral("set_viewport:") + request.value(QStringLiteral("mode")).toString());
        return nextResult;
    }
    QJsonObject clearOverrides(const QString &, const QString &, const QString &) override {
        calls.append(QStringLiteral("clear_overrides"));
        return nextResult;
    }
    void cancelPending() override { ++cancelCalls; }
    void completeAt(int index, const QJsonObject &payload) {
        if (index >= 0 && index < held.size() && held.at(index))
            held.at(index)(payload);
    }
};

QStringList allNames()
{
    QStringList names;
    for (const AiToolSpec &spec : builtinAiToolSpecs())
        names.append(spec.name);
    return names;
}

} // namespace

class TestL2SeismicDisplayContract : public QObject
{
    Q_OBJECT

private slots:
    void toolRegistryExposesExactSevenNames();
    void schemaClosesUnknownKeysAndShapesGainCurve();
    void strictValidationGivesMachineCodes();
    void dispatchRoutesExactNamesOnly();
    void providerMissingAndReasonsPassThrough();
    void syncToolsPassThroughWithoutTouchingSelect();
    void selectSingleInFlightCancelAndSupersedeDeliverOnce();
    void selectSyncVerdictsAreImmediate();
    void budgetConstantsMatchTaskBook();
};

void TestL2SeismicDisplayContract::toolRegistryExposesExactSevenNames()
{
    const QStringList readTools{tool(sd::kViewListTool), tool(sd::kViewGetTool)};
    const QStringList mutationTools{tool(sd::kSelectSliceTool), tool(sd::kSetRenderTool),
                                    tool(sd::kSetGainTool), tool(sd::kSetViewportTool),
                                    tool(sd::kClearOverridesTool)};
    const QStringList names = allNames();
    for (const QString &name : readTools + mutationTools) {
        QVERIFY2(names.count(name) == 1, qPrintable(name)); // 无重名、恰一次登记
        const AiToolSpec spec = aiToolSpec(name);
        QCOMPARE(spec.name, name);
        QVERIFY(!spec.requiresLocalOrt && !spec.legacyAdapter);
        QCOMPARE(spec.exposure, CapabilityExposure::Callable);
        QVERIFY(spec.resultSchemaJson.contains(QLatin1String(sd::kContract)));
        QCOMPARE(spec.effects, unsigned(readTools.contains(name)
                                            ? paleo::host::Read
                                            : paleo::host::Read | paleo::host::Presentation));
        QCOMPARE(spec.effectsForArguments({}), spec.effects); // 效果不随实参放宽
        QVERIFY(sd::isSeismicDisplayTool(name));
        QCOMPARE(sd::isSeismicDisplayMutationTool(name), mutationTools.contains(name));
        QCOMPARE(spec.toJsonSchema().value(QStringLiteral("additionalProperties")).toBool(false), false);
        const QJsonObject resultSchema =
            QJsonDocument::fromJson(spec.resultSchemaJson.toUtf8()).object();
        QCOMPARE(resultSchema.value(QStringLiteral("additionalProperties")).toBool(false), false);
        for (const char *key : {"status", "detail", "reason", "field"})
            QVERIFY2(resultSchema.value(QStringLiteral("properties")).toObject().contains(QLatin1String(key)), key);
        // 自授权限键不在任何 L2 工具的入参表里。
        const QStringList keys = spec.toJsonSchema().value(QStringLiteral("properties")).toObject().keys();
        for (const char *forbidden : {"approved", "actor", "scope", "path", "qss", "script"})
            QVERIFY(!keys.contains(QLatin1String(forbidden)));
    }
    // 三个修改回执在结果 schema 里声明 warnings（控件量程钳制等如实提示）。
    for (const char *name : {sd::kSetRenderTool, sd::kSetGainTool, sd::kSetViewportTool})
        QVERIFY(aiToolSpec(tool(name)).resultSchemaJson.contains(QLatin1String("warnings")));
}

void TestL2SeismicDisplayContract::schemaClosesUnknownKeysAndShapesGainCurve()
{
    const AiToolSpec gain = aiToolSpec(tool(sd::kSetGainTool));
    const QJsonObject schema = gain.toJsonSchema();
    QCOMPARE(schema.value(QStringLiteral("required")).toArray().size(), 3); // view/content/state 三件套
    const QJsonObject curve = schema.value(QStringLiteral("properties")).toObject()
                                  .value(QStringLiteral("gain_curve")).toObject();
    QCOMPARE(curve.value(QStringLiteral("type")).toString(), QStringLiteral("array"));
    QCOMPARE(curve.value(QStringLiteral("maxItems")).toInt(), sd::kMaxGainCurveNodes);
    const QJsonObject item = curve.value(QStringLiteral("items")).toObject();
    QCOMPARE(item.value(QStringLiteral("additionalProperties")).toBool(true), false);
    QCOMPARE(item.value(QStringLiteral("required")).toArray(),
             (QJsonArray{QStringLiteral("twt_ms"), QStringLiteral("gain")}));
    QCOMPARE(item.value(QStringLiteral("properties")).toObject().value(QStringLiteral("gain")).toObject()
                 .value(QStringLiteral("minimum")).toDouble(),
             sd::kMinCurveGain);
    // 描述与校验同一词表：枚举进 schema。
    const AiToolSpec render = aiToolSpec(tool(sd::kSetRenderTool));
    const QJsonObject renderProps = render.toJsonSchema().value(QStringLiteral("properties")).toObject();
    QCOMPARE(renderProps.value(QStringLiteral("display_mode")).toObject().value(QStringLiteral("enum")).toArray(),
             (QJsonArray{QStringLiteral("density"), QStringLiteral("wiggle_va"), QStringLiteral("mixed")}));
    QCOMPARE(renderProps.value(QStringLiteral("color_map")).toObject().value(QStringLiteral("enum")).toArray().size(), 8);
    const QJsonObject viewportProps = aiToolSpec(tool(sd::kSetViewportTool))
                                          .toJsonSchema()
                                          .value(QStringLiteral("properties"))
                                          .toObject();
    QCOMPARE(viewportProps.value(QStringLiteral("mode")).toObject().value(QStringLiteral("enum")).toArray(),
             (QJsonArray{QStringLiteral("fit"), QStringLiteral("window")}));
    const QJsonObject getProps = aiToolSpec(tool(sd::kViewGetTool)).toJsonSchema()
                                     .value(QStringLiteral("properties")).toObject();
    QCOMPARE(getProps.value(QStringLiteral("axis")).toObject().value(QStringLiteral("enum")).toArray(),
             (QJsonArray{QStringLiteral("inline"), QStringLiteral("crossline")}));
}

void TestL2SeismicDisplayContract::strictValidationGivesMachineCodes()
{
    QString field;
    const QString list = tool(sd::kViewListTool);
    const QString get = tool(sd::kViewGetTool);
    const QString select = tool(sd::kSelectSliceTool);
    const QString render = tool(sd::kSetRenderTool);
    const QString gain = tool(sd::kSetGainTool);
    const QString viewport = tool(sd::kSetViewportTool);
    const QString clear = tool(sd::kClearOverridesTool);
    const QJsonObject base = handles();
    // 两条严格入口同一口径：专用校验与 spec 外部校验（模型边界）必须给出同一机器码、
    // 同一字段。宽松基础校验（validateParameters）只负责必填/类型/枚举，其未知键分支
    // 转交同一严格解码器——所以仅「顶层未知键」一类要求三路一致（嵌套节点内的未知键
    // 只有两条严格入口能看见）。
    // 不一致时返回空串，由调用方的 QCOMPARE（期望字段名）抓住，并打印各路口径。
    const auto sameCode = [&](const QString &name, const QJsonObject &args, const QString &expected,
                              bool basicMirrors = true) {
        QString a, b;
        const QString direct = sd::validateSeismicDisplayArguments(name, args, &a);
        const QString external = aiToolSpec(name).validateExternalArguments(args, &b);
        const QString basic = aiToolSpec(name).validateParameters(args);
        const bool basicApplies = basicMirrors && expected == QStringLiteral("unsupported_argument");
        if (direct != expected || external != expected || a != b ||
            (basicApplies && basic != expected)) {
            qWarning().noquote() << QStringLiteral("validation mismatch") << name << direct
                                 << external << basic << a << b << expected;
            return QString();
        }
        return a;
    };
    QCOMPARE(sameCode(list, {{QStringLiteral("page_size"), 0}}, QStringLiteral("argument_out_of_range")),
             QStringLiteral("page_size"));
    QCOMPARE(sameCode(list, {{QStringLiteral("page_size"), 2.5}}, QStringLiteral("invalid_integer_representation")),
             QStringLiteral("page_size"));
    QCOMPARE(sameCode(list, {{QStringLiteral("page_size"), sd::kMaxPageSize + 1}}, QStringLiteral("argument_out_of_range")),
             QStringLiteral("page_size"));
    QCOMPARE(sameCode(list, {{QStringLiteral("cursor"), 7}}, QStringLiteral("invalid_cursor")),
             QStringLiteral("cursor"));
    QCOMPARE(sameCode(list, {{QStringLiteral("approved"), true}}, QStringLiteral("unsupported_argument")),
             QStringLiteral("approved"));
    QVERIFY(sd::validateSeismicDisplayArguments(list, {{QStringLiteral("page_size"), 8},
                                                        {QStringLiteral("cursor"), QStringLiteral("c.3")}})
                .isEmpty());

    QCOMPARE(sameCode(get, {{QStringLiteral("view_ref"), QStringLiteral("sv-xyz")}}, QStringLiteral("invalid_view_ref")),
             QStringLiteral("view_ref"));
    QCOMPARE(sameCode(get, {{QStringLiteral("view_ref"), kValidContent}}, QStringLiteral("invalid_view_ref")),
             QStringLiteral("view_ref"));
    QCOMPARE(sameCode(get, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("axis"), QStringLiteral("depth")}},
                      QStringLiteral("invalid_parameter_enum")),
             QStringLiteral("axis"));
    QCOMPARE(sameCode(get, {{QStringLiteral("view_ref"), kValidView}, {QStringLiteral("axis_cursor"), QStringLiteral("x")}},
                      QStringLiteral("unexpected_field")),
             QStringLiteral("axis_cursor"));
    QCOMPARE(sameCode(get, {{QStringLiteral("view_ref"), kValidView},
                            {QStringLiteral("axis"), QStringLiteral("inline")},
                            {QStringLiteral("axis_page_size"), sd::kMaxAxisPageSize + 1}},
                      QStringLiteral("argument_out_of_range")),
             QStringLiteral("axis_page_size"));
    QVERIFY(sd::validateSeismicDisplayArguments(get, {{QStringLiteral("view_ref"), kValidView},
                                                       {QStringLiteral("axis"), QStringLiteral("crossline")},
                                                       {QStringLiteral("axis_page_size"), 64}})
                .isEmpty());

    QCOMPARE(sameCode(select, {{QStringLiteral("view_ref"), kValidView},
                               {QStringLiteral("state_token"), QStringLiteral("short")},
                               {QStringLiteral("axis"), QStringLiteral("inline")},
                               {QStringLiteral("line_number"), 1003}},
                      QStringLiteral("invalid_state_token")),
             QStringLiteral("state_token"));
    QCOMPARE(sameCode(select, {{QStringLiteral("view_ref"), kValidView},
                               {QStringLiteral("state_token"), kValidToken},
                               {QStringLiteral("axis"), QStringLiteral("inline")},
                               {QStringLiteral("line_number"), 1003.5}},
                      QStringLiteral("invalid_integer_representation")),
             QStringLiteral("line_number"));
    QCOMPARE(sameCode(select, selectArgs(sd::kMaxLineNumber + 1), QStringLiteral("argument_out_of_range")),
             QStringLiteral("line_number"));
    QCOMPARE(sameCode(select, selectArgs(-sd::kMaxLineNumber - 1), QStringLiteral("argument_out_of_range")),
             QStringLiteral("line_number"));
    QVERIFY(sd::validateSeismicDisplayArguments(select, selectArgs()).isEmpty());

    // set_render
    QJsonObject args = base;
    QCOMPARE(sameCode(render, args, QStringLiteral("no_display_field")), QStringLiteral("render"));
    args = base;
    args.insert(QStringLiteral("color_map"), QStringLiteral("hot"));
    QCOMPARE(sameCode(render, args, QStringLiteral("invalid_parameter_enum")), QStringLiteral("color_map"));
    args = base;
    args.insert(QStringLiteral("contrast"), 6.0);
    QCOMPARE(sameCode(render, args, QStringLiteral("argument_out_of_range")), QStringLiteral("contrast"));
    args = base;
    args.insert(QStringLiteral("contrast"), QStringLiteral("x"));
    QCOMPARE(sameCode(render, args, QStringLiteral("invalid_number_representation")), QStringLiteral("contrast"));
    args = base;
    args.insert(QStringLiteral("color_map_inverted"), QStringLiteral("no"));
    QCOMPARE(sameCode(render, args, QStringLiteral("invalid_boolean_representation")),
             QStringLiteral("color_map_inverted"));
    args = base;
    args.insert(QStringLiteral("threshold"), 0.96);
    QCOMPARE(sameCode(render, args, QStringLiteral("argument_out_of_range")), QStringLiteral("threshold"));
    args = base;
    args.insert(QStringLiteral("display_mode"), QStringLiteral("wiggle_va"));
    args.insert(QStringLiteral("contrast"), 0.2);
    args.insert(QStringLiteral("threshold"), 0.95);
    QVERIFY(sd::validateSeismicDisplayArguments(render, args, &field).isEmpty());

    // set_gain
    args = base;
    QCOMPARE(sameCode(gain, args, QStringLiteral("no_display_field")), QStringLiteral("gain"));
    args = base;
    args.insert(QStringLiteral("gain"), 0.01);
    QCOMPARE(sameCode(gain, args, QStringLiteral("argument_out_of_range")), QStringLiteral("gain"));
    args = base;
    args.insert(QStringLiteral("gain"), 25.0);
    QCOMPARE(sameCode(gain, args, QStringLiteral("argument_out_of_range")), QStringLiteral("gain"));
    args = base;
    args.insert(QStringLiteral("agc_window_ms"), 10);
    QCOMPARE(sameCode(gain, args, QStringLiteral("argument_out_of_range")), QStringLiteral("agc_window_ms"));
    args = base;
    args.insert(QStringLiteral("polarity"), 1);
    QCOMPARE(sameCode(gain, args, QStringLiteral("invalid_boolean_representation")), QStringLiteral("polarity"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), QStringLiteral("flat"));
    QCOMPARE(sameCode(gain, args, QStringLiteral("invalid_gain_curve")), QStringLiteral("gain_curve"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), QJsonArray{7});
    QCOMPARE(sameCode(gain, args, QStringLiteral("invalid_gain_curve")), QStringLiteral("gain_curve.0"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), QJsonArray{QJsonObject{{QStringLiteral("twt_ms"), 0.0},
                                                                      {QStringLiteral("gain"), 1.0},
                                                                      {QStringLiteral("color"), QStringLiteral("red")}}});
    QCOMPARE(sameCode(gain, args, QStringLiteral("unsupported_argument"),
                     false /* 嵌套节点键：基础校验看不见 */),
             QStringLiteral("gain_curve.0.color"));
    args = base;
    args.insert(QStringLiteral("gain_curve"),
                nodes({{0.0, 1.0}, {100.0, 2.0}, {100.0, 3.0}}));
    QCOMPARE(sameCode(gain, args, QStringLiteral("duplicate_gain_node")), QStringLiteral("gain_curve.2.twt_ms"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), nodes({{200.0, 1.0}, {100.0, 2.0}}));
    QCOMPARE(sameCode(gain, args, QStringLiteral("invalid_gain_curve")), QStringLiteral("gain_curve.1.twt_ms"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), nodes({{0.0, 200.0}}));
    QCOMPARE(sameCode(gain, args, QStringLiteral("argument_out_of_range")), QStringLiteral("gain_curve.0.gain"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), nodes({{-1e9, 1.0}}));
    QCOMPARE(sameCode(gain, args, QStringLiteral("argument_out_of_range")), QStringLiteral("gain_curve.0.twt_ms"));
    args = base;
    QJsonArray many;
    for (int i = 0; i <= sd::kMaxGainCurveNodes; ++i)
        many.append(QJsonObject{{QStringLiteral("twt_ms"), double(i)}, {QStringLiteral("gain"), 1.0}});
    args.insert(QStringLiteral("gain_curve"), many);
    QCOMPARE(sameCode(gain, args, QStringLiteral("argument_out_of_range")), QStringLiteral("gain_curve"));
    args = base;
    args.insert(QStringLiteral("gain_curve"), QJsonArray());
    args.insert(QStringLiteral("agc_enabled"), true);
    args.insert(QStringLiteral("agc_window_ms"), 5000);
    QVERIFY(sd::validateSeismicDisplayArguments(gain, args, &field).isEmpty());

    // set_viewport
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("pan"));
    QCOMPARE(sameCode(viewport, args, QStringLiteral("invalid_viewport_mode")), QStringLiteral("mode"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("fit"));
    args.insert(QStringLiteral("trace_start"), 0);
    QCOMPARE(sameCode(viewport, args, QStringLiteral("unexpected_field")), QStringLiteral("trace_start"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("fit"));
    args.insert(QStringLiteral("vertical_exaggeration"), 25.0);
    QCOMPARE(sameCode(viewport, args, QStringLiteral("argument_out_of_range")),
             QStringLiteral("vertical_exaggeration"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("window"));
    args.insert(QStringLiteral("trace_start"), 0);
    args.insert(QStringLiteral("trace_end"), 4);
    QCOMPARE(sameCode(viewport, args, QStringLiteral("missing_required_field")), QStringLiteral("twt_top_ms"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("window"));
    args.insert(QStringLiteral("trace_start"), 0);
    args.insert(QStringLiteral("trace_end"), 0);
    args.insert(QStringLiteral("twt_top_ms"), 100.0);
    args.insert(QStringLiteral("twt_bottom_ms"), 200.0);
    QCOMPARE(sameCode(viewport, args, QStringLiteral("invalid_trace_window")), QStringLiteral("trace_end"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("window"));
    args.insert(QStringLiteral("trace_start"), 0);
    args.insert(QStringLiteral("trace_end"), 2);
    args.insert(QStringLiteral("twt_top_ms"), 200.0);
    args.insert(QStringLiteral("twt_bottom_ms"), 100.0);
    QCOMPARE(sameCode(viewport, args, QStringLiteral("invalid_twt_window")), QStringLiteral("twt_bottom_ms"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("window"));
    args.insert(QStringLiteral("trace_start"), 0);
    args.insert(QStringLiteral("trace_end"), 2);
    args.insert(QStringLiteral("twt_top_ms"), 100.0);
    args.insert(QStringLiteral("twt_bottom_ms"), 200.0);
    args.insert(QStringLiteral("vertical_exaggeration"), 2.0);
    QCOMPARE(sameCode(viewport, args, QStringLiteral("unexpected_field")), QStringLiteral("vertical_exaggeration"));
    args = base;
    args.insert(QStringLiteral("mode"), QStringLiteral("fit"));
    args.insert(QStringLiteral("vertical_exaggeration"), 20.0);
    QVERIFY(sd::validateSeismicDisplayArguments(viewport, args, &field).isEmpty());

    // clear_overrides：只需三件套
    args = base;
    args.insert(QStringLiteral("color_map"), QStringLiteral("grayscale"));
    QCOMPARE(sameCode(clear, args, QStringLiteral("unsupported_argument")), QStringLiteral("color_map"));
    QVERIFY(sd::validateSeismicDisplayArguments(clear, base).isEmpty());

    // 句柄/token 形状对三个修改工具与 get 同样生效。
    for (const QString &name : {render, gain, viewport, clear}) {
        args = base;
        args.insert(QStringLiteral("view_ref"), QStringLiteral("sv-XYZ"));
        QCOMPARE(sd::validateSeismicDisplayArguments(name, args, &field), QStringLiteral("invalid_view_ref"));
        args = base;
        args.insert(QStringLiteral("content_ref"), kValidView);
        QCOMPARE(sd::validateSeismicDisplayArguments(name, args, &field), QStringLiteral("invalid_content_ref"));
        args = base;
        args.insert(QStringLiteral("state_token"), QStringLiteral("ABCDEF"));
        QCOMPARE(sd::validateSeismicDisplayArguments(name, args, &field), QStringLiteral("invalid_state_token"));
    }
}

void TestL2SeismicDisplayContract::dispatchRoutesExactNamesOnly()
{
    QCOMPARE(dispatchAiTool(tool(sd::kViewListTool), {}).status, AiToolDispatchStatus::Routed);
    QCOMPARE(dispatchAiTool(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), kValidView}}).status,
             AiToolDispatchStatus::Routed);
    QCOMPARE(dispatchAiTool(tool(sd::kSelectSliceTool), selectArgs()).status, AiToolDispatchStatus::Routed);
    QCOMPARE(dispatchAiTool(tool(sd::kSetRenderTool), handles()).status, AiToolDispatchStatus::Routed);
    QCOMPARE(dispatchAiTool(tool(sd::kSetGainTool), handles()).status, AiToolDispatchStatus::Routed);
    // set_viewport 的 mode 是必填键：只有三件套会被严格校验挡下（Disabled）。
    QJsonObject fit = handles();
    fit.insert(QStringLiteral("mode"), QStringLiteral("fit"));
    QCOMPARE(dispatchAiTool(tool(sd::kSetViewportTool), fit).status, AiToolDispatchStatus::Routed);
    QCOMPARE(dispatchAiTool(tool(sd::kSetViewportTool), handles()).status, AiToolDispatchStatus::Disabled);
    QCOMPARE(dispatchAiTool(tool(sd::kClearOverridesTool), handles()).status, AiToolDispatchStatus::Routed);
    // 分派目标：真实执行面的入口（编排 + 适配器 + 主剖面 dock）。
    const QString target = dispatchAiTool(tool(sd::kSetGainTool), handles()).target;
    QVERIFY2(target.contains(QLatin1String("agentseismicdisplay")), qPrintable(target));
    QVERIFY2(target.contains(QLatin1String("agentseismicdisplayadapter")), qPrintable(target));
    QVERIFY2(target.contains(QLatin1String("SeismicSectionDockWidget")), qPrintable(target));
    // 前缀变体与任何未登记名不被本族吞掉。
    for (const char *name : {"paleo.seismic_view", "paleo.seismic_view_set", "paleo.seismic_view_list_v2",
                             "paleo.seismic_views", "paleo.seismic_viewport"})
        QCOMPARE(dispatchAiTool(QLatin1String(name), {}).status, AiToolDispatchStatus::NotFound);
    QVERIFY(!sd::isSeismicDisplayTool(QStringLiteral("paleo.open_seismic_line")));
    QVERIFY(!sd::isSeismicDisplayTool(QStringLiteral("paleo.map_layers")));
    QVERIFY(!sd::isSeismicDisplayTool(QStringLiteral("paleo.well_view_list")));
    QVERIFY(!sd::isSeismicDisplayTool(QStringLiteral("paleo.trace_relative_inversion")));
    QVERIFY(!sd::isSeismicDisplayTool(QStringLiteral("paleo.seismic_view")));
    QVERIFY(!sd::isSeismicDisplayTool(QStringLiteral("paleo.seismic_view_list ")));
    // 兄弟族工具仍各自登记（L2 不挤占、不重写）。
    for (const QString &name : {QStringLiteral("paleo.open_seismic_line"), QStringLiteral("paleo.map_layers"),
                                QStringLiteral("paleo.well_view_list"),
                                QStringLiteral("paleo.trace_relative_inversion")}) {
        const QStringList names = allNames();
        QVERIFY2(names.count(name) == 1, qPrintable(name));
        QCOMPARE(aiToolSpec(name).name, name);
    }
    // 实参类型不合格 = Disabled（工具名已知但调用不成），原因进 note。
    const AiToolDispatch invalid = dispatchAiTool(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), 42}});
    QCOMPARE(invalid.status, AiToolDispatchStatus::Disabled);
}

void TestL2SeismicDisplayContract::providerMissingAndReasonsPassThrough()
{
    sd::AgentSeismicDisplay display;
    QCOMPARE(display.unavailabilityReason(tool(sd::kViewGetTool)),
             QStringLiteral("seismic_display_provider_unavailable"));
    QCOMPARE(display.unavailabilityReason(QStringLiteral("paleo.open_seismic_line")), QStringLiteral("tool_not_found"));
    // 无 owner 的供给按未安装处理（诚实缺位优于悬垂可用性）。
    FakeAccess orphan;
    display.setAccess(&orphan, nullptr);
    QCOMPARE(display.unavailabilityReason(tool(sd::kViewGetTool)),
             QStringLiteral("seismic_display_provider_unavailable"));
    FakeAccess access;
    display.setAccess(&access, &access);
    QCOMPARE(display.unavailabilityReason(tool(sd::kViewGetTool)), QString());
    access.unavailableReason = QStringLiteral("seismic_display_provider_unavailable");
    QCOMPARE(display.unavailabilityReason(tool(sd::kSelectSliceTool)), access.unavailableReason);
    access.unavailableReason.clear();
    // owner 先亡：供给自动失效，任何工具都不触达已悬垂的访问对象。
    {
        auto *owner = new QObject;
        FakeAccess owned;
        sd::AgentSeismicDisplay scoped;
        scoped.setAccess(&owned, owner);
        QVERIFY(scoped.unavailabilityReason(tool(sd::kViewListTool)).isEmpty());
        delete owner;
        QCOMPARE(scoped.unavailabilityReason(tool(sd::kViewListTool)),
                 QStringLiteral("seismic_display_provider_unavailable"));
        Outcome outcome = l2_fixture::runDisplay(scoped, tool(sd::kViewListTool), {});
        QVERIFY(outcome.delivered() && !outcome.ok());
        QCOMPARE(outcome.code(), QStringLiteral("seismic_display_provider_unavailable"));
        QVERIFY(owned.calls.isEmpty());
    }
}

void TestL2SeismicDisplayContract::syncToolsPassThroughWithoutTouchingSelect()
{
    FakeAccess access;
    sd::AgentSeismicDisplay display;
    display.setAccess(&access, &access);
    const QString list = tool(sd::kViewListTool);
    const QString get = tool(sd::kViewGetTool);
    const QString render = tool(sd::kSetRenderTool);
    const QString gain = tool(sd::kSetGainTool);
    const QString viewport = tool(sd::kSetViewportTool);
    const QString clear = tool(sd::kClearOverridesTool);
    Outcome outcome = l2_fixture::runDisplay(display, list, {{QStringLiteral("page_size"), 4}});
    QVERIFY2(outcome.ok(), qPrintable(l2_fixture::compact(outcome.payload())));
    QCOMPARE(outcome.deliveries(), 1);
    QCOMPARE(outcome.payload().value(QStringLiteral("contract")).toString(), QLatin1String(sd::kContract));
    QCOMPARE(outcome.payload().value(QStringLiteral("tag")).toString(), QStringLiteral("fake"));
    QVERIFY(l2_fixture::runDisplay(display, get, {{QStringLiteral("view_ref"), kValidView},
                                                   {QStringLiteral("axis"), QStringLiteral("inline")},
                                                   {QStringLiteral("axis_page_size"), 16}})
                .ok());
    const QJsonObject base = handles();
    QJsonObject renderArgs = base;
    renderArgs.insert(QStringLiteral("color_map"), QStringLiteral("grayscale"));
    renderArgs.insert(QStringLiteral("contrast"), 1.5);
    QVERIFY(l2_fixture::runDisplay(display, render, renderArgs).ok());
    QJsonObject gainArgs = base;
    gainArgs.insert(QStringLiteral("gain_curve"), nodes({{0.0, 1.0}, {500.0, 2.0}}));
    QVERIFY(l2_fixture::runDisplay(display, gain, gainArgs).ok());
    QJsonObject viewportArgs = base;
    viewportArgs.insert(QStringLiteral("mode"), QStringLiteral("fit"));
    QVERIFY(l2_fixture::runDisplay(display, viewport, viewportArgs).ok());
    QVERIFY(l2_fixture::runDisplay(display, clear, base).ok());
    // 修改类工具把「已校验实参」整体作为 patch 交给 Access（与 K2 setDepthView 同口径）：
    // 三件套也在其内，真实适配器按字段名取用并忽略句柄键。
    const auto patchJson = [](QJsonObject fields) {
        fields.insert(QStringLiteral("view_ref"), kValidView);
        fields.insert(QStringLiteral("content_ref"), kValidContent);
        fields.insert(QStringLiteral("state_token"), kValidToken);
        return QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
    };
    QJsonObject gainFields;
    gainFields.insert(QStringLiteral("gain_curve"), nodes({{0.0, 1.0}, {500.0, 2.0}}));
    const QStringList expectedCalls{
        QStringLiteral("list:4"), QStringLiteral("get:") + kValidView + QLatin1String(":inline"),
        QStringLiteral("set_render:") + kValidView + QLatin1Char(':') + kValidContent + QLatin1Char(':') + kValidToken +
            QLatin1Char(':') + patchJson({{QStringLiteral("color_map"), QStringLiteral("grayscale")},
                                          {QStringLiteral("contrast"), 1.5}}),
        QStringLiteral("set_gain:") + kValidView + QLatin1Char(':') + kValidContent +
            QLatin1Char(':') + kValidToken + QLatin1Char(':') + patchJson(gainFields),
        QStringLiteral("set_viewport:fit"), QStringLiteral("clear_overrides")};
    QCOMPARE(access.calls, expectedCalls);
    QCOMPARE(access.selectCalls, 0);
    // 失败回执（如 state_stale / invalid_content_ref / blocked）同样透传：ok=false 且 code 保留。
    access.nextResult = result(false, QStringLiteral("state_stale"), {{QStringLiteral("field"), QStringLiteral("state_token")}});
    outcome = l2_fixture::runDisplay(display, clear, base);
    QVERIFY(outcome.delivered() && !outcome.ok());
    QCOMPARE(outcome.code(), QStringLiteral("state_stale"));
    QCOMPARE(outcome.payload().value(QStringLiteral("field")).toString(), QStringLiteral("state_token"));
    access.nextResult = result(false, QStringLiteral("blocked"),
                              {{QStringLiteral("status"), QStringLiteral("failed")},
                               {QStringLiteral("reason"), QStringLiteral("pick_mode")},
                               {QStringLiteral("detail"), QStringLiteral("拾取/断层模式激活中")}});
    outcome = l2_fixture::runDisplay(display, render, renderArgs);
    QVERIFY(!outcome.ok());
    QCOMPARE(outcome.code(), QStringLiteral("blocked"));
    QCOMPARE(outcome.status(), QStringLiteral("failed"));
    QCOMPARE(outcome.payload().value(QStringLiteral("reason")).toString(), QStringLiteral("pick_mode"));
    // 无效参数：到不了视图层（count 不变）。
    access.nextResult = result(true, QString(), {{QStringLiteral("tag"), QStringLiteral("fake")}});
    const int before = access.calls.size();
    QJsonObject invalid = base;
    invalid.insert(QStringLiteral("gain"), 0.0);
    outcome = l2_fixture::runDisplay(display, gain, invalid);
    QVERIFY(outcome.delivered() && !outcome.ok());
    QCOMPARE(outcome.code(), QStringLiteral("argument_out_of_range"));
    QCOMPARE(outcome.payload().value(QStringLiteral("field")).toString(), QStringLiteral("gain"));
    invalid = selectArgs();
    invalid.insert(QStringLiteral("axis"), QStringLiteral("depth"));
    outcome = l2_fixture::runDisplay(display, tool(sd::kSelectSliceTool), invalid);
    QVERIFY(outcome.delivered() && !outcome.ok());
    QCOMPARE(outcome.code(), QStringLiteral("invalid_parameter_enum"));
    QCOMPARE(outcome.payload().value(QStringLiteral("contract")).toString(), QLatin1String(sd::kContract));
    QCOMPARE(access.calls.size(), before);
    QCOMPARE(access.selectCalls, 0);
    // 未登记名：tool_not_found 且不触达访问层。
    outcome = l2_fixture::runDisplay(display, QStringLiteral("paleo.seismic_view_set"), {});
    QVERIFY(!outcome.ok());
    QCOMPARE(outcome.code(), QStringLiteral("tool_not_found"));
    QCOMPARE(access.calls.size(), before);
}

void TestL2SeismicDisplayContract::selectSingleInFlightCancelAndSupersedeDeliverOnce()
{
    FakeAccess access;
    sd::AgentSeismicDisplay display;
    display.setAccess(&access, &access);
    const QString select = tool(sd::kSelectSliceTool);
    // 取消：在途取片作废且不回调；迟到回执丢弃。
    Outcome cancelled;
    request(display, select, selectArgs(), cancelled);
    QTest::qWait(5);
    display.cancel();
    QCOMPARE(access.cancelCalls, 1); // 作废到达视图访问层
    access.completeAt(0, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")}}));
    QTest::qWait(20);
    QVERIFY(!cancelled.delivered());
    // 顶替：新取片顶替旧观察——旧回调按代次丢弃，新回调恰一次终态。
    Outcome first, second;
    request(display, select, selectArgs(1003), first);
    QTest::qWait(5);
    request(display, select, selectArgs(1007), second);
    QCOMPARE(access.selectedLine, 1007); // 视图层只收到最新导航
    access.completeAt(1, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")}}));
    QTest::qWait(20);
    QVERIFY(!first.delivered() && !second.delivered()); // 旧观察的回调不再触发
    access.completeAt(2, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")},
                                                   {QStringLiteral("content_ref"), kValidContent}}));
    QTest::qWait(20);
    QVERIFY(second.delivered() && second.ok());
    QCOMPARE(second.deliveries(), 1);
    QCOMPARE(second.string(QStringLiteral("content_ref")), kValidContent);
    QCOMPARE(second.string(QStringLiteral("status")), QStringLiteral("ready"));
    QVERIFY(!first.delivered());
    access.completeAt(2, result(true, QString(), {{QStringLiteral("status"), QStringLiteral("ready")}}));
    QTest::qWait(20);
    QVERIFY(!first.delivered());
    QVERIFY(second.delivered() && second.ok()); // 重复回调不产生第二终态
    QCOMPARE(second.deliveries(), 1);
    QCOMPARE(access.selectCalls, 3);
    // 失败终态同样恰一次且保留机器码。
    Outcome failed;
    request(display, select, selectArgs(1012), failed);
    access.completeAt(3, result(false, QStringLiteral("select_timeout"),
                                {{QStringLiteral("status"), QStringLiteral("pending")},
                                 {QStringLiteral("reason"), QStringLiteral("select_timeout")}}));
    QVERIFY(waitDelivered(failed, 2000));
    QVERIFY(!failed.ok());
    QCOMPARE(failed.code(), QStringLiteral("select_timeout"));
    QCOMPARE(failed.status(), QStringLiteral("pending"));
    QCOMPARE(failed.deliveries(), 1);
}

void TestL2SeismicDisplayContract::selectSyncVerdictsAreImmediate()
{
    FakeAccess access;
    sd::AgentSeismicDisplay display;
    display.setAccess(&access, &access);
    const QString select = tool(sd::kSelectSliceTool);
    // 视图层同步拒绝（非法线号零副作用）：立即终态，不等任何事件循环。
    access.selectMode = QStringLiteral("reject");
    Outcome outcome = l2_fixture::runDisplay(display, select, selectArgs(1001));
    QVERIFY(outcome.delivered() && !outcome.ok());
    QCOMPARE(outcome.code(), QStringLiteral("line_not_found"));
    QCOMPARE(outcome.status(), QStringLiteral("failed"));
    QCOMPARE(outcome.payload().value(QStringLiteral("contract")).toString(), QLatin1String(sd::kContract));
    QCOMPARE(access.selectCalls, 1);
    QTest::qWait(30);
    QCOMPARE(outcome.deliveries(), 1);
    // 幂等 unchanged：ok=true 且立即终态。
    access.selectMode = QStringLiteral("sync");
    outcome = l2_fixture::runDisplay(display, select, selectArgs(1003));
    QVERIFY(outcome.delivered() && outcome.ok());
    QCOMPARE(outcome.status(), QStringLiteral("unchanged"));
    QCOMPARE(access.selectedAxis, QStringLiteral("inline"));
    // 同步终态之后没有悬挂的在途：下一次 cancel 不重复交付。
    display.cancel();
    QTest::qWait(20);
    QCOMPARE(outcome.deliveries(), 1);
}

void TestL2SeismicDisplayContract::budgetConstantsMatchTaskBook()
{
    QCOMPARE(sd::kMaxSliceCells, qint64(4194304));
    QCOMPARE(sd::kMaxSliceWorksetBytes, qint64(128) * 1024 * 1024);
    QCOMPARE(sd::kMaxGainCurveNodes, 32);
    QCOMPARE(sd::kMaxAxisPageSize, 64);
    // 每格 ≤ 32 B 工作集（原始值 + 显示值 + 纹理 + 叠加缓冲）落在 128 MiB 内。
    QVERIFY(sd::kMaxSliceCells * 32 <= sd::kMaxSliceWorksetBytes);
    // 外部范围 = 原生真实范围（不静默依赖 setter clamp）。
    QCOMPARE(sd::kMinGain, 0.05);
    QCOMPARE(sd::kMaxGain, 20.0);
    QCOMPARE(sd::kMinContrast, 0.2);
    QCOMPARE(sd::kMaxContrast, 5.0);
    QCOMPARE(sd::kMinThreshold, 0.0);
    QCOMPARE(sd::kMaxThreshold, 0.95);
    QCOMPARE(sd::kMinAgcWindowMs, 20);
    QCOMPARE(sd::kMaxAgcWindowMs, 5000);
    QCOMPARE(sd::kMinVerticalExaggeration, 0.1);
    QCOMPARE(sd::kMaxVerticalExaggeration, 20.0);
}

PALEO_QTEST_GUILESS_MAIN( TestL2SeismicDisplayContract )
#include "tst_l2_seismic_display_contract.moc"
