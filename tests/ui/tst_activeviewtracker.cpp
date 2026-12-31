// 层：测试壳
#include <QtTest>

#include "../../src/services/commandspec.h"
#include "../../src/ui/chrome/workbenchcontexttoolbar.h"
#include "../../src/ui/chrome/workbenchinspector.h"
#include "../../src/ui/chrome/workbenchshell.h"
#include "../../src/ui/host/activeviewtracker.h"
#include "../../src/ui/host/ipaleoview.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

using namespace paleo::workspace;

namespace {

class TrackingStubView final : public IPaleoView {
public:
  TrackingStubView(QString instanceId,
                   QString typeId,
                   QString titleText,
                   LinkageChannel channel,
                   QWidget *parent,
                   QStringList *eventLog = nullptr)
      : m_instanceId(std::move(instanceId)),
        m_typeId(std::move(typeId)),
        m_title(std::move(titleText)),
        m_channel(channel),
        m_widget(new QWidget(parent)),
        m_eventLog(eventLog) {}

  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override { return m_typeId; }
  QWidget *widget() const override { return m_widget; }
  DataItemRef primaryItem() const override { return {}; }
  QList<DataItemRef> boundItems() const override { return {}; }
  paleo::VoidResult bindPrimary(const DataItemRef &) override { return paleo::VoidResult::ok({}); }
  QString title() const override { return m_title; }
  LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(LinkageChannel ch) override { m_channel = ch; }

  QWidget *createContextToolWidget(QWidget *parent) override {
    ++toolCreateCount;
    auto *btn = new QToolButton(parent);
    btn->setObjectName(QStringLiteral("trackerStubTool.") + m_instanceId);
    btn->setText(m_title);
    return btn;
  }

  void onViewActivated() override {
    ++activateCount;
    if (m_eventLog) {
      m_eventLog->append(QStringLiteral("activate:") + m_instanceId);
    }
  }

  void onViewDeactivated() override {
    ++deactivateCount;
    if (m_eventLog) {
      m_eventLog->append(QStringLiteral("deactivate:") + m_instanceId);
    }
  }

  int activateCount = 0;
  int deactivateCount = 0;
  int toolCreateCount = 0;

private:
  QString m_instanceId;
  QString m_typeId;
  QString m_title;
  LinkageChannel m_channel = LinkageChannel::None;
  QWidget *m_widget = nullptr;
  QStringList *m_eventLog = nullptr;
};

} // namespace

class TstActiveViewTracker : public QObject {
  Q_OBJECT
private slots:
  void testRegisterUnregisterAndValidation() {
    ActiveViewTracker tracker;
    QWidget host;
    TrackingStubView v1(QStringLiteral("v1"), QString::fromLatin1(ViewTypeIds::kMap2D),
                        QStringLiteral("二维地图"), LinkageChannel::A, &host);

    QVERIFY(!tracker.registerView(QString(), &v1, v1.widget()));
    QVERIFY(!tracker.registerView(QStringLiteral("   "), &v1, v1.widget()));
    QVERIFY(!tracker.registerView(QStringLiteral("null"), nullptr, nullptr));
    QCOMPARE(tracker.count(), 0);

    QSignalSpy regSpy(&tracker, &ActiveViewTracker::viewRegistered);
    QSignalSpy unregSpy(&tracker, &ActiveViewTracker::viewUnregistered);

    // 不传 widget 时自动回退到 view->widget()
    QVERIFY(tracker.registerView(QStringLiteral("v1"), &v1));
    QCOMPARE(tracker.count(), 1);
    QVERIFY(tracker.contains(QStringLiteral("v1")));
    QCOMPARE(tracker.viewForId(QStringLiteral("v1")), static_cast<IPaleoView *>(&v1));
    QCOMPARE(tracker.widgetForId(QStringLiteral("v1")), v1.widget());
    QCOMPARE(regSpy.count(), 1);

    // 支持仅注册 QWidget 的传统面板
    QWidget legacyPane(&host);
    QVERIFY(tracker.registerView(QStringLiteral("legacy"), nullptr, &legacyPane));
    QCOMPARE(tracker.count(), 2);
    QCOMPARE(tracker.viewForId(QStringLiteral("legacy")), nullptr);
    QCOMPARE(tracker.widgetForId(QStringLiteral("legacy")), &legacyPane);

    // 嵌套子控件向上遍历父链定位所属视图
    auto *nested = new QWidget(v1.widget());
    auto *deepChild = new QWidget(nested);
    QCOMPARE(tracker.viewIdForWidget(deepChild), QStringLiteral("v1"));
    QCOMPARE(tracker.viewIdForWidget(&host), QString());

    QVERIFY(tracker.setActiveView(QStringLiteral("v1")));
    QCOMPARE(v1.activateCount, 1);

    QVERIFY(tracker.unregisterView(QStringLiteral("v1")));
    QCOMPARE(unregSpy.count(), 1);
    QCOMPARE(v1.deactivateCount, 1);
    QVERIFY(tracker.activeViewId().isEmpty());
    QCOMPARE(tracker.activeView(), nullptr);
    QVERIFY(!tracker.unregisterView(QStringLiteral("v1")));
  }

