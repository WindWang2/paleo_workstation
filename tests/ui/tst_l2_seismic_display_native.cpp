// 层：测试壳
// tst_l2_seismic_display_native — L2：真实主剖面上的视图侧行为（任务书 W3/W4/W6）。
//
// 真实 SEG-Y（非连续 IL/XL、非零首样、整道零样、局部 NaN）→ 真实 SeismicTaskService
// → 真实 SeismicSectionDockWidget → 生产 AgentSeismicDisplayAdapter + 生产编排器
// AgentSeismicDisplay。没有任何测试注入的回包或伪造句柄：view_ref/content_ref/
// state_token 全部取自工具回包。覆盖：list/get 真实事实与轴候选分页、一次 patch
// 恰一次重建（displayRevision）、state_stale 零变更、控件量程钳制如实 warnings、
// 用户接管与 clear 只归还仍归助手的字段、视窗换算/钳制/拒绝、真实线号取片
//（ready/unchanged/line_not_found/blocked）、换内容前归还、来源可信度与文件变化、
// 取片预算。
#include "../support/paleo_qtest_batch.h"
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QWheelEvent>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>

#include "../l2_seismic_display_fixture.h"

using namespace l2_fixture;
using seismic::SeismicSectionCanvas;
using seismic::SeismicSectionDockWidget;

namespace {

QJsonArray array(const QStringList &values)
{
    QJsonArray out;
    for (const QString &value : values)
        out.append(value);
    return out;
}

QJsonObject viewOf(const Outcome &get)
{
    return get.payload().value(QStringLiteral("view")).toObject();
}

QString string(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toString();
}

bool near(double a, double b, double tolerance = 1e-6)
{
    return std::abs(a - b) <= tolerance;
}

// 增益滑杆（量程 10–500）：用户改增益的原生入口。
QSlider *gainSlider(SeismicSectionDockWidget &dock)
{
    for (QSlider *slider : dock.findChildren<QSlider *>())
        if (slider->minimum() == 10 && slider->maximum() == 500)
            return slider;
    return nullptr;
}

} // namespace

class TestL2SeismicDisplayNative : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_settingsDir;

    std::unique_ptr<NativeHost> m_host;

