// 层：测试壳
#include <QtTest>

#include "linkage/selectioncontext.h"
#include "linkage/viewlinkagehub.h"

#include <QSignalSpy>

using namespace paleo::workspace;

class TstViewLinkageHub : public QObject {
  Q_OBJECT
private slots:
  void testChannelAndCapabilityFiltering() {
    ViewLinkageHub hub;
    QList<ViewLinkageEvent> recvA1, recvA2, recvB1, recvNone, recvNoViewport;

    const auto fullCaps = ViewCapability::SupportsCursorSync |
                          ViewCapability::SupportsViewportSync |
                          ViewCapability::SupportsSelectionSync |
                          ViewCapability::SupportsStratigraphicContext;

    QVERIFY(hub.registerView(QStringLiteral("a1"), LinkageChannel::A, fullCaps,
                             [&](const ViewLinkageEvent &e) { recvA1.append(e); }));
    QVERIFY(hub.registerView(QStringLiteral("a2"), LinkageChannel::A, fullCaps,
                             [&](const ViewLinkageEvent &e) { recvA2.append(e); }));
    QVERIFY(hub.registerView(QStringLiteral("b1"), LinkageChannel::B, fullCaps,
                             [&](const ViewLinkageEvent &e) { recvB1.append(e); }));
    QVERIFY(hub.registerView(QStringLiteral("none1"), LinkageChannel::None, fullCaps,
                             [&](const ViewLinkageEvent &e) { recvNone.append(e); }));
    QVERIFY(hub.registerView(QStringLiteral("a3-novp"), LinkageChannel::A,
                             ViewCapability::SupportsCursorSync,
                             [&](const ViewLinkageEvent &e) { recvNoViewport.append(e); }));

    ViewLinkageEvent cursor;
    cursor.kind = LinkageEventKind::SpatialCursor;
    cursor.channel = LinkageChannel::A;
    cursor.originViewId = QStringLiteral("a1");
    cursor.worldX = 123.0;
    cursor.worldY = 456.0;
    QCOMPARE(hub.publish(cursor), 2); // a2 + a3-novp
    QCOMPARE(recvA1.size(), 0);
    QCOMPARE(recvA2.size(), 1);
    QCOMPARE(recvNoViewport.size(), 1);
    QCOMPARE(recvB1.size(), 0);
    QCOMPARE(recvNone.size(), 0);

    ViewLinkageEvent viewport;
    viewport.kind = LinkageEventKind::ViewportSync;
    viewport.channel = LinkageChannel::A;
    viewport.originViewId = QStringLiteral("a1");
    QCOMPARE(hub.publish(viewport), 1); // only a2 has SupportsViewportSync
    QCOMPARE(recvNoViewport.size(), 1);

    // DataMutation reaches every other registered view including None.
    ViewLinkageEvent mut;
    mut.kind = LinkageEventKind::DataMutation;
    mut.channel = LinkageChannel::None;
    mut.originViewId = QStringLiteral("a1");
    mut.mutatedItem = {QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                       QStringLiteral("sec-1"), {}, {}};
    QCOMPARE(hub.publish(mut), 4);
    QCOMPARE(recvNone.size(), 1);
    QCOMPARE(recvB1.size(), 1);

    // StratigraphicContext reaches only views with SupportsStratigraphicContext.
    ViewLinkageEvent strat;
    strat.kind = LinkageEventKind::StratigraphicContext;
    strat.originViewId = QStringLiteral("shell.selection");
    strat.activeHorizon = QStringLiteral("T72");
    QCOMPARE(hub.publish(strat), 4); // a1, a2, b1, none1 (not a3-novp)

    QSignalSpy chSpy(&hub, &ViewLinkageHub::viewChannelChanged);
    QVERIFY(hub.setViewChannel(QStringLiteral("b1"), LinkageChannel::A));
    QCOMPARE(chSpy.count(), 1);
    QCOMPARE(hub.viewsInChannel(LinkageChannel::A).size(), 4);
    QVERIFY(hub.unregisterView(QStringLiteral("b1")));
    QCOMPARE(hub.registeredCount(), 4);
  }

