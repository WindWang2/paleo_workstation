// 层：测试壳
#include "../../src/ui/workspacedockdocuments.h"
#include "../../src/ui/workspacedockdocuments_session.h"

#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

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
  void sessionRoundTripRestoresOrderAndActive();
  void unknownDocumentIsSkipped();
  void malformedSessionEntryIsSkipped();
  void unrestorableActiveLeavesDefault();
  void restoreWithEmptyStripAddsMapFirst();
  void restoreCallsPrepareBeforeOpening();
  void viewSessionSettingsRoundTrip();
  void sessionPrunedToRecentProjects();
  void emptySessionOpensNothing();
  void adoptDocumentActivatesAndClosesOnce();
  void mayCloseVetoKeepsTab();
  void openDocumentFallsBackToHostOpener();
  void restoreSessionUsesHostOpener();
  void renameAndVisibilityQueries();
  void unownedDocumentIsHiddenNotDeleted();
  void previewDocumentActivationSwitchesToDataPage();
  void documentNamesFollowTabOrder();
  void closeDocumentHonorsVetoAndRemoves();
  void currentChangedReportsDocumentIds();
  void clickingCurrentDocumentTabReshowsIt();
  void documentStateTracksLifetimeAndVisibility();
  void sameCurrentTabRoutesAfterStartup();
  void activePreviewCloseFallbackPreservesDataPage();
  void lastTabCloseEmitsEmptyDocumentId();
  void sessionCapKeepsActiveAndOrder();
  void restoreSessionFiltersBeforeCap();
  void documentTitleAndCentralContextMenu();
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
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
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

void tst_WorkspaceDockDocuments::sessionRoundTripRestoresOrderAndActive()
{
  Fixture f;
  auto *well = f.addDock(QStringLiteral("wellSectionDock"));
  auto *seismic = f.addDock(QStringLiteral("seismicSectionDock"));
  f.addSurface(QStringLiteral("data"));
  QVERIFY(f.docs.openDock(well));
  QVERIFY(f.docs.openDock(seismic));
  f.tabs->setCurrentIndex(2);
  const QVariantList session = f.docs.saveSession();

  f.docs.closeAll();
  QCOMPARE(f.docs.restoreSession(session), 2);
  QCOMPARE(f.tabs->count(), 3);
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("dockDocument")).toString(),
           QStringLiteral("wellSectionDock"));
  QCOMPARE(f.tabs->tabData(2).toMap().value(QStringLiteral("dockDocument")).toString(),
           QStringLiteral("seismicSectionDock"));
  QCOMPARE(f.tabs->currentIndex(), 2);
}

void tst_WorkspaceDockDocuments::unknownDocumentIsSkipped()
{
  Fixture f;
  auto *well = f.addDock(QStringLiteral("wellSectionDock"));
  f.addSurface(QStringLiteral("data"));
  const QVariantList session{
      QVariantMap{{QStringLiteral("id"), QStringLiteral("missing")}},
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")}}};

  QCOMPARE(f.docs.restoreSession(session), 1);
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("dockDocument")).toString(),
           QStringLiteral("wellSectionDock"));
}

void tst_WorkspaceDockDocuments::malformedSessionEntryIsSkipped()
{
  Fixture f;
  auto *well = f.addDock(QStringLiteral("wellSectionDock"));
  f.addSurface(QStringLiteral("data"));
  const QVariantList session{
      QVariant(42),
      QVariantMap{{QStringLiteral("active"), true}},
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")}}};

  QCOMPARE(f.docs.restoreSession(session), 1);
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("dockDocument")).toString(),
           QStringLiteral("wellSectionDock"));
}

void tst_WorkspaceDockDocuments::unrestorableActiveLeavesDefault()
{
  Fixture f;
  auto *well = f.addDock(QStringLiteral("wellSectionDock"));
  f.addSurface(QStringLiteral("data"));
  const QVariantList session{
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")},
                  {QStringLiteral("active"), false}},
      QVariantMap{{QStringLiteral("id"), QStringLiteral("missing")},
                  {QStringLiteral("active"), true}}};

  QCOMPARE(f.docs.restoreSession(session), 1);
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->currentIndex(), 1);
}

