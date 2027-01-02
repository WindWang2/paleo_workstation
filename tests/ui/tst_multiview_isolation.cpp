// 层：测试壳
#include <QtTest>

#include "../../src/services/workspace/viewdescriptor.h"
#include "../../src/ui/host/ipaleoview.h"
#include "../../src/ui/paleotheme.h"
#include "../../src/ui/workspace/viewinstancebudget.h"
#include "../../src/ui/workspace/viewoutlinehost.h"
#include "../../src/ui/workspace/workspacestatusbar.h"

#include <QLabel>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTreeWidget>
#include <QWidget>

using namespace paleo::workspace;

class FakeReadoutView final : public QWidget, public IPaleoView {
  Q_OBJECT
public:
  explicit FakeReadoutView(const QString &instanceId, QWidget *parent = nullptr)
      : QWidget(parent),
        m_instanceId(instanceId),
        m_typeId(QString::fromLatin1(ViewTypeIds::kWellComposite)) {
    setProperty("paleo.viewInstanceId", m_instanceId);
  }

  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override { return m_typeId; }
  QWidget *widget() const override { return const_cast<FakeReadoutView *>(this); }
  DataItemRef primaryItem() const override { return {}; }
  QList<DataItemRef> boundItems() const override { return {}; }
  paleo::VoidResult bindPrimary(const DataItemRef &) override { return paleo::VoidResult::ok({}); }
  QString title() const override { return m_instanceId; }
  void pushReadout(const ViewStatusReadout &readout) { emit statusReadoutChanged(readout); }

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);

private:
  QString m_instanceId;
  QString m_typeId;
};

class TstMultiviewIsolation : public QObject {
  Q_OBJECT
private slots:
  void test3DViewportLruBudgetAnd2DMapThemeIsolation() {
    ViewInstanceBudget budget;
    const QString t3d = QString::fromLatin1(ViewTypeIds::kSeismic3D);

    QVERIFY(budget.activateInstance(t3d, QStringLiteral("3d-1"), 2).isEmpty());
    QVERIFY(budget.activateInstance(t3d, QStringLiteral("3d-2"), 2).isEmpty());
    QCOMPARE(budget.activeCount(t3d), 2);

    // Activating a 3rd evicts the least recently used (3d-1).
    const QStringList evicted1 = budget.activateInstance(t3d, QStringLiteral("3d-3"), 2);
    QCOMPARE(evicted1, QStringList{QStringLiteral("3d-1")});
    QVERIFY(!budget.isActive(t3d, QStringLiteral("3d-1")));
    QVERIFY(budget.isActive(t3d, QStringLiteral("3d-2")));
    QVERIFY(budget.isActive(t3d, QStringLiteral("3d-3")));

    // Touching 3d-2 makes 3d-3 LRU, so re-activating 3d-1 evicts 3d-3.
    QVERIFY(budget.activateInstance(t3d, QStringLiteral("3d-2"), 2).isEmpty());
    const QStringList evicted2 = budget.activateInstance(t3d, QStringLiteral("3d-1"), 2);
    QCOMPARE(evicted2, QStringList{QStringLiteral("3d-3")});

    budget.removeInstance(t3d, QStringLiteral("3d-2"));
    QCOMPARE(budget.activeCount(t3d), 1);

    const QString k1 = budget.assignMapThemeKey(QStringLiteral("map-a"));
    const QString k2 = budget.assignMapThemeKey(QStringLiteral("map-b"));
    QVERIFY(k1 != k2);
    QCOMPARE(budget.assignMapThemeKey(QStringLiteral("map-a")), k1);
    QCOMPARE(budget.activeMapThemeKeys().size(), 2);
    budget.releaseMapThemeKey(QStringLiteral("map-a"));
    QCOMPARE(budget.activeMapThemeKeys(), QStringList{k2});
  }

