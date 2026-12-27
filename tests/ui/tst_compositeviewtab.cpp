// 层：测试壳
#include <QtTest>

#include "../../src/linkage/viewlinkagehub.h"
#include "../../src/services/workspace/viewdescriptor.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/workspace/compositeviewtab.h"
#include "../../src/ui/workspace/dragsplitoverlay.h"
#include "../../src/ui/workspace/workspacefloatingwindow.h"
#include "../../src/ui/workspacedockdocuments.h"

#include <QLabel>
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
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstCompositeViewTab)
#include "tst_compositeviewtab.moc"