private slots:
    void initTestCase()
    {
        const QString cap = qEnvironmentVariable("PALEO_UI_CAPTURE");
        if (cap.isEmpty())
            qputenv("PALEO_UI_CAPTURE", "0");
        QCoreApplication::setOrganizationName(QStringLiteral("paleo-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_l2_seismic_display_native"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void init()
    {
        m_host = std::make_unique<NativeHost>(); // 每个用例独立宿主（真实 SEG-Y + 真实服务 + 真实 dock）
        QVERIFY2(m_host->open(), qPrintable(m_host->error));
    }

    void listAndGetReportRealVolumeFacts();
    void renderPatchRebuildsOnceAndStaleTokenIsZeroChange();
    void gainPatchAppliesCurvePolarityAndAgc();
    void controlRangeClampIsReportedNotHidden();
    void userTakeoverAndClearRestoreOnlyOwnedFields();
    void gainCurveDialogEditIsUserTakeover();
    void viewportWindowFitClampAndReject();
    void userNavigationTakesViewportOver();
    void selectSliceNavigatesRealLines();
    void selectSliceIsBlockedByPickModeAndDualScale();
    void contentReplaceReturnsOwnedRenderFields();
    void sourceTrustAndFileChangeAreReported();
    void agentSelectHonorsSliceBudget();
    void selectSliceSyncFailureSettlesWithRealError();
};

void TestL2SeismicDisplayNative::listAndGetReportRealVolumeFacts()
{
    NativeHost &host = *m_host;
    // ---- list：一个真实实例，ready，带 content_ref ----
    const Outcome listed = host.list();
    QVERIFY2(listed.ok(), qPrintable(compact(listed.payload())));
    const QJsonArray views = listed.payload().value(QStringLiteral("views")).toArray();
    QCOMPARE(views.size(), 1);
    const QJsonObject item = views.first().toObject();
    QVERIFY(string(item, "view_ref").startsWith(QLatin1String("sv-")));
    QCOMPARE(string(item, "state"), QStringLiteral("ready"));
    QCOMPARE(item.value(QStringLiteral("visible")).toBool(), true);
    QCOMPARE(item.value(QStringLiteral("generation")).toInt(), 1);
    QCOMPARE(item.value(QStringLiteral("agent_overrides")).toInt(), 0);
    QVERIFY(string(item, "content_ref").startsWith(QLatin1String("sc-")));
    QCOMPARE(listed.payload().value(QStringLiteral("total_count")).toInt(), 1);
    QCOMPARE(listed.payload().value(QStringLiteral("has_more")).toBool(), false);
    QVERIFY(listed.payload().value(QStringLiteral("next_cursor")).isNull());

    // ---- get：真实显示内容（非连续线号、非零首样、真实行列）----
    const Outcome got = host.get();
    QVERIFY2(got.ok(), qPrintable(compact(got.payload())));
    const QJsonObject view = viewOf(got);
    QCOMPARE(string(view, "state"), QStringLiteral("ready"));
    const QJsonObject displayed = view.value(QStringLiteral("displayed")).toObject();
    QCOMPARE(string(displayed, "orientation"), QStringLiteral("inline"));
    QCOMPARE(displayed.value(QStringLiteral("line_number")).toInt(), 1007); // 初线 = 中线
    QCOMPARE(displayed.value(QStringLiteral("traces")).toInt(), 4);
    QCOMPARE(displayed.value(QStringLiteral("samples")).toInt(), 64);
    QCOMPARE(displayed.value(QStringLiteral("sample_interval_ms")).toDouble(), 2.0);
    QCOMPARE(displayed.value(QStringLiteral("first_sample_ms")).toDouble(), 100.0); // 道头 109–110
    QCOMPARE(displayed.value(QStringLiteral("last_sample_ms")).toDouble(), 226.0);
    QVERIFY(view.value(QStringLiteral("pending")).toObject().isEmpty());
    QCOMPARE(view.value(QStringLiteral("viewport_ready")).toBool(), true);
    const QJsonObject allowed = view.value(QStringLiteral("allowed")).toObject();
    for (const char *key : {"select_slice", "set_render", "set_gain", "set_viewport", "clear_overrides"})
        QVERIFY2(allowed.value(QLatin1String(key)).toBool(), key);
    const QJsonObject display = view.value(QStringLiteral("display")).toObject();
    QCOMPARE(string(display, "color_map"), QStringLiteral("red_white_blue"));
    QCOMPARE(string(display, "display_mode"), QStringLiteral("density"));
    QCOMPARE(display.value(QStringLiteral("gain")).toDouble(), 1.0);
    QCOMPARE(display.value(QStringLiteral("viewport")).toObject()
                 .value(QStringLiteral("vertical_exaggeration")).toDouble(), 1.0);
    // 来源：宿主绑定（资产/版本已登记），内容校验如实 not_verified，只给文件基名。
    const QJsonObject source = view.value(QStringLiteral("source")).toObject();
    QCOMPARE(string(source, "trust"), QStringLiteral("host_bound"));
    QCOMPARE(string(source, "content_verification"), QStringLiteral("not_verified"));
    QCOMPARE(string(source, "file_name"), QStringLiteral("l2.sgy"));
    QVERIFY(!source.contains(QStringLiteral("file_issue")));
    const QString full = compact(got.payload());
    QVERIFY2(!full.contains(host.tmp.path()), "绝对路径不得进入回执");
    QCOMPARE(got.payload().value(QStringLiteral("state_token")).toString().size(), sd::kStateTokenHexLength);
    QCOMPARE(string(view, "content_ref"), string(item, "content_ref"));

    // ---- 真实数据：整道零样与局部 NaN 都被原生通道原样接管 ----
    SeismicSectionCanvas *canvas = host.canvas();
    QCOMPARE(canvas->traceCount(), 4);
    QCOMPARE(canvas->sampleCount(), 64);
    QCOMPARE(canvas->startSampleMs(), 100.0);
    const float raw = canvas->displayValueAt(0, 5);
    QVERIFY2(near(raw, 0.25f * std::sin(0.21f * 5.0f + 1.4f), 1e-6), qPrintable(QString::number(raw)));
    QVERIFY(canvas->displayValueAt(1, 20) == 0.0f); // 整道零样
    QVERIFY(std::isnan(canvas->displayValueAt(3, 12))); // NaN 样
    QVERIFY(std::isfinite(canvas->displayValueAt(3, 5)));

    // ---- 轴候选：真实线号表（非连续、步长不均），分页游标 ----
    const Outcome axis = host.get({{QStringLiteral("axis"), QStringLiteral("inline")}});
    QVERIFY(axis.ok());
    QJsonObject page = axis.payload().value(QStringLiteral("view")).toObject()
                           .value(QStringLiteral("axis_candidates")).toObject();
    QCOMPARE(string(page, "axis"), QStringLiteral("inline"));
    QCOMPARE(page.value(QStringLiteral("values")).toArray(), (QJsonArray{1000, 1003, 1007, 1012, 1018}));
    QCOMPARE(page.value(QStringLiteral("total")).toInt(), 5);
    QCOMPARE(page.value(QStringLiteral("has_more")).toBool(), false);
    QVERIFY(page.value(QStringLiteral("next_cursor")).isNull());
    Outcome paged = host.get({{QStringLiteral("axis"), QStringLiteral("inline")},
                               {QStringLiteral("axis_page_size"), 2}});
    page = viewOf(paged).value(QStringLiteral("axis_candidates")).toObject();
    QCOMPARE(page.value(QStringLiteral("values")).toArray(), (QJsonArray{1000, 1003}));
    QCOMPARE(page.value(QStringLiteral("has_more")).toBool(), true);
    const QString cursor = string(page, "next_cursor");
    QVERIFY(!cursor.isEmpty());
    paged = host.get({{QStringLiteral("axis"), QStringLiteral("inline")},
                      {QStringLiteral("axis_cursor"), cursor},
                      {QStringLiteral("axis_page_size"), 2}});
    page = viewOf(paged).value(QStringLiteral("axis_candidates")).toObject();
    QCOMPARE(page.value(QStringLiteral("values")).toArray(), (QJsonArray{1007, 1012}));
    // 游标绑定轴：换轴复用 → stale_cursor
    Outcome stale = host.get({{QStringLiteral("axis"), QStringLiteral("crossline")},
                               {QStringLiteral("axis_cursor"), cursor}});
    QVERIFY(!stale.ok());
    QCOMPARE(stale.code(), QStringLiteral("stale_cursor"));
    stale = host.get({{QStringLiteral("axis"), QStringLiteral("crossline")},
                      {QStringLiteral("axis_cursor"), QStringLiteral("1.inline.999")}});
    QCOMPARE(stale.code(), QStringLiteral("stale_cursor"));
    // 负偏移（伪造游标）同样是 stale，不会越界取线号。
    stale = host.get({{QStringLiteral("axis"), QStringLiteral("inline")},
                      {QStringLiteral("axis_cursor"), QStringLiteral("1.inline.-1")}});
    QVERIFY(!stale.ok());
    QCOMPARE(stale.code(), QStringLiteral("stale_cursor"));
    // 回执净化：POSIX 与 Windows（盘符 / UNC）绝对路径都折叠为 [path]。
    QCOMPARE(::AgentSeismicDisplayAdapter::sanitizeText(QStringLiteral("cannot open /home/u/v/l2.sgy now")),
             QStringLiteral("cannot open [path] now"));
    QCOMPARE(::AgentSeismicDisplayAdapter::sanitizeText(QStringLiteral("cannot open C:\\Users\\u\\v\\l2.sgy now")),
             QStringLiteral("cannot open [path] now"));
    QCOMPARE(::AgentSeismicDisplayAdapter::sanitizeText(QStringLiteral("cannot open \\\\nas\\share\\l2.sgy now")),
             QStringLiteral("cannot open [path] now"));
    QCOMPARE(::AgentSeismicDisplayAdapter::sanitizeText(QStringLiteral("cannot open C:\\My Data\\set 1\\l2.sgy now")),
             QStringLiteral("cannot open [path] now"));
    QCOMPARE(::AgentSeismicDisplayAdapter::sanitizeText(QStringLiteral("gain is C:\\ temp and 2.5")),
             QStringLiteral("gain is [path] temp and 2.5")); // 相对/裸片段不过度吞并
    page = viewOf(host.get({{QStringLiteral("axis"), QStringLiteral("crossline")}}))
               .value(QStringLiteral("axis_candidates")).toObject();
    QCOMPARE(page.value(QStringLiteral("values")).toArray(), (QJsonArray{2000, 2002, 2005, 2009}));

    // ---- 坏句柄 ----
    Outcome bad = host.call(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), QStringLiteral("sv-deadbeef")}});
    QVERIFY(!bad.ok());
    QCOMPARE(bad.code(), QStringLiteral("invalid_view_ref"));
}