void tst_WorkspaceDockDocuments::restoreWithEmptyStripAddsMapFirst()
{
  Fixture f;
  auto *well = f.addDock(QStringLiteral("wellSectionDock"));
  const QVariantList session{
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")}}};

  QCOMPARE(f.docs.restoreSession(session), 1);
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->tabData(0).toMap().value(QStringLiteral("surface")).toString(),
           QStringLiteral("compose"));
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("dockDocument")).toString(),
           QStringLiteral("wellSectionDock"));
}

void tst_WorkspaceDockDocuments::restoreCallsPrepareBeforeOpening()
{
  Fixture f;
  auto *well = f.addDock(QStringLiteral("wellSectionDock"));
  auto *seismic = f.addDock(QStringLiteral("seismicSectionDock"));
  f.addSurface(QStringLiteral("data"));
  const QVariantList session{
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")}},
      QVariantMap{{QStringLiteral("id"), QStringLiteral("seismicSectionDock")}}};
  QStringList prepared;
  QCOMPARE(f.docs.restoreSession(session, [&prepared](const QString &id) { prepared << id; }), 2);
  QCOMPARE(prepared, QStringList({QStringLiteral("wellSectionDock"),
                                  QStringLiteral("seismicSectionDock")}));
}

void tst_WorkspaceDockDocuments::viewSessionSettingsRoundTrip()
{
  QTemporaryDir dir;
  QSettings settings(dir.filePath(QStringLiteral("views.ini")), QSettings::IniFormat);
  const QVariantList session{
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")},
                  {QStringLiteral("active"), true}}};
  saveViewSession(settings, QStringLiteral("/tmp/project"), session,
                  QStringList{QStringLiteral("/tmp/project")});
  QCOMPARE(loadViewSession(settings, QStringLiteral("/tmp/project")), session);

  settings.clear();
  saveViewSession(settings, QString(), session, QStringList{QStringLiteral("/tmp/project")});
  QVERIFY(settings.allKeys().isEmpty());
}

void tst_WorkspaceDockDocuments::sessionPrunedToRecentProjects()
{
  QTemporaryDir dir;
  QSettings settings(dir.filePath(QStringLiteral("views.ini")), QSettings::IniFormat);
  const QVariantList session{
      QVariantMap{{QStringLiteral("id"), QStringLiteral("wellSectionDock")}}};
  QStringList paths;
  for (int index = 0; index < 12; ++index) {
    const QString path = QStringLiteral("/tmp/project%1").arg(index);
    paths << path;
    saveViewSession(settings, path, session, paths);
  }
  const QStringList recent = paths.mid(2, 10);
  saveViewSession(settings, paths.last(), session, recent);

  QVERIFY(loadViewSession(settings, paths.at(0)).isEmpty());
  QVERIFY(loadViewSession(settings, paths.at(1)).isEmpty());
  for (const QString &path : recent)
    QCOMPARE(loadViewSession(settings, path), session);
}

void tst_WorkspaceDockDocuments::emptySessionOpensNothing()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QCOMPARE(f.docs.restoreSession({}), 0);
  QCOMPARE(f.tabs->count(), 1);
}

// ---- W4：预览页进中央标签（docs/planning/VIEW_DOCUMENT_TABS_W4_PLAN.md §4.1）----

void tst_WorkspaceDockDocuments::adoptDocumentActivatesAndClosesOnce()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QPointer<QWidget> content = new QLabel(QStringLiteral("A1"));
  QSignalSpy closed(&f.docs, &WorkspaceDockDocuments::documentClosed);

  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:ast-1"), content, QStringLiteral("A1 · IL1315")));
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->tabText(1), QStringLiteral("A1 · IL1315"));
  QCOMPARE(f.tabs->tabData(1).toMap().value(QStringLiteral("document")).toString(),
           QStringLiteral("preview:ast-1"));
  QVERIFY(f.stack->currentWidget() == content);
  QVERIFY(f.docs.isDocumentOpen(QStringLiteral("preview:ast-1")));
  QVERIFY(f.docs.isDocumentVisible(QStringLiteral("preview:ast-1")));
  QCOMPARE(f.page, QStringLiteral("data")); // 预览文档属于数据页：从数据页激活不换页

  f.tabs->setCurrentIndex(0);
  QVERIFY(!f.docs.isDocumentVisible(QStringLiteral("preview:ast-1")));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:ast-1"), content, QStringLiteral("ignored")));
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(f.tabs->currentIndex(), 1);
  QCOMPARE(f.tabs->tabText(1), QStringLiteral("A1 · IL1315")); // 重开不改标题

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 1)));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QVERIFY(content.isNull());
  QVERIFY(!f.docs.isDocumentOpen(QStringLiteral("preview:ast-1")));
  QCOMPARE(closed.count(), 1);
  QCOMPARE(closed.first().at(0).toString(), QStringLiteral("preview:ast-1"));
}

