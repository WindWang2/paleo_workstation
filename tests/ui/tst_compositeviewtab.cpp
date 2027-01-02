// 层：测试壳
#include <QtTest>

#include "../../src/linkage/viewlinkagehub.h"
#include "../../src/services/workspace/viewdescriptor.h"
#include "../../src/ui/docking/dockhost.h"
#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/workspace/dragsplitoverlay.h"
#include "../../src/ui/workspace/workspacefloatingwindow.h"
#include "../../src/ui/workspace/workspacelayoutpresets.h"
#include "../../src/ui/workspacedockdocuments.h"
#include "../../src/ui/workspacedockdocuments_session.h"

#include <QDataStream>
#include <QIODevice>
#include <QLabel>
#include <QPointer>
#include <QSettings>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QTemporaryFile>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

using namespace paleo::workspace;

namespace {
class FakeDirtyView final : public QWidget, public IPaleoView {
public:
  explicit FakeDirtyView(QString id, QWidget *parent = nullptr)
      : QWidget(parent), m_id(std::move(id)) {}
  bool allowClose = false;
  int mayCloseCalls = 0;
  QString viewInstanceId() const override { return m_id; }
  QString viewTypeId() const override { return QString::fromLatin1(ViewTypeIds::kWellComposite); }
  QWidget *widget() const override { return const_cast<FakeDirtyView *>(this); }
  DataItemRef primaryItem() const override { return {}; }
  paleo::VoidResult bindPrimary(const DataItemRef &) override { return paleo::VoidResult::ok({}); }
  QList<DataItemRef> boundItems() const override { return {}; }
  QString title() const override { return m_id; }
  bool isDirty() const override { return !allowClose; }
  bool mayClose() override {
    ++mayCloseCalls;
    return allowClose;
  }
  LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(LinkageChannel ch) override { m_channel = ch; }
  QVariantMap saveViewState() const override { return {}; }
  paleo::VoidResult restoreViewState(const QVariantMap &) override { return paleo::VoidResult::ok({}); }

private:
  QString m_id;
  LinkageChannel m_channel = LinkageChannel::A;
};
} // namespace

// 原 tst_compositeviewtab 保留测试注册名（#965），覆盖统一原生 DockHost + IPaleoView 契约。
class TstCompositeViewTab : public QObject {
  Q_OBJECT
private slots:
  void testDragSplitOverlayHitTestAndThemes() {
    const QRect box(0, 0, 1000, 800);
    QCOMPARE(DragSplitOverlay::hitTest(box, QPoint(500, 400)), DragSplitOverlay::DropZone::CenterOverlay);
    QCOMPARE(DragSplitOverlay::hitTest(box, QPoint(50, 400)), DragSplitOverlay::DropZone::SplitLeft);
    QCOMPARE(DragSplitOverlay::hitTest(box, QPoint(950, 400)), DragSplitOverlay::DropZone::SplitRight);
    QCOMPARE(DragSplitOverlay::hitTest(box, QPoint(500, 50)), DragSplitOverlay::DropZone::SplitTop);
    QCOMPARE(DragSplitOverlay::hitTest(box, QPoint(500, 750)), DragSplitOverlay::DropZone::SplitBottom);
    QCOMPARE(DragSplitOverlay::hitTest(box, QPoint(-10, 400)), DragSplitOverlay::DropZone::None);

    QWidget parent;
    parent.resize(400, 300);
    DragSplitOverlay overlay(&parent);
    overlay.setPreview(DragSplitOverlay::DropZone::SplitRight, true, QStringLiteral("向右拆分打开"));
    QVERIFY(!overlay.isHidden());
    PaleoTheme::applyTheme(PaleoTheme::Theme::Dark);
    overlay.repaint();
    PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
    overlay.clearPreview();
    QVERIFY(overlay.isHidden());
  }

