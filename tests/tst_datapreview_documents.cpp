// 层：测试壳
// W4：DataPreviewTabs 接上 WorkspaceDockDocuments 后，预览页是中央标签条上的文档
// （docs/planning/VIEW_DOCUMENT_TABS_W4_PLAN.md §4.2）。不接文档类时保持自带标签条。
#include "../src/ui/datapreview/datapreviewtabs.h"
#include "../src/ui/workspacedockdocuments.h"

#include <QLabel>
#include <QPointer>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QtTest>

namespace {
struct Fixture {
  QTabBar tabs;
  QStackedWidget stack;
  QString page = QStringLiteral("data");
  WorkspaceDockDocuments::Host host{
      [this] { return page; },
      [this](const QString &id) { page = id; },
      [this] { page = QStringLiteral("startup"); }};
  WorkspaceDockDocuments docs{&tabs, &stack, host};
  DataPreviewTabs preview;
  Fixture() {
    tabs.setTabsClosable(true);
    preview.setWorkspaceDocuments(&docs);
  }
  QString documentAt(int index) const {
    return tabs.tabData(index).toMap().value(QStringLiteral("document")).toString();
  }
};
} // namespace

class tst_DataPreviewDocuments final : public QObject {
  Q_OBJECT
private slots:
  void dashboardBecomesCentralDocumentAndCloses();
  void indexApiFollowsDocumentOrder();
  void workspacePageIsHiddenNotDeletedAndReused();
  void mayCloseDocumentAnswerForMissingAndWorkspacePages();
  void openDocumentByIdReopensKnownKeys();
  void standaloneModeKeepsInnerTabs();
};

void tst_DataPreviewDocuments::dashboardBecomesCentralDocumentAndCloses()
{
  Fixture f;
  QSignalSpy closed(&f.docs, &WorkspaceDockDocuments::documentClosed);
  f.preview.openProjectDashboard();

  QCOMPARE(f.tabs.count(), 1);
  QCOMPARE(f.tabs.tabText(0), QStringLiteral("工区看板"));
  QCOMPARE(f.documentAt(0), QStringLiteral("preview:project_dashboard"));
  QWidget *page = f.stack.currentWidget();
  QVERIFY(page);
  QCOMPARE(f.preview.tabCount(), 1);
  QCOMPARE(f.preview.currentAssetKey(), QStringLiteral("project_dashboard"));
  QVERIFY(f.docs.isDocumentVisible(QStringLiteral("preview:project_dashboard")));

  QPointer<QWidget> guard(page);
  QVERIFY(QMetaObject::invokeMethod(&f.tabs, "tabCloseRequested", Q_ARG(int, 0)));
  QVERIFY(guard.isNull()); // 资料页归中央区所有：关闭即销毁
  QCOMPARE(closed.count(), 1);
  QCOMPARE(f.tabs.count(), 0);
  QCOMPARE(f.preview.tabCount(), 0);
  QCOMPARE(f.preview.currentAssetKey(), QString());
  QCOMPARE(f.page, QStringLiteral("startup"));

  f.preview.openProjectDashboard();
  QCOMPARE(f.tabs.count(), 1); // 重开得新页：旧页已销毁（地址可能被复用，不比裸指针）
  QVERIFY(guard.isNull());
  QVERIFY(f.stack.currentWidget());
  QCOMPARE(f.preview.currentAssetKey(), QStringLiteral("project_dashboard"));
}

void tst_DataPreviewDocuments::indexApiFollowsDocumentOrder()
{
  Fixture f;
  f.preview.openProjectDashboard();
  f.preview.openWorkspace(new QLabel(QStringLiteral("graph")), QStringLiteral("资料图谱"));

  QCOMPARE(f.tabs.count(), 2);
  QCOMPARE(f.preview.tabCount(), 2);
  QCOMPARE(f.preview.assetIdAt(0), QStringLiteral("project_dashboard"));
  QCOMPARE(f.preview.assetIdAt(1), QStringLiteral("graph"));
  QCOMPARE(f.preview.assetIdAt(2), QString());
  QCOMPARE(f.preview.versionIdAt(0), QString());

  f.tabs.setCurrentIndex(0);
  QCOMPARE(f.preview.currentAssetKey(), QStringLiteral("project_dashboard"));
  f.preview.openProjectDashboard(); // 已有文档：只激活
  QCOMPARE(f.tabs.count(), 2);
  QCOMPARE(f.tabs.currentIndex(), 0);
}

void tst_DataPreviewDocuments::workspacePageIsHiddenNotDeletedAndReused()
{
  Fixture f;
  QPointer<QWidget> graph = new QLabel(QStringLiteral("graph"));
  f.preview.openWorkspace(graph, QStringLiteral("资料图谱"));
  QCOMPARE(f.documentAt(0), QStringLiteral("preview:graph"));
  QVERIFY(f.stack.currentWidget() == graph);

  QVERIFY(QMetaObject::invokeMethod(&f.tabs, "tabCloseRequested", Q_ARG(int, 0)));
  QVERIFY(!graph.isNull()); // 工作区页不归文档类所有
  QVERIFY(graph->isHidden());
  QVERIFY(graph->parentWidget() == &f.preview);
  QCOMPARE(f.tabs.count(), 0);

  f.preview.openWorkspace(graph, QStringLiteral("资料图谱"));
  QCOMPARE(f.tabs.count(), 1);
  QVERIFY(f.stack.currentWidget() == graph);
}

void tst_DataPreviewDocuments::mayCloseDocumentAnswerForMissingAndWorkspacePages()
{
  Fixture f;
  QVERIFY(f.preview.mayCloseDocument(QStringLiteral("preview:nobody")));
  f.preview.openWorkspace(new QLabel(QStringLiteral("graph")), QStringLiteral("资料图谱"));
  QVERIFY(f.preview.mayCloseDocument(QStringLiteral("preview:graph"))); // 没有 TOP 编辑可问
}

void tst_DataPreviewDocuments::openDocumentByIdReopensKnownKeys()
{
  Fixture f;
  QVERIFY(f.preview.openDocumentById(QStringLiteral("preview:project_dashboard")));
  QCOMPARE(f.tabs.count(), 1);
  QVERIFY(!f.preview.openDocumentById(QStringLiteral("preview:graph"))); // 没有可重开的页
  QVERIFY(!f.preview.openDocumentById(QStringLiteral("seismicSectionDock"))); // 不是预览文档
  QVERIFY(!f.preview.openDocumentById(QStringLiteral("preview:ast-1"))); // 没有目录：开不了
  QCOMPARE(f.tabs.count(), 1);
}

void tst_DataPreviewDocuments::standaloneModeKeepsInnerTabs()
{
  DataPreviewTabs preview;
  preview.openProjectDashboard();
  auto *inner = preview.findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs"));
  QVERIFY(inner);
  QCOMPARE(inner->count(), 1);
  QCOMPARE(preview.tabCount(), 1);
  QCOMPARE(preview.assetIdAt(0), QStringLiteral("project_dashboard"));
  QCOMPARE(preview.currentAssetKey(), QStringLiteral("project_dashboard"));
}

QTEST_MAIN(tst_DataPreviewDocuments)
#include "tst_datapreview_documents.moc"
