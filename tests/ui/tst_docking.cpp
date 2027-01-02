// 层：测试壳
#include <QtTest>

#include "../support/paleo_qtest_batch.h"
#include "../../src/ui/docking/dockhost.h"
#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/host/activeviewtracker.h"
#include "../../src/ui/docking/shellwidgetregistry.h"
#include "../../src/ui/edittools/undogrouprouter.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/workspacedockdocuments.h"
#include "../../src/ui/workspace/openviewspanel.h"

#include <QApplication>
#include <QDataStream>
#include <QDockWidget>
#include <QIODevice>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWidget>
#include <new>

using paleo::docking::DockHost;
using paleo::docking::DockSide;
using paleo::docking::ShellWidgetRegistry;

namespace {

class CounterCommand final : public QUndoCommand {
public:
  CounterCommand(int *target, int delta, const QString &text)
      : QUndoCommand(text), m_target(target), m_delta(delta) {}
  void redo() override { *m_target += m_delta; }
  void undo() override { *m_target -= m_delta; }

private:
  int *m_target;
  int m_delta;
};

struct WorkspaceFixture {
  QMainWindow win;
  ShellWidgetRegistry *registry = nullptr;
  QTabBar *tabs = nullptr;
  QStackedWidget *stack = nullptr;
  DockHost *dockHost = nullptr;
  WorkspaceDockDocuments *docs = nullptr;
  QString currentPage = QStringLiteral("compose");

  WorkspaceFixture() {
    win.resize(1200, 800);
    registry = new ShellWidgetRegistry(&win, &win);
    auto *central = new QWidget(&win);
    auto *lay = new QVBoxLayout(central);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    tabs = new QTabBar(central);
    tabs->setTabsClosable(true);
    stack = new QStackedWidget(central);
    dockHost = new DockHost(central);
    dockHost->setWidgetRegistry(registry);
    dockHost->setSingleWidgetTitleBarHidden(true);
    dockHost->addView(QStringLiteral("surface:workspace"), QStringLiteral("工作区"),
                      stack, {}, false, false, false, false);
    lay->addWidget(tabs);
    lay->addWidget(dockHost, 1);
    win.setCentralWidget(central);

    WorkspaceDockDocuments::Host host;
    host.currentPage = [this] { return currentPage; };
    host.showPage = [this](const QString &p) { currentPage = p; };
    host.showStartup = [] {};
    docs = new WorkspaceDockDocuments(tabs, stack, host);
    docs->setDockHost(dockHost);
    win.show();
    QCoreApplication::processEvents();
  }
};

} // namespace

class TestDocking final : public QObject {
  Q_OBJECT

private slots:
  void dockHostTabsSplitFloatRedockAndCloseVeto() {
    QMainWindow win;
    win.resize(1200, 800);
    ShellWidgetRegistry reg(&win);
    DockHost host(&win);
    host.setWidgetRegistry(&reg);
    win.setCentralWidget(&host);

    QLabel viewA(QStringLiteral("A"));
    QLabel viewB(QStringLiteral("B"));
    QLabel viewC(QStringLiteral("C"));
    QVERIFY(host.addView(QStringLiteral("view:a"), QStringLiteral("View A"), &viewA, {}, true, false));
    QVERIFY(host.addView(QStringLiteral("view:b"), QStringLiteral("View B"), &viewB, {}, true, false));
    QVERIFY(host.addView(QStringLiteral("view:c"), QStringLiteral("View C"), &viewC, {}, true, false));
    win.show();
    QTest::qWait(30);

    QCOMPARE(host.viewIds().size(), 3);
    QVERIFY(host.activateView(QStringLiteral("view:b")));
    QVERIFY(host.viewState(QStringLiteral("view:b")).currentInArea);

    QVERIFY(host.splitView(QStringLiteral("view:c"), QStringLiteral("view:b"), DockSide::Right));
    QTest::qWait(30);
    QVERIFY(host.viewState(QStringLiteral("view:b")).visible);
    QVERIFY(host.viewState(QStringLiteral("view:c")).visible);

    QVERIFY(host.floatView(QStringLiteral("view:c"), QRect(120, 120, 420, 320)));
    QTest::qWait(30);
    QVERIFY(host.viewState(QStringLiteral("view:c")).floating);
    QVERIFY(host.viewState(QStringLiteral("view:c")).visible);
    QVERIFY(viewC.window() != &win);

    // Close veto rejects close when returning false.
    bool allowClose = false;
    host.setCloseVeto([&allowClose](const QString &) { return allowClose; });
    QVERIFY(host.viewState(QStringLiteral("view:c")).open);

    QVERIFY(host.dockViewToCenter(QStringLiteral("view:c")));
    QTest::qWait(30);
    QVERIFY(!host.viewState(QStringLiteral("view:c")).floating);
    QVERIFY(host.viewState(QStringLiteral("view:c")).visible);

    // Theme switching refreshes ADS stylesheet without crashing.
    PaleoTheme::applyTheme(PaleoTheme::Theme::Dark);
    host.applyTheme();
    PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
    host.applyTheme();

    // Removing unowned view detaches cleanly without deleting stack widget.
    QWidget *taken = nullptr;
    QVERIFY(host.removeView(QStringLiteral("view:c"), &taken));
    QCOMPARE(taken, &viewC);
    QVERIFY(!host.hasView(QStringLiteral("view:c")));
  }

  void dockHostSessionSaveRestoreAndCorruptFallback() {
    QMainWindow win;
    win.resize(1200, 800);
    ShellWidgetRegistry reg(&win);
    DockHost host(&win);
    host.setWidgetRegistry(&reg);
    win.setCentralWidget(&host);

    QLabel viewA(QStringLiteral("A"));
    QLabel viewB(QStringLiteral("B"));
    QLabel viewC(QStringLiteral("C"));
    host.addView(QStringLiteral("view:a"), QStringLiteral("A"), &viewA, {}, true, false);
    host.addView(QStringLiteral("view:b"), QStringLiteral("B"), &viewB, {}, true, false);
    host.addView(QStringLiteral("view:c"), QStringLiteral("C"), &viewC, {}, true, false);
    win.show();
    QTest::qWait(30);

    QVERIFY(host.splitView(QStringLiteral("view:b"), QStringLiteral("view:a"), DockSide::Right));
    QVERIFY(host.floatView(QStringLiteral("view:c"), QRect(150, 150, 360, 260)));
    QTest::qWait(30);
    const QByteArray saved = host.saveLayout();
    QVERIFY(!saved.isEmpty());

    host.resetLayoutToTabs();
    QTest::qWait(30);
    QVERIFY(!host.viewState(QStringLiteral("view:c")).floating);

    QVERIFY(host.restoreLayout(saved));
    QTest::qWait(30);
    QVERIFY(host.viewState(QStringLiteral("view:a")).visible);
    QVERIFY(host.viewState(QStringLiteral("view:b")).visible);
    QVERIFY(host.viewState(QStringLiteral("view:c")).floating);

    // Legacy perspective XML containing retired dock names (bottomDock, mapBookDock,
    // seismic3dDock, etc.) or legacy aliases restores cleanly without dropping valid views.
    // ADS 默认压缩保存（qCompress），先解压成 XML 再注入旧 dock 名，最后按原格式压回。
    const bool savedCompressed = !saved.startsWith("<?xml");
    QByteArray legacyXml = savedCompressed ? qUncompress(saved) : saved;
    QVERIFY(legacyXml.contains("QtAdvancedDockingSystem"));
    const int insertAt = legacyXml.indexOf("<Widget Name=\"view.");
    QVERIFY(insertAt > 0);
    legacyXml.insert(
        insertAt,
        QByteArrayLiteral("<Widget Name=\"bottomDock\" Closed=\"0\"/>"
                          "<Widget Name=\"workspaceInspectorDock\" Closed=\"0\"/>"
                          "<Widget Name=\"faciesMappingDock\" Closed=\"0\"/>"
                          "<Widget Name=\"propertyModelDock\" Closed=\"0\"/>"));
    QVERIFY(legacyXml.contains("bottomDock"));
    if (savedCompressed)
      legacyXml = qCompress(legacyXml, 9);
    host.resetLayoutToTabs();
    QTest::qWait(30);
    QVERIFY(host.restoreLayout(legacyXml));
    QTest::qWait(30);
    QVERIFY(host.viewState(QStringLiteral("view:a")).visible);
    QVERIFY(host.viewState(QStringLiteral("view:b")).visible);
    QVERIFY(host.viewState(QStringLiteral("view:c")).floating);

    // Corrupt bytes fail gracefully and never drop open views.
    QVERIFY(!host.restoreLayout(QByteArrayLiteral("not-an-ads-layout")));
    host.resetLayoutToTabs();
    QCOMPARE(host.viewIds().size(), 3);
    QVERIFY(host.viewState(QStringLiteral("view:a")).open);
    QVERIFY(host.viewState(QStringLiteral("view:b")).open);
    QVERIFY(host.viewState(QStringLiteral("view:c")).open);
  }

