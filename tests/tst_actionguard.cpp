// 层：测试壳
// PR-2.3：ActionGuard（前置校验 / 只读锁存）与 paleo::ui::PaleoNotify（分级提示路由）。
#include <QtTest>

#include <QAction>
#include <QMainWindow>
#include <QPushButton>
#include <QStatusBar>
#include <QVector>

#include "../src/services/errorhub.h"
#include "../src/ui/actionguard.h"
#include "../src/ui/notifications/paleonotify.h"
#include "../src/ui/notifications/notificationcenter.h"
#include "../src/ui/paleonotify.h"

using paleo::ui::ActionGuard;
using paleo::ui::NotifyLevel;
using paleo::ui::Precondition;

class TstActionGuard : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void statusHintGoesToStatusBar();
    void statusHintKeepsTimeout();
    void toastLevelsRouteToToastWhenPresenterExists();
    void toastFallsBackToStatusBarWithoutPresenter();
    void toastFallsBackToLogWithoutAnyHost();
    void legacyNotifyNamespaceStillReachable();

    void requireAllPassesWhenEveryRuleHolds();
    void requireAllShortCircuitsOnFirstFailure();
    void requireAllEmitsWarningNotification();
    void requireAllTreatsEmptyCheckAsSatisfied();

    void readOnlyLatchDisablesActionAndRestores();
    void readOnlyLatchKeepsPreviouslyDisabledAction();
    void readOnlyLatchOnWidget();
    void readOnlyLatchIgnoresNullTargets();

private:
    QVector<paleo::ui::PaleoNotify::Delivery> m_deliveries;
};

void TstActionGuard::init()
{
    m_deliveries.clear();
    paleo::ui::PaleoNotify::setSinkForTest(
        [this](const paleo::ui::PaleoNotify::Delivery &d) { m_deliveries.append(d); });
    paleo::ui::PaleoNotify::setHost(nullptr, nullptr);
}

void TstActionGuard::cleanup()
{
    paleo::ui::PaleoNotify::clearSinkForTest();
    paleo::ui::PaleoNotify::setHost(nullptr, nullptr);
}

void TstActionGuard::statusHintGoesToStatusBar()
{
    QMainWindow win;
    win.statusBar();
    QCOMPARE(paleo::ui::PaleoNotify::statusHint(&win, QStringLiteral("已切换到紧凑密度"), 4000),
             paleo::ui::PaleoNotify::Channel::StatusBar);
    QCOMPARE(win.statusBar()->currentMessage(), QStringLiteral("已切换到紧凑密度"));
    QCOMPARE(m_deliveries.size(), 1);
    QCOMPARE(m_deliveries.last().level, NotifyLevel::StatusHint);
    QCOMPARE(m_deliveries.last().channel, paleo::ui::PaleoNotify::Channel::StatusBar);

    // 子控件作为 host 时解析到所在主窗口的状态栏。
    auto *child = new QPushButton(&win);
    paleo::ui::PaleoNotify::notify(child, NotifyLevel::StatusHint, QStringLiteral("子控件提示"), 1000);
    QCOMPARE(win.statusBar()->currentMessage(), QStringLiteral("子控件提示"));

    // 空串清除状态栏消息（与 QStatusBar::showMessage("") 一致）。
    paleo::ui::PaleoNotify::statusHint(&win, QString(), 0);
    QVERIFY(win.statusBar()->currentMessage().isEmpty());
}

void TstActionGuard::statusHintKeepsTimeout()
{
    QMainWindow win;
    paleo::ui::PaleoNotify::statusHint(&win, QStringLiteral("x"), 12000);
    QCOMPARE(m_deliveries.last().timeoutMs, 12000);
    paleo::ui::PaleoNotify::statusHint(&win, QStringLiteral("y"));
    QCOMPARE(m_deliveries.last().timeoutMs, 0);
    paleo::ui::PaleoNotify::warning(&win, QStringLiteral("z"));
    QVERIFY(m_deliveries.last().timeoutMs > 0);
}