void TestL2SeismicDisplayNative::renderPatchRebuildsOnceAndStaleTokenIsZeroChange()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    const quint64 revision = host.canvas()->displayRevision();
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("color_map"), QStringLiteral("grayscale")},
                                                         {QStringLiteral("contrast"), 1.5},
                                                         {QStringLiteral("threshold"), 0.3}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(set.payload().value(QStringLiteral("changed")).toArray(),
             (QJsonArray{QStringLiteral("color_map"), QStringLiteral("contrast"),
                         QStringLiteral("threshold")}));
    const QJsonObject previous = set.payload().value(QStringLiteral("previous")).toObject();
    QCOMPARE(string(previous, "color_map"), QStringLiteral("red_white_blue"));
    QVERIFY(near(previous.value(QStringLiteral("contrast")).toDouble(), 1.45, 1e-5)); // 原生默认对比度（float）
    const QJsonObject readback = set.payload().value(QStringLiteral("readback")).toObject();
    QCOMPARE(string(readback, "color_map"), QStringLiteral("grayscale"));
    QVERIFY(near(readback.value(QStringLiteral("contrast")).toDouble(), 1.5, 1e-6));
    QVERIFY(near(readback.value(QStringLiteral("threshold")).toDouble(), 0.3, 1e-6)); // float 回读
    QCOMPARE(set.payload().value(QStringLiteral("presentation")).toString(), QStringLiteral("pending"));
    QVERIFY(set.payload().value(QStringLiteral("warnings")).toArray().isEmpty());
    // 真实 getter 回读一致；三字段一次 patch 恰一次显示修订（不是三次重建）。
    QCOMPARE(int(host.canvas()->colorMap()), 1);
    QCOMPARE(host.canvas()->contrast(), 1.5f);
    QCOMPARE(host.canvas()->amplitudeThreshold(), 0.3f);
    QCOMPARE(host.canvas()->displayRevision(), revision + 1);
    // 真实上屏：update() 排队后经事件循环送达一次绘制。
    const quint64 painted = host.canvas()->paintRevision();
    QTest::qWait(80);
    QVERIFY(host.canvas()->paintRevision() > painted);
    // 归属：三个字段归助手；get 回报。
    const Outcome after = host.get();
    const QJsonObject overrides = viewOf(after).value(QStringLiteral("agent_overrides")).toObject();
    QCOMPARE(overrides.value(QStringLiteral("count")).toInt(), 3);
    QCOMPARE(overrides.value(QStringLiteral("fields")).toArray(),
             (QJsonArray{QStringLiteral("color_map"), QStringLiteral("contrast"),
                         QStringLiteral("threshold")}));
    QVERIFY(string(after.payload(), "state_token") != string(got.payload(), "state_token"));

    // 旧 token：state_stale，零显示变更。
    set = host.call(tool(sd::kSetRenderTool),
                    NativeHost::mutateArgs(got, {{QStringLiteral("contrast"), 2.0}}));
    QVERIFY(!set.ok());
    QCOMPARE(set.code(), QStringLiteral("state_stale"));
    QCOMPARE(set.payload().value(QStringLiteral("field")).toString(), QStringLiteral("state_token"));
    QCOMPARE(host.canvas()->contrast(), 1.5f);
    QCOMPARE(host.canvas()->displayRevision(), revision + 1);

    // 与现状一致的请求：unchanged，不虚增归属，也不推进修订。
    const quint64 revision2 = host.canvas()->displayRevision();
    set = host.call(tool(sd::kSetRenderTool),
                    NativeHost::mutateArgs(after, {{QStringLiteral("contrast"), 1.5}}));
    QVERIFY(set.ok());
    QCOMPARE(set.status(), QStringLiteral("unchanged"));
    QVERIFY(set.payload().value(QStringLiteral("changed")).toArray().isEmpty());
    QCOMPARE(host.canvas()->displayRevision(), revision2);
    QCOMPARE(viewOf(host.get()).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 3);

    // 越界/非法枚举：外部拒绝，到不了画布。
    set = host.call(tool(sd::kSetRenderTool),
                    NativeHost::mutateArgs(after, {{QStringLiteral("display_mode"), QStringLiteral("plain")}}));
    QVERIFY(!set.ok());
    QCOMPARE(set.code(), QStringLiteral("invalid_parameter_enum"));
    QCOMPARE(host.canvas()->displayRevision(), revision2);
}

void TestL2SeismicDisplayNative::gainPatchAppliesCurvePolarityAndAgc()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    const float raw = host.canvas()->displayValueAt(0, 5);
    const QJsonArray curve{QJsonObject{{QStringLiteral("twt_ms"), 0.0}, {QStringLiteral("gain"), 1.0}},
                           QJsonObject{{QStringLiteral("twt_ms"), 200.0}, {QStringLiteral("gain"), 3.0}}};
    const quint64 revision = host.canvas()->displayRevision();
    Outcome set = host.call(tool(sd::kSetGainTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("gain"), 2.0},
                                                         {QStringLiteral("polarity"), true},
                                                         {QStringLiteral("gain_curve"), curve}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(set.payload().value(QStringLiteral("changed")).toArray().size(), 3);
    QCOMPARE(host.canvas()->gain(), 2.0f);
    QVERIFY(host.canvas()->polarityInverted());
    QCOMPARE(host.canvas()->gainCurve().size(), std::size_t(2));
    QCOMPARE(host.canvas()->displayRevision(), revision + 1); // 三字段一次重建
    // 原生口径：极性 → 逐 TWT 曲线（TWT=110 ms 处线性插值 2.1）→ AGC。
    const float shown = host.canvas()->displayValueAt(0, 5);
    // gain 在纹理阶段施加，不进显示值缓冲：显示值 = 极性 × 曲线（× AGC）。
    QVERIFY2(near(shown, -raw * 2.1, 2e-3), qPrintable(QString::number(shown)));
    QVERIFY(host.canvas()->displayValueAt(1, 20) == 0.0f);
    QVERIFY(std::isnan(host.canvas()->displayValueAt(3, 12))); // 原始样点不被改写，NaN 保留

    // AGC 开：消费真实垂直 TWT 采样；零道仍为零。
    set = host.call(tool(sd::kSetGainTool),
                    NativeHost::mutateArgs(host.get(), {{QStringLiteral("agc_enabled"), true},
                                                        {QStringLiteral("agc_window_ms"), 40}}));
    QVERIFY(set.ok());
    QVERIFY(host.canvas()->agcEnabled());
    QCOMPARE(host.canvas()->agcWindowMs(), 40);
    QVERIFY(std::isfinite(host.canvas()->displayValueAt(0, 5)));
    QVERIFY(std::abs(host.canvas()->displayValueAt(0, 5)) > 1e-6f);
    QVERIFY(host.canvas()->displayValueAt(1, 20) == 0.0f);

    // 空数组 = 清空曲线；其余保持。
    set = host.call(tool(sd::kSetGainTool),
                    NativeHost::mutateArgs(host.get(), {{QStringLiteral("gain_curve"), QJsonArray()}}));
    QVERIFY(set.ok());
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(host.canvas()->gainCurve().size(), std::size_t(0));
    QVERIFY(host.canvas()->agcEnabled());
    QCOMPARE(host.canvas()->gain(), 2.0f);
    QCOMPARE(viewOf(host.get()).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 5);
}