void tst_WorkspaceDockDocuments::mayCloseVetoKeepsTab()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto host = blankHost(&f.page);
  QStringList asked;
  host.mayClose = [&asked](const QString &id) {
    asked << id;
    return id != QLatin1String("preview:keep");
  };
  f.docs.setHost(host);
  QPointer<QWidget> kept = new QLabel(QStringLiteral("kept"));
  QPointer<QWidget> dropped = new QLabel(QStringLiteral("dropped"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:keep"), kept, QStringLiteral("keep")));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:drop"), dropped, QStringLiteral("drop")));

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 1)));
  QCOMPARE(f.tabs->count(), 3);
  QVERIFY(!kept.isNull());
  QVERIFY(f.docs.isDocumentOpen(QStringLiteral("preview:keep")));

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 2)));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QCOMPARE(f.tabs->count(), 2);
  QVERIFY(dropped.isNull());
  QCOMPARE(asked, (QStringList{QStringLiteral("preview:keep"), QStringLiteral("preview:drop")}));
}

void tst_WorkspaceDockDocuments::openDocumentFallsBackToHostOpener()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto host = blankHost(&f.page);
  host.openDocument = [&f](const QString &id) -> bool {
    if (id == QLatin1String("nobody"))
      return false;
    return f.docs.adoptDocument(id, new QLabel(id), id);
  };
  f.docs.setHost(host);
  QSignalSpy failed(&f.docs, &WorkspaceDockDocuments::openFailed);

  QVERIFY(f.docs.openDocument(QStringLiteral("preview:ast-9")));
  QCOMPARE(f.tabs->count(), 2);
  QCOMPARE(failed.count(), 0);
  QVERIFY(!f.docs.openDocument(QStringLiteral("nobody"))); // 宿主也开不了：如实失败
  QCOMPARE(failed.count(), 1);
  QCOMPARE(failed.first().at(0).toString(), QStringLiteral("nobody"));
}

void tst_WorkspaceDockDocuments::restoreSessionUsesHostOpener()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto host = blankHost(&f.page);
  QStringList opened;
  host.openDocument = [&](const QString &id) -> bool {
    opened << id;
    if (id == QLatin1String("ghost"))
      return false;
    return f.docs.adoptDocument(id, new QLabel(id), id);
  };
  f.docs.setHost(host);
  const QVariantList session{QVariantMap{{QStringLiteral("id"), QStringLiteral("preview:ast-1")},
                                         {QStringLiteral("active"), true}},
                             QVariantMap{{QStringLiteral("id"), QStringLiteral("ghost")},
                                         {QStringLiteral("active"), false}}};

  QCOMPARE(f.docs.restoreSession(session), 1); // ghost：宿主也开不了，跳过
  QCOMPARE(opened, (QStringList{QStringLiteral("preview:ast-1"), QStringLiteral("ghost")}));
  QCOMPARE(f.tabs->currentIndex(), 1);
  QCOMPARE(f.tabs->tabText(1), QStringLiteral("preview:ast-1"));
}

void tst_WorkspaceDockDocuments::renameAndVisibilityQueries()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QPointer<QWidget> content = new QLabel(QStringLiteral("c"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:ast-1"), content, QStringLiteral("old")));

  f.docs.renameDocument(QStringLiteral("preview:ast-1"), QStringLiteral("A1 · GR"));
  QCOMPARE(f.tabs->tabText(1), QStringLiteral("A1 · GR"));
  QCOMPARE(f.tabs->tabToolTip(1), QStringLiteral("A1 · GR"));
  f.docs.renameDocument(QStringLiteral("preview:missing"), QStringLiteral("x")); // 未知标识：无事
  QCOMPARE(f.tabs->tabText(1), QStringLiteral("A1 · GR"));

  QCOMPARE(f.docs.currentSurface(), QString()); // 当前是文档，不是面
  QCOMPARE(f.docs.count(), 2);
  f.tabs->setCurrentIndex(0);
  QCOMPARE(f.docs.currentSurface(), QStringLiteral("data"));
}

void tst_WorkspaceDockDocuments::unownedDocumentIsHiddenNotDeleted()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QPointer<QWidget> page = new QLabel(QStringLiteral("graph"));
  QSignalSpy closed(&f.docs, &WorkspaceDockDocuments::documentClosed);
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:graph"), page,
                               QStringLiteral("资料图谱"), false));

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabCloseRequested", Q_ARG(int, 1)));
  QVERIFY(!page.isNull()); // 工作区页不归文档类所有
  QVERIFY(f.stack->indexOf(page) < 0);
  QVERIFY(page->isHidden());
  QVERIFY(!f.docs.isDocumentOpen(QStringLiteral("preview:graph")));
  QCOMPARE(closed.count(), 1);
}