  void testEchoSuppressionAndReentrancy() {
    ViewLinkageHub hub;
    int aCount = 0;
    int bCount = 0;
    const auto caps = ViewCapability::SupportsCursorSync;

    hub.registerView(QStringLiteral("v1"), LinkageChannel::A, caps, [&](const ViewLinkageEvent &e) {
      ++aCount;
      // Re-publish back from v1: must not ping-pong back to v2 endlessly.
      ViewLinkageEvent echo = e;
      echo.originViewId = QStringLiteral("v1");
      hub.publish(echo);
    });
    hub.registerView(QStringLiteral("v2"), LinkageChannel::A, caps, [&](const ViewLinkageEvent &e) {
      ++bCount;
      ViewLinkageEvent echo = e;
      echo.originViewId = QStringLiteral("v2");
      hub.publish(echo);
    });

    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SpatialCursor;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("v1");
    hub.publish(ev);
    QCOMPARE(bCount, 1);
    QCOMPARE(aCount, 0);

    ev.broadcastDepth = ViewLinkageHub::kMaxBroadcastDepth;
    QCOMPARE(hub.publish(ev), 0);
  }

  void testDomainIsolationAndSelectionContextBridge() {
    QVERIFY(ViewLinkageHub::isWellSelectionDomain(QStringLiteral("well")));
    QVERIFY(ViewLinkageHub::isWellSelectionDomain(QStringLiteral("wellpanel")));
    QVERIFY(ViewLinkageHub::isWellSelectionDomain(QStringLiteral("stratigraphy")));
    QVERIFY(!ViewLinkageHub::isWellSelectionDomain(QStringLiteral("seismic")));
    QVERIFY(!ViewLinkageHub::isWellSelectionDomain(QStringLiteral("canvas")));

    SelectionContext selection;
    ViewLinkageHub hub;
    hub.attachSelectionContext(&selection, LinkageChannel::A);

    QList<ViewLinkageEvent> received;
    hub.registerView(QStringLiteral("map-1"), LinkageChannel::A,
                     ViewCapability::SupportsSelectionSync |
                         ViewCapability::SupportsStratigraphicContext,
                     [&](const ViewLinkageEvent &e) { received.append(e); });

    selection.setSelection({QStringLiteral("W-01")}, QStringLiteral("wellpanel"));
    QCOMPARE(received.size(), 1);
    QCOMPARE(received.first().kind, LinkageEventKind::SelectionSync);
    QCOMPARE(received.first().spatialDomain, QStringLiteral("well"));
    QCOMPARE(received.first().selectedIds, QStringList{QStringLiteral("W-01")});

    selection.setActiveHorizon(QStringLiteral("T70"));
    QCOMPARE(received.size(), 2);
    QCOMPARE(received.last().kind, LinkageEventKind::StratigraphicContext);
    QCOMPARE(received.last().activeHorizon, QStringLiteral("T70"));

    // View publishes selection back to hub -> updates SelectionContext without echo loop.
    ViewLinkageEvent sel;
    sel.kind = LinkageEventKind::SelectionSync;
    sel.channel = LinkageChannel::A;
    sel.originViewId = QStringLiteral("map-1");
    sel.selectionDomain = QStringLiteral("canvas");
    sel.selectedIds = {QStringLiteral("L-09")};
    hub.publish(sel);
    QCOMPARE(selection.selectedIds(), QStringList{QStringLiteral("L-09")});
    QCOMPARE(received.size(), 2);
  }
  void testSectionMarkerSelectionBroadcastsUnitId() {
    ViewLinkageHub hub;
    const auto caps = ViewCapability::SupportsSelectionSync |
                      ViewCapability::SupportsStratigraphicContext;
    QList<ViewLinkageEvent> stratView, otherChannel;
    QVERIFY(hub.registerView(QStringLiteral("strat.column"), LinkageChannel::A, caps,
                             [&](const ViewLinkageEvent &e) { stratView.append(e); }));
    QVERIFY(hub.registerView(QStringLiteral("map.b"), LinkageChannel::B, caps,
                             [&](const ViewLinkageEvent &e) { otherChannel.append(e); }));
    QVERIFY(hub.registerView(QStringLiteral("seismic.section_marker"), LinkageChannel::A, caps,
                             [&](const ViewLinkageEvent &) {}));

    // 与 seismicfeatureplugin_wiring.cpp 中 activeMarkerChanged 发布的事件一致。
    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SelectionSync;
    ev.channel = LinkageChannel::A;
    ev.originViewId = QStringLiteral("seismic.section_marker");
    ev.sectionId = QStringLiteral("sec-1");
    ev.markerId = QStringLiteral("mk-7");
    ev.traceFraction = 0.42;
    ev.twtMs = 1520.0;
    ev.hasTwtMs = true;
    ev.worldX = 100.0;
    ev.worldY = 200.0;
    ev.unitId = QStringLiteral("sfu-2");
    ev.unitDisplayName = QStringLiteral("SQ1 / TST");
    ev.selectionDomain = QStringLiteral("seismic.section_marker");
    ev.selectedIds = QStringList{QStringLiteral("sec-1#marker:mk-7")};
    QCOMPARE(hub.publish(ev), 1);
    QCOMPARE(stratView.size(), 1);
    QCOMPARE(otherChannel.size(), 0);
    const auto &got = stratView.first();
    QCOMPARE(got.kind, LinkageEventKind::SelectionSync);
    QCOMPARE(got.sectionId, QStringLiteral("sec-1"));
    QCOMPARE(got.markerId, QStringLiteral("mk-7"));
    QCOMPARE(got.unitId, QStringLiteral("sfu-2"));
    QCOMPARE(got.unitDisplayName, QStringLiteral("SQ1 / TST"));
    QCOMPARE(got.traceFraction, 0.42);
    QVERIFY(got.hasTwtMs);
    QCOMPARE(got.twtMs, 1520.0);
    QCOMPARE(got.selectedIds, QStringList{QStringLiteral("sec-1#marker:mk-7")});
  }