void TestL2SeismicDisplayNative::controlRangeClampIsReportedNotHidden()
{
    NativeHost &host = *m_host;
    // 原生增益控件量程 0.1–5 小于画布真实范围 0.05–20：回执如实 warnings，
    // 画布与回读为真实值，控件读数钳制到量程。
    const Outcome got = host.get();
    Outcome set = host.call(tool(sd::kSetGainTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("gain"), 8.0}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(set.payload().value(QStringLiteral("readback")).toObject()
                 .value(QStringLiteral("gain")).toDouble(), 8.0);
    QCOMPARE(host.canvas()->gain(), 8.0f);
    const QJsonArray warnings = set.payload().value(QStringLiteral("warnings")).toArray();
    QCOMPARE(warnings.size(), 1);
    QVERIFY2(warnings.first().toString().contains(QStringLiteral("gain")), qPrintable(compact(set.payload())));
    QSlider *slider = gainSlider(host.dock);
    QVERIFY(slider);
    QCOMPARE(slider->value(), slider->maximum()); // 控件读数钳制到 5.0x
    // 用户在量程内拖动滑杆：仍是用户接管（画布落到用户值）。
    slider->setValue(250);
    QVERIFY(near(host.canvas()->gain(), 2.5, 1e-4));
    QCOMPARE(host.agent()->ownedFields() & AgentDisplay::FGain, 0u);
}

void TestL2SeismicDisplayNative::userTakeoverAndClearRestoreOnlyOwnedFields()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("color_map"), QStringLiteral("grayscale")}}));
    QVERIFY(set.ok());
    set = host.call(tool(sd::kSetGainTool), NativeHost::mutateArgs(host.get(), {{QStringLiteral("gain"), 2.0}}));
    QVERIFY(set.ok());
    QCOMPARE(int(host.canvas()->colorMap()), 1);
    QCOMPARE(host.canvas()->gain(), 2.0f);
    // 用户在原生界面改同一字段：该字段归用户（基线条目作废）。
    QSlider *slider = gainSlider(host.dock);
    QVERIFY(slider);
    slider->setValue(300);
    QVERIFY(near(host.canvas()->gain(), 3.0, 1e-4));
    QCOMPARE(host.agent()->ownedFields(), quint64(AgentDisplay::FColorMap));

    // 清除：只归还仍归助手的 color_map；用户值 3.0 保留；不整份写回旧快照。
    const quint64 revision = host.canvas()->displayRevision();
    Outcome cleared = host.call(tool(sd::kClearOverridesTool),
                                 NativeHost::mutateArgs(host.get()));
    QVERIFY2(cleared.ok(), qPrintable(compact(cleared.payload())));
    QCOMPARE(cleared.status(), QStringLiteral("cleared"));
    QCOMPARE(cleared.payload().value(QStringLiteral("restored")).toArray(),
             (QJsonArray{QStringLiteral("color_map")}));
    QCOMPARE(cleared.payload().value(QStringLiteral("taken_over")).toArray(),
             (QJsonArray{QStringLiteral("gain")}));
    QCOMPARE(int(host.canvas()->colorMap()), 0);
    QVERIFY(near(host.canvas()->gain(), 3.0, 1e-4));
    QCOMPARE(cleared.payload().value(QStringLiteral("readback")).toObject()
                 .value(QStringLiteral("gain")).toDouble(), 3.0);
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    // 归还恰一次重建（render 组）且不推进多余的修订。
    QVERIFY(host.canvas()->displayRevision() == revision + 1);
    // 无覆盖时清除：no_change。
    cleared = host.call(tool(sd::kClearOverridesTool), NativeHost::mutateArgs(host.get()));
    QVERIFY(cleared.ok());
    QCOMPARE(cleared.status(), QStringLiteral("no_change"));
    QVERIFY(cleared.payload().value(QStringLiteral("restored")).toArray().isEmpty());
    // 旧 content_ref（取自清除前的 get）：仍是同一内容代次 → 仍有效；旧 token 失效。
    cleared = host.call(tool(sd::kClearOverridesTool), NativeHost::mutateArgs(got));
    QVERIFY(!cleared.ok());
    QCOMPARE(cleared.code(), QStringLiteral("state_stale"));
}

