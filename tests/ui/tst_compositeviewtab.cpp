// 层：测试壳
#include <QtTest>

#include "../../src/linkage/viewlinkagehub.h"
#include "../../src/services/workspace/viewdescriptor.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/workspace/compositeviewtab.h"
#include "../../src/ui/workspace/dragsplitoverlay.h"
#include "../../src/ui/workspace/workspacefloatingwindow.h"
#include "../../src/ui/docking/dockhost.h"
#include "../../src/ui/workspace/workspacelayoutpresets.h"
#include "../../src/ui/workspacedockdocuments.h"
#include "../../src/ui/workspacedockdocuments_session.h"

#include <QDataStream>
#include <QIODevice>
#include <QLabel>
#include <QPointer>
#include <QSettings>
#include <QTemporaryFile>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QWidget>

using namespace paleo::workspace;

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
    CompositeViewTab tab;
    tab.resize(1200, 778);

    const auto left = ViewLayoutNode::makeSplit(
        Qt::Vertical, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A),
        ViewLayoutNode::makeLeaf(QStringLiteral("p-sec"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::A));
    const auto right = ViewLayoutNode::makeSplit(
        Qt::Vertical, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-3d"), QString::fromLatin1(ViewTypeIds::kSeismic3D), {}, LinkageChannel::A),
        ViewLayoutNode::makeLeaf(QStringLiteral("p-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::A));
    const auto root = ViewLayoutNode::makeSplit(Qt::Horizontal, 0.5, left, right);

    auto factory = [](const ViewLayoutNode &leaf, QWidget *parent) -> QWidget * {
      return new QLabel(leaf.viewInstanceId, parent);
    };
    tab.loadLayout(root, factory);
    tab.show();
    QTest::qWait(40);

    QCOMPARE(tab.currentLayout().leafCount(), 4);
    for (const QString &id : tab.currentLayout().leafInstanceIds()) {
      QWidget *content = tab.paneContent(id);
      QVERIFY(content != nullptr);
      QVERIFY2(content->width() >= 400 && content->height() >= 300,
               qPrintable(QStringLiteral("pane %1 size %2x%3 below 400x300")
                              .arg(id).arg(content->width()).arg(content->height())));
    }

    QSignalSpy focusSpy(&tab, &CompositeViewTab::focusedPaneChanged);
    tab.focusPane(QStringLiteral("p-sec"));
    QCOMPARE(tab.focusedPaneId(), QStringLiteral("p-sec"));
    QCOMPARE(focusSpy.count(), 1);

    tab.setPaneDirty(QStringLiteral("p-sec"), true);
    QVERIFY(tab.paneTitle(QStringLiteral("p-sec")).startsWith(QStringLiteral("● ")));

    QSignalSpy chSpy(&tab, &CompositeViewTab::paneChannelChanged);
    tab.setPaneChannel(QStringLiteral("p-sec"), LinkageChannel::B);
    QCOMPARE(chSpy.count(), 1);
    QCOMPARE(tab.currentLayout().findLeaf(QStringLiteral("p-sec"))->linkageChannel, LinkageChannel::B);

    // Maximize and restore.
    tab.toggleMaximizePane(QStringLiteral("p-sec"));
    QVERIFY(tab.isMaximized());
    tab.toggleMaximizePane(QStringLiteral("p-sec"));
    QVERIFY(!tab.isMaximized());
    QCOMPARE(tab.currentLayout().leafCount(), 4);

    // Narrow width degrades losslessly and widens back intact.
    tab.resize(640, 600);
    QTest::qWait(40);
    QVERIFY(tab.isNarrowDegraded());
    QCOMPARE(tab.currentLayout().leafCount(), 4);

    tab.resize(1200, 778);
    QTest::qWait(40);
    QVERIFY(!tab.isNarrowDegraded());
    QCOMPARE(tab.currentLayout().leafCount(), 4);

    // Split, swap, remove.
    const auto extraLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("p-table"), QString::fromLatin1(ViewTypeIds::kTable), {}, LinkageChannel::None);
    QVERIFY(tab.splitPane(QStringLiteral("p-well"), Qt::Horizontal, false, extraLeaf, factory));
    QCOMPARE(tab.currentLayout().leafCount(), 5);
    QVERIFY(tab.swapPanes(QStringLiteral("p-map"), QStringLiteral("p-table")));
    QVERIFY(tab.removePane(QStringLiteral("p-table")));
    QCOMPARE(tab.currentLayout().leafCount(), 4);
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
    QVERIFY(docs.adoptDocument(QStringLiteral("composite:demo"), content, QStringLiteral("演示组合"), true));

    QWidget *detached = nullptr;
    QString title;
    QVERIFY(docs.detachDocument(QStringLiteral("composite:demo"), &detached, &title));
    QCOMPARE(detached, content);
    QCOMPARE(title, QStringLiteral("演示组合"));
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("composite:demo")));

    WorkspaceFloatingWindow floating(QStringLiteral("composite:demo"), title, detached, LinkageChannel::A);
    QWidget *returned = nullptr;
    QObject::connect(&floating, &WorkspaceFloatingWindow::reattachRequested,
                     &floating, [&](const QString &id, QWidget *w, const QString &t) {
                       returned = w;
                       docs.adoptDocument(id, w, t, true);
                     });
    floating.reattachButton()->click();
    QCOMPARE(returned, content);
    QVERIFY(docs.isDocumentOpen(QStringLiteral("composite:demo")));
  }

  void testHeterogeneousPanesChannelIsolationWithHub() {
    CompositeViewTab tab;
    tab.resize(1200, 720);
    const auto root = ViewLayoutNode::makeSplit(
        Qt::Horizontal, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A),
        ViewLayoutNode::makeSplit(
            Qt::Vertical, 0.5,
            ViewLayoutNode::makeLeaf(QStringLiteral("p-sec"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::B),
            ViewLayoutNode::makeLeaf(QStringLiteral("p-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::None)));
    tab.loadLayout(root, [](const ViewLayoutNode &leaf, QWidget *parent) -> QWidget * {
      return new QLabel(leaf.viewInstanceId, parent);
    });

    ViewLinkageHub hub;
    QHash<QString, int> hits;
    const auto caps = ViewCapability::SupportsCursorSync;
    for (const QString &id : tab.currentLayout().leafInstanceIds()) {
      const auto ch = tab.currentLayout().findLeaf(id)->linkageChannel;
      QVERIFY(hub.registerView(id, ch, caps, [&, id](const ViewLinkageEvent &) { ++hits[id]; }));
    }
    QObject::connect(&tab, &CompositeViewTab::paneChannelChanged, &hub,
                     [&hub](const QString &paneId, LinkageChannel ch) {
                       hub.setViewChannel(paneId, ch);
                     });

    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SpatialCursor;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("p-map");
    QCOMPARE(hub.publish(ev), 0);
    QCOMPARE(hits.value(QStringLiteral("p-sec")), 0);
    QCOMPARE(hits.value(QStringLiteral("p-well")), 0);

    // Move seismic pane onto channel A; well pane stays isolated on None.
    tab.setPaneChannel(QStringLiteral("p-sec"), LinkageChannel::A);
    QCOMPARE(hub.publish(ev), 1);
    QCOMPARE(hits.value(QStringLiteral("p-sec")), 1);
    QCOMPARE(hits.value(QStringLiteral("p-well")), 0);

    // Detach and reattach composite tab without losing pane structure or channel.
    QWidget hostWin;
    QTabBar tabs(&hostWin);
    QStackedWidget stack(&hostWin);
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("predict"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments docs(&tabs, &stack, host);
    QVERIFY(docs.adoptDocument(QStringLiteral("composite:iso"), &tab, QStringLiteral("异构联动"), true));
    QWidget *detached = nullptr;
    QString title;
    QVERIFY(docs.detachDocument(QStringLiteral("composite:iso"), &detached, &title));
    QCOMPARE(detached, &tab);
    QVERIFY(docs.adoptDocument(QStringLiteral("composite:iso"), detached, title, true));
    QCOMPARE(tab.currentLayout().leafCount(), 3);
    QCOMPARE(tab.currentLayout().findLeaf(QStringLiteral("p-sec"))->linkageChannel, LinkageChannel::A);
    QCOMPARE(tab.currentLayout().findLeaf(QStringLiteral("p-well"))->linkageChannel, LinkageChannel::None);
    // Avoid double-delete when docs destructs before stack-allocated tab.
    QWidget *reclaimed = nullptr;
    docs.detachDocument(QStringLiteral("composite:iso"), &reclaimed, &title);
    tab.setParent(nullptr);
  }

  void paneAndTabCloseGuardBlocksUnsavedEdits() {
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
      bool mayClose() override { ++mayCloseCalls; return allowClose; }
      LinkageChannel linkageChannel() const override { return LinkageChannel::A; }
      void setLinkageChannel(LinkageChannel) override {}
      QVariantMap saveViewState() const override { return {}; }
      paleo::VoidResult restoreViewState(const QVariantMap &) override { return paleo::VoidResult::ok({}); }
    private:
      QString m_id;
    };

    CompositeViewTab tab;
    tab.resize(1100, 620);
    ViewLayoutNode root = ViewLayoutNode::makeSplit(
        Qt::Horizontal, 0.5,
        ViewLayoutNode::makeLeaf(QStringLiteral("p-dirty"),
                                 QString::fromLatin1(ViewTypeIds::kWellComposite),
                                 DataItemRef{}, LinkageChannel::A),
        ViewLayoutNode::makeLeaf(QStringLiteral("p-clean"),
                                 QString::fromLatin1(ViewTypeIds::kWellSection),
                                 DataItemRef{}, LinkageChannel::A));
    FakeDirtyView *dirtyView = nullptr;
    tab.loadLayout(root, [&](const ViewLayoutNode &leaf, QWidget *parent) -> QWidget * {
      if (leaf.viewInstanceId == QLatin1String("p-dirty")) {
        dirtyView = new FakeDirtyView(leaf.viewInstanceId, parent);
        return dirtyView;
      }
      return new QLabel(leaf.viewInstanceId, parent);
    });
    QVERIFY(dirtyView != nullptr);

    QSignalSpy closedSpy(&tab, &CompositeViewTab::paneClosed);
    auto *closeBtn = tab.findChild<QToolButton *>(QStringLiteral("compositePaneClose.p-dirty"));
    QVERIFY(closeBtn != nullptr);
    closeBtn->click();
    QCOMPARE(tab.currentLayout().leafCount(), 2);
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(!tab.canCloseAllPanes());
    QVERIFY(dirtyView->mayCloseCalls >= 2);

    QWidget hostWin;
    QTabBar tabs(&hostWin);
    QStackedWidget stack(&hostWin);
    WorkspaceDockDocuments::Host host;
    host.currentPage = [] { return QStringLiteral("predict"); };
    host.showPage = [](const QString &) {};
    host.showStartup = [] {};
    WorkspaceDockDocuments docs(&tabs, &stack, host);
    host.mayClose = [&docs](const QString &id) {
      auto *ct = qobject_cast<CompositeViewTab *>(docs.documentContent(id));
      return !ct || ct->canCloseAllPanes();
    };
    docs.setHost(host);
    QVERIFY(docs.adoptDocument(QStringLiteral("composite:guard"), &tab, QStringLiteral("组合保护"), true));
    QCOMPARE(docs.documentContent(QStringLiteral("composite:guard")), &tab);
    QVERIFY(!docs.closeDocument(QStringLiteral("composite:guard"), true));
    QVERIFY(docs.isDocumentOpen(QStringLiteral("composite:guard")));

    bool allowGuard = false;
    int guardCalls = 0;
    tab.setPaneCloseGuard([&](const QString &, QWidget *) {
      ++guardCalls;
      return allowGuard;
    });
    closeBtn->click();
    QCOMPARE(tab.currentLayout().leafCount(), 2);
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(!docs.closeDocument(QStringLiteral("composite:guard"), true));
    QVERIFY(guardCalls >= 2);

    allowGuard = true;
    closeBtn->click();
    QCOMPARE(tab.currentLayout().leafCount(), 1);
    QCOMPARE(closedSpy.count(), 1);
    QCOMPARE(closedSpy.first().first().toString(), QStringLiteral("p-dirty"));

    QWidget *reclaimed = nullptr;
    QString title;
    QVERIFY(docs.detachDocument(QStringLiteral("composite:guard"), &reclaimed, &title));
    tab.setParent(nullptr);
  }

  void testLayoutPersistenceV2SaveRestoreV1CompatAndCorruptFallback() {
    QWidget root;
    root.resize(960, 640);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new paleo::docking::DockHost(&root);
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
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->viewState(QStringLiteral("surface:compose")).visible);

    // 空宿主（模拟工程关闭后 closeAll）不写出非空布局。
    docs.closeAll();
    QVERIFY(dockHost->viewIds().isEmpty());
    QVERIFY(docs.saveDockLayout().isEmpty());
    QVERIFY(docs.activateOpenView(QString(), QStringLiteral("compose")));
    QVERIFY(docs.activateOpenView(QString(), QStringLiteral("data")));
    QVERIFY(docs.adoptDocument(QStringLiteral("doc:sec1"), new QLabel(QStringLiteral("S1")), QStringLiteral("剖面1"), true));

    // 主画布与剖面同组、焦点在剖面：恢复不带焦点字段的 v2（PR-3 载荷）后焦点仍为剖面。
    docs.redockAllDocuments();
    QVERIFY(dockHost->activateView(QStringLiteral("doc:sec1")));
    QTest::qWait(30);
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("doc:sec1"));
    QVERIFY(dockHost->viewState(QStringLiteral("surface:compose")).open);
    QVERIFY(!dockHost->viewState(QStringLiteral("surface:compose")).visible); // 前提：主画布是同组非当前标签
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
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("doc:sec1"));

    // v1 布局向原生 DockHost v2 兼容迁移（即便内嵌 ADS XML 不可用也能按 splitIds/floatingIds 迁移）。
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
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    docs.registerSurfaceWidget(QStringLiteral("compose"), new QLabel(QStringLiteral("Map")), QStringLiteral("地图"), false, true);
    docs.registerSurfaceWidget(QStringLiteral("data"), new QLabel(QStringLiteral("Data")), QStringLiteral("数据"), true, true);

    bool sidebarVis = true;
    bool inspectorVis = true;
    bool bottomVis = true;
    WorkspaceLayoutPresets::ShellControls ctl;
    ctl.setSidebarVisible = [&](bool v) { sidebarVis = v; };
    ctl.setInspectorVisible = [&](bool v) { inspectorVis = v; };
    ctl.setBottomVisible = [&](bool v) { bottomVis = v; };

    // 1) 单图专注：收起冗余侧栏，主地图获焦。
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("single_map"), ctl));
    QVERIFY(!sidebarVis);
    QVERIFY(!inspectorVis);
    QVERIFY(!bottomVis);
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("surface:compose"));

    // 2) 地图 + 数据对照。
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("map_data_split"), ctl));
    QVERIFY(sidebarVis);
    QVERIFY(dockHost->hasView(QStringLiteral("surface:compose")));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));

    // 关闭数据面后应用「地图 + 数据对照」，数据面应被重新挂回。
    QVERIFY(docs.closeView(QStringLiteral("surface:data"), true));
    QVERIFY(!dockHost->hasView(QStringLiteral("surface:data")));
    ctl.ensureDataSurface = [&] { docs.activateOpenView(QString(), QStringLiteral("data")); };
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("map_data_split"), ctl));
    QVERIFY(dockHost->hasView(QStringLiteral("surface:data")));

    // legacy 模式：预设与重置默认布局直接返回 false，不改动侧栏。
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

    // 3) 综合地质解释：无已开解释视图时优雅降级为地图 + 数据分屏，不报错。
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("geology_interpret"), ctl));
    QVERIFY(sidebarVis);
    QVERIFY(inspectorVis);
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("surface:compose"));

    // 打开剖面解释视图与属性表后再次应用综合地质解释。
    QVERIFY(docs.adoptDocument(QStringLiteral("seismic:inline100"), new QLabel(QStringLiteral("Seis")), QStringLiteral("地震剖面"), true));
    QVERIFY(docs.adoptDocument(QStringLiteral("table:wells"), new QLabel(QStringLiteral("Tbl")), QStringLiteral("井属性表"), true));
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("geology_interpret"), ctl));
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("seismic:inline100"));

    // 4) 数据与属性分析：以 surface:data 为主工作区焦点。
    QVERIFY(WorkspaceLayoutPresets::applyPreset(&docs, QStringLiteral("data_analysis"), ctl));
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("surface:data"));

    // 5) 重置默认布局。
    QVERIFY(WorkspaceLayoutPresets::resetDefaultLayout(&docs, ctl));
    QVERIFY(sidebarVis);
    QVERIFY(!inspectorVis);
    QCOMPARE(dockHost->focusedViewId(), QStringLiteral("surface:compose"));
  }

  void testCompositeViewTabMigratesToNativeDockHost() {
    // 1) ViewLayoutNode 树直接物化到原生 DockHost。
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
    // 目标 id 已存在时再次物化：不重复创建，工厂新建的控件被释放。
    QPointer<QLabel> dupGuard;
    const QStringList again = WorkspaceLayoutPresets::materializeLayoutTreeToDockHost(
        &directHost, tree, [&](const ViewLayoutNode &leaf) {
          auto *lbl = new QLabel(leaf.viewInstanceId);
          if (leaf.viewInstanceId == QLatin1String("p-seis")) dupGuard = lbl;
          return NativeDockLeaf{leaf.viewInstanceId, leaf.viewInstanceId, lbl, true};
        });
    QVERIFY(again.isEmpty());
    QVERIFY(dupGuard.isNull());

    // 2) 将已打开的 CompositeViewTab 一键展开/迁移为原生 DockHost 一等公民视图组。
    QWidget root;
    root.resize(960, 640);
    auto *tabs = new QTabBar(&root);
    auto *stack = new QStackedWidget(&root);
    auto *dockHost = new paleo::docking::DockHost(&root);
    WorkspaceDockDocuments::Host hostCb;
    hostCb.currentPage = [] { return QStringLiteral("compose"); };
    hostCb.showPage = [](const QString &) {};
    hostCb.showStartup = [] {};
    WorkspaceDockDocuments docs(tabs, stack, hostCb);
    docs.setDockHost(dockHost);
    docs.setNativeDockMode(true);
    docs.registerSurfaceWidget(QStringLiteral("compose"), new QLabel(QStringLiteral("Map")), QStringLiteral("地图"), false, true);

    auto *comp = new CompositeViewTab();
    QPointer<QLabel> mapLbl;
    QPointer<QLabel> seisLbl;
    QPointer<QLabel> tblLbl;
    comp->loadLayout(tree, [&](const ViewLayoutNode &leaf, QWidget *parent) -> QWidget * {
      auto *lbl = new QLabel(leaf.viewInstanceId, parent);
      if (leaf.viewInstanceId == QLatin1String("p-map")) mapLbl = lbl;
      else if (leaf.viewInstanceId == QLatin1String("p-seis")) seisLbl = lbl;
      else if (leaf.viewInstanceId == QLatin1String("p-tbl")) tblLbl = lbl;
      return lbl;
    });
    QVERIFY(docs.adoptDocument(QStringLiteral("composite:well_seismic"), comp, QStringLiteral("井震联合"), true));
    const QStringList migrated = WorkspaceLayoutPresets::migrateCompositeTabToNativeDock(
        comp, &docs, QStringLiteral("composite:well_seismic"));
    QCOMPARE(migrated.size(), 3);
    QVERIFY(!docs.isDocumentOpen(QStringLiteral("composite:well_seismic")));
    QVERIFY(!mapLbl.isNull() && !seisLbl.isNull() && !tblLbl.isNull());
    for (const QString &id : migrated) {
      QVERIFY(docs.isDocumentOpen(id));
      QVERIFY(dockHost->hasView(id));
    }
    // 迁移后保留原面板视图类型。
    QCOMPARE(docs.documentViewType(QStringLiteral("p-map")), QStringLiteral("map2d"));
    QCOMPARE(docs.documentViewType(QStringLiteral("p-seis")), QStringLiteral("seismic_section"));
    QCOMPARE(docs.documentViewType(QStringLiteral("p-tbl")), QStringLiteral("data_table"));
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstCompositeViewTab)
#include "tst_compositeviewtab.moc"
