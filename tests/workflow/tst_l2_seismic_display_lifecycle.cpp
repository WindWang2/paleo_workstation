// 层：测试壳
// tst_l2_seismic_display_lifecycle — L2：临时句柄/在途取片/阻塞原因/适配器寿命的
// 生命周期行為（任务书 W5/W7）。
//
// 真实 SEG-Y + 真实 SeismicTaskService + 真实 SeismicSectionDockWidget + 生产适配器
// 与编排。覆盖：关闭重开重签 view_ref/content_ref；换体使内容句柄/轴游标失效并
// 归还归助手的字段；在途取片下适配器销毁/编排器取消都不产生悬垂回调且不回滚
// 已发生的显示事实；时间切片模式阻塞导航与视窗；来源文件消失时取片如实失败且
// 不泄露路径。
#include <QDeadlineTimer>
#include <QFile>
#include <QFileInfo>
#include <QMainWindow>
#include <QSettings>
#include <QStackedWidget>
#include <QTabBar>
#include <QThread>
#include <QVBoxLayout>

#include <atomic>
#include <memory>

#include "../l2_seismic_display_fixture.h"
#include "../../src/ui/workspacedockdocuments.h"

using namespace l2_fixture;
using seismic::SeismicSectionDockWidget;

namespace {

QJsonObject viewOf(const Outcome &outcome)
{
    return outcome.payload().value(QStringLiteral("view")).toObject();
}

QString string(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toString();
}

// #421 同款闸闩：占满并发槽，让被测取片确定性排队，直到 release 放行。
bool saturateGate(seismic::SeismicTaskService &svc, std::atomic_bool &release)
{
    for (int i = 0; i < seismic::SeismicTaskService::kMaxConcurrentTasks; ++i)
        svc.startBounded(QStringLiteral("filler-%1").arg(i),
                         [&release](::PaleoTask *) {
                              for (QDeadlineTimer timer(30'000);
                                   !release.load(std::memory_order_acquire) && !timer.hasExpired();)
                                  QThread::msleep(5);
                              return QString();
                          },
                          QString(), /*quiet=*/true);
    QDeadlineTimer deadline(5000);
    while (svc.activeTaskCount() < seismic::SeismicTaskService::kMaxConcurrentTasks &&
           !deadline.hasExpired())
        QTest::qWait(1);
    const bool saturated = svc.activeTaskCount() >= seismic::SeismicTaskService::kMaxConcurrentTasks;
    if (!saturated)
        release = true; // 不把未占满的闸门留给后续用例
    return saturated;
}

} // namespace

class TestL2SeismicDisplayLifecycle : public QObject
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
        QCoreApplication::setApplicationName(QStringLiteral("tst_l2_seismic_display_lifecycle"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void init()
    {
        m_host = std::make_unique<NativeHost>();
        QVERIFY2(m_host->open(), qPrintable(m_host->error));
    }

    void closeReopenResignsHandles();
    void promotedSectionIsReportedVisible();
    void hiddenDockIsReportedAndNeverReopenedByTools();
    void volumeSwitchInvalidatesHandlesAndReturnsOwned();
    void adapterDestroyClosesInFlightSelectWithoutDangling();
    void releaseDuringInFlightSelectRejectsStaleHandle();
    void orchestratorCancelDropsReceiptAndKeepsVisibleFact();
    void timeSliceModeBlocksNavigationAndViewport();
    void missingSourceFileFailsHonestlyWithoutLeakingPaths();
};

void TestL2SeismicDisplayLifecycle::closeReopenResignsHandles()
{
    NativeHost &host = *m_host;
    const Outcome first = host.get();
    const QString oldView = string(viewOf(first), "view_ref");
    const QString oldContent = string(viewOf(first), "content_ref");
    // 关闭重开 = 新视图实例：旧 view_ref 失效，content_ref 重签。
    host.dock.close();
    QVERIFY(!host.dock.isVisible());
    Outcome stale = host.call(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), oldView}});
    // 关闭期间旧句柄仍能观察（隐藏是用户可见事实，由 visible=false 如实报告）。
    QVERIFY2(stale.ok(), qPrintable(compact(stale.payload())));
    QCOMPARE(viewOf(stale).value(QStringLiteral("visible")).toBool(), false);
    host.dock.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host.dock));
    stale = host.call(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), oldView}});
    QVERIFY(!stale.ok());
    QCOMPARE(stale.code(), QStringLiteral("invalid_view_ref"));
    const Outcome listed = host.list();
    const QJsonObject item = listed.payload().value(QStringLiteral("views")).toArray().first().toObject();
    const QString newView = string(item, "view_ref");
    QVERIFY(newView.startsWith(QLatin1String("sv-")));
    QVERIFY(newView != oldView);
    // 旧 content_ref 对新句柄也无效。
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            {{QStringLiteral("view_ref"), newView},
                             {QStringLiteral("content_ref"), oldContent},
                             {QStringLiteral("state_token"), QStringLiteral("00000000000000000000000000000000")},
                             {QStringLiteral("contrast"), 1.4}});
    QVERIFY(!set.ok());
    QVERIFY2(set.code() == QStringLiteral("invalid_content_ref") || set.code() == QStringLiteral("state_stale"),
             qPrintable(set.code() + " " + compact(set.payload())));
    const Outcome reopened = host.call(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), newView}});
    QVERIFY(reopened.ok());
    QCOMPARE(viewOf(reopened).value(QStringLiteral("visible")).toBool(), true);
    QVERIFY(string(viewOf(reopened), "content_ref").startsWith(QLatin1String("sc-")));
    // 工具从不代替用户重开/聚焦窗口：hidden 期间 list 只报告，不改可见性。
    QCOMPARE(listed.payload().value(QStringLiteral("views")).toArray().size(), 1);
}