  void testComposite2x2AreaBudgetMaximizeAndNarrowDegrade() {
    QWidget root;
    root.resize(1200, 778);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new paleo::docking::DockHost(&root);
    auto *lay = new QVBoxLayout(&root);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(dockHost, 1);

    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);

    const auto left = ViewLayoutNode::makeSplit(
        Qt::Vertical, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A),
        ViewLayoutNode::makeLeaf(QStringLiteral("p-sec"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::A));
    const auto right = ViewLayoutNode::makeSplit(
        Qt::Vertical, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-3d"), QString::fromLatin1(ViewTypeIds::kSeismic3D), {}, LinkageChannel::A),
        ViewLayoutNode::makeLeaf(QStringLiteral("p-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::A));
    const auto tree = ViewLayoutNode::makeSplit(Qt::Horizontal, 0.5, left, right);

    QHash<QString, QString> leafToDoc;
    for (const QString &id : tree.leafInstanceIds()) {
      QVERIFY(docs.adoptDocument(id, new QLabel(id), id, true));
      leafToDoc.insert(id, id);
    }
    QVERIFY(WorkspaceLayoutPresets::applyLayoutTreeForDocs(&docs, tree, leafToDoc));
    root.show();
    QTest::qWait(40);

    for (const QString &id : tree.leafInstanceIds()) {
      QWidget *content = docs.documentContent(id);
      QVERIFY(content != nullptr);
      QVERIFY2(content->width() >= 400 && content->height() >= 300,
               qPrintable(QStringLiteral("pane %1 size %2x%3 below 400x300")
                              .arg(id).arg(content->width()).arg(content->height())));
    }

    docs.setDocumentDirty(QStringLiteral("p-sec"), true);
    QVERIFY(docs.isDocumentDirty(QStringLiteral("p-sec")));

    QVERIFY(dockHost->toggleMaximizeGroup(QStringLiteral("p-sec")));
    QVERIFY(dockHost->isGroupMaximized());
    QVERIFY(dockHost->toggleMaximizeGroup(QStringLiteral("p-sec")));
    QVERIFY(!dockHost->isGroupMaximized());
    QCOMPARE(dockHost->viewIds().size(), 4);

    // Non-owned view returns to homeParent on close instead of becoming an orphan top-level window.
    QWidget homeOwner;
    auto *unowned = new QLabel(QStringLiteral("unowned"), &homeOwner);
    QVERIFY(docs.adoptDocument(QStringLiteral("p-home"), unowned, QStringLiteral("Home"), false));
    QVERIFY(docs.closeDocument(QStringLiteral("p-home"), false));
    QCOMPARE(unowned->parentWidget(), &homeOwner);
    QVERIFY(unowned->isHidden());
  }

  void testDetachAndFloatingWindowReattach() {
    QWidget hostWin;
    QTabBar tabs(&hostWin);
    QStackedWidget stack(&hostWin);
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("data"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments docs(&tabs, &stack, host);

    auto *content = new QLabel(QStringLiteral("detached-body"), &hostWin);
    QVERIFY(docs.adoptDocument(QStringLiteral("native:demo"), content, QStringLiteral("演示视图"), true));

    QWidget *detached = nullptr;
    QString title;
    QVERIFY(docs.detachDocument(QStringLiteral("native:demo"), &detached, &title));
    QCOMPARE(detached, content);
    QCOMPARE(title, QStringLiteral("演示视图"));
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("native:demo")));

    WorkspaceFloatingWindow floating(QStringLiteral("native:demo"), title, detached, LinkageChannel::A);
    QWidget *returned = nullptr;
    QObject::connect(&floating, &WorkspaceFloatingWindow::reattachRequested,
                     &floating, [&](const QString &id, QWidget *w, const QString &t) {
                       returned = w;
                       docs.adoptDocument(id, w, t, true);
                     });
    floating.reattachButton()->click();
    QCOMPARE(returned, content);
    QVERIFY(docs.isDocumentOpen(QStringLiteral("native:demo")));
  }

  void testHeterogeneousPanesChannelIsolationWithHub() {
    QWidget root;
    root.resize(1200, 720);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new paleo::docking::DockHost(&root);
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("predict"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, host);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);

    const auto tree = ViewLayoutNode::makeSplit(
        Qt::Horizontal, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A),
        ViewLayoutNode::makeSplit(
            Qt::Vertical, 0.5,
            ViewLayoutNode::makeLeaf(QStringLiteral("p-sec"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::B),
            ViewLayoutNode::makeLeaf(QStringLiteral("p-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::None)));

    QHash<QString, QString> leafToDoc;
    ViewLinkageHub hub;
    QHash<QString, int> hits;
    const auto caps = ViewCapability::SupportsCursorSync;
    for (const QString &id : tree.leafInstanceIds()) {
      auto *view = new FakeDirtyView(id);
      const auto ch = tree.findLeaf(id)->linkageChannel;
      view->setLinkageChannel(ch);
      QVERIFY(docs.adoptDocument(id, view, id, true));
      leafToDoc.insert(id, id);
      QVERIFY(hub.registerView(id, ch, caps, [&, id](const ViewLinkageEvent &) { ++hits[id]; }));
    }
    QVERIFY(WorkspaceLayoutPresets::applyLayoutTreeForDocs(&docs, tree, leafToDoc));

    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SpatialCursor;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("p-map");
    QCOMPARE(hub.publish(ev), 0);
    QCOMPARE(hits.value(QStringLiteral("p-sec")), 0);
    QCOMPARE(hits.value(QStringLiteral("p-well")), 0);

    hub.setViewChannel(QStringLiteral("p-sec"), LinkageChannel::A);
    QCOMPARE(hub.publish(ev), 1);
    QCOMPARE(hits.value(QStringLiteral("p-sec")), 1);
    QCOMPARE(hits.value(QStringLiteral("p-well")), 0);

    QWidget *detached = nullptr;
    QString title;
    QVERIFY(docs.detachDocument(QStringLiteral("p-sec"), &detached, &title));
    QVERIFY(docs.adoptDocument(QStringLiteral("p-sec"), detached, title, true));
    QCOMPARE(hub.viewChannel(QStringLiteral("p-sec")), LinkageChannel::A);
    QCOMPARE(hub.viewChannel(QStringLiteral("p-well")), LinkageChannel::None);
  }

  void paneAndTabCloseGuardBlocksUnsavedEdits() {
    QWidget hostWin;
    QTabBar tabs(&hostWin);
    QStackedWidget stack(&hostWin);
    auto *dockHost = new paleo::docking::DockHost(&hostWin);
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("predict"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments docs(&tabs, &stack, host);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    host.mayClose = [&docs](const QString &id) {
      auto *view = dynamic_cast<IPaleoView *>(docs.documentContent(id));
      return !view || view->mayClose();
    };
    docs.setHost(host);

    auto *dirtyView = new FakeDirtyView(QStringLiteral("p-dirty"));
    QVERIFY(docs.adoptDocument(QStringLiteral("p-dirty"), dirtyView, QStringLiteral("Dirty"), true));
    QVERIFY(docs.adoptDocument(QStringLiteral("p-clean"), new QLabel(QStringLiteral("Clean")), QStringLiteral("Clean"), true));

    QVERIFY(!docs.closeDocument(QStringLiteral("p-dirty"), true));
    QVERIFY(docs.isDocumentOpen(QStringLiteral("p-dirty")));
    QVERIFY(dirtyView->mayCloseCalls >= 1);

    dirtyView->allowClose = true;
    QVERIFY(docs.closeDocument(QStringLiteral("p-dirty"), true));
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("p-dirty")));
    QVERIFY(docs.isDocumentOpen(QStringLiteral("p-clean")));
  }

  void testLayoutPersistenceV2SaveRestoreV1CompatAndCorruptFallback() {
    QWidget root;
    root.resize(960, 640);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new paleo::docking::DockHost(&root);
    auto *lay = new QVBoxLayout(&root);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(dockHost, 1);
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    docs.registerSurfaceWidget(QStringLiteral("compose"), new QLabel(QStringLiteral("Map")), QStringLiteral("地图"), false, true);
    docs.registerSurfaceWidget(QStringLiteral("data"), new QLabel(QStringLiteral("Data")), QStringLiteral("数据"), true, true);
    QVERIFY(docs.adoptDocument(QStringLiteral("doc:sec1"), new QLabel(QStringLiteral("S1")), QStringLiteral("剖面1"), true));
    root.show();
    QTest::qWait(30);

    // v2 保存与恢复（含焦点与编码往返）。
    QVERIFY(docs.splitView(QStringLiteral("surface:data"), paleo::docking::DockSide::Right, QStringLiteral("surface:compose")));
    dockHost->activateView(QStringLiteral("doc:sec1"));
    const QByteArray v2 = docs.saveDockLayout();
    QVERIFY(!v2.isEmpty());
    const QString encoded = encodeProjectDockLayout(v2);
    QVERIFY(encoded.startsWith(QStringLiteral("v2:")));
    QCOMPARE(decodeProjectDockLayout(encoded), v2);
    QVERIFY(decodeProjectDockLayout(QStringLiteral("v2:!!!not-base64!!!")).isEmpty());

    docs.redockAllDocuments();
    QVERIFY(docs.restoreDockLayout(v2));
    QTest::qWait(30);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->viewState(QStringLiteral("surface:compose")).open);
    QVERIFY(dockHost->viewState(QStringLiteral("doc:sec1")).visible);

    // 空宿主（模拟工程关闭后 closeAll）不写出非空布局。
    docs.closeAll();
    QVERIFY(dockHost->viewIds().isEmpty());
    QVERIFY(docs.saveDockLayout().isEmpty());
    QVERIFY(docs.activateOpenView(QString(), QStringLiteral("compose")));
    QVERIFY(docs.activateOpenView(QString(), QStringLiteral("data")));
    QVERIFY(docs.adoptDocument(QStringLiteral("doc:sec1"), new QLabel(QStringLiteral("S1")), QStringLiteral("剖面1"), true));

    // 主画布与剖面同组、焦点在剖面：恢复不带焦点字段的 v2（PR-3 载荷）后焦点仍为剖面。
    docs.redockAllDocuments();
    QVERIFY(docs.activateOpenView(QStringLiteral("doc:sec1"), {}));
    QTest::qWait(30);
    QCOMPARE(docs.activeViewId(), QStringLiteral("doc:sec1"));
    QVERIFY(dockHost->viewState(QStringLiteral("surface:compose")).open);
    QVERIFY(!dockHost->viewState(QStringLiteral("surface:compose")).visible);
    const QByteArray withFocus = docs.saveDockLayout();
    QByteArray noFocus;
    {
      QDataStream in(withFocus);
      quint32 magic = 0, version = 0;
      QByteArray ads;
      in >> magic >> version >> ads;
      QDataStream out(&noFocus, QIODevice::WriteOnly);
      out << magic << version << ads;
    }
    QVERIFY(docs.restoreDockLayout(noFocus));
    QTest::qWait(30);
    QVERIFY(dockHost->viewState(QStringLiteral("surface:compose")).open);
    QCOMPARE(docs.activeViewId(), QStringLiteral("doc:sec1"));

    // v1 布局向原生 DockHost v2 兼容迁移。
    QByteArray v1;
    {
      QDataStream out(&v1, QIODevice::WriteOnly);
      out << quint32(0x50444C33u) << quint32(1u) << QStringList{}
          << QStringList{QStringLiteral("doc:sec1")} << QByteArray("<corrupt/>");
    }
    QVERIFY(docs.restoreDockLayout(v1));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("doc:sec1")));

    // 未知版本与损坏 XML 均返回 false，fallback 安全重置到默认布局且不丢主画布。
    QByteArray badVersion;
    {
      QDataStream out(&badVersion, QIODevice::WriteOnly);
      out << quint32(0x50444C33u) << quint32(99u) << QByteArray("<xml/>");
    }
    QVERIFY(!docs.restoreDockLayout(badVersion));
    QVERIFY(!docs.restoreDockLayout(QByteArray("garbage-layout-bytes")));
    QVERIFY(!docs.restoreDockLayoutWithFallback({badVersion, QByteArray("garbage-layout-bytes")}));
    QTest::qWait(30);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->viewState(QStringLiteral("surface:compose")).visible);

