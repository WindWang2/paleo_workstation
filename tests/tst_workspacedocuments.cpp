// 层：测试壳
#include "../src/ui/workspacedockdocuments.h"

#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>
#include <QtTest>

namespace {
WorkspaceDockDocuments::Host blankHost(QString *page)
{
  return WorkspaceDockDocuments::Host{
      [page] { return *page; },
      [page](const QString &id) { *page = id; },
      [page] { *page = QStringLiteral("startup"); }};
}

struct Fixture {
  QMainWindow window;
  QTabBar *tabs = new QTabBar;
  QStackedWidget *stack = new QStackedWidget;
  QString page = QStringLiteral("data");
  WorkspaceDockDocuments docs{tabs, stack, blankHost(&page)};
  Fixture() {
    tabs->setTabsClosable(true);
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->addWidget(tabs);
    layout->addWidget(stack);
    window.setCentralWidget(central);
  }
  void addSurface(const QString &surface) {
    const QSignalBlocker blocker(tabs);
    const int index = tabs->addTab(QStringLiteral("面"));
    tabs->setTabData(index, QVariantMap{{QStringLiteral("surface"), surface},
                                        {QStringLiteral("page"), QStringLiteral("data")}});
  }
  QDockWidget *addDock(const QString &name) {
    auto *dock = new QDockWidget(QStringLiteral("面板"));
    dock->setObjectName(name);
    dock->setWidget(new QLabel(QStringLiteral("内容")));
    window.addDockWidget(Qt::BottomDockWidgetArea, dock);
    return dock;
  }
};
} // namespace

class tst_WorkspaceDockDocuments final : public QObject {
  Q_OBJECT
private slots:
  void openPromotesDockContentOnceAndActivatesExisting();
  void freeDocumentCreatesActivatesAndClosesOnce();
  void failedCreateLeavesNoTab();
  void closingFreeDocumentDestroysContent();
  void activatingDockDocumentLeavesDataPage();
  void closingDockDocumentReturnsContentToItsDock();
  void closingLastTabReturnsToStartup();
  void closeAllClearsStripAndReturnsDockContent();
  void openWithEmptyStripShowsDock();
  void closingSurfaceTabRemovesOnlyTheTab();
  void showSurfaceKeepsMapFirstAndTracksPage();
  void mapSurfaceIsNotClosable();
  void showSurfaceWithoutProjectAddsNoMap();
};

void tst_WorkspaceDockDocuments::openPromotesDockContentOnceAndActivatesExisting()
{
  Fixture f;
  auto *dock = f.addDock(QStringLiteral("wellSectionDock"));
  QWidget *content = dock->widget();
  f.addSurface(QStringLiteral("data"));

  QVERIFY(f.docs.openDock(dock));
  QCOMPARE(f.tabs->count(), 2);
  QVERIFY(dock->widget() == nullptr);
  QVERIFY(f.stack->indexOf(content) >= 0);

  f.tabs->setCurrentIndex(0);
  QVERIFY(f.docs.openDock(dock));
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->currentIndex(), 1);
}

void tst_WorkspaceDockDocuments::freeDocumentCreatesActivatesAndClosesOnce()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  int created = 0;
  f.docs.registerDocument(QStringLiteral("free"), [&]() -> QWidget * {
    ++created;
    return new QLabel(QStringLiteral("free document"));
  });

  QVERIFY(f.docs.openDocument(QStringLiteral("free")));
  QVERIFY(f.docs.isDocumentOpen(QStringLiteral("free")));
  QCOMPARE(created, 1);
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("document")).toString(),
           QStringLiteral("free"));
  QWidget *content = f.stack->currentWidget();
  QVERIFY(content);
  QCOMPARE(f.page, QStringLiteral("compose"));

  f.tabs->setCurrentIndex(0);
  QVERIFY(f.docs.openDocument(QStringLiteral("free")));
  QCOMPARE(created, 1);
  QCOMPARE(f.tabs->currentIndex(), 1);
  QCOMPARE(f.stack->currentWidget(), content);

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 1)));
  QCOMPARE(f.tabs->count(), 1);
  QVERIFY(!f.docs.isDocumentOpen(QStringLiteral("free")));
  QVERIFY(f.stack->indexOf(content) < 0);
}

void tst_WorkspaceDockDocuments::failedCreateLeavesNoTab()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QSignalSpy failed(&f.docs, &WorkspaceDockDocuments::openFailed);
  f.docs.registerDocument(QStringLiteral("broken"), []() -> QWidget * { return nullptr; });

  QVERIFY(!f.docs.openDocument(QStringLiteral("broken")));
  QCOMPARE(f.tabs->count(), 1);
  QVERIFY(!f.docs.isDocumentOpen(QStringLiteral("broken")));
  QCOMPARE(failed.count(), 1);
  QCOMPARE(failed.first().at(0).toString(), QStringLiteral("broken"));
}