void TestL2SeismicDisplayLifecycle::promotedSectionIsReportedVisible()
{
    NativeHost &host = *m_host;
    QMainWindow window;
    auto *tabs = new QTabBar;
    auto *stack = new QStackedWidget;
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->addWidget(tabs);
    layout->addWidget(stack);
    window.setCentralWidget(central);
    tabs->setTabsClosable(true);
    const int surface = tabs->addTab(QStringLiteral("data"));
    tabs->setTabData(surface, QVariantMap{{QStringLiteral("surface"), QStringLiteral("data")},
                                        {QStringLiteral("page"), QStringLiteral("data")}});
    WorkspaceDockDocuments::Host documentsHost;
    documentsHost.currentPage = [] { return QStringLiteral("data"); };
    documentsHost.showPage = [](const QString &) {};
    documentsHost.showStartup = [] {};
    WorkspaceDockDocuments documents(tabs, stack, documentsHost);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QWidget *content = host.dock.widget();
    WorkspaceDockDocuments::open(&window, &host.dock);
    QVERIFY(host.dock.widget() == nullptr);
    QVERIFY(stack->indexOf(content) >= 0);
    QTest::qWait(20);
    const Outcome promoted = host.get();
    QVERIFY2(promoted.ok(), qPrintable(compact(promoted.payload())));
    QCOMPARE(viewOf(promoted).value(QStringLiteral("visible")).toBool(), true);
    const QString oldView = string(viewOf(promoted), "view_ref");
    const QString oldContent = string(viewOf(promoted), "content_ref");
    const Outcome set = host.call(tool(sd::kSetRenderTool),
                                  NativeHost::mutateArgs(promoted, {{QStringLiteral("contrast"), 1.3}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));

    tabs->setCurrentIndex(surface);
    QTest::qWait(20);
    const Outcome hidden = host.call(tool(sd::kViewGetTool),
                                     {{QStringLiteral("view_ref"), oldView}});
    QVERIFY2(hidden.ok(), qPrintable(compact(hidden.payload())));
    QCOMPARE(string(viewOf(hidden), "view_ref"), oldView);
    QCOMPARE(string(viewOf(hidden), "content_ref"), oldContent);
    QCOMPARE(viewOf(hidden).value(QStringLiteral("visible")).toBool(), false);
    QCOMPARE(viewOf(hidden).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 1);

    tabs->setCurrentIndex(1);
    QTest::qWait(20);
    const Outcome shown = host.call(tool(sd::kViewGetTool),
                                    {{QStringLiteral("view_ref"), oldView}});
    QVERIFY2(shown.ok(), qPrintable(compact(shown.payload())));
    QCOMPARE(string(viewOf(shown), "view_ref"), oldView);
    QCOMPARE(string(viewOf(shown), "content_ref"), oldContent);
    QCOMPARE(viewOf(shown).value(QStringLiteral("visible")).toBool(), true);

    documents.release(1, true);
    tabs->removeTab(1);
    QVERIFY(host.dock.widget() == content);
    QVERIFY(host.dock.isVisible());
    QTest::qWait(20);
    const Outcome stale = host.call(tool(sd::kViewGetTool),
                                    {{QStringLiteral("view_ref"), oldView}});
    QVERIFY(!stale.ok());
    QCOMPARE(stale.code(), QStringLiteral("invalid_view_ref"));
    QCOMPARE(viewOf(host.get()).value(QStringLiteral("visible")).toBool(), true);

    host.dock.hide();
    QTest::qWait(20);
    QCOMPARE(viewOf(host.get()).value(QStringLiteral("visible")).toBool(), false);
}

void TestL2SeismicDisplayLifecycle::hiddenDockIsReportedAndNeverReopenedByTools()
{
    NativeHost &host = *m_host;
    host.dock.hide();
    Outcome listed = host.list();
    const QJsonObject item = listed.payload().value(QStringLiteral("views")).toArray().first().toObject();
    QCOMPARE(item.value(QStringLiteral("visible")).toBool(), false);
    const Outcome got = host.get();
    QCOMPARE(viewOf(got).value(QStringLiteral("visible")).toBool(), false);
    // 隐藏时的修改回执如实 presentation=hidden（已应用、尚未上屏）。
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("contrast"), 1.3}}));
    QVERIFY2(set.ok(), qPrintable(compact(set.payload())));
    QCOMPARE(set.payload().value(QStringLiteral("presentation")).toString(), QStringLiteral("hidden"));
    QVERIFY(!host.dock.isVisible());
    // 重新显示后旧 view_ref 重签，新句柄回报 visible=true。
    host.dock.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host.dock));
    Outcome stale = host.call(tool(sd::kViewGetTool),
                              {{QStringLiteral("view_ref"), string(viewOf(got), "view_ref")}});
    QVERIFY(!stale.ok());
    QCOMPARE(stale.code(), QStringLiteral("invalid_view_ref"));
    QCOMPARE(viewOf(host.get()).value(QStringLiteral("visible")).toBool(), true);
}