    // 全局与工程级 QSettings / .qgz 候选优先级。
    QTemporaryFile ini;
    QVERIFY(ini.open());
    QSettings settings(ini.fileName(), QSettings::IniFormat);
    const QString projPath = QStringLiteral("/tmp/demo/project.qgz");
    const QByteArray globalBytes = QByteArray("global-v2-bytes");
    saveGlobalDockLayout(settings, globalBytes);
    QCOMPARE(loadGlobalDockLayout(settings), globalBytes);
    saveViewDockLayout(settings, projPath, v2, {projPath});
    const QList<QByteArray> cands = candidateDockLayouts(settings, projPath, encodeProjectDockLayout(v1));
    QCOMPARE(cands.size(), 3);
    QCOMPARE(cands.at(0), v2);
    QCOMPARE(cands.at(1), v1);
    QCOMPARE(cands.at(2), globalBytes);
  }

  void testGeologicalLayoutPresetsAndGracefulDegradation() {
    QCOMPARE(WorkspaceLayoutPresets::builtinPresets().size(), 4);
    QCOMPARE(WorkspaceLayoutPresets::normalizePresetId(QStringLiteral("single_map")),
             QString::fromLatin1(WorkspaceLayoutPresetIds::kSingleMap));
    QVERIFY(WorkspaceLayoutPresets::isLayoutPresetId(QStringLiteral("geology_interpret")));
    QVERIFY(!WorkspaceLayoutPresets::isLayoutPresetId(QStringLiteral("unknown_preset")));

    QWidget root;
    root.resize(1200, 800);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new paleo::docking::DockHost(&root);
    auto *lay = new QVBoxLayout(&root);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(dockHost, 1);
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    docs.registerSurfaceWidget(QStringLiteral("compose"), new QLabel(QStringLiteral("Map")), QStringLiteral("地图"), false, true);
    docs.registerSurfaceWidget(QStringLiteral("data"), new QLabel(QStringLiteral("Data")), QStringLiteral("数据"), true, true);
    root.show();
    QTest::qWait(30);

    bool sidebarVis = true;
    bool inspectorVis = true;
    bool bottomVis = true;
    WorkspaceLayoutPresets::ShellControls ctl;
    ctl.setSidebarVisible = [&](bool v) { sidebarVis = v; };
    ctl.setInspectorVisible = [&](bool v) { inspectorVis = v; };
    ctl.setBottomVisible = [&](bool v) { bottomVis = v; };

    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("single_map"), ctl));
    QTest::qWait(20);
    QVERIFY(!sidebarVis);
    QVERIFY(!inspectorVis);
    QVERIFY(!bottomVis);
    QCOMPARE(docs.activeViewId(), QStringLiteral("surface:compose"));

    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("map_data_split"), ctl));
    QVERIFY(sidebarVis);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));

    QVERIFY(docs.closeView(QStringLiteral("surface:data"), true));
    QVERIFY(!dockHost->hasView(QStringLiteral("surface:data")));
    ctl.ensureDataSurface = [&] { docs.activateOpenView(QString(), QStringLiteral("data")); };
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("map_data_split"), ctl));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));

    {
      QWidget legacyRoot;
      auto *lt = new QTabBar(&legacyRoot);
      auto *ls = new QStackedWidget(&legacyRoot);
      auto *lh = new paleo::docking::DockHost(&legacyRoot);
      WorkspaceDockDocuments legacy(lt, ls, hostCb);
      legacy.setDockHost(lh);
      QVERIFY(!legacy.isNativeDockMode());
      int sidebarCalls = 0;
      WorkspaceLayoutPresets::ShellControls legacyCtl;
      legacyCtl.setSidebarVisible = [&](bool) { ++sidebarCalls; };
      QVERIFY(!WorkspaceLayoutPresets::applyPreset(&legacy, QStringLiteral("single_map"), legacyCtl));
      QVERIFY(!WorkspaceLayoutPresets::resetDefaultLayout(&legacy, legacyCtl));
      QCOMPARE(sidebarCalls, 0);
    }

    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("geology_interpret"), ctl));
    QVERIFY(sidebarVis);
    QVERIFY(inspectorVis);
    QCOMPARE(docs.activeViewId(), QStringLiteral("surface:compose"));

    QVERIFY(docs.adoptDocument(QStringLiteral("seismic:inline100"), new QLabel(QStringLiteral("Seis")), QStringLiteral("地震剖面"), true));
    QVERIFY(docs.adoptDocument(QStringLiteral("table:wells"), new QLabel(QStringLiteral("Tbl")), QStringLiteral("井属性表"), true));
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("geology_interpret"), ctl));
    QCOMPARE(docs.activeViewId(), QStringLiteral("seismic:inline100"));

    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("data_analysis"), ctl));
    QCOMPARE(docs.activeViewId(), QStringLiteral("surface:data"));

    QVERIFY(WorkspaceLayoutPresets::resetDefaultLayout(&docs, ctl));
    QVERIFY(sidebarVis);
    QVERIFY(!inspectorVis);
    QCOMPARE(docs.activeViewId(), QStringLiteral("surface:compose"));
  }

  void testCompositeViewTabMigratesToNativeDockHost() {
    ViewLayoutNode tree = ViewLayoutNode::makeSplit(
        Qt::Horizontal,
        0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-map"), QStringLiteral("map2d")),
        ViewLayoutNode::makeSplit(
            Qt::Vertical,
            0.6,
            ViewLayoutNode::makeLeaf(QStringLiteral("p-seis"), QStringLiteral("seismic_section")),
            ViewLayoutNode::makeLeaf(QStringLiteral("p-tbl"), QStringLiteral("data_table"))));
    paleo::docking::DockHost directHost;
    directHost.resize(960, 640);
    const QStringList materialized = WorkspaceLayoutPresets::materializeLayoutTreeToDockHost(
        &directHost, tree, [](const ViewLayoutNode &leaf) {
          return NativeDockLeaf{leaf.viewInstanceId, leaf.viewInstanceId, new QLabel(leaf.viewInstanceId), true};
        });
    QCOMPARE(materialized.size(), 3);
    QVERIFY(directHost.hasView(QStringLiteral("p-map")));
    QVERIFY(directHost.hasView(QStringLiteral("p-seis")));
    QVERIFY(directHost.hasView(QStringLiteral("p-tbl")));
    QPointer<QLabel> dupGuard;
    const QStringList again = WorkspaceLayoutPresets::materializeLayoutTreeToDockHost(
        &directHost, tree, [&](const ViewLayoutNode &leaf) {
          auto *lbl = new QLabel(leaf.viewInstanceId);
          if (leaf.viewInstanceId == QLatin1String("p-seis")) dupGuard = lbl;
          return NativeDockLeaf{leaf.viewInstanceId, leaf.viewInstanceId, lbl, true};
        });
    QVERIFY(again.isEmpty());
    QVERIFY(dupGuard.isNull());
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstCompositeViewTab)
#include "tst_compositeviewtab.moc"