  void dockHostClearViewsAndRegistrySwapUnregisterWidgets() {
    QMainWindow win;
    win.resize(1000, 700);
    ShellWidgetRegistry reg1(&win);
    ShellWidgetRegistry reg2(&win);
    DockHost host(&win);
    host.setWidgetRegistry(&reg1);
    win.setCentralWidget(&host);

    QLabel viewA(QStringLiteral("A"));
    QLabel viewB(QStringLiteral("B"));
    QLabel panelP(QStringLiteral("P"));
    QVERIFY(host.addView(QStringLiteral("view:a"), QStringLiteral("A"), &viewA, {}, true, false));
    QVERIFY(host.addView(QStringLiteral("view:b"), QStringLiteral("B"), &viewB, {}, true, false));
    QVERIFY(host.addPanel(QStringLiteral("panel:p"), QStringLiteral("P"), &panelP, DockSide::Left));
    win.show();
    QTest::qWait(30);

    QVERIFY(host.floatView(QStringLiteral("view:b"), QRect(120, 120, 320, 220)));
    QTest::qWait(30);
    QCOMPARE(reg1.findWidget(QStringLiteral("view:a")), &viewA);
    QCOMPARE(reg1.findWidget(QStringLiteral("view:b")), &viewB);
    QCOMPARE(reg1.findWidget(QStringLiteral("panel:p")), &panelP);

    host.setWidgetRegistry(&reg2);
    QCOMPARE(reg1.findWidget(QStringLiteral("view:a")), nullptr);
    QCOMPARE(reg1.findWidget(QStringLiteral("view:b")), nullptr);
    QCOMPARE(reg1.findWidget(QStringLiteral("panel:p")), nullptr);
    QCOMPARE(reg2.findWidget(QStringLiteral("view:a")), &viewA);
    QCOMPARE(reg2.findWidget(QStringLiteral("view:b")), &viewB);
    QCOMPARE(reg2.findWidget(QStringLiteral("panel:p")), &panelP);

    host.clearViewsWithoutDeleting();
    QCOMPARE(reg2.findWidget(QStringLiteral("view:a")), nullptr);
    QCOMPARE(reg2.findWidget(QStringLiteral("view:b")), nullptr);
    QCOMPARE(reg2.findWidget(QStringLiteral("panel:p")), &panelP);
  }