void TstActionGuard::toastLevelsRouteToToastWhenPresenterExists()
{
    QMainWindow win;
    win.resize(1000, 700);
    win.show();
    win.statusBar();
    ErrorHub hub;
    NotificationCenter center(&win, &hub);
    center.setStatusBar(win.statusBar());
    ErrorHub::installGlobal(&hub);

    QCOMPARE(paleo::ui::PaleoNotify::warning(&win, QStringLiteral("请先选择层位")),
             paleo::ui::PaleoNotify::Channel::Toast);
    QCOMPARE(m_deliveries.last().level, NotifyLevel::WarningToast);
    QCOMPARE(center.visibleCardCount(), 1);
    QVERIFY(win.statusBar()->currentMessage().isEmpty());

    QCOMPARE(paleo::ui::PaleoNotify::error(&win, QStringLiteral("保存失败")),
             paleo::ui::PaleoNotify::Channel::Toast);
    QCOMPARE(m_deliveries.last().level, NotifyLevel::ErrorToast);
    QCOMPARE(center.visibleCardCount(), 2);
    QCOMPARE(center.modalShownCount(), 0); // ErrorToast 非 severe，不弹模态

    QCOMPARE(paleo::ui::PaleoNotify::info(&win, QStringLiteral("已存入图库")),
             paleo::ui::PaleoNotify::Channel::Toast);
    QCOMPARE(m_deliveries.last().level, NotifyLevel::InfoToast);
    QVERIFY(win.findChild<QWidget *>(QStringLiteral("paleoInfoToast")) != nullptr);
    QVERIFY(win.findChild<QWidget *>(QStringLiteral("paleoInfoToast"))->isVisible());
    QVERIFY(win.statusBar()->currentMessage().isEmpty()); // InfoToast 不落状态栏

    // StatusHint 仍走状态栏，即便呈现层存在。
    QCOMPARE(paleo::ui::PaleoNotify::statusHint(&win, QStringLiteral("轻提示"), 3000),
             paleo::ui::PaleoNotify::Channel::StatusBar);
    QCOMPARE(win.statusBar()->currentMessage(), QStringLiteral("轻提示"));

    ErrorHub::installGlobal(nullptr);
}

void TstActionGuard::toastFallsBackToStatusBarWithoutPresenter()
{
    QMainWindow win;
    win.statusBar();
    ErrorHub::installGlobal(nullptr);
    QCOMPARE(paleo::ui::PaleoNotify::warning(&win, QStringLiteral("请先打开工程")),
             paleo::ui::PaleoNotify::Channel::StatusBar);
    QCOMPARE(win.statusBar()->currentMessage(), QStringLiteral("请先打开工程"));
    QCOMPARE(paleo::ui::PaleoNotify::error(&win, QStringLiteral("失败")),
             paleo::ui::PaleoNotify::Channel::StatusBar);
    QCOMPARE(win.statusBar()->currentMessage(), QStringLiteral("失败"));
}

void TstActionGuard::toastFallsBackToLogWithoutAnyHost()
{
    ErrorHub::installGlobal(nullptr);
    QWidget orphan; // 非主窗口、无状态栏
    QCOMPARE(paleo::ui::PaleoNotify::warning(&orphan, QStringLiteral("无处呈现")),
             paleo::ui::PaleoNotify::Channel::Log);
    QCOMPARE(m_deliveries.last().channel, paleo::ui::PaleoNotify::Channel::Log);
}

void TstActionGuard::legacyNotifyNamespaceStillReachable()
{
    // 既有 ::PaleoNotify 命名空间与新 paleo::ui::PaleoNotify 类并存。
    QVERIFY(::PaleoNotify::AskButtons::OkCancel != ::PaleoNotify::AskButtons::YesNo);
}

void TstActionGuard::requireAllPassesWhenEveryRuleHolds()
{
    QMainWindow win;
    int calls = 0;
    const bool ok = ActionGuard::requireAll(&win, {
        {[&] { ++calls; return true; }, QStringLiteral("a")},
        {[&] { ++calls; return true; }, QStringLiteral("b")},
    });
    QVERIFY(ok);
    QCOMPARE(calls, 2);
    QVERIFY(m_deliveries.isEmpty());
    QVERIFY(ActionGuard::requireAll(&win, {}));
}

void TstActionGuard::requireAllShortCircuitsOnFirstFailure()
{
    QMainWindow win;
    win.statusBar();
    int later = 0;
    const bool ok = ActionGuard::requireAll(&win, {
        {[] { return true; }, QStringLiteral("ok")},
        {[] { return false; }, QStringLiteral("请先打开工程")},
        {[] { return false; }, QStringLiteral("不应到达")},
        {[&] { ++later; return true; }, QStringLiteral("later")},
    });
    QVERIFY(!ok);
    QCOMPARE(later, 0);
    QCOMPARE(m_deliveries.size(), 1);
    QCOMPARE(m_deliveries.first().message, QStringLiteral("请先打开工程"));
    QCOMPARE(m_deliveries.first().level, NotifyLevel::WarningToast);
}