void TestL2SeismicDisplayNative::gainCurveDialogEditIsUserTakeover()
{
    NativeHost &host = *m_host;
    // 助手落一条曲线（拥有 gain_curve）。
    const Outcome got = host.get();
    const QJsonArray agentCurve{QJsonObject{{QStringLiteral("twt_ms"), 0.0}, {QStringLiteral("gain"), 1.0}},
                                QJsonObject{{QStringLiteral("twt_ms"), 200.0}, {QStringLiteral("gain"), 2.0}}};
    Outcome set = host.call(tool(sd::kSetGainTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("gain_curve"), agentCurve}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QVERIFY(host.agent()->ownedFields() & AgentDisplay::FGainCurve);
    // 用户经原生「增益曲线…」对话框改曲线：对话框路径最终就是 canvas->setGainCurve
    //（没有原生信号可挂），下一次工具入口必须把它折算成用户接管。
    host.canvas()->setGainCurve({{0.0, 1.0}, {300.0, 4.0}});
    const Outcome after = host.get();
    QCOMPARE(viewOf(after).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 0);
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    // clear：曲线是用户值，不归还、如实分到 taken_over。
    const Outcome cleared = host.call(tool(sd::kClearOverridesTool), NativeHost::mutateArgs(after));
    QVERIFY(cleared.ok());
    QCOMPARE(cleared.payload().value(QStringLiteral("taken_over")).toArray(),
             (QJsonArray{QStringLiteral("gain_curve")}));
    QVERIFY(cleared.payload().value(QStringLiteral("restored")).toArray().isEmpty());
    QCOMPARE(host.canvas()->gainCurve().size(), std::size_t(2));
    QVERIFY(near(host.canvas()->gainCurve().at(1).gain, 4.0, 1e-9)); // 用户的曲线保留
}

void TestL2SeismicDisplayNative::viewportWindowFitClampAndReject()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    const QRect vp = host.canvas()->logicalViewport();
    QVERIFY(vp.width() > 1 && vp.height() > 1);
    // fit 前的用户视窗基线（原生 fit 的结果）。
    const double baseZoomX = host.canvas()->zoomX(), baseZoomY = host.canvas()->zoomY();
    const double baseVExag = host.canvas()->verticalExaggeration();
    // fit + 纵向拉伸 2：按当前真实视口反推 zoom；回执给真实读回。
    Outcome set = host.call(tool(sd::kSetViewportTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("mode"), QStringLiteral("fit")},
                                                        {QStringLiteral("vertical_exaggeration"), 2.0}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(set.payload().value(QStringLiteral("viewport_ready")).toBool(), true);
    const QJsonObject actual = set.payload().value(QStringLiteral("actual")).toObject();
    // fit = 整幅 4 道 × 全部样点铺满逻辑视口，与原生 fitToWindow 同口径：zoomX = 宽/4、
    // zoomY = 高/样点数 × 拉伸，**不钳制**（原生 fit 的 zoom 可远超用户缩放上限 64）；
    // 纵向拉伸 2 → 纵向只覆盖一半样点（32 × 2 ms）。回执给真实读回，clamped=false。
    QVERIFY(vp.width() / 4.0 > 64.0); // 前提：本画布的 fit 横向 zoom 超出用户缩放上限
    QCOMPARE(set.payload().value(QStringLiteral("clamped")).toBool(), false);
    QVERIFY(string(set.payload(), "clamp_reason").isEmpty());
    const double zoomX = double(vp.width()) / 4.0;
    QVERIFY(near(actual.value(QStringLiteral("zoom_x")).toDouble(), zoomX, 1e-9));
    QVERIFY(near(actual.value(QStringLiteral("vertical_exaggeration")).toDouble(), 2.0, 1e-9));
    QVERIFY(near(actual.value(QStringLiteral("trace_start")).toDouble(), 0.0, 1e-9));
    QVERIFY(near(actual.value(QStringLiteral("trace_end")).toDouble(), 4.0, 1e-6));
    QVERIFY(near(actual.value(QStringLiteral("twt_top_ms")).toDouble(), 100.0, 1e-6));
    QVERIFY(near(actual.value(QStringLiteral("twt_bottom_ms")).toDouble(), 164.0, 1e-6));
    QVERIFY(near(host.canvas()->verticalExaggeration(), 2.0, 1e-9));
    QCOMPARE(host.agent()->ownedFields(), quint64(AgentDisplay::FViewport));
    // 清除：视窗精确回到 fit 前的用户基线（含超过 64 的原生 zoom），不因钳制走样。
    Outcome cleared = host.call(tool(sd::kClearOverridesTool), NativeHost::mutateArgs(host.get()));
    QVERIFY2(cleared.ok(), qPrintable(compact(cleared.payload())));
    QCOMPARE(cleared.payload().value(QStringLiteral("restored")).toArray(),
             (QJsonArray{QStringLiteral("viewport")}));
    QVERIFY2(near(host.canvas()->zoomX(), baseZoomX, 1e-9),
             qPrintable(QStringLiteral("zoomX %1 vs base %2").arg(host.canvas()->zoomX()).arg(baseZoomX)));
    QVERIFY2(near(host.canvas()->zoomY(), baseZoomY, 1e-9),
             qPrintable(QStringLiteral("zoomY %1 vs base %2 (vExag %3)").arg(host.canvas()->zoomY()).arg(baseZoomY).arg(host.canvas()->verticalExaggeration())));
    QVERIFY(near(host.canvas()->verticalExaggeration(), baseVExag, 1e-9));
    QCOMPARE(host.agent()->ownedFields(), quint64(0));

    // window：道区间 [1,3) × TWT [120,160) —— 4 道小体在 900 px 宽画布上横向
    // zoom = 450 超出原生上限 64：如实 clamped=true（zoom_limit），左上角与 TWT 范围
    // 与请求一致，右侧覆盖被原生 zoom 上限放宽（回执给真实读回）。
    set = host.call(tool(sd::kSetViewportTool),
                    NativeHost::mutateArgs(host.get(), {{QStringLiteral("mode"), QStringLiteral("window")},
                                                        {QStringLiteral("trace_start"), 1},
                                                        {QStringLiteral("trace_end"), 3},
                                                        {QStringLiteral("twt_top_ms"), 120.0},
                                                        {QStringLiteral("twt_bottom_ms"), 160.0}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(set.payload().value(QStringLiteral("clamped")).toBool(), true);
    QCOMPARE(string(set.payload(), "clamp_reason"), QStringLiteral("zoom_limit"));
    const QJsonObject window = set.payload().value(QStringLiteral("actual")).toObject();
    QVERIFY(near(window.value(QStringLiteral("trace_start")).toDouble(), 1.0, 1e-6));
    QVERIFY(near(window.value(QStringLiteral("trace_end")).toDouble(), 1.0 + vp.width() / 64.0, 1e-6));
    QVERIFY(near(window.value(QStringLiteral("twt_top_ms")).toDouble(), 120.0, 1e-6));
    QVERIFY(near(window.value(QStringLiteral("twt_bottom_ms")).toDouble(), 160.0, 1e-6));

    // 部分越界：与剖面相交 → 钳制并如实报告原因。
    set = host.call(tool(sd::kSetViewportTool),
                    NativeHost::mutateArgs(host.get(), {{QStringLiteral("mode"), QStringLiteral("window")},
                                                        {QStringLiteral("trace_start"), 2},
                                                        {QStringLiteral("trace_end"), 40},
                                                        {QStringLiteral("twt_top_ms"), -50.0},
                                                        {QStringLiteral("twt_bottom_ms"), 120.0}}));
    QVERIFY(set.ok());
    QCOMPARE(set.payload().value(QStringLiteral("clamped")).toBool(), true);
    QCOMPARE(string(set.payload(), "clamp_reason"), QStringLiteral("intersected_with_section"));
    // 完全不相交：零副作用拒绝。
    const quint64 revision = host.canvas()->displayRevision();
    Outcome rejected = host.call(tool(sd::kSetViewportTool),
                                 NativeHost::mutateArgs(host.get(), {{QStringLiteral("mode"), QStringLiteral("window")},
                                                                     {QStringLiteral("trace_start"), 10},
                                                                     {QStringLiteral("trace_end"), 12},
                                                                     {QStringLiteral("twt_top_ms"), 100.0},
                                                                     {QStringLiteral("twt_bottom_ms"), 120.0}}));
    QVERIFY(!rejected.ok());
    QCOMPARE(rejected.code(), QStringLiteral("window_outside_section"));
    QCOMPARE(rejected.status(), QStringLiteral("failed"));
    QCOMPARE(host.canvas()->displayRevision(), revision);
    // 屏幕像素/深度不在合同里：外部拒绝。
    rejected = host.call(tool(sd::kSetViewportTool),
                         NativeHost::mutateArgs(host.get(), {{QStringLiteral("mode"), QStringLiteral("window")},
                                                             {QStringLiteral("trace_start"), 0},
                                                             {QStringLiteral("trace_end"), 2},
                                                             {QStringLiteral("twt_top_ms"), 100.0},
                                                             {QStringLiteral("twt_bottom_ms"), 120.0},
                                                             {QStringLiteral("pan_px"), 40}}));
    QCOMPARE(rejected.code(), QStringLiteral("unsupported_argument"));
}

void TestL2SeismicDisplayNative::userNavigationTakesViewportOver()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    // 助手 fit 取与当前不同的纵向拉伸：是真实覆盖（fit 与原生同口径，取当前拉伸时等于
    // 现状，按设计不构成覆盖）。
    Outcome set = host.call(tool(sd::kSetViewportTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("mode"), QStringLiteral("fit")},
                                                        {QStringLiteral("vertical_exaggeration"), 2.0}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(host.agent()->ownedFields(), quint64(AgentDisplay::FViewport));
    // 用户滚轮：原生导航 → 视窗组移交用户，助手覆盖清零。
    QWheelEvent wheel(QPointF(host.canvas()->rect().center()), host.canvas()->mapToGlobal(host.canvas()->rect().center()),
                      QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(host.canvas(), &wheel);
    QTest::qWait(20);
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    const Outcome after = host.get();
    QCOMPARE(viewOf(after).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 0);
    // 清除：无可归还字段，用户的视窗保持。
    set = host.call(tool(sd::kClearOverridesTool), NativeHost::mutateArgs(after));
    QVERIFY(set.ok());
    QCOMPARE(set.status(), QStringLiteral("no_change"));
}

void TestL2SeismicDisplayNative::selectSliceNavigatesRealLines()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get({{QStringLiteral("axis"), QStringLiteral("inline")}});
    const QString oldContent = string(viewOf(got), "content_ref");
    const quint64 oldSerial = host.agent()->contentSerial();
    QSignalSpy extracted(&host.dock, &SeismicSectionDockWidget::sectionExtractionFinished);
    // 真实线号（取自轴候选表）→ 原生取片通道 → 就绪后新 content_ref。
    Outcome selected = host.call(tool(sd::kSelectSliceTool), host.selectArgs(got, QStringLiteral("inline"), 1012));
    QVERIFY2(selected.ok(), qPrintable(compact(selected.payload())));
    QCOMPARE(selected.status(), QStringLiteral("ready"));
    QVERIFY(extracted.size() >= 1);
    QVERIFY(extracted.first().first().toBool());
    const QJsonObject displayed = selected.payload().value(QStringLiteral("displayed")).toObject();
    QCOMPARE(string(displayed, "orientation"), QStringLiteral("inline"));
    QCOMPARE(displayed.value(QStringLiteral("line_number")).toInt(), 1012);
    QCOMPARE(displayed.value(QStringLiteral("traces")).toInt(), 4);
    QCOMPARE(host.canvas()->sectionRef().index, 1012);
    QCOMPARE(host.agent()->contentSerial(), oldSerial + 1);
    const QString newContent = string(selected.payload(), "content_ref");
    QVERIFY(newContent.startsWith(QLatin1String("sc-")));
    QVERIFY(newContent != oldContent);
    QVERIFY(!string(selected.payload(), "state_token").isEmpty());
    QVERIFY(selected.payload().value(QStringLiteral("pending")).toObject().isEmpty());
    // 旧 content_ref 失效；新三件套可用。
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("contrast"), 1.2}}));
    QVERIFY(!set.ok());
    QCOMPARE(set.code(), QStringLiteral("invalid_content_ref"));
    Outcome fresh = host.get();
    QCOMPARE(string(viewOf(fresh), "content_ref"), newContent);
    set = host.call(tool(sd::kSetRenderTool),
                    NativeHost::mutateArgs(fresh, {{QStringLiteral("contrast"), 1.2}}));
    QVERIFY(set.ok());
    // 同线重选：幂等 unchanged（零副作用，不重新取片）。
    set = host.call(tool(sd::kSelectSliceTool),
                    host.selectArgs(host.get(), QStringLiteral("inline"), 1012));
    QVERIFY(set.ok());
    QCOMPARE(set.status(), QStringLiteral("unchanged"));
    QCOMPARE(host.agent()->contentSerial(), oldSerial + 1);
    // 线号不在真实线号表：零副作用拒绝，不静默吸附（1001 介于 1000 与 1003 之间）。
    const int before = extracted.size();
    Outcome bad = host.call(tool(sd::kSelectSliceTool), host.selectArgs(host.get(), QStringLiteral("inline"), 1001));
    QVERIFY(!bad.ok());
    QCOMPARE(bad.code(), QStringLiteral("line_not_found"));
    QCOMPARE(bad.status(), QStringLiteral("failed"));
    QCOMPARE(string(bad.payload(), "reason"), QStringLiteral("line_not_found"));
    QCOMPARE(extracted.size(), before);
    QCOMPARE(host.canvas()->sectionRef().index, 1012);
    // 横测线：切模式并取真实 XL 2005。
    selected = host.call(tool(sd::kSelectSliceTool), host.selectArgs(host.get(), QStringLiteral("crossline"), 2005));
    QVERIFY2(selected.ok(), qPrintable(compact(selected.payload())));
    QCOMPARE(selected.status(), QStringLiteral("ready"));
    QCOMPARE(string(selected.payload().value(QStringLiteral("displayed")).toObject(), "orientation"),
             QStringLiteral("crossline"));
    QCOMPARE(host.canvas()->sectionRef().index, 2005);
    QCOMPARE(host.canvas()->traceCount(), 5); // 5 条纵测线
    // 旧 token（取片推进了显示修订）失效。
    bad = host.call(tool(sd::kSelectSliceTool),
                    {{QStringLiteral("view_ref"), string(viewOf(got), "view_ref")},
                     {QStringLiteral("state_token"), string(got.payload(), "state_token")},
                     {QStringLiteral("axis"), QStringLiteral("inline")},
                     {QStringLiteral("line_number"), 1000}});
    QCOMPARE(bad.code(), QStringLiteral("state_stale"));
}