  void testLinkageChannelPillLightAndDarkThemes() {
    LinkageChannelPill pill;
    QSignalSpy spy(&pill, &LinkageChannelPill::channelSelected);

    pill.setChannel(LinkageChannel::A);
    QCOMPARE(pill.text(), QStringLiteral("联动 A"));
    pill.setChannel(LinkageChannel::B);
    QCOMPARE(pill.text(), QStringLiteral("联动 B"));
    pill.setChannel(LinkageChannel::C);
    QCOMPARE(pill.text(), QStringLiteral("联动 C"));
    pill.setChannel(LinkageChannel::None);
    QCOMPARE(pill.text(), QStringLiteral("独立"));

    PaleoTheme::applyTheme(PaleoTheme::Theme::Dark);
    pill.setChannel(LinkageChannel::A);
    QVERIFY(!pill.styleSheet().isEmpty());
    PaleoTheme::applyTheme(PaleoTheme::Theme::Light);

    QCOMPARE(spy.count(), 0);
  }

  void testDynamicStatusBarReadoutsAndUndoTarget() {
    QStatusBar statusBar;
    QLabel coords(&statusBar);
    QLabel scale(&statusBar);
    QLabel crs(&statusBar);
    statusBar.addPermanentWidget(&coords);
    statusBar.addPermanentWidget(&scale);
    statusBar.addPermanentWidget(&crs);

    WorkspaceStatusBarController ctrl(&statusBar);
    ctrl.registerMap2DReadoutWidgets(&coords, &scale, &crs);

    // 2D Map keeps legacy coords/scale/crs visible and hides dynamic metrics label.
    ctrl.setActiveView(QString::fromLatin1(ViewTypeIds::kMap2D), QStringLiteral("map-main"), LinkageChannel::A);
    QVERIFY(!coords.isHidden());
    QVERIFY(!scale.isHidden());
    QVERIFY(!crs.isHidden());
    QVERIFY(ctrl.viewMetricsLabel()->isHidden());

    // Seismic section hides 2D readouts and shows section readout updated by linkage events.
    ctrl.setActiveView(QString::fromLatin1(ViewTypeIds::kSeismicSection),
                       QStringLiteral("sec-1"), LinkageChannel::A);
    QVERIFY(coords.isHidden());
    QVERIFY(scale.isHidden());
    QVERIFY(crs.isHidden());
    QVERIFY(!ctrl.viewMetricsLabel()->isHidden());
    // #1610 removed fake "—" placeholders; live linkage events populate TWT below.
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("地震剖面")));

    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SpatialCursor;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("map-main");
    ev.traceFraction = 0.425;
    ev.hasTwtMs = true;
    ev.twtMs = 1420.0;
    ev.worldX = 451230.0;
    ev.worldY = 3912840.0;
    ctrl.updateFromLinkageEvent(ev);
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("42.5%")));
    QVERIFY(!ctrl.viewMetricsLabel()->text().contains(QStringLiteral("道 ")));
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("1420.0")));

    // Different channel event must be ignored.
    ev.channel = LinkageChannel::B;
    ev.twtMs = 9999.0;
    ctrl.updateFromLinkageEvent(ev);
    QVERIFY(!ctrl.viewMetricsLabel()->text().contains(QStringLiteral("9999.0")));

    // Undo target summary truncates long labels cleanly.
    ctrl.syncUndoStep(true, QStringLiteral("这是一个非常非常长的撤销操作描述文本用来测试截断显示是否正常工作"));
    QVERIFY(!ctrl.undoTargetLabel()->isHidden());
    QVERIFY(ctrl.undoTargetLabel()->text().startsWith(QStringLiteral("撤销：")));
    QVERIFY(ctrl.undoTargetLabel()->text().size() <= 28);
    QVERIFY(ctrl.undoTargetLabel()->toolTip().contains(QStringLiteral("截断显示")));

    ctrl.syncUndoStep(false, {});
    QVERIFY(ctrl.undoTargetLabel()->isHidden());
  }

  void testStatusBarReadoutOnlyFollowsActiveView() {
    QStatusBar statusBar;
    WorkspaceStatusBarController ctrl(&statusBar);
    FakeReadoutView viewA(QStringLiteral("view-a"));
    FakeReadoutView viewB(QStringLiteral("view-b"));

    ctrl.setActiveView(QString::fromLatin1(ViewTypeIds::kWellComposite),
                       QStringLiteral("view-b"), LinkageChannel::A);
    ctrl.setActiveView(QString::fromLatin1(ViewTypeIds::kWellComposite),
                       QStringLiteral("view-a"), LinkageChannel::A);
    ViewStatusReadout fromB;
    fromB.primaryMetrics = QStringLiteral("READOUT-FROM-B");
    viewB.pushReadout(fromB);
    QVERIFY(!ctrl.viewMetricsLabel()->text().contains(QStringLiteral("READOUT-FROM-B")));

    ViewStatusReadout fromA;
    fromA.primaryMetrics = QStringLiteral("READOUT-FROM-A");
    viewA.pushReadout(fromA);
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("READOUT-FROM-A")));
    QVERIFY(!ctrl.viewMetricsLabel()->isHidden());

    // 切回 B 后，旧活跃视图 A 的读数不得再覆盖状态栏。
    ctrl.setActiveView(QString::fromLatin1(ViewTypeIds::kWellComposite),
                       QStringLiteral("view-b"), LinkageChannel::A);
    fromA.primaryMetrics = QStringLiteral("READOUT-FROM-A-STALE");
    viewA.pushReadout(fromA);
    QVERIFY(!ctrl.viewMetricsLabel()->text().contains(QStringLiteral("READOUT-FROM-A-STALE")));
    fromB.primaryMetrics = QStringLiteral("READOUT-FROM-B-NEW");
    viewB.pushReadout(fromB);
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("READOUT-FROM-B-NEW")));
  }

  void testHiddenMetricsLabelShowsWellMdFromLinkageEvent() {
    QStatusBar statusBar;
    WorkspaceStatusBarController ctrl(&statusBar);
    ctrl.setActiveView(QString::fromLatin1(ViewTypeIds::kWellComposite),
                       QStringLiteral("well-view"), LinkageChannel::A);
    QVERIFY(ctrl.viewMetricsLabel()->isHidden());

    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SpatialCursor;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("peer-well");
    ev.hasMdMeters = true;
    ev.mdMeters = 1234.5;
    ctrl.updateFromLinkageEvent(ev);
    QVERIFY(!ctrl.viewMetricsLabel()->isHidden());
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("MD 1234.50 m")));
  }

  void testViewOutlineHostLiveRegistrationAndSwitching() {
    auto *layerTree = new QLabel(QStringLiteral("map-layer-tree"));
    ViewOutlineHost host(layerTree);
    auto *stack = host.findChild<QStackedWidget *>(QStringLiteral("viewOutlineStack"));
    QVERIFY(stack);
    QCOMPARE(stack->currentIndex(), 0);

    int sectionBuilds = 0;
    host.registerLiveOutline(QString::fromLatin1(ViewTypeIds::kSeismicSection),
                             [&](QTreeWidget *tree) {
                               ++sectionBuilds;
                               auto *item = new QTreeWidgetItem(tree, QStringList{QStringLiteral("Horizon #%1").arg(sectionBuilds)});
                               item->setData(0, Qt::UserRole + 1, QStringLiteral("hz-1"));
                             });
    QSignalSpy activeSpy(&host, &ViewOutlineHost::activeViewChanged);

    host.setActiveView(QString::fromLatin1(ViewTypeIds::kSeismicSection), QStringLiteral("Line A"), true);
    QCOMPARE(activeSpy.count(), 1);
    QVERIFY(host.isCompositePaneContext());
    QVERIFY(host.scopeHeaderText().contains(QStringLiteral("Line A")));
    QCOMPARE(stack->currentIndex(), 1);
    QCOMPARE(host.outlineTree()->topLevelItemCount(), 1);
    QCOMPARE(host.outlineTree()->topLevelItem(0)->text(0), QStringLiteral("Horizon #1"));

    host.refreshActiveOutline();
    QCOMPARE(sectionBuilds, 2);
    QCOMPARE(host.outlineTree()->topLevelItem(0)->text(0), QStringLiteral("Horizon #2"));

    // Unregistering falls back cleanly; returning to Map2D restores index 0.
    host.registerLiveOutline(QString::fromLatin1(ViewTypeIds::kSeismicSection), {});
    host.setActiveView(QString::fromLatin1(ViewTypeIds::kMap2D), QStringLiteral("Main Map"), false);
    QVERIFY(!host.isCompositePaneContext());
    QCOMPARE(stack->currentIndex(), 0);
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstMultiviewIsolation)
#include "tst_multiview_isolation.moc"