void TestL2SeismicDisplayLifecycle::volumeSwitchInvalidatesHandlesAndReturnsOwned()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get({{QStringLiteral("axis"), QStringLiteral("inline")}});
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            NativeHost::mutateArgs(got, {{QStringLiteral("color_map"), QStringLiteral("grayscale")}}));
    QVERIFY(set.ok());
    set = host.call(tool(sd::kSetGainTool), NativeHost::mutateArgs(host.get(), {{QStringLiteral("gain"), 4.0}}));
    QVERIFY(set.ok());
    const QString oldContent = string(viewOf(got), "content_ref");
    const QString cursor = string(viewOf(got).value(QStringLiteral("axis_candidates")).toObject(), "next_cursor");
    seismic::SgyVolume volume;
    std::string why;
    QVERIFY2(volume.Load(host.segy.toStdString(), why), why.c_str());
    host.dock.setVolume(std::make_shared<seismic::SgyVolume>(std::move(volume)));
    QVERIFY(waitFor([&] { return host.canvas()->hasData(); }));
    QVERIFY(waitFor([&] { return !host.agent()->pending().active; }));
    // 归还：助手的色标/增益在换体时回到用户值；归属清零；代次推进。
    QCOMPARE(int(host.canvas()->colorMap()), 0);
    QVERIFY(std::abs(host.canvas()->gain() - 1.0f) < 1e-6f);
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    QCOMPARE(host.agent()->volumeSerial(), quint64(2));
    const Outcome fresh = host.get();
    QCOMPARE(viewOf(fresh).value(QStringLiteral("agent_overrides")).toObject()
                 .value(QStringLiteral("count")).toInt(), 0);
    QVERIFY(string(viewOf(fresh), "content_ref") != oldContent);
    QCOMPARE(viewOf(fresh).value(QStringLiteral("source")).toObject().value(QStringLiteral("trust")).toString(),
             QStringLiteral("unbound")); // 换体后宿主未重新登记来源
    // 旧内容句柄：invalid_content_ref（内容先于代次判定；不写任何显示）。
    set = host.call(tool(sd::kSetGainTool),
                    NativeHost::mutateArgs(got, {{QStringLiteral("gain"), 2.0}}));
    QVERIFY(!set.ok());
    QCOMPARE(set.code(), QStringLiteral("invalid_content_ref"));
    set = host.call(tool(sd::kSetGainTool),
                    {{QStringLiteral("view_ref"), string(viewOf(fresh), "view_ref")},
                     {QStringLiteral("content_ref"), oldContent},
                     {QStringLiteral("state_token"), string(fresh.payload(), "state_token")},
                     {QStringLiteral("gain"), 2.0}});
    QVERIFY(!set.ok());
    QCOMPARE(set.code(), QStringLiteral("invalid_content_ref"));
    QVERIFY(std::abs(host.canvas()->gain() - 1.0f) < 1e-6f);
    // 轴候选游标绑定体代次：换体后旧游标 stale。
    Outcome stale = host.call(tool(sd::kViewGetTool),
                               {{QStringLiteral("view_ref"), string(viewOf(fresh), "view_ref")},
                                {QStringLiteral("axis"), QStringLiteral("inline")},
                                {QStringLiteral("axis_cursor"), QStringLiteral("1.inline.2")}});
    QVERIFY(!stale.ok());
    QCOMPARE(stale.code(), QStringLiteral("stale_cursor"));
    const QString newCursor = string(viewOf(host.get({{QStringLiteral("axis"), QStringLiteral("inline")},
                                                      {QStringLiteral("axis_page_size"), 2}}))
                                         .value(QStringLiteral("axis_candidates")).toObject(), "next_cursor");
    QVERIFY(newCursor.startsWith(QLatin1String("2.inline.")));
    QVERIFY(!newCursor.isEmpty() && cursor != newCursor);
}

