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
  void activatingDockDocumentLeavesDataPage();
  void closingDockDocumentReturnsContentToItsDock();
  void closingLastTabReturnsToStartup();
  void closeAllClearsStripAndReturnsDockContent();
  void openWithEmptyStripShowsDock();
  void closingSurfaceTabRemovesOnlyTheTab();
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

QTEST_MAIN(tst_WorkspaceDockDocuments)
#include "tst_workspacedocuments.moc"