  void workspaceDocumentsSessionRestoreAndLegacyUpgrade() {
    WorkspaceFixture f;
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("地图"), QStringLiteral("地图"), true);
    auto *sec = new QLabel(QStringLiteral("Section"));
    auto *well = new QLabel(QStringLiteral("Well"));
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:sec"), sec, QStringLiteral("剖面"), true));
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:well"), well, QStringLiteral("单井"), true));
    QVERIFY(f.docs->floatDocument(QStringLiteral("doc:sec"), QRect(100, 100, 400, 300)));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentFloating(QStringLiteral("doc:sec")));

    const QVariantList session = f.docs->saveSession();
    const QByteArray dockLayout = f.docs->saveDockLayout();
    QVERIFY(!dockLayout.isEmpty());

    // Corrupt legacy dock layout: resets dock placement while keeping open views.
    QVERIFY(!f.docs->restoreDockLayout(QByteArrayLiteral("legacy-invalid-bytes")));
    QVERIFY(f.docs->isDocumentOpen(QStringLiteral("doc:sec")));
    QVERIFY(!f.docs->isDocumentFloating(QStringLiteral("doc:sec")));

    // Full restore round-trip preserves floating state.
    QVERIFY(f.docs->restoreDockLayout(dockLayout));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentFloating(QStringLiteral("doc:sec")));
    QCOMPARE(session.size(), 2);

    // Redock returns document into stack cleanly.
    QVERIFY(f.docs->redockDocument(QStringLiteral("doc:sec")));
    QVERIFY(!f.docs->isDocumentFloating(QStringLiteral("doc:sec")));
    QVERIFY(!f.docs->isDocumentInDockHost(QStringLiteral("doc:sec")));
  }

  void workspaceDocumentsRestoreRejectsOversizedDockLayoutPayload() {
    WorkspaceFixture f;
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("地图"), QStringLiteral("地图"), true);
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:sec"), new QLabel(QStringLiteral("Section")),
                                  QStringLiteral("剖面"), true));
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:well"), new QLabel(QStringLiteral("Well")),
                                  QStringLiteral("单井"), true));
    QVERIFY(f.docs->floatDocument(QStringLiteral("doc:sec"), QRect(100, 100, 400, 300)));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentFloating(QStringLiteral("doc:sec")));

    // 合法 magic/version 后声明超大 QStringList 数量：有界解析立即拒绝，不分配大内存。
    QByteArray oversizedListCount;
    {
      QDataStream out(&oversizedListCount, QIODevice::WriteOnly);
      out << quint32(0x50444C33u) << quint32(1u) << quint32(0x7fffffffu);
    }
    bool threw = false;
    bool restored = true;
    try {
      restored = f.docs->restoreDockLayout(oversizedListCount);
    } catch (const std::bad_alloc &) {
      threw = true;
    } catch (...) {
      threw = true;
    }
    QVERIFY2(!threw, "corrupt dock layout must not throw bad_alloc");
    QVERIFY(!restored);
    QVERIFY(f.docs->isDocumentOpen(QStringLiteral("doc:sec")));
    QVERIFY(f.docs->isDocumentOpen(QStringLiteral("doc:well")));
    QVERIFY(!f.docs->isDocumentFloating(QStringLiteral("doc:sec")));
    QVERIFY(!f.docs->isDocumentInDockHost(QStringLiteral("doc:sec")));

    // 截断载荷（合法 magic/version 后仅 2 字节）同样安全返回 false 并回退。
    QVERIFY(f.docs->floatDocument(QStringLiteral("doc:sec"), QRect(100, 100, 400, 300)));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentFloating(QStringLiteral("doc:sec")));
    QByteArray truncated;
    {
      QDataStream out(&truncated, QIODevice::WriteOnly);
      out << quint32(0x50444C33u) << quint32(1u) << quint16(0u);
    }
    threw = false;
    restored = true;
    try {
      restored = f.docs->restoreDockLayout(truncated);
    } catch (...) {
      threw = true;
    }
    QVERIFY2(!threw, "truncated dock layout must not throw");
    QVERIFY(!restored);
    QVERIFY(f.docs->isDocumentOpen(QStringLiteral("doc:sec")));
    QVERIFY(!f.docs->isDocumentFloating(QStringLiteral("doc:sec")));

    // 损坏载荷处理后正常布局往返仍可用。
    QVERIFY(f.docs->floatDocument(QStringLiteral("doc:sec"), QRect(100, 100, 400, 300)));
    QTest::qWait(30);
    const QByteArray valid = f.docs->saveDockLayout();
    QVERIFY(!valid.isEmpty());
    QVERIFY(f.docs->restoreDockLayout(valid));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentFloating(QStringLiteral("doc:sec")));
  }

  void nativeDockModeRestoreRejectsCorruptLayoutWithoutMutatingViews() {
    QWidget root;
    root.resize(960, 640);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new DockHost(&root);
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    QVERIFY(docs.registerSurfaceWidget(QStringLiteral("compose"), new QLabel(QStringLiteral("Map")),
                                       QStringLiteral("地图"), false, true));
    QVERIFY(docs.registerSurfaceWidget(QStringLiteral("data"), new QLabel(QStringLiteral("Data")),
                                       QStringLiteral("数据"), true, true));
    QVERIFY(docs.adoptDocument(QStringLiteral("doc:sec"), new QLabel(QStringLiteral("Section")),
                               QStringLiteral("剖面"), true));
    QVERIFY(docs.splitView(QStringLiteral("doc:sec"), DockSide::Right,
                           QStringLiteral("surface:compose")));
    QTest::qWait(30);
    const QStringList viewsBefore = dockHost->viewIds();
    const QString focusBefore = dockHost->focusedViewId();
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("doc:sec")));
    QVERIFY(docs.isDocumentOpen(QStringLiteral("doc:sec")));

    // 合法 magic + version=2，但 adsState 的 QByteArray 长度声明为 0x7fffffff。
    QByteArray oversizedAdsState;
    {
      QDataStream out(&oversizedAdsState, QIODevice::WriteOnly);
      out << quint32(0x50444C33u) << quint32(2u) << quint32(0x7fffffffu);
    }
    bool threw = false;
    bool restored = true;
    try {
      restored = docs.restoreDockLayout(oversizedAdsState);
    } catch (const std::bad_alloc &) {
      threw = true;
    } catch (...) {
      threw = true;
    }
    QVERIFY2(!threw, "oversized adsState must not throw bad_alloc");
    QVERIFY(!restored);
    QCOMPARE(dockHost->viewIds(), viewsBefore);
    QCOMPARE(dockHost->focusedViewId(), focusBefore);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("doc:sec")));
    QVERIFY(docs.isDocumentOpen(QStringLiteral("doc:sec")));

    // 截断的 native v2 负载同样返回 false 且不改动视图。
    QByteArray truncatedNative;
    {
      QDataStream out(&truncatedNative, QIODevice::WriteOnly);
      out << quint32(0x50444C33u) << quint32(2u) << quint16(0u);
    }
    threw = false;
    restored = true;
    try {
      restored = docs.restoreDockLayout(truncatedNative);
    } catch (...) {
      threw = true;
    }
    QVERIFY(!threw);
    QVERIFY(!restored);
    QCOMPARE(dockHost->viewIds(), viewsBefore);
    QCOMPARE(dockHost->focusedViewId(), focusBefore);

    // 合法 adsState 后跟超长 savedFocus 声明：解析阶段失败，不得先套用 adsState。
    const QByteArray saved = docs.saveDockLayout();
    QVERIFY(!saved.isEmpty());
    QVERIFY(docs.floatView(QStringLiteral("doc:sec"), QRect(80, 80, 320, 240)));
    QTest::qWait(30);
    QVERIFY(dockHost->viewState(QStringLiteral("doc:sec")).floating);
    const QStringList viewsBeforeCorruptFocus = dockHost->viewIds();
    const QString focusBeforeCorruptFocus = dockHost->focusedViewId();
    QByteArray oversizedFocus;
    {
      QDataStream in(saved);
      quint32 magic = 0;
      quint32 version = 0;
      QByteArray adsState;
      QString savedFocus;
      in >> magic >> version >> adsState >> savedFocus;
      QVERIFY(in.status() == QDataStream::Ok);
      QDataStream out(&oversizedFocus, QIODevice::WriteOnly);
      out << magic << version << adsState << quint32(0x7fffffffu);
    }
    threw = false;
    restored = true;
    try {
      restored = docs.restoreDockLayout(oversizedFocus);
    } catch (...) {
      threw = true;
    }
    QVERIFY(!threw);
    QVERIFY(!restored);
    QCOMPARE(dockHost->viewIds(), viewsBeforeCorruptFocus);
    QCOMPARE(dockHost->focusedViewId(), focusBeforeCorruptFocus);
    QVERIFY(dockHost->viewState(QStringLiteral("doc:sec")).floating);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
  }

  void shellWidgetRegistryLookupAcrossTabsSplitsAndFloats() {
    QMainWindow win;
    win.resize(1200, 800);
    ShellWidgetRegistry reg(&win);
    DockHost host(&win);
    host.setWidgetRegistry(&reg);
    win.setCentralWidget(&host);

    QWidget hiddenTab;
    hiddenTab.setObjectName(QStringLiteral("hiddenView"));
    auto *nestedChild = new QLabel(QStringLiteral("child"), &hiddenTab);
    QWidget floatedView;
    floatedView.setObjectName(QStringLiteral("floatedView"));
    auto *floatedChild = new QLineEdit(&floatedView);

    host.addView(QStringLiteral("hiddenView"), QStringLiteral("Hidden"), &hiddenTab, {}, true, false);
    host.addView(QStringLiteral("floatedView"), QStringLiteral("Floated"), &floatedView, {}, true, false);
    reg.registerWidgetRole(QStringLiteral("customRole"), &hiddenTab);
    reg.registerWidgetRole(QStringLiteral("customRole"), &floatedView);
    win.show();
    QTest::qWait(30);

    host.activateView(QStringLiteral("floatedView"));
    host.floatView(QStringLiteral("floatedView"), QRect(180, 180, 320, 240));
    QTest::qWait(30);

    // Cross-window findChild from a floated top-level window breaks; ID registry succeeds.
    QVERIFY(floatedView.window() != &win);
    QVERIFY(floatedView.window()->findChild<QWidget *>(QStringLiteral("hiddenView")) == nullptr);
    QCOMPARE(ShellWidgetRegistry::findIn<QWidget>(floatedView.window(), QStringLiteral("hiddenView")), &hiddenTab);
    QCOMPARE(ShellWidgetRegistry::findIn<QWidget>(&win, QStringLiteral("floatedView")), &floatedView);
    QCOMPARE(ShellWidgetRegistry::findIn<QWidget>(&win, QStringLiteral("hiddenView")), &hiddenTab);
    QCOMPARE(ShellWidgetRegistry::forWindow(floatedChild), &reg);
    QCOMPARE(ShellWidgetRegistry::forWindow(nestedChild), &reg);
    QVERIFY(ShellWidgetRegistry::belongToSameSession(floatedChild, &win));
    const auto all = reg.widgetsByRole(QStringLiteral("customRole"));
    QCOMPARE(all.size(), 2);
    QVERIFY(all.contains(&hiddenTab));
    QVERIFY(all.contains(&floatedView));
    reg.registerWidgetRole(QStringLiteral("inputRole"), floatedChild);
    const auto inputs = ShellWidgetRegistry::findAllIn<QLineEdit>(&win, QStringLiteral("inputRole"));
    QCOMPARE(inputs.size(), 1);
    QCOMPARE(inputs.first(), floatedChild);
  }

  void undoRouterRoutesAcrossAdsFloatingWindowAndSplits() {
    QMainWindow win;
    win.resize(1200, 800);
    ShellWidgetRegistry reg(&win);
    auto *chrome = new QToolBar(QStringLiteral("Chrome"), &win);
    auto *chromeBtn = new QPushButton(QStringLiteral("Undo"), chrome);
    chrome->addWidget(chromeBtn);
    win.addToolBar(chrome);

    DockHost host(&win);
    host.setWidgetRegistry(&reg);
    win.setCentralWidget(&host);

    PaleoUndoGroupRouter router(&win);
    router.setCommandChrome(chrome);

    QWidget scopeA;
    auto *inputA = new QLineEdit(&scopeA);
    (new QVBoxLayout(&scopeA))->addWidget(inputA);
    QUndoStack stackA;
    int valueA = 0;
    stackA.push(new CounterCommand(&valueA, 1, QStringLiteral("Inc A")));
    QCOMPARE(valueA, 1);

    QWidget scopeB;
    auto *inputB = new QLineEdit(&scopeB);
    (new QVBoxLayout(&scopeB))->addWidget(inputB);
    QUndoStack stackB;
    int valueB = 0;
    stackB.push(new CounterCommand(&valueB, 10, QStringLiteral("Inc B")));
    QCOMPARE(valueB, 10);

    router.registerScope(&scopeA, &stackA);
    router.registerScope(&scopeB, &stackB);

    host.addView(QStringLiteral("scopeA"), QStringLiteral("A"), &scopeA, {}, true, false);
    host.addView(QStringLiteral("scopeB"), QStringLiteral("B"), &scopeB, {}, true, false);
    win.show();
    host.floatView(QStringLiteral("scopeB"), QRect(200, 200, 320, 240));
    QTest::qWait(40);
    QVERIFY(scopeB.window() != &win);

    // Focus floated view B, then move focus to main window command chrome:
    // undo scope MUST stay on stackB across different top-level windows.
    router.handleFocusChanged(inputB);
    QCOMPARE(router.activeStack(), &stackB);
    router.handleFocusChanged(chromeBtn);
    QCOMPARE(router.activeStack(), &stackB);
    QVERIFY(router.step(true));
    QCOMPARE(valueB, 0);
    QCOMPARE(valueA, 1);
    QVERIFY(router.step(false));
    QCOMPARE(valueB, 10);

    // Hiding floated scope clears active undo stack immediately.
    scopeB.hide();
    QCoreApplication::processEvents();
    QVERIFY(router.activeStack() == nullptr);
  }

  void agentVisibilityAcrossTabSwitchSplitFloatRedockCloseReopen() {
    WorkspaceFixture f;
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("地图"), QStringLiteral("地图"), true);
    auto *panel = new QLabel(QStringLiteral("Agent Observed"));
    auto *other = new QLabel(QStringLiteral("Other"));
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:a"), panel, QStringLiteral("A"), true));
    const auto active = WorkspaceDockDocuments::stateFor(panel);
    QVERIFY(active.open);
    QVERIFY(active.visible);
    QVERIFY(active.generation > 0);
    const quint64 gen1 = active.generation;

    // Inactive tab: still open with same generation, visible=false.
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:b"), other, QStringLiteral("B"), true));
    const auto inactive = WorkspaceDockDocuments::stateFor(panel);
    QVERIFY(inactive.open);
    QVERIFY(!inactive.visible);
    QCOMPARE(inactive.generation, gen1);

    // Split side-by-side: both open and visible, same generation.
    QVERIFY(f.docs->splitDocument(QStringLiteral("doc:a"), DockSide::Right));
    QTest::qWait(30);
    const auto splitState = WorkspaceDockDocuments::stateFor(panel);
    QVERIFY(splitState.open);
    QVERIFY(splitState.visible);
    QCOMPARE(splitState.generation, gen1);

    // Float in ADS CFloatingDockContainer: STILL open, visible, same generation!
    QVERIFY(f.docs->floatDocument(QStringLiteral("doc:a"), QRect(160, 160, 360, 260)));
    QTest::qWait(30);
    QVERIFY(panel->window() != &f.win);
    const auto floated = WorkspaceDockDocuments::stateFor(panel);
    QVERIFY(floated.open);
    QVERIFY(floated.visible);
    QCOMPARE(floated.generation, gen1);

    // Redock to central tab: stays open, visible, same generation.
    QVERIFY(f.docs->redockDocument(QStringLiteral("doc:a")));
    QTest::qWait(30);
    const auto redocked = WorkspaceDockDocuments::stateFor(panel);
    QVERIFY(redocked.open);
    QVERIFY(redocked.visible);
    QCOMPARE(redocked.generation, gen1);

    // Close and reopen: closed=open:false, reopened gets a strictly newer generation.
    QVERIFY(f.docs->closeDocument(QStringLiteral("doc:a"), false));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    auto *reopenedPanel = new QLabel(QStringLiteral("Agent Observed Reopened"));
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:a"), reopenedPanel, QStringLiteral("A2"), true));
    const auto reopened = WorkspaceDockDocuments::stateFor(reopenedPanel);
    QVERIFY(reopened.open);
    QVERIFY(reopened.visible);
    QVERIFY(reopened.generation > gen1);
  }

  void tabContextMenuSplitFloatAndRedock() {
    WorkspaceFixture f;
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("平面"), QStringLiteral("平面"), true);
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:sec"), new QLabel(QStringLiteral("Sec")),
                                  QStringLiteral("剖面 A-A'"), true));

    std::unique_ptr<QMenu> m1(f.docs->buildTabContextMenu(QStringLiteral("doc:sec"), &f.win));
    QVERIFY(m1 != nullptr);
    QAction *sr = m1->findChild<QAction *>(QStringLiteral("tabSplitRightAction"));
    QAction *fl = m1->findChild<QAction *>(QStringLiteral("tabFloatAction"));
    QVERIFY(sr && fl);
    QVERIFY(m1->findChild<QAction *>(QStringLiteral("tabRedockAction")) == nullptr);
    sr->trigger();
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentInDockHost(QStringLiteral("doc:sec")));
    QVERIFY(f.docs->hasAnyDockedDocuments());

    std::unique_ptr<QMenu> m2(f.docs->buildTabContextMenu(QStringLiteral("doc:sec"), &f.win));
    QVERIFY(m2 != nullptr);
    QAction *rd = m2->findChild<QAction *>(QStringLiteral("tabRedockAction"));
    QAction *ra = m2->findChild<QAction *>(QStringLiteral("tabRedockAllAction"));
    QVERIFY(rd && ra);
    rd->trigger();
    QTest::qWait(30);
    QVERIFY(!f.docs->isDocumentInDockHost(QStringLiteral("doc:sec")));
    QVERIFY(!f.docs->hasAnyDockedDocuments());
  }

  void splitDocumentPreservesComposeSurface() {
    WorkspaceFixture f;
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("平面"), QStringLiteral("平面"), true);
    f.currentPage = QStringLiteral("seismic");
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:sec"), new QLabel(QStringLiteral("Sec")),
                                  QStringLiteral("剖面"), true));
    QVERIFY(f.docs->splitDocument(QStringLiteral("doc:sec"), DockSide::Right));
    QTest::qWait(30);
    QCOMPARE(f.currentPage, QStringLiteral("compose"));
    QVERIFY(f.docs->isDocumentInDockHost(QStringLiteral("doc:sec")));
    QVERIFY(f.dockHost->viewState(QStringLiteral("doc:sec")).visible);
  }

  void dockHostPinAndBatchCloseRespectPinnedAndVeto() {
    QMainWindow win;
    DockHost host(&win);
    win.setCentralWidget(&host);
    win.resize(900, 600);
    win.show();

    QVERIFY(host.addView(QStringLiteral("a"), QStringLiteral("A"), new QLabel(QStringLiteral("A"))));
    QVERIFY(host.addView(QStringLiteral("b"), QStringLiteral("B"), new QLabel(QStringLiteral("B"))));
    QVERIFY(host.addView(QStringLiteral("c"), QStringLiteral("C"), new QLabel(QStringLiteral("C")),
                         {}, /*closable=*/false));
    QVERIFY(host.addView(QStringLiteral("d"), QStringLiteral("D"), new QLabel(QStringLiteral("D"))));

    QSignalSpy pinSpy(&host, &DockHost::viewPinnedChanged);
    QVERIFY(host.setViewPinned(QStringLiteral("b"), true));
    QVERIFY(host.isViewPinned(QStringLiteral("b")));
    QVERIFY(host.viewState(QStringLiteral("b")).pinned);
    QCOMPARE(pinSpy.count(), 1);

    bool vetoD = true;
    host.setCloseVeto([&](const QString &id) { return !(vetoD && id == QStringLiteral("d")); });

    QCOMPARE(host.closeOtherViewsInGroup(QStringLiteral("a")), 0);
    QVERIFY(host.viewState(QStringLiteral("b")).open);
    QVERIFY(host.viewState(QStringLiteral("c")).open);
    QVERIFY(host.viewState(QStringLiteral("d")).open);

    vetoD = false;
    QCOMPARE(host.closeViewsToRightInGroup(QStringLiteral("a")), 1);
    QVERIFY(!host.viewState(QStringLiteral("d")).open);
    QVERIFY(host.viewState(QStringLiteral("b")).open);
    QVERIFY(host.viewState(QStringLiteral("c")).open);

    QVERIFY(host.setViewPinned(QStringLiteral("b"), false));
    QVERIFY(!host.isViewPinned(QStringLiteral("b")));
    QCOMPARE(host.closeOtherViewsInGroup(QStringLiteral("a")), 1);
    QVERIFY(!host.viewState(QStringLiteral("b")).open);
    QVERIFY(host.viewState(QStringLiteral("c")).open);
  }

  void dockHostMaximizeGroupAndRestore() {
    QMainWindow win;
    DockHost host(&win);
    win.setCentralWidget(&host);
    win.resize(900, 600);
    win.show();

    QVERIFY(host.addView(QStringLiteral("a"), QStringLiteral("A"), new QLabel(QStringLiteral("A"))));
    QVERIFY(host.splitNewView(QStringLiteral("b"), QStringLiteral("B"), new QLabel(QStringLiteral("B")),
                              QStringLiteral("a"), DockSide::Right));
    QVERIFY(host.addPanel(QStringLiteral("p"), QStringLiteral("P"), new QLabel(QStringLiteral("P")),
                          DockSide::Left, 180));

    QSignalSpy maxSpy(&host, &DockHost::groupMaximizedChanged);
    QVERIFY(!host.isGroupMaximized());
    QVERIFY(host.toggleMaximizeGroup(QStringLiteral("a")));
    QVERIFY(host.isGroupMaximized());
    QCOMPARE(host.maximizedViewId(), QStringLiteral("a"));
    QVERIFY(host.viewState(QStringLiteral("a")).open);
    QVERIFY(!host.viewState(QStringLiteral("b")).open);
    QVERIFY(!host.isPanelVisible(QStringLiteral("p")));
    QCOMPARE(maxSpy.count(), 1);

    // F8-2：最大化期间保存布局不得把临时 Closed 状态写进布局，恢复后其余视图/面板仍打开。
    const QByteArray savedWhileMaximized = host.saveLayout();
    QVERIFY(!savedWhileMaximized.isEmpty());
    QVERIFY(host.restoreLayout(savedWhileMaximized));
    QTest::qWait(30);
    QVERIFY(!host.isGroupMaximized());
    QVERIFY(host.viewState(QStringLiteral("a")).open);
    QVERIFY(host.viewState(QStringLiteral("b")).open);
    QVERIFY(host.isPanelVisible(QStringLiteral("p")));
    QVERIFY(host.toggleMaximizeGroup(QStringLiteral("a")));
    QVERIFY(host.isGroupMaximized());

    QVERIFY(host.toggleMaximizeGroup(QStringLiteral("a")));
    QVERIFY(!host.isGroupMaximized());
    QVERIFY(host.viewState(QStringLiteral("b")).open);
    QVERIFY(host.isPanelVisible(QStringLiteral("p")));

    QVERIFY(host.toggleMaximizeGroup(QStringLiteral("a")));
    QVERIFY(host.isGroupMaximized());
    QVERIFY(host.removeView(QStringLiteral("b")));
    QVERIFY(!host.isGroupMaximized());
    QVERIFY(host.isPanelVisible(QStringLiteral("p")));

    // 最大化期间分屏 / 新增视图：其余被隐藏的视图与面板必须恢复可见。
    QVERIFY(host.addView(QStringLiteral("b2"), QStringLiteral("B2"), new QLabel(QStringLiteral("B2"))));
    QVERIFY(host.splitView(QStringLiteral("b2"), QStringLiteral("a"), DockSide::Right));
    QVERIFY(host.toggleMaximizeGroup(QStringLiteral("a")));
    QVERIFY(host.isGroupMaximized());
    QVERIFY(!host.viewState(QStringLiteral("b2")).open);
    QVERIFY(!host.isPanelVisible(QStringLiteral("p")));
    QVERIFY(host.splitNewView(QStringLiteral("c2"), QStringLiteral("C2"), new QLabel(QStringLiteral("C2")),
                              QStringLiteral("a"), DockSide::Bottom));
    QVERIFY(!host.isGroupMaximized());
    QVERIFY(host.viewState(QStringLiteral("b2")).open);
    QVERIFY(host.isPanelVisible(QStringLiteral("p")));
    QVERIFY(host.toggleMaximizeGroup(QStringLiteral("a")));
    QVERIFY(host.isGroupMaximized());
    QVERIFY(host.addView(QStringLiteral("d2"), QStringLiteral("D2"), new QLabel(QStringLiteral("D2"))));
    QVERIFY(!host.isGroupMaximized());
    QVERIFY(host.viewState(QStringLiteral("b2")).open);
    QVERIFY(host.viewState(QStringLiteral("c2")).open);
    QVERIFY(host.isPanelVisible(QStringLiteral("p")));
  }

  void dockHostLegacyLayoutDropsEmptyAreasAndAdjustsSplitter() {
    QMainWindow win;
    win.resize(900, 600);
    DockHost host(&win);
    win.setCentralWidget(&host);
    QLabel viewA(QStringLiteral("A"));
    QLabel viewB(QStringLiteral("B"));
    QLabel viewC(QStringLiteral("C"));
    QVERIFY(host.addView(QStringLiteral("view:a"), QStringLiteral("A"), &viewA, {}, true, false));
    QVERIFY(host.addView(QStringLiteral("view:b"), QStringLiteral("B"), &viewB, {}, true, false));
    QVERIFY(host.addView(QStringLiteral("view:c"), QStringLiteral("C"), &viewC, {}, true, false));
    win.show();
    QTest::qWait(30);
    QVERIFY(host.splitView(QStringLiteral("view:b"), QStringLiteral("view:a"), DockSide::Right));
    QTest::qWait(30);

    const QByteArray saved = host.saveLayout();
    QVERIFY(!saved.isEmpty());
    const bool compressed = !saved.startsWith("<?xml");
    const QByteArray xml = compressed ? qUncompress(saved) : saved;
    QVERIFY(xml.contains("QtAdvancedDockingSystem"));
    const auto repack = [compressed](const QByteArray &raw) {
      return compressed ? qCompress(raw, 9) : raw;
    };

    // F8-7：分屏 Area 的 Widget 全部退役后该 Area 应被丢弃，父 Splitter Count/Sizes
    // 同步收紧；其余视图仍按原布局恢复。
    QByteArray partial = xml;
    partial.replace("Name=\"view.view:b\"", "Name=\"retiredDockB\"");
    QVERIFY(partial != xml);
    QVERIFY(host.restoreLayout(repack(partial)));
    QTest::qWait(30);
    QVERIFY(host.viewState(QStringLiteral("view:a")).open);
    QVERIFY(host.viewState(QStringLiteral("view:c")).open);
    QVERIFY(!host.viewState(QStringLiteral("view:b")).open);

    // 全部 Area 清洗后为空：restoreLayout 必须返回 false 保留当前视图，不能假成功清空布局。
    QByteArray allRetired = xml;
    allRetired.replace("Name=\"view.view:a\"", "Name=\"retiredDockA\"");
    allRetired.replace("Name=\"view.view:b\"", "Name=\"retiredDockB\"");
    allRetired.replace("Name=\"view.view:c\"", "Name=\"retiredDockC\"");
    QVERIFY(host.restoreLayout(saved));
    QTest::qWait(30);
    QVERIFY(!host.restoreLayout(repack(allRetired)));
    QTest::qWait(30);
    QVERIFY(host.viewState(QStringLiteral("view:a")).open);
    QVERIFY(host.viewState(QStringLiteral("view:b")).open);
    QVERIFY(host.viewState(QStringLiteral("view:c")).open);
  }

  void dockHostCorruptXmlFallbackAndReparentHooks() {
    class FakeReparentView final : public QWidget, public paleo::workspace::IPaleoView {
    public:
      explicit FakeReparentView(QWidget *parent = nullptr) : QWidget(parent) {}
      QString viewInstanceId() const override { return QStringLiteral("fake:1"); }
      QString viewTypeId() const override { return QStringLiteral("fake"); }
      QWidget *widget() const override { return const_cast<FakeReparentView *>(this); }
      paleo::workspace::DataItemRef primaryItem() const override { return {}; }
      QList<paleo::workspace::DataItemRef> boundItems() const override { return {}; }
      paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &) override {
        return paleo::VoidResult::ok({});
      }
      QString title() const override { return QStringLiteral("Fake"); }
      void prepareForReparent(bool toFloating) override {
        events.append(toFloating ? QStringLiteral("view:before:float") : QStringLiteral("view:before:dock"));
      }
      void finishReparent(bool isFloating) override {
        events.append(isFloating ? QStringLiteral("view:after:float") : QStringLiteral("view:after:dock"));
      }
      QStringList events;
    };

    QMainWindow win;
    DockHost host(&win);
    win.setCentralWidget(&host);
    win.resize(900, 600);
    win.show();

    auto *fv = new FakeReparentView();
    QVERIFY(host.addView(QStringLiteral("v1"), QStringLiteral("V1"), fv));
    QVERIFY(host.addView(QStringLiteral("v2"), QStringLiteral("V2"), new QLabel(QStringLiteral("V2"))));

    QStringList hookLog;
    host.setReparentHooks(
        [&](const QString &id, bool toFloat) {
          hookLog.append(QStringLiteral("before:%1:%2").arg(id).arg(toFloat ? 1 : 0));
        },
        [&](const QString &id, bool isFloat) {
          hookLog.append(QStringLiteral("after:%1:%2").arg(id).arg(isFloat ? 1 : 0));
        });
    QSignalSpy beforeSpy(&host, &DockHost::viewAboutToReparent);
    QSignalSpy afterSpy(&host, &DockHost::viewReparented);

    QVERIFY(host.floatView(QStringLiteral("v1"), QRect(-99999, -99999, 320, 220)));
    QCOMPARE(beforeSpy.count(), 1);
    QCOMPARE(afterSpy.count(), 1);
    QVERIFY(fv->events.contains(QStringLiteral("view:before:float")));
    QVERIFY(fv->events.contains(QStringLiteral("view:after:float")));
    QCOMPARE(hookLog.first(), QStringLiteral("before:v1:1"));
    QCOMPARE(hookLog.last(), QStringLiteral("after:v1:1"));

    const QByteArray validState = host.saveLayout();
    QVERIFY(!host.restoreLayout(QByteArrayLiteral("corrupt-garbage-not-xml")));
    QVERIFY(!host.restoreLayout(QByteArrayLiteral("<?xml version='1.0'?><QtAdvancedDockingSystem><Broken")));
    QVERIFY(host.hasView(QStringLiteral("v1")));
    QVERIFY(host.restoreLayout(validState));

    QVERIFY(host.dockViewToCenter(QStringLiteral("v1")));
    QCOMPARE(beforeSpy.count(), 2);
    QCOMPARE(afterSpy.count(), 2);
    QVERIFY(fv->events.contains(QStringLiteral("view:before:dock")));
    QVERIFY(fv->events.contains(QStringLiteral("view:after:dock")));

    std::unique_ptr<QMenu> menu(host.buildTabContextMenu(QStringLiteral("v1")));
    QVERIFY(menu != nullptr);
    QVERIFY(menu->actions().size() >= 7);
  }

  void dockHostDispatchesReparentToNestedViews() {
    class FakeNestedView final : public QWidget, public paleo::workspace::IPaleoView {
    public:
      explicit FakeNestedView(QWidget *parent = nullptr) : QWidget(parent) {}
      QString viewInstanceId() const override { return QStringLiteral("nested:1"); }
      QString viewTypeId() const override { return QStringLiteral("nested"); }
      QWidget *widget() const override { return const_cast<FakeNestedView *>(this); }
      paleo::workspace::DataItemRef primaryItem() const override { return {}; }
      QList<paleo::workspace::DataItemRef> boundItems() const override { return {}; }
      paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &) override {
        return paleo::VoidResult::ok({});
      }
      QString title() const override { return QStringLiteral("Nested"); }
      void prepareForReparent(bool toFloating) override {
        ++prepareCount;
        lastBeforeFloating = toFloating;
      }
      void finishReparent(bool) override { ++finishCount; }
      int prepareCount = 0;
      int finishCount = 0;
      bool lastBeforeFloating = false;
    };

    QMainWindow win;
    DockHost host(&win);
    win.setCentralWidget(&host);
    win.resize(900, 600);
    win.show();

    // 模拟 CompositeViewTab：DockHost 的直接内容是容器，真正的视图是其子控件。
    auto *container = new QWidget();
    auto *lay = new QVBoxLayout(container);
    auto *nested = new FakeNestedView(container);
    auto *deeper = new QWidget(container);
    auto *deepLay = new QVBoxLayout(deeper);
    auto *nested2 = new FakeNestedView(deeper);
    deepLay->addWidget(nested2);
    lay->addWidget(nested);
    lay->addWidget(deeper);
    QVERIFY(host.addView(QStringLiteral("doc"), QStringLiteral("Doc"), container));
    QVERIFY(host.addView(QStringLiteral("other"), QStringLiteral("Other"), new QLabel(QStringLiteral("Other"))));

    QVERIFY(host.floatView(QStringLiteral("doc")));
    QCOMPARE(nested->prepareCount, 1);
    QCOMPARE(nested->finishCount, 1);
    QCOMPARE(nested2->prepareCount, 1);
    QCOMPARE(nested2->finishCount, 1);
    QVERIFY(nested->lastBeforeFloating);

    QVERIFY(host.dockViewToCenter(QStringLiteral("doc")));
    QCOMPARE(nested->prepareCount, 2);
    QCOMPARE(nested->finishCount, 2);
    QCOMPARE(nested2->prepareCount, 2);
    QCOMPARE(nested2->finishCount, 2);
    QVERIFY(!nested->lastBeforeFloating);
  }

  void tabDragDropSplitsAndFloats() {
    WorkspaceFixture f;
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("平面"), QStringLiteral("平面"), true);
    QVERIFY(f.docs->adoptDocument(QStringLiteral("doc:a"), new QLabel(QStringLiteral("A")),
                                  QStringLiteral("View A"), true));
    const QPoint origin = f.dockHost->mapToGlobal(QPoint(0, 0));
    const QSize sz = f.dockHost->size();
    QVERIFY(sz.width() > 100 && sz.height() > 100);

    QVERIFY(f.docs->handleTabDropAtGlobalPos(
        QStringLiteral("doc:a"), origin + QPoint(sz.width() * 85 / 100, sz.height() / 2)));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentInDockHost(QStringLiteral("doc:a")));
    QVERIFY(!f.docs->isDocumentFloating(QStringLiteral("doc:a")));

    QVERIFY(f.docs->handleTabDropAtGlobalPos(
        QStringLiteral("doc:a"), origin + QPoint(sz.width() / 2, sz.height() / 2)));
    QTest::qWait(30);
    QVERIFY(!f.docs->isDocumentInDockHost(QStringLiteral("doc:a")));

    QVERIFY(f.docs->handleTabDropAtGlobalPos(
        QStringLiteral("doc:a"), origin + QPoint(-200, -120)));
    QTest::qWait(30);
    QVERIFY(f.docs->isDocumentFloating(QStringLiteral("doc:a")));

    f.docs->redockAllDocuments();
    QTest::qWait(30);
    QVERIFY(!f.docs->hasAnyDockedDocuments());
    QVERIFY(!f.docs->isDocumentFloating(QStringLiteral("doc:a")));
  }

  void nativeDockModeFirstClassViewsAndTrackerSync() {
    class TrackedNativeView final : public QWidget, public paleo::workspace::IPaleoView {
    public:
      explicit TrackedNativeView(QString id, QString titleText, QWidget *parent = nullptr)
          : QWidget(parent), m_id(std::move(id)), m_title(std::move(titleText)) {}
      QString viewInstanceId() const override { return m_id; }
      QString viewTypeId() const override { return QStringLiteral("paleo.view.table"); }
      QWidget *widget() const override { return const_cast<TrackedNativeView *>(this); }
      paleo::workspace::DataItemRef primaryItem() const override { return {}; }
      QList<paleo::workspace::DataItemRef> boundItems() const override { return {}; }
      paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &) override {
        return paleo::VoidResult::ok({});
      }
      QString title() const override { return m_title; }
      void onViewActivated() override { ++activated; }
      void onViewDeactivated() override { ++deactivated; }
      int activated = 0;
      int deactivated = 0;
    private:
      QString m_id;
      QString m_title;
    };

    QMainWindow win;
    win.resize(1200, 800);
    ShellWidgetRegistry registry(&win, &win);
    auto *central = new QWidget(&win);
    auto *lay = new QVBoxLayout(central);
    auto *tabs = new QTabBar(central);
    auto *stack = new QStackedWidget(central);
    auto *composePane = new QLabel(QStringLiteral("Compose"), stack);
    auto *dataPane = new QLabel(QStringLiteral("Data"), stack);
    stack->addWidget(composePane);
    stack->addWidget(dataPane);
    auto *dockHost = new DockHost(central);
    dockHost->setWidgetRegistry(&registry);
    dockHost->setSingleWidgetTitleBarHidden(false);
    lay->addWidget(tabs);
    lay->addWidget(dockHost, 1);
    win.setCentralWidget(central);

    WorkspaceDockDocuments::Host host;
    QString page = QStringLiteral("compose");
    host.currentPage = [&] { return page; };
    host.showPage = [&](const QString &p) { page = p; };
    host.showStartup = [] {};

    WorkspaceDockDocuments docs(tabs, stack, host);
    paleo::workspace::ActiveViewTracker tracker(&win);
    docs.setNativeDockMode(true);
    docs.setDockHost(dockHost);
    QVERIFY(docs.registerSurfaceWidget(QStringLiteral("compose"), composePane,
                                       QStringLiteral("QGIS 视图"), false, true));
    QVERIFY(docs.registerSurfaceWidget(QStringLiteral("data"), dataPane,
                                       QStringLiteral("数据可视化"), true, true));
    docs.setActiveViewTracker(&tracker);
    QVERIFY(docs.activateOpenView(QString(), QStringLiteral("compose")));
    win.show();
    QTest::qWait(30);

    QVERIFY(docs.isNativeDockMode());
    QVERIFY(!tabs->isVisible());
    QVERIFY(!dockHost->hasView(QStringLiteral("surface:workspace")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));
    QCOMPARE(docs.currentSurface(), QStringLiteral("compose"));
    QCOMPARE(tracker.activeViewId(), QStringLiteral("surface:compose"));

    auto *v1 = new TrackedNativeView(QStringLiteral("doc:v1"), QStringLiteral("View 1"));
    auto *v2 = new TrackedNativeView(QStringLiteral("doc:v2"), QStringLiteral("View 2"));
    QVERIFY(docs.adoptDocument(QStringLiteral("doc:v1"), v1, QStringLiteral("View 1"), true));
    QVERIFY(docs.adoptDocument(QStringLiteral("doc:v2"), v2, QStringLiteral("View 2"), true));
    QVERIFY(docs.isDocumentInDockHost(QStringLiteral("doc:v1")));
    QVERIFY(docs.isDocumentInDockHost(QStringLiteral("doc:v2")));
    QVERIFY(tracker.contains(QStringLiteral("doc:v1")));
    QVERIFY(tracker.contains(QStringLiteral("doc:v2")));
    QCOMPARE(docs.openViews().size(), 4);

    QVERIFY(docs.splitView(QStringLiteral("doc:v2"), DockSide::Right, QStringLiteral("doc:v1")));
    QTest::qWait(30);
    QVERIFY(docs.isDocumentVisible(QStringLiteral("doc:v1")));
    QVERIFY(docs.isDocumentVisible(QStringLiteral("doc:v2")));

    QSignalSpy trackerSpy(&tracker, &paleo::workspace::ActiveViewTracker::activeViewChanged);
    QVERIFY(docs.activateOpenView(QStringLiteral("doc:v1")));
    QCOMPARE(tracker.activeViewId(), QStringLiteral("doc:v1"));
    QCOMPARE(docs.currentDocumentId(), QStringLiteral("doc:v1"));
    QVERIFY(v1->activated >= 1);

    // 点击/焦点切换直接经 ActiveViewTracker 驱动回 WorkspaceDockDocuments。
    QVERIFY(tracker.setActiveView(QStringLiteral("doc:v2")));
    QCOMPARE(docs.currentDocumentId(), QStringLiteral("doc:v2"));
    QVERIFY(trackerSpy.count() >= 1);
    QVERIFY(v2->activated >= 1);

    const QByteArray saved = docs.saveDockLayout();
    QVERIFY(!saved.isEmpty());
    QVERIFY(docs.restoreDockLayout(saved));

    QVERIFY(docs.closeDocument(QStringLiteral("doc:v2"), true));
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("doc:v2")));
    QVERIFY(!tracker.contains(QStringLiteral("doc:v2")));

    // 真正关闭 data 常驻面后重开：不销毁原控件，且关闭期间仍归属 m_stack。
    QPointer<QWidget> dataGuard(dataPane);
    QPointer<QWidget> composeGuard(composePane);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));
    QVERIFY(!docs.closeView(QStringLiteral("surface:compose"), true)); // 主地图不可关闭
    QVERIFY(docs.closeView(QStringLiteral("surface:data"), true));
    QVERIFY(!dockHost->hasView(QStringLiteral("surface:data")));
    QVERIFY(!tracker.contains(QStringLiteral("surface:data")));
    QVERIFY(!dataGuard.isNull());
    QCOMPARE(dataGuard->parentWidget(), static_cast<QWidget *>(stack));
    QVERIFY(!dataGuard->isVisible());
    docs.showSurface(QStringLiteral("data"), QStringLiteral("data"),
                     QStringLiteral("数据可视化"), QStringLiteral("QGIS 视图"), true);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));
    QCOMPARE(dockHost->viewContent(QStringLiteral("surface:data")), dataGuard.data());
    QCOMPARE(docs.currentSurface(), QStringLiteral("data"));
    QVERIFY(!dataGuard.isNull());

    // 分组最大化/还原会临时 toggleView(false) 并发出 viewClosed，不得销毁文档或移除常驻面。
    QPointer<QWidget> v1Guard(v1);
    QVERIFY(docs.splitView(QStringLiteral("doc:v1"), DockSide::Right, QStringLiteral("surface:compose")));
    QTest::qWait(30);
    const int viewsBeforeMax = dockHost->viewIds().size();
    QVERIFY(dockHost->toggleMaximizeGroup(QStringLiteral("doc:v1")));
    QTest::qWait(30);
    QVERIFY(docs.isDocumentOpen(QStringLiteral("doc:v1")));
    QVERIFY(!v1Guard.isNull());
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));
    QCOMPARE(dockHost->viewIds().size(), viewsBeforeMax);
    QVERIFY(dockHost->toggleMaximizeGroup(QStringLiteral("doc:v1")));
    QTest::qWait(30);
    QVERIFY(docs.isDocumentOpen(QStringLiteral("doc:v1")));
    QVERIFY(!v1Guard.isNull());
    QVERIFY(dockHost->hasView(QStringLiteral("doc:v1")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));
    QCOMPARE(dockHost->viewIds().size(), viewsBeforeMax);

    // 布局恢复同样可能临时隐藏视图，不得销毁文档。
    const QByteArray savedAgain = docs.saveDockLayout();
    QVERIFY(!savedAgain.isEmpty());
    QVERIFY(docs.restoreDockLayout(savedAgain));
    QTest::qWait(30);
    QVERIFY(docs.isDocumentOpen(QStringLiteral("doc:v1")));
    QVERIFY(!v1Guard.isNull());
    QCOMPARE(dockHost->viewIds().size(), viewsBeforeMax);

    // closeAll 后常驻面仍归属 m_stack，主窗口对象树可达。
    docs.closeAll();
    QVERIFY(dockHost->viewIds().isEmpty());
    QVERIFY(docs.saveDockLayout().isEmpty()); // 空宿主不写出非空布局，避免覆盖已保存的全局布局
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("doc:v1")));
    QVERIFY(!dataGuard.isNull());
    QVERIFY(!composeGuard.isNull());
    QCOMPARE(dataGuard->parentWidget(), static_cast<QWidget *>(stack));
    QCOMPARE(composeGuard->parentWidget(), static_cast<QWidget *>(stack));
  }

  void legacyTabStackModeRemainsCompatible() {
    WorkspaceFixture f;
    QVERIFY(!f.docs->isNativeDockMode());
    QVERIFY(f.dockHost->hasView(QStringLiteral("surface:workspace")));
    f.docs->showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                        QStringLiteral("QGIS 视图"), QStringLiteral("QGIS 视图"), true);
    QVERIFY(f.docs->adoptDocument(QStringLiteral("legacy:doc"), new QLabel(QStringLiteral("L")),
                                  QStringLiteral("Legacy"), true));
    QVERIFY(!f.docs->isDocumentInDockHost(QStringLiteral("legacy:doc")));
    QCOMPARE(f.docs->currentDocumentId(), QStringLiteral("legacy:doc"));
    QVERIFY(f.docs->closeDocument(QStringLiteral("legacy:doc"), true));
    QVERIFY(!f.docs->isDocumentOpen(QStringLiteral("legacy:doc")));
  }

  void openViewsPanelRedocksFloatingSurfaceInNativeMode() {
    QWidget root;
    root.resize(960, 640);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new DockHost(&root);
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    docs.registerSurfaceWidget(QStringLiteral("compose"), new QLabel(QStringLiteral("Map")), QStringLiteral("地图"), false, true);
    docs.registerSurfaceWidget(QStringLiteral("data"), new QLabel(QStringLiteral("Data")), QStringLiteral("数据"), true, true);
    QVERIFY(docs.floatView(QStringLiteral("surface:data"), QRect(120, 120, 360, 260)));
    QTest::qWait(30);
    QVERIFY(dockHost->viewState(QStringLiteral("surface:data")).floating);

    OpenViewsPanel panel(&docs, nullptr, &root);
    auto *redockBtn = panel.findChild<QToolButton *>(QStringLiteral("openViewsRedockAllBtn"));
    QVERIFY(redockBtn != nullptr);
    QVERIFY(redockBtn->isEnabled());
    redockBtn->click();
    QTest::qWait(30);
    QVERIFY(!dockHost->viewState(QStringLiteral("surface:data")).floating);
  }

  void legacyDocksOpenHideReopenInNativeDockHost() {
    QWidget root;
    root.resize(960, 640);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new DockHost(&root);
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    auto *dock = new QDockWidget(QStringLiteral("断层解释"), &root);
    dock->setObjectName(QStringLiteral("faultPanelDock"));
    QPointer<QLabel> panel = new QLabel(QStringLiteral("Faults"), dock);
    dock->setWidget(panel);
    dock->hide();
    docs.registerDockDocument(dock);
    QVERIFY(docs.openDocument(QStringLiteral("faultPanelDock")));
    QVERIFY(docs.isDocumentOpen(QStringLiteral("faultPanelDock")));
    QVERIFY(dockHost->hasView(QStringLiteral("faultPanelDock")));
    QVERIFY(docs.closeDocument(QStringLiteral("faultPanelDock"), false));
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("faultPanelDock")));
    QVERIFY(panel != nullptr);
    QCOMPARE(dock->widget(), static_cast<QWidget *>(panel.data()));
    QVERIFY(dock->isHidden());
    QVERIFY(docs.openDocument(QStringLiteral("faultPanelDock")));
    QCOMPARE(docs.activeViewId(), QStringLiteral("faultPanelDock"));
    QVERIFY(panel != nullptr);
  }
};

PALEO_QTEST_MAIN(TestDocking)
#include "tst_docking.moc"