void tst_WorkspaceDockDocuments::previewDocumentActivationSwitchesToDataPage()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QPointer<QWidget> content = new QLabel(QStringLiteral("preview"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:ast-1"), content, QStringLiteral("A1")));
  QCOMPARE(f.page, QStringLiteral("data"));

  f.page = QStringLiteral("correlation");
  f.tabs->setCurrentIndex(0);
  QCOMPARE(f.page, QStringLiteral("data"));
  f.page = QStringLiteral("compose");
  f.tabs->setCurrentIndex(1);
  QCOMPARE(f.page, QStringLiteral("data")); // 预览文档属于数据管理页
  QCOMPARE(f.tabs->currentIndex(), 1);
}

void tst_WorkspaceDockDocuments::documentNamesFollowTabOrder()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), new QLabel(QStringLiteral("a")), QStringLiteral("A")));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:b"), new QLabel(QStringLiteral("b")), QStringLiteral("B")));

  QCOMPARE(f.docs.documentNames(), (QStringList{QStringLiteral("preview:a"), QStringLiteral("preview:b")}));
  QCOMPARE(f.docs.currentDocumentId(), QStringLiteral("preview:b"));
  QWidget *b = f.stack->currentWidget();
  QCOMPARE(f.docs.currentDocumentContent(), b);
  f.tabs->setCurrentIndex(0);
  QCOMPARE(f.docs.currentDocumentId(), QString());
  QVERIFY(f.docs.currentDocumentContent() == nullptr);
}

void tst_WorkspaceDockDocuments::closeDocumentHonorsVetoAndRemoves()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto host = blankHost(&f.page);
  host.mayClose = [](const QString &id) { return id != QLatin1String("preview:keep"); };
  f.docs.setHost(host);
  QPointer<QWidget> kept = new QLabel(QStringLiteral("kept"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:keep"), kept, QStringLiteral("keep")));

  QVERIFY(!f.docs.closeDocument(QStringLiteral("preview:keep"), true)); // 询问被否决：保留
  QVERIFY(!kept.isNull());
  QVERIFY(!f.docs.closeDocument(QStringLiteral("preview:ghost"), true)); // 没有这个文档
  QVERIFY(f.docs.closeDocument(QStringLiteral("preview:keep"), false));  // 不问（工程收尾）
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QVERIFY(kept.isNull());
  QCOMPARE(f.tabs->count(), 1);
}

void tst_WorkspaceDockDocuments::currentChangedReportsDocumentIds()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  QSignalSpy changed(&f.docs, &WorkspaceDockDocuments::currentChanged);
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), new QLabel(QStringLiteral("a")), QStringLiteral("A")));
  QCOMPARE(changed.count(), 1);
  QCOMPARE(changed.last().at(0).toString(), QStringLiteral("preview:a"));
  f.tabs->setCurrentIndex(0);
  QCOMPARE(changed.count(), 2);
  QCOMPARE(changed.last().at(0).toString(), QString());
}

void tst_WorkspaceDockDocuments::clickingCurrentDocumentTabReshowsIt()
{
  Fixture f;
  f.stack->addWidget(new QLabel(QStringLiteral("map"))); // 堆叠面板里另有一页
  f.addSurface(QStringLiteral("data"));
  QPointer<QWidget> content = new QLabel(QStringLiteral("doc"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), content, QStringLiteral("A")));
  QCOMPARE(f.stack->currentWidget(), content.data());

  f.stack->setCurrentIndex(0); // 别处把堆叠面板拨到了地图（如 requestShowOnMainCanvas）
  QVERIFY(f.stack->currentWidget() != content.data());
  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabBarClicked", Q_ARG(int, 1)));
  QCOMPARE(f.stack->currentWidget(), content.data()); // 重点击当前标签：画面跟回标签
}