  void testExplicitSwitchOrderingAndDeduplication() {
    ActiveViewTracker tracker;
    QWidget host;
    QStringList log;
    TrackingStubView v1(QStringLiteral("v1"), QString::fromLatin1(ViewTypeIds::kMap2D),
                        QStringLiteral("地图"), LinkageChannel::A, &host, &log);
    TrackingStubView v2(QStringLiteral("v2"), QString::fromLatin1(ViewTypeIds::kSeismicSection),
                        QStringLiteral("地震剖面"), LinkageChannel::B, &host, &log);

    QVERIFY(tracker.registerView(QStringLiteral("v1"), &v1));
    QVERIFY(tracker.registerView(QStringLiteral("v2"), &v2));

    QSignalSpy changedSpy(&tracker, &ActiveViewTracker::activeViewChanged);

    // 未知 ID 不触发切换
    QVERIFY(!tracker.setActiveView(QStringLiteral("missing")));
    QCOMPARE(changedSpy.count(), 0);

    // 首次激活 v1
    QVERIFY(tracker.setActiveView(QStringLiteral("v1")));
    QCOMPARE(tracker.activeViewId(), QStringLiteral("v1"));
    QCOMPARE(tracker.activeView(), static_cast<IPaleoView *>(&v1));
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(log, QStringList({QStringLiteral("activate:v1")}));

    // 同 ID 去重防护
    QVERIFY(!tracker.setActiveView(QStringLiteral("v1")));
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(v1.activateCount, 1);
    QCOMPARE(v1.deactivateCount, 0);

    // 切换 v1 -> v2：严格先旧视图 deactivate，再新视图 activate
    QVERIFY(tracker.setActiveView(QStringLiteral("v2")));
    QCOMPARE(tracker.activeViewId(), QStringLiteral("v2"));
    QCOMPARE(tracker.activeView(), static_cast<IPaleoView *>(&v2));
    QCOMPARE(changedSpy.count(), 2);
    QCOMPARE(changedSpy.at(1).at(0).toString(), QStringLiteral("v2"));
    QCOMPARE(changedSpy.at(1).at(2).toString(), QStringLiteral("v1"));
    QCOMPARE(log, QStringList({QStringLiteral("activate:v1"),
                               QStringLiteral("deactivate:v1"),
                               QStringLiteral("activate:v2")}));

    // 置空清除活跃视图
    QVERIFY(tracker.setActiveView(QString()));
    QVERIFY(tracker.activeViewId().isEmpty());
    QCOMPARE(tracker.activeView(), nullptr);
    QCOMPARE(changedSpy.count(), 3);
    QCOMPARE(v2.deactivateCount, 1);
  }