void TestL2SeismicDisplayLifecycle::adapterDestroyClosesInFlightSelectWithoutDangling()
{
    NativeHost &host = *m_host;
    // 供给来自可销毁的适配器（主窗先于会话关闭的场景）。
    auto late = std::make_unique<::AgentSeismicDisplayAdapter>(&host.dock);
    host.display.setAccess(late.get(), late.get());
    std::atomic_bool release{false};
    QVERIFY(saturateGate(host.svc, release)); // 取片排队：回执悬挂
    const Outcome got = host.get();
    Outcome pending;
    request(host.display, tool(sd::kSelectSliceTool), host.selectArgs(got, QStringLiteral("inline"), 1012), pending);
    QTest::qWait(50);
    QVERIFY2(!pending.delivered(), qPrintable(compact(pending.payload())));
    QVERIFY(host.agent()->pending().active && host.agent()->pending().agentOwned);
    // 适配器销毁：在途回执被关闭——编排器不再收到任何触达已销毁适配器的回调；
    // 供给自动失效（owner 守卫），工具如实报不可用。
    late.reset();
    QCOMPARE(host.display.unavailabilityReason(tool(sd::kViewGetTool)),
             QStringLiteral("seismic_display_provider_unavailable"));
    Outcome refused = host.call(tool(sd::kViewGetTool), {{QStringLiteral("view_ref"), string(viewOf(got), "view_ref")}});
    QVERIFY(!refused.ok());
    QCOMPARE(refused.code(), QStringLiteral("seismic_display_provider_unavailable"));
    release = true;
    QVERIFY(waitFor([&] { return !host.agent()->pending().active; }));
    QTest::qWait(80);
    QVERIFY(!pending.delivered()); // 销毁后不再有终态，也无悬垂回调
    // 已发生的显示事实不回滚：已受理的取片在后台完成，用户看到那条线。
    QCOMPARE(host.canvas()->sectionRef().index, 1012);
    // 重新供给后工具照常（同一真实主剖面）。
    host.display.setAccess(&host.adapter, &host.adapter);
    QCOMPARE(host.display.unavailabilityReason(tool(sd::kViewGetTool)), QString());
    const Outcome fresh = host.get();
    QCOMPARE(viewOf(fresh).value(QStringLiteral("displayed")).toObject()
                 .value(QStringLiteral("line_number")).toInt(), 1012);
    // 切换供给会关闭在途回执但不取消 dock 任务：原生取片通道单在途，第二次取片在
    // dock 任务收口前被如实拒绝（task_busy），不会排到已被作废的回执后面。
    release = false;
    QVERIFY(saturateGate(host.svc, release));
    Outcome superseded;
    request(host.display, tool(sd::kSelectSliceTool), host.selectArgs(fresh, QStringLiteral("inline"), 1003), superseded);
    QTest::qWait(50);
    QVERIFY(!superseded.delivered());
    host.display.cancel();
    QVERIFY(!superseded.delivered());
    Outcome busy = host.call(tool(sd::kSelectSliceTool), host.selectArgs(host.get(), QStringLiteral("inline"), 1000));
    QVERIFY(!busy.ok());
    QCOMPARE(busy.code(), QStringLiteral("blocked"));
    QCOMPARE(string(busy.payload(), "reason"), QStringLiteral("task_busy"));
    release = true;
    QVERIFY(waitFor([&] { return !host.agent()->pending().active; }));
    QVERIFY(!superseded.delivered());
}