void tst_WorkspaceDockDocuments::documentStateTracksLifetimeAndVisibility()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto *content = new QWidget;
  auto *descendant = new QLabel(QStringLiteral("child"), content);
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), content, QStringLiteral("A"), false));
  f.window.show();
  QVERIFY(QTest::qWaitForWindowExposed(&f.window));

  const auto exact = WorkspaceDockDocuments::stateFor(content);
  const auto child = WorkspaceDockDocuments::stateFor(descendant);
  QVERIFY(exact.open);
  QVERIFY(exact.visible);
  QVERIFY(exact.generation > 0);
  QCOMPARE(child.open, exact.open);
  QCOMPARE(child.visible, exact.visible);
  QCOMPARE(child.generation, exact.generation);

  f.tabs->setCurrentIndex(0);
  const auto hidden = WorkspaceDockDocuments::stateFor(content);
  QVERIFY(hidden.open);
  QVERIFY(!hidden.visible);
  QCOMPARE(hidden.generation, exact.generation);

  f.docs.release(1, false);
  f.tabs->removeTab(1);
  const auto released = WorkspaceDockDocuments::stateFor(content);
  QVERIFY(!released.open);
  QVERIFY(!released.visible);
  QCOMPARE(released.generation, exact.generation);

  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), content, QStringLiteral("A"), false));
  const auto reopened = WorkspaceDockDocuments::stateFor(content);
  QVERIFY(reopened.open);
  QVERIFY(reopened.visible);
  QVERIFY(reopened.generation > exact.generation);

  QLabel native;
  native.show();
  QVERIFY(QTest::qWaitForWindowExposed(&native));
  const auto fallback = WorkspaceDockDocuments::stateFor(&native);
  QVERIFY(!fallback.open);
  QVERIFY(fallback.visible);
  QCOMPARE(fallback.generation, quint64(0));
}

void tst_WorkspaceDockDocuments::sameCurrentTabRoutesAfterStartup()
{
  Fixture f;
  f.addSurface(QStringLiteral("data"));
  auto *content = new QLabel(QStringLiteral("preview"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), content, QStringLiteral("A")));
  auto *other = new QLabel(QStringLiteral("other"));
  f.stack->addWidget(other);
  f.stack->setCurrentWidget(other);
  f.page = QStringLiteral("startup");
  QSignalSpy activated(&f.docs, &WorkspaceDockDocuments::documentUserActivated);

  QVERIFY(QMetaObject::invokeMethod(f.tabs, "tabBarClicked", Q_ARG(int, 1)));
  QCOMPARE(f.page, QStringLiteral("data"));
  QCOMPARE(f.stack->currentWidget(), content);
  QCOMPARE(activated.count(), 1);
  QCOMPARE(activated.first().at(0).toString(), QStringLiteral("preview:a"));
}

void tst_WorkspaceDockDocuments::activePreviewCloseFallbackPreservesDataPage()
{
  Fixture f;
  const QSignalBlocker blocker(f.tabs);
  const int surface = f.tabs->addTab(QStringLiteral("map"));
  f.tabs->setTabData(surface, QVariantMap{{QStringLiteral("surface"), QStringLiteral("compose")},
                                         {QStringLiteral("page"), QStringLiteral("compose")}});
  auto *map = new QLabel(QStringLiteral("map"));
  f.stack->addWidget(map);
  auto host = blankHost(&f.page);
  host.showPage = [&f, map](const QString &id) {
    f.page = id;
    if (id == QLatin1String("compose")) f.stack->setCurrentWidget(map);
  };
  f.docs.setHost(host);
  auto *content = new QLabel(QStringLiteral("preview"));
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), content, QStringLiteral("A")));
  QCOMPARE(f.page, QStringLiteral("data"));
  QSignalSpy changed(&f.docs, &WorkspaceDockDocuments::currentChanged);

  QVERIFY(f.docs.closeDocument(QStringLiteral("preview:a"), false));
  QCOMPARE(f.tabs->currentIndex(), surface);
  QCOMPARE(f.page, QStringLiteral("data"));
  QCOMPARE(f.stack->currentWidget(), map);
  QVERIFY(!changed.isEmpty());
  QCOMPARE(changed.last().at(0).toString(), QString());
}