void tst_WorkspaceDockDocuments::closingFreeDocumentDestroysContent()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QPointer<QWidget> content;
  f.docs.registerDocument(QStringLiteral("free"), [&]() -> QWidget * {
    content = new QLabel(QStringLiteral("free document"));
    return content;
  });
  QVERIFY(f.docs.openDocument(QStringLiteral("free")));
  QVERIFY(content);

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 1)));
  QVERIFY(content.isNull());
  QCOMPARE(f.tabs->count(), 1);
}

void tst_WorkspaceDockDocuments::activatingDockDocumentLeavesDataPage()
{
  Fixture f;
  auto *dock = f.addDock(QStringLiteral("wellSectionDock"));
  f.addSurface(QStringLiteral("data"));

  QVERIFY(f.docs.openDock(dock));
  QCOMPARE(f.page, QStringLiteral("compose"));
}

void tst_WorkspaceDockDocuments::closingDockDocumentReturnsContentToItsDock()
{
  Fixture f;
  auto *dock = f.addDock(QStringLiteral("wellSectionDock"));
  QWidget *content = dock->widget();
  f.addSurface(QStringLiteral("data"));
  QVERIFY(f.docs.openDock(dock));

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 1)));
  QCOMPARE(f.tabs->count(), 1);
  QVERIFY(dock->widget() == content);
}

void tst_WorkspaceDockDocuments::closingLastTabReturnsToStartup()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 0)));
  QCOMPARE(f.tabs->count(), 0);
  QCOMPARE(f.page, QStringLiteral("startup"));
}

void tst_WorkspaceDockDocuments::closeAllClearsStripAndReturnsDockContent()
{
  Fixture f;
  auto *dock = f.addDock(QStringLiteral("wellSectionDock"));
  QWidget *content = dock->widget();
  f.addSurface(QStringLiteral("data"));
  QVERIFY(f.docs.openDock(dock));

  f.docs.closeAll();
  QCOMPARE(f.tabs->count(), 0);
  QVERIFY(dock->widget() == content);
}

void tst_WorkspaceDockDocuments::openWithEmptyStripShowsDock()
{
  Fixture f;
  auto *dock = f.addDock(QStringLiteral("wellSectionDock"));
  dock->hide();

  QVERIFY(f.docs.openDock(dock));
  QCOMPARE(f.tabs->count(), 0);
  QVERIFY(!dock->isHidden());
}

void tst_WorkspaceDockDocuments::closingSurfaceTabRemovesOnlyTheTab()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto *surface = new QLabel(QStringLiteral("surface"));
  f.stack->addWidget(surface);

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 0)));
  QCOMPARE(f.tabs->count(), 0);
  QVERIFY(f.stack->indexOf(surface) >= 0);
}

void tst_WorkspaceDockDocuments::showSurfaceKeepsMapFirstAndTracksPage()
{
  Fixture f;
  f.docs.showSurface(QStringLiteral("data"), QStringLiteral("data"),
                     QStringLiteral("数据"), QStringLiteral("地图"), true);
  f.docs.showSurface(QStringLiteral("compose"), QStringLiteral("predict"),
                     QStringLiteral("地图"), QStringLiteral("地图"), true);

  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->tabData(0).toMap().value(QStringLiteral("surface")).toString(),
           QStringLiteral("compose"));
  QCOMPARE(f.tabs->tabData(0).toMap().value(QStringLiteral("page")).toString(),
           QStringLiteral("predict"));
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("surface")).toString(),
           QStringLiteral("data"));
  QCOMPARE(f.tabs->currentIndex(), 0);
}

void tst_WorkspaceDockDocuments::mapSurfaceIsNotClosable()
{
  Fixture f;
  f.docs.showSurface(QStringLiteral("compose"), QStringLiteral("compose"),
                     QStringLiteral("地图"), QStringLiteral("地图"), true);

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 0)));
  QCOMPARE(f.tabs->count(), 1);
}

void tst_WorkspaceDockDocuments::showSurfaceWithoutProjectAddsNoMap()
{
  Fixture f;
  f.docs.showSurface(QStringLiteral("data"), QStringLiteral("data"),
                     QStringLiteral("数据"), QStringLiteral("地图"), false);

  QCOMPARE(f.tabs->count(), 1);
  QCOMPARE(f.tabs->tabData(0).toMap().value(QStringLiteral("surface")).toString(),
           QStringLiteral("data"));
}

QTEST_MAIN(tst_WorkspaceDockDocuments)
#include "tst_workspacedocuments.moc"