  void testFootprintPublishChannelSyncAndUnregisterCleanup() {
    ViewLinkageHub hub;
    const auto caps = ViewCapability::SupportsCursorSync;
    QVERIFY(hub.registerView(QStringLiteral("sec-view-1"), LinkageChannel::A, caps, nullptr));
    QVERIFY(hub.registerView(QStringLiteral("well-view-1"), LinkageChannel::B, caps, nullptr));

    QSignalSpy upSpy(&hub, &ViewLinkageHub::footprintUpserted);
    QSignalSpy rmSpy(&hub, &ViewLinkageHub::footprintRemoved);

    SpatialCompanionFootprint invalid;
    QVERIFY(!hub.publishFootprint(invalid));
    QCOMPARE(upSpy.count(), 0);

    SpatialCompanionFootprint fp;
    fp.viewInstanceId = QStringLiteral("sec-view-1");
    fp.footprintId = QStringLiteral("line-1");
    fp.title = QStringLiteral("测线 L1");
    fp.sourceViewType = QStringLiteral("seismic_section");
    fp.channel = LinkageChannel::B; // Endpoint is A -> hub must sync to A.
    fp.geometryKind = CompanionGeometryKind::Polyline;
    fp.features.append({QStringLiteral("f1"), QStringLiteral("L1"),
                        {{0.0, 0.0}, {100.0, 50.0}}, QStringLiteral("section_line"), {}});
    QVERIFY(hub.publishFootprint(fp));
    QCOMPARE(upSpy.count(), 1);
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::A).size(), 1);
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::B).size(), 0);
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::None).size(), 0);
    QCOMPARE(hub.allFootprints().first().channel, LinkageChannel::A);

    // In-place replace preserves single footprint count.
    fp.title = QStringLiteral("测线 L1（已更新）");
    QVERIFY(hub.publishFootprint(fp));
    QCOMPARE(hub.allFootprints().size(), 1);
    QCOMPARE(hub.allFootprints().first().title, QStringLiteral("测线 L1（已更新）"));

    // Second footprint on the same view.
    SpatialCompanionFootprint mkFp;
    mkFp.viewInstanceId = QStringLiteral("sec-view-1");
    mkFp.footprintId = QStringLiteral("markers-1");
    mkFp.geometryKind = CompanionGeometryKind::Point;
    QVERIFY(hub.publishFootprint(mkFp));
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::A).size(), 2);

    // Switching channel migrates all footprints owned by that view.
    QVERIFY(hub.setViewChannel(QStringLiteral("sec-view-1"), LinkageChannel::B));
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::A).size(), 0);
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::B).size(), 2);

    // removeFootprint removes one entry.
    QVERIFY(hub.removeFootprint(QStringLiteral("sec-view-1"), QStringLiteral("markers-1")));
    QVERIFY(!hub.removeFootprint(QStringLiteral("sec-view-1"), QStringLiteral("missing")));
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::B).size(), 1);
    QCOMPARE(rmSpy.count(), 1);

    // unregisterView automatically clears remaining footprints.
    QVERIFY(hub.unregisterView(QStringLiteral("sec-view-1")));
    QCOMPARE(hub.allFootprints().size(), 0);
    QCOMPARE(rmSpy.count(), 2);

    // Unregistered view can still be cleared explicitly.
    SpatialCompanionFootprint orphan;
    orphan.viewInstanceId = QStringLiteral("orphan-1");
    orphan.footprintId = QStringLiteral("fp-1");
    orphan.channel = LinkageChannel::C;
    QVERIFY(hub.publishFootprint(orphan));
    QCOMPARE(hub.clearViewFootprints(QStringLiteral("orphan-1")), 1);
    QCOMPARE(hub.allFootprints().size(), 0);
  }

  void testObjectKeyedFootprintCanonicalKeyAndVisualStates() {
    SpatialCompanionFootprint a;
    a.viewInstanceId = QStringLiteral("view-1");
    a.footprintId = QStringLiteral("section_line");
    a.objectRef = {QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                   QStringLiteral("sec-42"), {}, {}};
    a.visualState = CompanionVisualState::Active;
    QVERIFY(a.isValid());
    QCOMPARE(a.canonicalKey(),
             QStringLiteral("companion.obj.seismic_section_object:sec-42.section_line"));

    SpatialCompanionFootprint b;
    b.viewInstanceId = QStringLiteral("view-2");
    b.footprintId = QStringLiteral("section_line");
    b.objectRef = a.objectRef;
    b.visualState = CompanionVisualState::OpenInactive;
    QCOMPARE(b.canonicalKey(), a.canonicalKey());

    // Object-keyed footprint without explicit viewInstanceId is valid and normalized by hub.
    SpatialCompanionFootprint objOnly;
    objOnly.footprintId = QStringLiteral("section_line");
    objOnly.objectRef = a.objectRef;
    objOnly.visualState = CompanionVisualState::ReferenceVisible;
    QVERIFY(objOnly.isValid());
    ViewLinkageHub hub;
    QVERIFY(hub.publishFootprint(objOnly));
    QCOMPARE(hub.allFootprints().size(), 1);
    QVERIFY(hub.allFootprints().first().viewInstanceId.startsWith(QStringLiteral("object:")));
  }
};

QTEST_MAIN(TstViewLinkageHub)
#include "tst_viewlinkagehub.moc"
