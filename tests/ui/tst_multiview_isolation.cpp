// 层：测试壳
#include <QtTest>

#include "services/workspace/viewdescriptor.h"
#include "ui/paleotheme.h"
#include "ui/workspace/viewinstancebudget.h"
#include "ui/workspace/workspacestatusbar.h"

#include <QLabel>
#include <QSignalSpy>
#include <QStatusBar>
#include <QWidget>

using namespace paleo::workspace;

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
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("TWT")));

    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SpatialCursor;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("map-main");
    ev.traceFraction = 142.5;
    ev.hasTwtMs = true;
    ev.twtMs = 1420.0;
    ev.worldX = 451230.0;
    ev.worldY = 3912840.0;
    ctrl.updateFromLinkageEvent(ev);
    QVERIFY(ctrl.viewMetricsLabel()->text().contains(QStringLiteral("142.50")));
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
};

QTEST_MAIN(TstMultiviewIsolation)
#include "tst_multiview_isolation.moc"