void TstActionGuard::requireAllEmitsWarningNotification()
{
    QMainWindow win;
    win.resize(1000, 700);
    win.show();
    win.statusBar();
    ErrorHub hub;
    NotificationCenter center(&win, &hub);
    center.setStatusBar(win.statusBar());
    ErrorHub::installGlobal(&hub);

    QVERIFY(!ActionGuard::requireAll(&win, {{[] { return false; }, QStringLiteral("请先选择一口井")}}));
    QCOMPARE(m_deliveries.size(), 1);
    QCOMPARE(m_deliveries.first().level, NotifyLevel::WarningToast);
    QCOMPARE(m_deliveries.first().channel, paleo::ui::PaleoNotify::Channel::Toast);
    QCOMPARE(center.visibleCardCount(), 1);
    QVERIFY(center.visibleCardTexts().join(QLatin1Char('\n')).contains(QStringLiteral("请先选择一口井")));

    ErrorHub::installGlobal(nullptr);
}

void TstActionGuard::requireAllTreatsEmptyCheckAsSatisfied()
{
    QMainWindow win;
    QVERIFY(ActionGuard::requireAll(&win, {{nullptr, QStringLiteral("空规则")}}));
    QVERIFY(m_deliveries.isEmpty());
}

void TstActionGuard::readOnlyLatchDisablesActionAndRestores()
{
    QAction action(QStringLiteral("保存"), nullptr);
    QVERIFY(action.isEnabled());
    bool readOnly = true;
    ActionGuard::bindReadOnlyLatch(&action, [&] { return readOnly; });
    QVERIFY(!action.isEnabled());
    QVERIFY(ActionGuard::isReadOnlyLatched(&action));

    // 重复锁存不覆盖最初的启用态。
    ActionGuard::bindReadOnlyLatch(&action, [&] { return readOnly; });
    QVERIFY(!action.isEnabled());

    readOnly = false;
    ActionGuard::bindReadOnlyLatch(&action, [&] { return readOnly; });
    QVERIFY(action.isEnabled());
    QVERIFY(!ActionGuard::isReadOnlyLatched(&action));

    ActionGuard::refreshReadOnlyLatch(&action, true);
    QVERIFY(!action.isEnabled());
    ActionGuard::refreshReadOnlyLatch(&action, false);
    QVERIFY(action.isEnabled());
}

void TstActionGuard::readOnlyLatchKeepsPreviouslyDisabledAction()
{
    QAction action(QStringLiteral("删除"), nullptr);
    action.setEnabled(false); // 业务上本就禁用
    ActionGuard::bindReadOnlyLatch(&action, [] { return true; });
    QVERIFY(!action.isEnabled());
    ActionGuard::refreshReadOnlyLatch(&action, false);
    QVERIFY(!action.isEnabled()); // 解除只读后仍保持业务禁用
}

void TstActionGuard::readOnlyLatchOnWidget()
{
    QPushButton button(QStringLiteral("导入"));
    QWidget *w = &button;
    ActionGuard::bindReadOnlyLatch(w, [] { return true; });
    QVERIFY(!button.isEnabled());
    QVERIFY(ActionGuard::isReadOnlyLatched(w));
    ActionGuard::refreshReadOnlyLatch(w, false);
    QVERIFY(button.isEnabled());

    button.setEnabled(false);
    ActionGuard::bindReadOnlyLatch(w, [] { return true; });
    ActionGuard::bindReadOnlyLatch(w, [] { return false; });
    QVERIFY(!button.isEnabled());
}

void TstActionGuard::readOnlyLatchIgnoresNullTargets()
{
    ActionGuard::bindReadOnlyLatch(static_cast<QAction *>(nullptr), [] { return true; });
    ActionGuard::bindReadOnlyLatch(static_cast<QWidget *>(nullptr), [] { return true; });
    ActionGuard::refreshReadOnlyLatch(static_cast<QAction *>(nullptr), false);
    QVERIFY(!ActionGuard::isReadOnlyLatched(nullptr));
}

QTEST_MAIN(TstActionGuard)
#include "tst_actionguard.moc"