void TestL2SeismicDisplayLifecycle::releaseDuringInFlightSelectRejectsStaleHandle()
{
    NativeHost &host = *m_host;
    QMainWindow window;
    auto *tabs = new QTabBar;
    auto *stack = new QStackedWidget;
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->addWidget(tabs);
    layout->addWidget(stack);
    window.setCentralWidget(central);
    tabs->setTabsClosable(true);
    const int surface = tabs->addTab(QStringLiteral("data"));
    tabs->setTabData(surface, QVariantMap{{QStringLiteral("surface"), QStringLiteral("data")},
                                        {QStringLiteral("page"), QStringLiteral("data")}});
    WorkspaceDockDocuments::Host documentsHost;
    documentsHost.currentPage = [] { return QStringLiteral("data"); };
    documentsHost.showPage = [](const QString &) {};
    documentsHost.showStartup = [] {};
    WorkspaceDockDocuments documents(tabs, stack, documentsHost);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    WorkspaceDockDocuments::open(&window, &host.dock);
    QTest::qWait(20);

    const Outcome got = host.get();
    std::atomic_bool release{false};
    QVERIFY(saturateGate(host.svc, release));
    Outcome pending;
    request(host.display, tool(sd::kSelectSliceTool),
            host.selectArgs(got, QStringLiteral("inline"), 1012), pending);
    QTest::qWait(50);
    QVERIFY2(!pending.delivered(), qPrintable(compact(pending.payload())));
    documents.release(1, false); // 不重显 dock：让回调只观察到文档生命周期变化
    tabs->removeTab(1);
    release = true;
    QVERIFY(waitFor([&] { return !host.agent()->pending().active; }));
    QVERIFY(waitDelivered(pending, 5000));
    QVERIFY(!pending.ok());
    QVERIFY(pending.code() == QStringLiteral("invalid_view_ref") ||
            pending.code() == QStringLiteral("view_closed"));
}

void TestL2SeismicDisplayLifecycle::orchestratorCancelDropsReceiptAndKeepsVisibleFact()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    std::atomic_bool release{false};
    QVERIFY(saturateGate(host.svc, release));
    Outcome pending;
    request(host.display, tool(sd::kSelectSliceTool), host.selectArgs(got, QStringLiteral("inline"), 1000), pending);
    QTest::qWait(50);
    QVERIFY(!pending.delivered());
    host.display.cancel();
    release = true;
    QVERIFY(waitFor([&] { return !host.agent()->pending().active; }));
    QTest::qWait(80);
    QVERIFY(!pending.delivered());
    QCOMPARE(host.canvas()->sectionRef().index, 1000);
    // 之后工具照常可用（新 token）。
    const Outcome fresh = host.get();
    QVERIFY(fresh.ok());
    Outcome set = host.call(tool(sd::kSetRenderTool), NativeHost::mutateArgs(fresh, {{QStringLiteral("contrast"), 1.4}}));
    QVERIFY(set.ok());
}