void tst_WorkspaceDockDocuments::lastTabCloseEmitsEmptyDocumentId()
{
  Fixture f;
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), new QLabel(QStringLiteral("preview")),
                               QStringLiteral("A")));
  QSignalSpy changed(&f.docs, &WorkspaceDockDocuments::currentChanged);
  QVERIFY(f.docs.closeDocument(QStringLiteral("preview:a"), false));
  QCOMPARE(f.tabs->count(), 0);
  QCOMPARE(f.page, QStringLiteral("startup"));
  QVERIFY(!changed.isEmpty());
  QCOMPARE(changed.last().at(0).toString(), QString());
}

void tst_WorkspaceDockDocuments::sessionCapKeepsActiveAndOrder()
{
  Fixture f;
  for (int index = 0; index < 10; ++index) {
    const QString id = QStringLiteral("free%1").arg(index);
    f.docs.registerDocument(id, [id] { return new QLabel(id); });
    QVERIFY(f.docs.openDocument(id));
  }
  const QVariantList session = f.docs.saveSession();
  QCOMPARE(session.size(), 8);
  QStringList ids;
  for (const QVariant &entry : session)
    ids << entry.toMap().value(QStringLiteral("id")).toString();
  QCOMPARE(ids, (QStringList{QStringLiteral("free0"), QStringLiteral("free1"),
                            QStringLiteral("free2"), QStringLiteral("free3"),
                            QStringLiteral("free4"), QStringLiteral("free5"),
                            QStringLiteral("free6"), QStringLiteral("free9")}));
  QVERIFY(session.last().toMap().value(QStringLiteral("active")).toBool());
}

void tst_WorkspaceDockDocuments::restoreSessionFiltersBeforeCap()
{
  Fixture f;
  auto host = blankHost(&f.page);
  QStringList opened;
  host.canOpenDocument = [](const QString &id) {
    return id.startsWith(QStringLiteral("preview:ok"));
  };
  host.openDocument = [&f, &opened](const QString &id) {
    opened << id;
    return f.docs.adoptDocument(id, new QLabel(id), id);
  };
  f.docs.setHost(host);
  QVariantList session;
  for (int index = 0; index < 10; ++index) {
    session.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("preview:ok%1").arg(index)},
                               {QStringLiteral("active"), index == 9}});
    if (index == 2)
      session.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("preview:stale")},
                                 {QStringLiteral("active"), false}});
    if (index == 4)
      session.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("preview:ok1")},
                                 {QStringLiteral("active"), false}});
  }

  QCOMPARE(f.docs.restoreSession(session), 8);
  const QStringList expected{QStringLiteral("preview:ok0"), QStringLiteral("preview:ok1"),
                             QStringLiteral("preview:ok2"), QStringLiteral("preview:ok3"),
                             QStringLiteral("preview:ok4"), QStringLiteral("preview:ok5"),
                             QStringLiteral("preview:ok6"), QStringLiteral("preview:ok9")};
  QCOMPARE(opened, expected);
  QCOMPARE(f.docs.documentNames(), expected);
  QCOMPARE(f.docs.currentDocumentId(), QStringLiteral("preview:ok9"));
}

void tst_WorkspaceDockDocuments::documentTitleAndCentralContextMenu()
{
  Fixture f;
  QVERIFY(f.docs.adoptDocument(QStringLiteral("preview:a"), new QLabel(QStringLiteral("preview")),
                               QStringLiteral("A · GR")));
  QCOMPARE(f.docs.documentTitle(QStringLiteral("preview:a")), QStringLiteral("A · GR"));
  QCOMPARE(f.docs.documentTitle(QStringLiteral("preview:missing")), QString());
  QSignalSpy menu(&f.docs, &WorkspaceDockDocuments::documentContextMenuRequested);
  emit f.tabs->customContextMenuRequested(QPoint(2, 2));
  QCOMPARE(menu.count(), 1);
  QCOMPARE(menu.first().at(0).toString(), QStringLiteral("preview:a"));
}

PALEO_QTEST_MAIN(tst_WorkspaceDockDocuments)
#include "tst_workspacedocuments.moc"