void TestL2SeismicDisplayNative::selectSliceIsBlockedByPickModeAndDualScale()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    host.dock.setPickMode(seismic::SectionPickMode::Seed);
    Outcome view = host.get();
    QCOMPARE(viewOf(view).value(QStringLiteral("allowed")).toObject()
                 .value(QStringLiteral("select_slice")).toBool(), false);
    QCOMPARE(viewOf(view).value(QStringLiteral("blockers")).toObject()
                 .value(QStringLiteral("select_slice")).toArray(),
             (QJsonArray{QStringLiteral("pick_mode")}));
    Outcome blocked = host.call(tool(sd::kSelectSliceTool), host.selectArgs(view, QStringLiteral("inline"), 1012));
    QVERIFY(!blocked.ok());
    QCOMPARE(blocked.code(), QStringLiteral("blocked"));
    QCOMPARE(blocked.status(), QStringLiteral("failed"));
    QCOMPARE(string(blocked.payload(), "reason"), QStringLiteral("pick_mode"));
    QVERIFY(!string(blocked.payload(), "detail").isEmpty());
    QCOMPARE(host.canvas()->sectionRef().index, 1007); // 修改前拒绝
    host.dock.setPickMode(seismic::SectionPickMode::None);

    // 双刻度：导航与视窗都阻塞，渲染/增益仍可。
    host.canvas()->setDualScaleEnabled(true);
    view = host.get();
    const QJsonObject blockers = viewOf(view).value(QStringLiteral("blockers")).toObject();
    QCOMPARE(blockers.value(QStringLiteral("select_slice")).toArray(), (QJsonArray{QStringLiteral("dual_scale")}));
    QCOMPARE(blockers.value(QStringLiteral("set_viewport")).toArray(), (QJsonArray{QStringLiteral("dual_scale")}));
    QCOMPARE(blockers.value(QStringLiteral("set_render")).toArray(), QJsonArray());
    Outcome set = host.call(tool(sd::kSetViewportTool),
                            NativeHost::mutateArgs(view, {{QStringLiteral("mode"), QStringLiteral("fit")}}));
    QCOMPARE(set.code(), QStringLiteral("blocked"));
    QCOMPARE(string(set.payload(), "reason"), QStringLiteral("dual_scale"));
    QVERIFY(string(set.payload(), "detail").contains(QStringLiteral("双刻度")));
    set = host.call(tool(sd::kSetRenderTool),
                    NativeHost::mutateArgs(view, {{QStringLiteral("contrast"), 1.1}}));
    QVERIFY(set.ok());
    host.canvas()->setDualScaleEnabled(false);
}

