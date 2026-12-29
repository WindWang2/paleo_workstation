// 层：测试壳
#include <QtTest>

#include "domain/seismic/seismicsectionobject.h"
#include "linkage/viewlinkagehub.h"
#include "ui/chrome/workbenchcontexttoolbar.h"
#include "ui/crossplot/crossplotview.h"
#include "ui/pages/datanavtree.h"
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/seismicsection/seismicsectionview.h"
#include "ui/workspace/mapcanvaslinkageadapter.h"
#include "ui/workspace/stratigraphycorrview.h"

#include <QMenu>
#include <QSignalSpy>
#include <QToolButton>

using namespace paleo::workspace;

class TstViewLinkageBidirectional : public QObject {
  Q_OBJECT

private slots:
  void testPublishThrottledAndPeers() {
    ViewLinkageHub hub;
    int received = 0;
    hub.registerView(QStringLiteral("v1"), LinkageChannel::A, ViewCapability::SupportsCursorSync,
                     [&](const ViewLinkageEvent &) { ++received; });
    hub.registerView(QStringLiteral("v2"), LinkageChannel::A, ViewCapability::SupportsCursorSync,
                     [&](const ViewLinkageEvent &) { ++received; });
    hub.registerView(QStringLiteral("v3"), LinkageChannel::B, ViewCapability::SupportsCursorSync,
                     [&](const ViewLinkageEvent &) { ++received; });

    QCOMPARE(hub.peerViewsInChannel(QStringLiteral("v1")), QStringList{QStringLiteral("v2")});
    QVERIFY(hub.peerViewsInChannel(QStringLiteral("v3")).isEmpty());

    ViewLinkageEvent cur;
    cur.kind = LinkageEventKind::SpatialCursor;
    cur.channel = LinkageChannel::A;
    cur.originViewId = QStringLiteral("v1");
    cur.cursorVisible = true;
    cur.worldX = 100.0;
    cur.worldY = 200.0;

    QCOMPARE(hub.publishThrottled(cur, 200), 1);
    QCOMPARE(hub.publishThrottled(cur, 200), 0); // 节流窗口内合并跳过
    QCOMPARE(received, 1);

    cur.cursorVisible = false; // 离开事件必须立即放行
    QCOMPARE(hub.publishThrottled(cur, 200), 1);
    QCOMPARE(received, 2);
  }

  void testSeismicSectionClickAndStratContextLinkage() {
    ViewLinkageHub hub;
    seismic::SeismicSectionView secView(QStringLiteral("sec:1"), nullptr);
    secView.setLinkageChannel(LinkageChannel::A);
    secView.setLinkageHub(&hub);

    QVector<ViewLinkageEvent> peerEvents;
    hub.registerView(QStringLiteral("map:1"), LinkageChannel::A,
                     ViewCapability::SupportsCursorSync | ViewCapability::SupportsSelectionSync |
                         ViewCapability::SupportsStratigraphicContext,
                     [&](const ViewLinkageEvent &ev) { peerEvents.append(ev); });

    // 点击剖面应主动发布 LocationFocus
    emit secView.canvas()->traceClicked(5, 120.0, 240.0, 0.5f, 1234.0, 5678.0);
    QCOMPARE(peerEvents.size(), 1);
    QCOMPARE(peerEvents.first().kind, LinkageEventKind::LocationFocus);
    QVERIFY(peerEvents.first().hasTwtMs);
    QCOMPARE(peerEvents.first().twtMs, 120.0);
    QCOMPARE(peerEvents.first().worldX, 1234.0);

    // 接收 StratigraphicContext 应开启层位显示并更新 modeBadge
    secView.canvas()->setHorizonOverlaysVisible(false);
    ViewLinkageEvent stratEv;
    stratEv.kind = LinkageEventKind::StratigraphicContext;
    stratEv.channel = LinkageChannel::A;
    stratEv.originViewId = QStringLiteral("map:1");
    stratEv.activeHorizon = QStringLiteral("T2");
    hub.publish(stratEv);
    QVERIFY(secView.canvas()->horizonOverlaysVisible());
    QCOMPARE(secView.statusReadout().modeBadge, QStringLiteral("T2"));

    // 接收井域 SelectionSync 应更新状态读数
    ViewLinkageEvent selEv;
    selEv.kind = LinkageEventKind::SelectionSync;
    selEv.channel = LinkageChannel::A;
    selEv.originViewId = QStringLiteral("map:1");
    selEv.selectionDomain = QStringLiteral("well");
    selEv.selectedIds = {QStringLiteral("W1"), QStringLiteral("W2")};
    hub.publish(selEv);
    QVERIFY(secView.statusReadout().primaryMetrics.contains(QStringLiteral("W1")));
  }