  void testFocusAndMousePressAutoSwitch() {
    ActiveViewTracker tracker;
    QWidget window;
    auto *lay = new QHBoxLayout(&window);

    QStringList log;
    TrackingStubView leftView(QStringLiteral("pane.left"),
                              QString::fromLatin1(ViewTypeIds::kMap2D),
                              QStringLiteral("左窗格地图"),
                              LinkageChannel::A,
                              &window,
                              &log);
    TrackingStubView rightView(QStringLiteral("pane.right"),
                               QString::fromLatin1(ViewTypeIds::kOffice),
                               QStringLiteral("右窗格文档"),
                               LinkageChannel::B,
                               &window,
                               &log);
    auto *outsideWidget = new QWidget(&window);

    auto *leftEdit = new QLineEdit(leftView.widget());
    auto *rightCanvas = new QWidget(rightView.widget());
    rightCanvas->setFocusPolicy(Qt::NoFocus);

    lay->addWidget(leftView.widget());
    lay->addWidget(rightView.widget());
    lay->addWidget(outsideWidget);

    QVERIFY(tracker.registerView(QStringLiteral("pane.left"), &leftView));
    QVERIFY(tracker.registerView(QStringLiteral("pane.right"), &rightView));

    // 1. 鼠标点击左窗格子控件触发自动切换
    QMouseEvent leftPress(QEvent::MouseButtonPress, QPointF(4, 4), QPointF(4, 4),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(leftEdit, &leftPress);
    QCOMPARE(tracker.activeViewId(), QStringLiteral("pane.left"));
    QCOMPARE(leftView.activateCount, 1);

    // 2. 点击右窗格内不可获焦的画布/空白区域，仍通过应用级 MouseButtonPress 过滤自动切换
    QMouseEvent rightPress(QEvent::MouseButtonPress, QPointF(8, 8), QPointF(8, 8),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(rightCanvas, &rightPress);
    QCOMPARE(tracker.activeViewId(), QStringLiteral("pane.right"));
    QCOMPARE(log, QStringList({QStringLiteral("activate:pane.left"),
                               QStringLiteral("deactivate:pane.left"),
                               QStringLiteral("activate:pane.right")}));

    // 3. 点击窗格外未注册控件不影响当前活跃视图
    QMouseEvent outsidePress(QEvent::MouseButtonPress, QPointF(2, 2), QPointF(2, 2),
                             Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(outsideWidget, &outsidePress);
    QCOMPARE(tracker.activeViewId(), QStringLiteral("pane.right"));

    // 4. 暂停追踪时不自动切换
    tracker.setTrackingEnabled(false);
    QMouseEvent pausedPress(QEvent::MouseButtonPress, QPointF(4, 4), QPointF(4, 4),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(leftEdit, &pausedPress);
    QCOMPARE(tracker.activeViewId(), QStringLiteral("pane.right"));
  }

  void testDestroyedWidgetSafety() {
    ActiveViewTracker tracker;
    QWidget host;
    auto *ephemeralView = new TrackingStubView(QStringLiteral("ephemeral"),
                                               QString::fromLatin1(ViewTypeIds::kTable),
                                               QStringLiteral("临时表格"),
                                               LinkageChannel::C,
                                               &host);
    QWidget *ephemeralWidget = ephemeralView->widget();
    QVERIFY(tracker.registerView(QStringLiteral("ephemeral"), ephemeralView, ephemeralWidget));
    QVERIFY(tracker.setActiveView(QStringLiteral("ephemeral")));
    QCOMPARE(tracker.activeViewId(), QStringLiteral("ephemeral"));

    QSignalSpy changedSpy(&tracker, &ActiveViewTracker::activeViewChanged);
    QSignalSpy unregSpy(&tracker, &ActiveViewTracker::viewUnregistered);

    // 销毁控件且未显式 unregisterView：必须安全清理，不悬空、不误调已销毁对象
    delete ephemeralWidget;
    QVERIFY(!tracker.contains(QStringLiteral("ephemeral")));
    QVERIFY(tracker.activeViewId().isEmpty());
    QCOMPARE(tracker.activeView(), nullptr);
    QCOMPARE(tracker.activeWidget(), nullptr);
    QCOMPARE(unregSpy.count(), 1);
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(changedSpy.at(0).at(2).toString(), QStringLiteral("ephemeral"));
    QCOMPARE(ephemeralView->deactivateCount, 0);

    delete ephemeralView;
  }

  void testContextToolbarShellAndCommandContextLinkage() {
    QWidget hostWindow;
    paleo::chrome::WorkbenchShell shell(&hostWindow);
    auto *tracker = shell.activeViewTracker();
    QVERIFY(tracker != nullptr);
    QCOMPARE(shell.contextToolbar()->activeViewTracker(), tracker);

    auto *stratBar = new QWidget(&hostWindow);
    shell.contextToolbar()->setStratigraphicWidget(stratBar);

    QWidget paneHost(&hostWindow);
    TrackingStubView mapView(QStringLiteral("view.map.1"),
                             QString::fromLatin1(ViewTypeIds::kMap2D),
                             QStringLiteral("二维主图"),
                             LinkageChannel::A,
                             &paneHost);
    TrackingStubView docView(QStringLiteral("view.doc.1"),
                             QString::fromLatin1(ViewTypeIds::kOffice),
                             QStringLiteral("钻井报告"),
                             LinkageChannel::B,
                             &paneHost);

    QVERIFY(tracker->registerView(QStringLiteral("view.map.1"), &mapView));
    QVERIFY(tracker->registerView(QStringLiteral("view.doc.1"), &docView));

    const auto resolveCommandContext = [&shell](const QString &fallbackPage) {
      paleo::command::CommandContext ctx;
      const QString tracked =
          shell.activeViewTracker() ? shell.activeViewTracker()->activeViewId() : QString();
      ctx.activeViewId = !tracked.isEmpty() ? tracked : fallbackPage;
      return ctx;
    };

    // 无活跃视图时回退至当前页
    QCOMPARE(resolveCommandContext(QStringLiteral("data")).activeViewId, QStringLiteral("data"));

    // 激活 2D 地图视图：工具栏、通道、空间槽与命令上下文联动
    QVERIFY(tracker->setActiveView(QStringLiteral("view.map.1")));
    QCOMPARE(shell.contextToolbar()->activeViewId(), QStringLiteral("view.map.1"));
    QCOMPARE(shell.contextToolbar()->activeViewTypeId(),
             QString::fromLatin1(ViewTypeIds::kMap2D));
    QCOMPARE(shell.contextToolbar()->linkageChannel(), LinkageChannel::A);
    QVERIFY(shell.contextToolbar()->isSpatialSlotVisible());
    QVERIFY(shell.contextToolbar()->isViewToolsVisible());
    QCOMPARE(mapView.toolCreateCount, 1);
    QCOMPARE(resolveCommandContext(QStringLiteral("data")).activeViewId,
             QStringLiteral("view.map.1"));

    // 点击文档视图子控件：自动切换工具栏（隐藏空间槽）、通道与命令上下文
    QMouseEvent docClick(QEvent::MouseButtonPress, QPointF(6, 6), QPointF(6, 6),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(docView.widget(), &docClick);
    QCOMPARE(tracker->activeViewId(), QStringLiteral("view.doc.1"));
    QCOMPARE(shell.contextToolbar()->activeViewId(), QStringLiteral("view.doc.1"));
    QCOMPARE(shell.contextToolbar()->activeViewTypeId(),
             QString::fromLatin1(ViewTypeIds::kOffice));
    QCOMPARE(shell.contextToolbar()->linkageChannel(), LinkageChannel::B);
    QVERIFY(!shell.contextToolbar()->isSpatialSlotVisible());
    QVERIFY(shell.contextToolbar()->isViewToolsVisible());
    QCOMPARE(docView.toolCreateCount, 1);
    QCOMPARE(resolveCommandContext(QStringLiteral("data")).activeViewId,
             QStringLiteral("view.doc.1"));

    // 切回地图视图命中缓存，不重复创建工具控件
    QVERIFY(tracker->setActiveView(QStringLiteral("view.map.1")));
    QCOMPARE(mapView.toolCreateCount, 1);

    // 注销视图后清理缓存工具控件
    QVERIFY(tracker->unregisterView(QStringLiteral("view.doc.1")));
    QVERIFY(tracker->unregisterView(QStringLiteral("view.map.1")));
    QVERIFY(!shell.contextToolbar()->isViewToolsVisible());
    QCOMPARE(resolveCommandContext(QStringLiteral("data")).activeViewId, QStringLiteral("data"));
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstActiveViewTracker)
#include "tst_activeviewtracker.moc"
