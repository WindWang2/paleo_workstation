// 层：测试壳
#include <QtTest>

#include "catalog/datacatalog.h"
#include "domain/seismic/seismicsectionobject.h"
#include "metadata/seismicsectionobjectstore.h"
#include "qgis/seismicsectionmapoverlay.h"
#include "qgis/seismicsectiontool.h"
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/seismicsection/seismicsectionobjectpanel.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <qgsapplication.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsrectangle.h>

#include <QApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <cmath>

using namespace paleo::seismicobj;

class TstSeismicSectionObjectUi : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { QgsApplication::initQgis(); }
  void cleanupTestCase() { QgsApplication::exitQgis(); }

  void panelOverlayCanvasAndBidirectionalSync() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("ui.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    const auto opened = store.open();
    QVERIFY2(opened.hasValue(), qPrintable(opened.message()));

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    QgsMapCanvas mapCanvas;
    mapCanvas.resize(600, 400);
    mapCanvas.setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
    mapCanvas.setExtent(QgsRectangle(0.0, 0.0, 2000.0, 2000.0));

    SeismicSectionMapOverlay overlay(&mapCanvas);

    seismic::SeismicSectionCanvas secCanvas;
    secCanvas.resize(500, 320);
    seismic::SgySliceImage img;
    img.width = 41;
    img.height = 50;
    img.valueMin = -1.0f;
    img.valueMax = 1.0f;
    img.values.assign(std::size_t(41) * 50, 0.2f);
    std::vector<float> dists(41);
    std::vector<glm::dvec2> mapCoords(41);
    for (int i = 0; i < 41; ++i) {
      const double f = static_cast<double>(i) / 40.0;
      dists[i] = static_cast<float>(f * 1000.0);
      mapCoords[i] = {500.0 + f * 1000.0, 1000.0};
    }
    secCanvas.setSectionData(img, 2.0f, 0.0, dists, mapCoords);

    SeismicSectionObjectPanel panel(&ctl);
    QObject::connect(&panel, &SeismicSectionObjectPanel::mapOverlayVisibleToggled, &overlay,
                     &SeismicSectionMapOverlay::setOverlayVisible);
    QObject::connect(&ctl, &SeismicSectionObjectController::collectionChanged, [&] {
      overlay.setSections(ctl.collection(), ctl.activeSectionId(), ctl.activeMarkerId());
      QVector<seismic::SeismicSectionCanvas::SectionPointMarkerDisplay> disp;
      if (const auto *s = ctl.activeSection()) {
        for (const auto &m : s->markers) {
          disp.append({m.id, m.name, m.category, m.traceFrac, m.twtMs,
                       QColor(m.colorHex), m.id == ctl.activeMarkerId(), m.visible});
        }
      }
      secCanvas.setPointMarkerOverlays(disp);
    });
    QObject::connect(&ctl, &SeismicSectionObjectController::sectionUpdated, [&] {
      overlay.setSections(ctl.collection(), ctl.activeSectionId(), ctl.activeMarkerId());
      QVector<seismic::SeismicSectionCanvas::SectionPointMarkerDisplay> disp;
      if (const auto *s = ctl.activeSection()) {
        for (const auto &m : s->markers) {
          disp.append({m.id, m.name, m.category, m.traceFrac, m.twtMs,
                       QColor(m.colorHex), m.id == ctl.activeMarkerId(), m.visible});
        }
      }
      secCanvas.setPointMarkerOverlays(disp);
    });
    QObject::connect(&ctl, &SeismicSectionObjectController::mapCursorPositionChanged, &overlay,
                     &SeismicSectionMapOverlay::setSectionCursor);
    QObject::connect(&ctl, &SeismicSectionObjectController::mapFocusRequested, &overlay,
                     &SeismicSectionMapOverlay::focusMapPoint);
    QObject::connect(&ctl, &SeismicSectionObjectController::sectionCursorHighlightChanged,
                     &secCanvas, &seismic::SeismicSectionCanvas::setMapSyncCursor);
    QObject::connect(&ctl, &SeismicSectionObjectController::sectionPositionFocused,
                     [&](const QString &, double frac, double, const QString &) {
                       secCanvas.setMapSyncCursor(true, frac);
                       secCanvas.centerOnTraceFrac(frac);
                     });

    SeismicSectionObject sec;
    sec.name = QStringLiteral("Arbitrary Line 1");
    sec.profile.kind = SectionKind::ArbitraryLine;
    sec.profile.traceCount = 41;
    sec.planar.polyline = {{500.0, 1000.0}, {1500.0, 1000.0}};
    sec.planar.recomputeMetrics();

    SectionStratumAttribute st;
    st.name = QStringLiteral("K1d");
    st.lithology = QStringLiteral("砂岩");
    sec.strata.append(st);

    const auto secRes = ctl.createSection(sec);
    QVERIFY2(secRes.hasValue(), qPrintable(secRes.message()));
    const QString secId = secRes.value();
    QCOMPARE(panel.sectionRowCount(), 1);
    QCOMPARE(panel.stratumRowCount(), 1);
    QCOMPARE(overlay.sectionBandCount(), 1);
    QVERIFY(overlay.overlayVisible());

    // 剖面模式开启与 PointMarker 添加
    panel.setPointPickModeActive(true);
    secCanvas.setPickMode(seismic::SectionPickMode::PointMarker);
    QCOMPARE(secCanvas.pickMode(), seismic::SectionPickMode::PointMarker);

    SectionPointMarker mk;
    mk.name = QStringLiteral("构造高点 H1");
    mk.category = QStringLiteral("构造高点");
    mk.traceFrac = 0.6;
    mk.twtMs = 40.0;
    const auto mkRes = ctl.addMarker(secId, mk);
    QVERIFY2(mkRes.hasValue(), qPrintable(mkRes.message()));
    const QString mkId = mkRes.value();
    QCOMPARE(panel.markerRowCount(), 1);
    QCOMPARE(secCanvas.pointMarkerOverlays().size(), 1);
    QCOMPARE(overlay.markerItemCount(), 1);

    // 剖面光标联动地图十字marker
    ctl.onSectionCursorMoved(0.4, 30.0);
    QVERIFY(overlay.cursorMarkerVisible());
    ctl.onSectionCursorLeft();
    QVERIFY(!overlay.cursorMarkerVisible());

    // 地图点击回传聚焦剖面同步竖线
    ctl.onMapPointClicked(1100.0, 1000.0, 40.0);
    QVERIFY(secCanvas.mapSyncCursorVisible());
    QVERIFY(std::abs(secCanvas.mapSyncTraceFrac() - 0.6) < 1e-6);

    // 面板切换隐藏地图叠加
    overlay.setOverlayVisible(false);
    QVERIFY(!overlay.overlayVisible());
  }

  void overlayBadgesZonesVisibilityAndDoubleClickDraw() {
    QgsMapCanvas mapCanvas;
    mapCanvas.resize(600, 400);
    mapCanvas.setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
    mapCanvas.setExtent(QgsRectangle(0.0, 0.0, 2000.0, 2000.0));

    SeismicSectionMapOverlay overlay(&mapCanvas);

    SeismicSectionCollection col;
    SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-s1");
    sec.name = QStringLiteral("HZ19 联测");
    sec.lineCode = QStringLiteral("A-A'");
    sec.planar.polyline = {{200.0, 1000.0}, {1800.0, 1000.0}};
    sec.planar.recomputeMetrics();

    SectionPointMarker mk;
    mk.id = QStringLiteral("m1");
    mk.name = QStringLiteral("亮点");
    mk.symbolShape = MarkerSymbolShape::Star;
    mk.mapX = 1000.0;
    mk.mapY = 1000.0;
    sec.markers.append(mk);

    SectionZoneAnnotation z;
    z.id = QStringLiteral("z1");
    z.name = QStringLiteral("河道带");
    z.startFrac = 0.25;
    z.endFrac = 0.75;
    sec.zones.append(z);
    col.upsert(sec);

    overlay.setSections(col, sec.id, mk.id, z.id);
    QCOMPARE(overlay.sectionBandCount(), 1);
    QCOMPARE(overlay.zoneBandCount(), 1);
    QCOMPARE(overlay.markerItemCount(), 1);
    QVERIFY(overlay.labelItemCount() >= 4); // A, A', mid caption, marker label

    // visibleOnMap = false suppresses all overlay items for that section.
    sec.planar.visibleOnMap = false;
    col.upsert(sec);
    overlay.setSections(col, sec.id);
    QCOMPARE(overlay.sectionBandCount(), 0);
    QCOMPARE(overlay.zoneBandCount(), 0);
    QCOMPARE(overlay.markerItemCount(), 0);
    QCOMPARE(overlay.labelItemCount(), 0);

    // SeismicSectionTool double-click finishes capture and emits live metrics.
    SeismicSectionTool tool(&mapCanvas);
    mapCanvas.setMapTool(&tool);
    QSignalSpy captured(&tool, &SeismicSectionTool::sectionPathCaptured);
    QSignalSpy metrics(&tool, &SeismicSectionTool::liveMetricsChanged);

    auto sendPress = [&](int px, int py) {
      QgsMapMouseEvent ev(&mapCanvas, QEvent::MouseButtonPress, QPoint(px, py),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      mapCanvas.mapTool()->canvasPressEvent(&ev);
    };
    sendPress(100, 200);
    sendPress(400, 200);
    QVERIFY(metrics.count() >= 2);
    QgsMapMouseEvent dbl(&mapCanvas, QEvent::MouseButtonDblClick, QPoint(400, 200),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    mapCanvas.mapTool()->canvasDoubleClickEvent(&dbl);
    QCOMPARE(captured.count(), 1);
    const auto pts = captured.first().at(0).value<QVector<QgsPointXY>>();
    QCOMPARE(pts.size(), 2);
    mapCanvas.unsetMapTool(&tool);
  }
};

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  TstSeismicSectionObjectUi tc;
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_seismicsectionobjectui.moc"