  void testMapCanvasLinkageAdapterNoEchoAndChannelIsolation() {
    ViewLinkageHub hub;
    int highlights = 0;
    QStringList wells;
    QString horizon;
    MapCanvasLinkageAdapter adapter(
        &hub, QStringLiteral("surface.compose"), LinkageChannel::A,
        {
            [&](double, double, const QString &, bool panOnly) {
              QVERIFY(panOnly);
              ++highlights;
            },
            [&](const QStringList &ids) { wells = ids; },
            [&](const QString &h) { horizon = h; },
            {},
        });

    adapter.publishPointFocus(100.0, 200.0);
    QCOMPARE(highlights, 0); // 无自身回环

    ViewLinkageEvent foreignChannel;
    foreignChannel.kind = LinkageEventKind::LocationFocus;
    foreignChannel.channel = LinkageChannel::B;
    foreignChannel.originViewId = QStringLiteral("other");
    foreignChannel.worldX = 1.0;
    foreignChannel.worldY = 2.0;
    hub.publish(foreignChannel);
    QCOMPARE(highlights, 0); // B 频道隔离

    ViewLinkageEvent sameChannel = foreignChannel;
    sameChannel.channel = LinkageChannel::A;
    hub.publish(sameChannel);
    QCOMPARE(highlights, 1);

    ViewLinkageEvent sel;
    sel.kind = LinkageEventKind::SelectionSync;
    sel.channel = LinkageChannel::A;
    sel.originViewId = QStringLiteral("other");
    sel.selectionDomain = QStringLiteral("well");
    sel.selectedIds = {QStringLiteral("W9")};
    hub.publish(sel);
    QCOMPARE(wells, QStringList{QStringLiteral("W9")});

    ViewLinkageEvent strat;
    strat.kind = LinkageEventKind::StratigraphicContext;
    strat.channel = LinkageChannel::A;
    strat.originViewId = QStringLiteral("other");
    strat.activeHorizon = QStringLiteral("T1");
    hub.publish(strat);
    QCOMPARE(horizon, QStringLiteral("T1"));
  }

  void testStratigraphyAndCrossplotLinkageEvents() {
    ViewLinkageHub hub;
    StratigraphyCorrViewHooks stratHooks;
    stratHooks.linkageHub = &hub;
    StratigraphyCorrView stratView(QStringLiteral("strat:1"), stratHooks);

    paleo::crossplot::CrossplotViewHooks cpHooks;
    cpHooks.linkageHub = &hub;
    paleo::crossplot::CrossplotView cpView(QStringLiteral("cp:1"), cpHooks);
    QCOMPARE(cpView.linkageChannel(), LinkageChannel::A);

    ViewLinkageEvent strat;
    strat.kind = LinkageEventKind::StratigraphicContext;
    strat.channel = LinkageChannel::A;
    strat.originViewId = QStringLiteral("sender");
    strat.activeHorizon = QStringLiteral("T3");
    hub.publish(strat);
    QCOMPARE(stratView.statusReadout().modeBadge, QStringLiteral("T3"));
    QCOMPARE(cpView.statusReadout().modeBadge, QStringLiteral("T3"));

    ViewLinkageEvent sel;
    sel.kind = LinkageEventKind::SelectionSync;
    sel.channel = LinkageChannel::A;
    sel.originViewId = QStringLiteral("sender");
    sel.selectionDomain = QStringLiteral("well");
    sel.selectedIds = {QStringLiteral("W11")};
    hub.publish(sel);
    QVERIFY(stratView.statusReadout().primaryMetrics.contains(QStringLiteral("W11")));
    QVERIFY(cpView.statusReadout().primaryMetrics.contains(QStringLiteral("W11")));
  }

  void testDataNavTreeMimeMatchesCompositePayload() {
    const QByteArray payload = paleo::dataops::DataNavTree::encodeDataItemPayload(
        QString::fromLatin1(DataItemKinds::kCatalogAsset),
        QStringLiteral("asset-99"), QStringLiteral("horizon"));
    const QStringList lines = QString::fromUtf8(payload).split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 2);
    const auto decoded = DataItemRef::fromCanonicalKey(lines.at(0));
    QVERIFY(decoded.hasValue());
    QCOMPARE(decoded.value().kind, QString::fromLatin1(DataItemKinds::kCatalogAsset));
    QCOMPARE(decoded.value().id, QStringLiteral("asset-99"));
    QCOMPARE(lines.at(1), QStringLiteral("horizon"));

    std::unique_ptr<QMimeData> wellMime(
        paleo::dataops::DataNavTree::mimeForModelWellId(QStringLiteral("42")));
    QVERIFY(wellMime->hasFormat(QString::fromLatin1(paleo::dataops::kMimeDataItem)));
  }

  void testContextToolbarPeerLabels() {
    paleo::chrome::WorkbenchContextToolbar bar;
    bar.setLinkageChannel(LinkageChannel::A);
    bar.setLinkagePeerLabels({QStringLiteral("主平面图"), QStringLiteral("测线 1")});
    auto *btn = bar.findChild<QToolButton *>(QStringLiteral("workbenchChannelButton"));
    QVERIFY(btn != nullptr);
    QVERIFY(btn->toolTip().contains(QStringLiteral("主平面图")));
    QVERIFY(btn->toolTip().contains(QStringLiteral("测线 1")));
    QVERIFY(btn->menu() != nullptr);
    auto *hdr = btn->menu()->findChild<QAction *>(QStringLiteral("linkagePeerHeader"));
    if (!hdr) {
      for (QAction *a : btn->menu()->actions()) {
        if (a->objectName() == QLatin1String("linkagePeerHeader")) {
          hdr = a;
          break;
        }
      }
    }
    QVERIFY(hdr != nullptr);
    QVERIFY(hdr->text().contains(QStringLiteral("(2)")));
  }
};

QTEST_MAIN(TstViewLinkageBidirectional)
#include "tst_viewlinkage_bidirectional.moc"