void TestL2SeismicDisplayLifecycle::timeSliceModeBlocksNavigationAndViewport()
{
    NativeHost &host = *m_host;
    host.dock.setSectionMode(2);
    QVERIFY(waitFor([&] { return host.canvas()->orientation() == seismic::SectionOrientation::TimeSlice; }, 20000));
    const Outcome got = host.get();
    const QJsonObject displayed = viewOf(got).value(QStringLiteral("displayed")).toObject();
    QCOMPARE(string(displayed, "orientation"), QStringLiteral("time_slice"));
    QVERIFY(!displayed.contains(QStringLiteral("line_number")));
    const QJsonObject blockers = viewOf(got).value(QStringLiteral("blockers")).toObject();
    QCOMPARE(blockers.value(QStringLiteral("select_slice")).toArray(), (QJsonArray{QStringLiteral("time_slice")}));
    QCOMPARE(blockers.value(QStringLiteral("set_viewport")).toArray(), (QJsonArray{QStringLiteral("time_slice")}));
    QVERIFY(blockers.value(QStringLiteral("set_render")).toArray().isEmpty());
    Outcome blocked = host.call(tool(sd::kSelectSliceTool), host.selectArgs(got, QStringLiteral("inline"), 1012));
    QCOMPARE(blocked.code(), QStringLiteral("blocked"));
    QCOMPARE(string(blocked.payload(), "reason"), QStringLiteral("time_slice"));
    blocked = host.call(tool(sd::kSetViewportTool),
                        NativeHost::mutateArgs(got, {{QStringLiteral("mode"), QStringLiteral("fit")}}));
    QCOMPARE(blocked.code(), QStringLiteral("blocked"));
    Outcome set = host.call(tool(sd::kSetRenderTool), NativeHost::mutateArgs(got, {{QStringLiteral("contrast"), 1.2}}));
    QVERIFY(set.ok()); // 渲染在时间切片上仍可
    QCOMPARE(host.canvas()->contrast(), 1.2f);
    // 回到纵测线：归还归助手的字段（换内容前归还），阻塞解除。
    host.dock.setSectionMode(0);
    QVERIFY(waitFor([&] { return host.canvas()->orientation() == seismic::SectionOrientation::Vertical; }, 20000));
    QVERIFY(waitFor([&] { return !host.agent()->pending().active; }));
    QCOMPARE(host.agent()->ownedFields(), quint64(0));
    QVERIFY(viewOf(host.get()).value(QStringLiteral("blockers")).toObject()
                .value(QStringLiteral("select_slice")).toArray().isEmpty());
}

void TestL2SeismicDisplayLifecycle::missingSourceFileFailsHonestlyWithoutLeakingPaths()
{
    NativeHost &host = *m_host;
    const Outcome got = host.get();
    QVERIFY(QFile::remove(host.segy));
    Outcome selected = host.call(tool(sd::kSelectSliceTool), host.selectArgs(got, QStringLiteral("inline"), 1012), 20000);
    QVERIFY2(selected.delivered(), "select never settled");
    QVERIFY(!selected.ok());
    QCOMPARE(selected.code(), QStringLiteral("extraction_failed"));
    QCOMPARE(selected.status(), QStringLiteral("failed"));
    QVERIFY(!string(selected.payload(), "detail").contains(host.tmp.path()));
    // 内容被原生失败路径清空：get 如实 failed、无 content_ref；修改类零变更拒绝。
    const Outcome after = host.get();
    QCOMPARE(string(viewOf(after), "state"), QStringLiteral("failed"));
    QVERIFY(viewOf(after).value(QStringLiteral("content_ref")).isNull());
    Outcome set = host.call(tool(sd::kSetRenderTool),
                            {{QStringLiteral("view_ref"), string(viewOf(after), "view_ref")},
                             {QStringLiteral("content_ref"), QStringLiteral("sc-0123456789abcdef01234567")},
                             {QStringLiteral("state_token"), string(after.payload(), "state_token")},
                             {QStringLiteral("contrast"), 1.2}});
    QVERIFY(!set.ok());
    QCOMPARE(set.code(), QStringLiteral("no_content"));
    QCOMPARE(viewOf(after).value(QStringLiteral("source")).toObject().value(QStringLiteral("file_issue")).toString(),
             QStringLiteral("file_missing"));
}

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TestL2SeismicDisplayLifecycle)
#include "tst_l2_seismic_display_lifecycle.moc"