void TestL2SeismicDisplayNative::contentReplaceReturnsOwnedRenderFields()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("color_map"), QStringLiteral("grayscale")},
                                                         {QStringLiteral("display_mode"), QStringLiteral("wiggle_va")}}));
    QVERIFY(set.ok());
    // 视窗取与当前不同的纵向拉伸（fit 与原生同口径：取当前拉伸等于现状，不构成覆盖）。
    set = host.call(tool(sd::kSetViewportTool),
                    NativeHost::mutateArgs(host.get(), {{QStringLiteral("mode"), QStringLiteral("fit")},
                                                        {QStringLiteral("vertical_exaggeration"), 2.0}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.status(), QStringLiteral("applied"));
    QCOMPARE(host.agent()->ownedFields(),
             quint64(AgentDisplay::FColorMap | AgentDisplay::FDisplayMode | AgentDisplay::FViewport));
    // 换内容（助手取片）：归助手的 render/gain 字段在替换前归还，视窗归属作废。
    set = host.call(tool(sd::kSelectSliceTool), host.selectArgs(host.get(), QStringLiteral("inline"), 1003));
    QVERIFY2(set.ok() && set.status() == QStringLiteral("ready"), qPrintable(compact(set.payload())));
    QCOMPARE(int(host.canvas()->colorMap()), 0);
    QCOMPARE(int(host.canvas()->displayMode()), int(seismic::SectionDisplayMode::Density));
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    QCOMPARE(viewOf(host.get()).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 0);
    // 用户换线同样归还：字段基线不复用、不整份写回。
    set = host.call(tool(sd::kSetGainTool), NativeHost::mutateArgs(host.get(), {{QStringLiteral("gain"), 1.5}}));
    QVERIFY(set.ok());
    QSpinBox *spin = host.dock.findChild<QSpinBox *>();
    QVERIFY(spin);
    spin->setValue(1018);
    QVERIFY(waitFor([&] { return host.canvas()->sectionRef().index == 1018; }));
    QVERIFY(near(host.canvas()->gain(), 1.0, 1e-6));
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    // 控件读数与归还后的画布一致（不能停在助手的 1.5）。
    QSlider *slider = gainSlider(host.dock);
    QVERIFY(slider);
    QCOMPARE(slider->value(), 100);
}

void TestL2SeismicDisplayNative::sourceTrustAndFileChangeAreReported()
{
    NativeHost &host = *m_host;
    // 宿主绑定 + Catalog 登记一致 → catalog_match。
    host.dock.setInterpretationCatalog(nullptr, QStringLiteral("ast-l2-seismic"),
                                       QStringLiteral("ver-l2-seismic-raw"), host.tmp.path());
    QJsonObject source = viewOf(host.get()).value(QStringLiteral("source")).toObject();
    QCOMPARE(string(source, "trust"), QStringLiteral("catalog_match"));
    // 登记不符 → 仍是宿主绑定，不冒充 catalog_match。
    host.dock.setInterpretationCatalog(nullptr, QStringLiteral("ast-other"),
                                       QStringLiteral("ver-l2-seismic-raw"), host.tmp.path());
    source = viewOf(host.get()).value(QStringLiteral("source")).toObject();
    QCOMPARE(string(source, "trust"), QStringLiteral("host_bound"));
    // 来源文件在装载后被改写：如实报 file_issue（内容未校验）。
    {
        QFile file(host.segy);
        QVERIFY(file.open(QIODevice::Append));
        QVERIFY(file.write(QByteArray(4096, '\0')) > 0);
    }
    source = viewOf(host.get()).value(QStringLiteral("source")).toObject();
    QCOMPARE(string(source, "file_issue"), QStringLiteral("file_changed_since_load"));
    QCOMPARE(string(source, "content_verification"), QStringLiteral("not_verified"));
    QVERIFY(string(source, "file_name").endsWith(QStringLiteral(".sgy")));
}

void TestL2SeismicDisplayNative::agentSelectHonorsSliceBudget()
{
    // 2049 列 × 2048 样 = 4,196,352 格 > kMaxSliceCells(4,194,304)：用户合同
    //（64M）照常装载；Agent 取片按当前体真实几何在任何修改之前零副作用拒绝，
    // 不静默放大预算、不顶掉用户正在看的剖面。
    SegySpec spec;
    QVector<int> xlines;
    for (int j = 0; j < 2049; ++j)
        xlines.append(2000 + j);
    spec.xlines = xlines;
    spec.inlines = QVector<int>{1000, 1003};
    spec.ns = 2048;
    spec.zeroTraceColumn = -1;
    spec.nanTraceColumn = -1;
    NativeHost big;
    QVERIFY2(big.open(spec), qPrintable(big.error));
    QVERIFY(big.canvas()->traceCount() == 2049); // 用户通道不受 Agent 预算影响
    const Outcome got = big.get();
    const quint64 serial = big.agent()->contentSerial();
    const int before = big.extracted.size();
    const QString contentBefore = string(viewOf(got), "content_ref");
    Outcome selected = big.call(tool(sd::kSelectSliceTool), big.selectArgs(got, QStringLiteral("inline"), 1003));
    QVERIFY2(selected.delivered(), "select never settled");
    QVERIFY(!selected.ok());
    QCOMPARE(selected.code(), QStringLiteral("slice_budget_exceeded"));
    QCOMPARE(selected.status(), QStringLiteral("failed"));
    QCOMPARE(string(selected.payload(), "reason"), QStringLiteral("slice_budget_exceeded"));
    QVERIFY2(string(selected.payload(), "detail").contains(QStringLiteral("预算")),
             qPrintable(compact(selected.payload())));
    QVERIFY(!string(selected.payload(), "detail").contains(big.tmp.path()));
    QCOMPARE(big.extracted.size(), before);      // 没有任何取片请求发出
    QCOMPARE(big.agent()->contentSerial(), serial); // 用户画面未被替换
    QVERIFY(big.canvas()->hasData());
    QCOMPARE(string(viewOf(big.get()), "content_ref"), contentBefore);
    // 同一 Agent 预算内的轴照常就绪。
    selected = big.call(tool(sd::kSelectSliceTool), big.selectArgs(big.get(), QStringLiteral("crossline"), 2005),
                        20000);
    QVERIFY2(selected.ok(), qPrintable(compact(selected.payload())));
    QCOMPARE(selected.status(), QStringLiteral("ready"));
    QCOMPARE(big.canvas()->traceCount(), 2);

    // 服务层第二道防线：startDataPlane 的 per-request 限额在 worker 内按最新几何
    // 复核，在读取/分配之前拒绝；不传限额 = 既有合同照常。
    std::atomic_bool settled{false};
    bool limitOk = true;
    QString limitError;
    seismic::DataPlaneReadLimit limit;
    limit.maxValues = 1000;
    big.svc.startDataPlane(
        big.segy, seismic::SgySliceType::Inline, 1003,
        [&](bool ok, std::shared_ptr<const seismic::SgySliceImage>, const seismic::SeismicNativeInfo &,
            const QString &error) {
            limitOk = ok;
            limitError = error;
            settled = true;
        },
        &limit);
    QVERIFY(waitFor([&] { return settled.load(); }));
    QVERIFY(!limitOk);
    QVERIFY2(limitError.contains(QStringLiteral("预算")), qPrintable(limitError));
    QVERIFY2(limitError.contains(QStringLiteral("4196352")) && limitError.contains(QStringLiteral("1000")),
             qPrintable(limitError)); // 需要的格点数与允许值都如实给出
}

// F7-7：同步失败回调路径（任务服务未连接时 startDataPlane 同步 done(false)）
// 必须立即以真实失败码结案，不得挂起等待 60s deadline 误报 select_timeout。
void TestL2SeismicDisplayNative::selectSliceSyncFailureSettlesWithRealError()
{
    NativeHost &host = *m_host; // init() 已写真实 SEG-Y
    seismic::SgyVolume volume;
    std::string why;
    QVERIFY2(volume.Load(host.segy.toStdString(), why), why.c_str());

    seismic::SeismicTaskService noTasks(nullptr); // taskService_ 空 → 同步失败
    seismic::SeismicSectionDockWidget dock;
    dock.resize(900, 650);
    dock.setTaskService(&noTasks);
    dock.setVolume(std::make_shared<seismic::SgyVolume>(std::move(volume)));
    QVERIFY(dock.agentDisplay() != nullptr);

    AgentDisplay::SelectCompletion done =
        [](bool, const QString &, const QString &) {};
    AgentDisplay::SelectVerdict verdict;
    const bool accepted = dock.agentDisplay()->selectLine(
        seismic::SgySliceType::Inline, 1000, done, &verdict);
    QVERIFY2(!accepted, "同步失败应返回同步终态而非挂起等 deadline");
    QVERIFY(!verdict.ok);
    QCOMPARE(verdict.code, QStringLiteral("extraction_failed"));
    QVERIFY2(verdict.detail.contains(QStringLiteral("未连接")),
             qPrintable(verdict.detail)); // 真实失败原因不得丢失
}

PALEO_QTEST_MAIN( TestL2SeismicDisplayNative )
#include "tst_l2_seismic_display_native.moc"
