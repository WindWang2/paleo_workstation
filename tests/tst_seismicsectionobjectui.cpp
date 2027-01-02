// 层：测试壳
#include <QtTest>

#include "catalog/datacatalog.h"
#include "domain/seismic/seismicsectionobject.h"
#include "metadata/seismicsectionobjectstore.h"
#include "qgis/seismicsectiongispublisher.h"
#include "qgis/seismicsectionmapoverlay.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/spatialcompanionlayerregistry.h"
#include "linkage/viewlinkagehub.h"
#include "qgis/seismicsectiontool.h"
#include "ui/seismic3d/seismic3dview.h"
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/seismicsection/seismicsectioninspectorwidget.h"
#include "ui/pages/datalist.h"
#include "io/perffixtures.h"
#include "io/dataimportservice.h"
#include "services/previewdoc.h"
#include <QTemporaryDir>
#include "ui/seismicsection/seismicsectionobjectdialogs.h"
#include "ui/seismicsection/seismicsectionobjectpanel.h"
#include "ui/seismicsection/seismicsectionoutlinecontroller.h"
#include "ui/seismicsection/seismicsectionpresentationexport.h"
#include "ui/seismicsection/seismicsectionview.h"
#include "ui/docking/dockhost.h"
#include "ui/workspace/workspacelayoutpresets.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspace/workspaceinspectorpanel.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <qgsapplication.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsrectangle.h>
#include <qgsvectorlayer.h>

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QUndoStack>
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
    auto *cornerPt = secCanvas.findChild<QToolButton *>(QStringLiteral("ssvCornerPointMode"));
    auto *cornerZn = secCanvas.findChild<QToolButton *>(QStringLiteral("ssvCornerZoneMode"));
    QVERIFY(cornerPt && cornerZn);
    secCanvas.syncCornerAnnotationState(true, false, true, false);
    QVERIFY(cornerPt->isChecked() && !cornerZn->isChecked());
    secCanvas.syncCornerAnnotationState(true, true, false, false);
    QVERIFY(!cornerPt->isEnabled() && !cornerZn->isEnabled());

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

    // visibleOnMap = false suppresses section line & zone bands while keeping visible markers on the plan map.
    sec.planar.visibleOnMap = false;
    col.upsert(sec);
    overlay.setSections(col, sec.id);
    QCOMPARE(overlay.sectionBandCount(), 0);
    QCOMPARE(overlay.zoneBandCount(), 0);
    QCOMPARE(overlay.markerItemCount(), 1);
    QVERIFY(overlay.labelItemCount() >= 1);

    // Hiding the marker itself suppresses it on the plan map.
    sec.markers[0].visible = false;
    col.upsert(sec);
    overlay.setSections(col, sec.id);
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

  void multiInstanceSectionViewAnnotationsUndoAndCompositeTab() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("s2.project.sqlite")), nullptr);
    QVERIFY2(store.open().hasValue(), "open failed");

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    auto makeImg = [] {
      seismic::SgySliceImage img;
      img.width = 41;
      img.height = 50;
      img.valueMin = -1.0f;
      img.valueMax = 1.0f;
      img.values.assign(std::size_t(41) * 50, 0.2f);
      return img;
    };

    SeismicSectionObject a;
    a.name = QStringLiteral("Main A");
    a.profile.traceCount = 41;
    a.planar.crs = QStringLiteral("EPSG:32650");
    a.planar.polyline = {{0.0, 0.0}, {1000.0, 0.0}};
    const QString idA = ctl.createSection(a).value();

    SeismicSectionObject b;
    b.name = QStringLiteral("Cross B");
    b.profile.traceCount = 41;
    b.planar.crs = QStringLiteral("EPSG:32650");
    b.planar.polyline = {{500.0, -500.0}, {500.0, 500.0}};
    const QString idB = ctl.createSection(b).value();

    seismic::SeismicSectionView viewA(QStringLiteral("ssv:a"), &ctl);
    seismic::SeismicSectionView viewB(QStringLiteral("ssv:b"), &ctl);
    viewA.bindSectionId(idA);
    viewB.bindSectionId(idB);
    viewA.canvas()->setSectionData(makeImg(), 2.0f, 0.0);
    viewB.canvas()->setSectionData(makeImg(), 2.0f, 0.0);
    viewA.resize(700, 380);
    viewB.resize(700, 380);

    // No duplicate bottom coordinate readout row & slim toolbar fits cleanly.
    QVERIFY(viewA.findChild<QWidget *>(QStringLiteral("lblSectionCoordinates")) == nullptr);
    QVERIFY2(viewA.minimumSizeHint().width() <= 700,
             qPrintable(QString::number(viewA.minimumSizeHint().width())));

    // Independent per-view colormap/display isolation.
    viewA.findChild<QComboBox *>(QStringLiteral("ssvColorMap"))->setCurrentIndex(2);
    QCOMPARE(viewA.canvas()->colorMap(), seismic::SectionColorMapType::Rainbow);
    QCOMPARE(viewB.canvas()->colorMap(), seismic::SectionColorMapType::RedWhiteBlue);

    // Automatic intersection line appears on viewA for crossing section B.
    QCOMPARE(viewA.canvas()->intersectionOverlays().size(), 1);
    QCOMPARE(viewA.canvas()->intersectionOverlays().first().otherSectionId, idB);

    // In-place marker placement (no modal dialog) + undo/redo.
    emit viewA.canvas()->pointMarkerPlaced(20, 0.5, 40.0, 60.0, 500.0, 0.0);
    QCOMPARE(ctl.sectionById(idA)->markers.size(), 1);
    QCOMPARE(viewA.canvas()->pointMarkerOverlays().size(), 1);
    QVERIFY(viewA.isDirty());
    const QString mkId = ctl.sectionById(idA)->markers.first().id;

    // Marker drag-reposition updates controller & coordinates live.
    emit viewA.canvas()->pointMarkerMoved(mkId, 0.75, 50.0, 75.0, 750.0, 0.0);
    QVERIFY(std::abs(ctl.sectionById(idA)->findMarker(mkId)->mapX - 750.0) < 1e-6);

    // Zone box placement creates zone & updates overlay/canvas (uses data color, not UI primary).
    emit viewA.canvas()->zoneAnnotationPlaced(0.2, 0.6, 20.0, 60.0);
    QCOMPARE(ctl.sectionById(idA)->zones.size(), 1);
    QVERIFY(ctl.sectionById(idA)->zones.first().colorHex.compare(QStringLiteral("#1B73D0"), Qt::CaseInsensitive) != 0);
    QCOMPARE(viewA.canvas()->zoneOverlays().size(), 1);

    // Read-only mode disables edit buttons, cancels pick mode, and blocks marker/zone placement.
    auto *ptBtn = viewA.findChild<QToolButton *>(QStringLiteral("ssvPointMode"));
    auto *znBtn = viewA.findChild<QToolButton *>(QStringLiteral("ssvZoneMode"));
    QVERIFY(ptBtn && znBtn);
    ptBtn->setChecked(true);
    QCOMPARE(viewA.canvas()->pickMode(), seismic::SectionPickMode::PointMarker);
    viewA.setReadOnly(true);
    QVERIFY(viewA.isReadOnly());
    QVERIFY(!ptBtn->isEnabled());
    QVERIFY(!znBtn->isEnabled());
    QVERIFY(!ptBtn->isChecked());
    QCOMPARE(viewA.canvas()->pickMode(), seismic::SectionPickMode::None);
    emit viewA.canvas()->pointMarkerPlaced(5, 0.1, 10.0, 15.0, 100.0, 0.0);
    QCOMPARE(ctl.sectionById(idA)->markers.size(), 1);
    viewA.setReadOnly(false);
    QVERIFY(ptBtn->isEnabled());
    QVERIFY(znBtn->isEnabled());

    // Full QUndoStack undo/redo across zone -> move -> add.
    viewA.undoStack()->undo();
    QVERIFY(ctl.sectionById(idA)->zones.isEmpty());
    viewA.undoStack()->undo();
    QVERIFY(std::abs(ctl.sectionById(idA)->findMarker(mkId)->mapX - 500.0) < 1e-6);
    viewA.undoStack()->undo();
    QVERIFY(ctl.sectionById(idA)->markers.isEmpty());
    viewA.undoStack()->redo();
    QCOMPARE(ctl.sectionById(idA)->markers.size(), 1);

    QVERIFY(viewA.viewInstanceId() != viewB.viewInstanceId());

    // Embed live SeismicSectionView inside native DockHost via factory.
    auto factory = seismic::createSeismicSectionViewFactory(&ctl);
    paleo::docking::DockHost dockHost;
    dockHost.resize(960, 640);
    const auto root = paleo::workspace::ViewLayoutNode::makeLeaf(
        QStringLiteral("pane-1"),
        QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection));
    const QStringList ids = paleo::workspace::WorkspaceLayoutPresets::materializeLayoutTreeToDockHost(
        &dockHost, root, [&](const paleo::workspace::ViewLayoutNode &leaf) {
          paleo::workspace::ViewOpenRequest req;
          req.preferredViewTypeId = leaf.viewTypeId;
          req.primaryItem = {QString::fromLatin1(paleo::workspace::DataItemKinds::kSeismicSectionObject), idA, {}, {}};
          auto created = factory->createView(req, nullptr);
          QWidget *w = created ? created.value()->widget() : nullptr;
          return paleo::workspace::NativeDockLeaf{leaf.viewInstanceId, leaf.viewInstanceId, w, true};
        });
    QCOMPARE(ids, QStringList{QStringLiteral("pane-1")});
    auto *embedded = qobject_cast<seismic::SeismicSectionView *>(dockHost.viewContent(QStringLiteral("pane-1")));
    QVERIFY(embedded != nullptr);
    QCOMPARE(embedded->sectionId(), idA);
  }

  void s3OutlineInspectorLinkageAnd3DCurtain() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("s3.project.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("Main S3");
    sec.lineCode = QStringLiteral("L-01");
    sec.profile.traceCount = 21;
    sec.planar.crs = QStringLiteral("EPSG:32650");
    sec.planar.polyline = {{0.0, 0.0}, {1000.0, 0.0}};
    SectionPointMarker mk;
    mk.name = QStringLiteral("M1");
    mk.traceFrac = 0.5;
    mk.twtMs = 500.0;
    mk.visible = true;
    sec.markers.append(mk);
    SectionZoneAnnotation zn;
    zn.name = QStringLiteral("Z1");
    zn.startFrac = 0.2;
    zn.endFrac = 0.6;
    zn.visible = true;
    sec.zones.append(zn);
    const QString secId = ctl.createSection(sec).value();
    const QString mkId = ctl.sectionById(secId)->markers.first().id;
    const QString znId = ctl.sectionById(secId)->zones.first().id;
    ctl.setActiveSection(secId);

    // 1. Live 7-group checkable ViewOutlineHost
    seismic::SeismicSectionCanvas canvas;
    ViewOutlineHost host(nullptr);
    seismic::SeismicSectionOutlineController outlineCtl(
        &host, &ctl, [&canvas] { return &canvas; }, [secId] { return secId; });
    host.setActiveView(QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection),
                       QStringLiteral("地震剖面"), false);
    QTreeWidget *tree = host.outlineTree();
    QCOMPARE(tree->topLevelItemCount(), 7);
    auto findByKey = [tree](const QString &key) -> QTreeWidgetItem * {
      QTreeWidgetItemIterator it(tree);
      while (*it) {
        if ((*it)->data(0, Qt::UserRole + 1).toString() == key) return *it;
        ++it;
      }
      return nullptr;
    };
    findByKey(QStringLiteral("layer:amplitude"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showAmplitude());
    findByKey(QStringLiteral("layer:horizons"))->setCheckState(0, Qt::Checked);
    QVERIFY(canvas.horizonOverlaysVisible());
    findByKey(QStringLiteral("layer:wells"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showWells());
    findByKey(QStringLiteral("layer:tops"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showFormationTops());
    findByKey(QStringLiteral("layer:faults"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showFaults());
    findByKey(QStringLiteral("layer:markers"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showPointMarkers());
    findByKey(QStringLiteral("layer:zones"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showZoneAnnotations());
    findByKey(QStringLiteral("layer:intersections"))->setCheckState(0, Qt::Unchecked);
    QVERIFY(!canvas.showIntersections());

    findByKey(QStringLiteral("marker:") + mkId)->setCheckState(0, Qt::Unchecked);
    QVERIFY(!ctl.sectionById(secId)->findMarker(mkId)->visible);
    findByKey(QStringLiteral("zone:") + znId)->setCheckState(0, Qt::Unchecked);
    QVERIFY(!ctl.sectionById(secId)->findZone(znId)->visible);

    // 2. Unified WorkspaceInspectorPanel extension widget
    WorkspaceInspectorPanel insp;
    auto *secInsp = new seismic::SeismicSectionInspectorWidget(&ctl);
    insp.registerViewExtensionWidget(
        QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection), secInsp);
    insp.setActiveViewContext(QString::fromLatin1(paleo::workspace::ViewTypeIds::kMap2D),
                              QStringLiteral("二维地图"), QStringLiteral("m1"),
                              paleo::workspace::LinkageChannel::A, 1, false);
    QVERIFY(!secInsp->isVisibleTo(&insp));
    insp.setActiveViewContext(QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection),
                              QStringLiteral("地震剖面"), QStringLiteral("s1"),
                              paleo::workspace::LinkageChannel::A, 1, false);
    QVERIFY(!secInsp->isHidden());

    secInsp->findChild<QLineEdit *>(QStringLiteral("ssiLineCode"))->setText(QStringLiteral("AA-99"));
    secInsp->findChild<QLineEdit *>(QStringLiteral("ssiName"))->setText(QStringLiteral("Renamed S3"));
    secInsp->findChild<QPushButton *>(QStringLiteral("ssiSaveMeta"))->click();
    QCOMPARE(ctl.sectionById(secId)->lineCode, QStringLiteral("AA-99"));
    QCOMPARE(ctl.sectionById(secId)->name, QStringLiteral("Renamed S3"));

    ctl.selectMarker(secId, mkId);
    secInsp->findChild<QLineEdit *>(QStringLiteral("ssiMarkerName"))->setText(QStringLiteral("Bright Spot"));
    secInsp->findChild<QPushButton *>(QStringLiteral("ssiApplyMarker"))->click();
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->name, QStringLiteral("Bright Spot"));

    HorizonProfileSample h;
    h.horizonId = QStringLiteral("T1");
    h.name = QStringLiteral("T1");
    h.twtMsSamples = {100.0, 120.0, 140.0};
    QVERIFY(ctl.refreshStrataFromHorizons(secId, {h}).hasValue());
    QCOMPARE(secInsp->findChild<QTableWidget *>(QStringLiteral("ssiStrataTable"))->rowCount(), 1);

    // 3. ViewLinkageHub channel scoping across multiple SeismicSectionView instances
    paleo::workspace::ViewLinkageHub hub;
    seismic::SeismicSectionView viewA(QStringLiteral("ssv:chA"), &ctl);
    seismic::SeismicSectionView viewB(QStringLiteral("ssv:chB"), &ctl);
    viewA.bindSectionId(secId);
    viewB.bindSectionId(secId);
    viewA.setLinkageChannel(paleo::workspace::LinkageChannel::A);
    viewB.setLinkageChannel(paleo::workspace::LinkageChannel::B);
    viewA.setLinkageHub(&hub);
    viewB.setLinkageHub(&hub);

    paleo::workspace::ViewLinkageEvent ev;
    ev.kind = paleo::workspace::LinkageEventKind::SpatialCursor;
    ev.channel = paleo::workspace::LinkageChannel::A;
    ev.originViewId = QStringLiteral("map:probe");
    ev.cursorVisible = true;
    ev.worldX = 500.0;
    ev.worldY = 0.0;
    hub.publish(ev);
    QVERIFY(viewA.canvas()->mapSyncCursorVisible());
    QVERIFY(!viewB.canvas()->mapSyncCursorVisible());

    viewB.setLinkageChannel(paleo::workspace::LinkageChannel::A);
    hub.publish(ev);
    QVERIFY(viewB.canvas()->mapSyncCursorVisible());

    ev.cursorVisible = false;
    viewB.setLinkageChannel(paleo::workspace::LinkageChannel::None);
    hub.publish(ev);
    QVERIFY(!viewA.canvas()->mapSyncCursorVisible());
    QVERIFY(viewB.canvas()->mapSyncCursorVisible()); // isolated on None channel
  }

  void s4GisPublishPresentationExportAndEvidence() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("s4.project.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("Presentation S4");
    sec.lineCode = QStringLiteral("P-01");
    sec.planar.crs = QStringLiteral("EPSG:32650");
    sec.planar.polyline = {{0.0, 0.0}, {1000.0, 500.0}};
    SectionPointMarker mk;
    mk.name = QStringLiteral("EvMarker");
    mk.traceFrac = 0.5;
    mk.twtMs = 800.0;
    mk.mapX = 500.0;
    mk.mapY = 250.0;
    mk.evidenceId = QStringLiteral("ev_seismic_xyz");
    sec.markers.append(mk);
    const QString secId = ctl.createSection(sec).value();
    const QString mkId = ctl.sectionById(secId)->markers.first().id;
    ctl.setActiveSection(secId);

    // 1. GeoPackage publishing readable by QgsVectorLayer
    const QString gpkgPath = tmp.filePath(QStringLiteral("sections.gpkg"));
    const auto pub = publishSectionsToGeoPackage(ctl.collection(), gpkgPath, QStringLiteral("EPSG:32650"));
    QVERIFY2(pub.hasValue(), qPrintable(pub.message()));
    QCOMPARE(pub.value().lineFeatureCount, 1);
    QCOMPARE(pub.value().markerFeatureCount, 1);
    QVERIFY(QFile::exists(gpkgPath + QStringLiteral(".qml")));

    // 0 marker 重发同一 GPKG 时 markers 表不消失（#1743），旧标记被清空为空表而非数据源失效。
    // 注意：必须在未持有任何打开的 QgsVectorLayer 句柄时重发（CreateOrOverwriteFile 要求独占文件）。
    {
      auto noMarkers = ctl.collection();
      for (auto &s : noMarkers.sections)
        s.markers.clear();
      const auto pub2 = publishSectionsToGeoPackage(noMarkers, gpkgPath, QStringLiteral("EPSG:32650"));
      QVERIFY2(pub2.hasValue(), qPrintable(pub2.message()));
      QCOMPARE(pub2.value().markerFeatureCount, 0);
    }
    QgsVectorLayer linesLayer(gpkgPath + QStringLiteral("|layername=seismic_section_lines"),
                              QStringLiteral("lines"), QStringLiteral("ogr"));
    QVERIFY(linesLayer.isValid());
    QCOMPARE(linesLayer.featureCount(), 1LL);
    QgsVectorLayer markersLayer(gpkgPath + QStringLiteral("|layername=seismic_section_markers"),
                                QStringLiteral("markers"), QStringLiteral("ogr"));
    QVERIFY(markersLayer.isValid());
    QCOMPARE(markersLayer.featureCount(), 0LL);

    // 2. Presentation export: PNG, SVG, PDF
    QImage fakeSection(400, 200, QImage::Format_ARGB32_Premultiplied);
    fakeSection.fill(Qt::darkBlue);
    const QString pngPath = tmp.filePath(QStringLiteral("out.png"));
    const QString svgPath = tmp.filePath(QStringLiteral("out.svg"));
    const QString pdfPath = tmp.filePath(QStringLiteral("out.pdf"));
    QVERIFY(seismic::exportSectionPresentation(*ctl.sectionById(secId), ctl.collection(), fakeSection, pngPath).hasValue());
    QImage loadedPng(pngPath);
    QVERIFY(!loadedPng.isNull());
    QCOMPARE(loadedPng.width(), 1600);
    QCOMPARE(loadedPng.height(), 1080);

    QVERIFY(seismic::exportSectionPresentation(*ctl.sectionById(secId), ctl.collection(), fakeSection, svgPath).hasValue());
    QFile svgFile(svgPath);
    QVERIFY(svgFile.open(QIODevice::ReadOnly));
    const QByteArray svgData = svgFile.readAll();
    QVERIFY(svgData.contains("<svg"));
    QVERIFY(svgData.contains("P-01"));

    QVERIFY(seismic::exportSectionPresentation(*ctl.sectionById(secId), ctl.collection(), fakeSection, pdfPath).hasValue());
    QFile pdfFile(pdfPath);
    QVERIFY(pdfFile.open(QIODevice::ReadOnly));
    QVERIFY(pdfFile.read(8).startsWith("%PDF-"));

    // 3. Inspector evidence status & 4 new signals
    seismic::SeismicSectionInspectorWidget insp(&ctl);
    QSignalSpy pubSpy(&insp, &seismic::SeismicSectionInspectorWidget::publishGisLayerRequested);
    QSignalSpy geoSpy(&insp, &seismic::SeismicSectionInspectorWidget::exportGeoJsonCsvRequested);
    QSignalSpy presSpy(&insp, &seismic::SeismicSectionInspectorWidget::exportPresentationRequested);
    QSignalSpy evSpy(&insp, &seismic::SeismicSectionInspectorWidget::markAsEvidenceRequested);
    insp.findChild<QPushButton *>(QStringLiteral("ssiPublishGis"))->click();
    insp.findChild<QPushButton *>(QStringLiteral("ssiExportGeoJson"))->click();
    insp.findChild<QPushButton *>(QStringLiteral("ssiExportPresentation"))->click();
    ctl.selectMarker(secId, mkId);
    QVERIFY(insp.findChild<QLabel *>(QStringLiteral("ssiMarkerEvidence"))->text().contains(QStringLiteral("已挂接")));
    insp.findChild<QPushButton *>(QStringLiteral("ssiMarkEvidence"))->click();
    QCOMPARE(pubSpy.count(), 1);
    QCOMPARE(geoSpy.count(), 1);
    QCOMPARE(presSpy.count(), 1);
    QCOMPARE(evSpy.count(), 1);
  }

  void markerEditDialogPreservesUnknownAsNaN() {
    SectionPointMarker seed;
    seed.name = QStringLiteral("NaN-keep");
    seed.traceFrac = 0.4;
    seed.twtMs = 1500.0;
    seed.depthM = qQNaN();
    seed.mapX = qQNaN();
    seed.mapY = qQNaN();
    SectionPointMarkerEditDialog dlg(seed, {});
    const SectionPointMarker out = dlg.result();
    QVERIFY(!std::isfinite(out.depthM));
    QVERIFY(!std::isfinite(out.mapX));
    QVERIFY(!std::isfinite(out.mapY));
    QCOMPARE(out.traceFrac, 0.4);
  }


  void markerEditDialogManualStrat() {
    SectionPointMarker seed;
    seed.name = QStringLiteral("Manual");
    seed.traceFrac = 0.3;
    seed.twtMs = 1100.0;
    SectionPointMarkerEditDialog dlg(seed, {});
    auto *unitCombo = dlg.findChild<QComboBox *>(QStringLiteral("spmStratUnitCombo"));
    QVERIFY(unitCombo != nullptr);
    dlg.addFrameworkUnitChoice(QStringLiteral("sfu-9"), QStringLiteral("SQ1 / HST"));
    const int idx = unitCombo->findData(QStringLiteral("sfu-9"));
    QVERIFY(idx > 0);
    QCOMPARE(unitCombo->itemText(idx), QStringLiteral("SQ1 / HST"));
    unitCombo->setCurrentIndex(idx);
    const SectionPointMarker out = dlg.result();
    QCOMPARE(out.strat.mode, StratBindingMode::Manual);
    QCOMPARE(out.strat.unitId, QStringLiteral("sfu-9"));
    QVERIFY(!out.strat.stale);
  }


  void dataListShowsMarkerChildren() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(PerfFixtures::makeSyntheticCatalogDir(dir.path(), 4));
    DataImportService importer;
    importer.setProjectDir(dir.path());
    PreviewDocService doc(&importer);
    DataListPanel panel(nullptr, nullptr);
    panel.setDocService(&doc);
    panel.setViewMode(0);
    panel.refreshAssetTable();
    SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-tree");
    sec.name = QStringLiteral("TreeSec");
    SectionPointMarker mk;
    mk.id = QStringLiteral("mk-tree");
    mk.name = QStringLiteral("亮点 A");
    mk.traceFrac = 0.42;
    mk.twtMs = 1520.0;
    sec.markers.append(mk);
    panel.setSeismicSections({sec});
    auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree != nullptr);
    bool found = false;
    const auto items = tree->findItems(QStringLiteral("*"), Qt::MatchWildcard | Qt::MatchRecursive);
    for (auto *item : items) {
      if (item->data(0, Qt::UserRole + 2).toString() == QLatin1String("seismic_section_marker") &&
          item->data(0, Qt::UserRole + 3).toString() == sec.id &&
          item->data(0, Qt::UserRole + 4).toString() == mk.id) {
        found = true;
        QVERIFY(item->text(0).contains(QStringLiteral("亮点")));
      }
    }
    QVERIFY2(found, "marker leaf missing from data list tree");
    QTreeWidgetItem *leaf = nullptr;
    QTreeWidgetItem *mkRoot = nullptr;
    for (auto *item : items) {
      if (item->data(0, Qt::UserRole + 2).toString() == QLatin1String("category") &&
          item->data(0, Qt::UserRole + 3).toString() == QLatin1String("seismic_section_markers_root")) {
        mkRoot = item;
      }
      if (item->data(0, Qt::UserRole + 2).toString() == QLatin1String("seismic_section_marker"))
        leaf = item;
    }
    QVERIFY2(mkRoot != nullptr, "peer group 剖面标注点 missing from data list tree");
    QCOMPARE(mkRoot->text(0), QStringLiteral("剖面标注点 (1)"));
    QCOMPARE(mkRoot->childCount(), 1);
    QVERIFY(leaf != nullptr);
    QVERIFY(leaf->flags().testFlag(Qt::ItemIsUserCheckable));
    QCOMPARE(leaf->checkState(1), Qt::Checked);

    QSignalSpy spy(&panel, &DataListPanel::seismicSectionMarkerSelected);
    tree->setCurrentItem(leaf);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toString(), sec.id);
    QCOMPARE(spy.at(0).at(1).toString(), mk.id);

    QSignalSpy visSpy(&panel, &DataListPanel::seismicSectionMarkerToggleVisibleRequested);
    QSignalSpy actSpy(&panel, &DataListPanel::seismicSectionMarkerActivated);
    leaf->setCheckState(1, Qt::Unchecked);
    QCOMPARE(visSpy.count(), 1);
    QCOMPARE(visSpy.at(0).at(0).toString(), sec.id);
    QCOMPARE(visSpy.at(0).at(1).toString(), mk.id);
    QCOMPARE(visSpy.at(0).at(2).toBool(), false);
    QCOMPARE(actSpy.count(), 0);

    // Programmatic refresh with mk.visible = false must sync checkbox with zero reverse-write.
    visSpy.clear();
    sec.markers[0].visible = false;
    panel.setSeismicSections({sec});
    QCoreApplication::processEvents();
    QCOMPARE(visSpy.count(), 0);
    for (auto *item : tree->findItems(QStringLiteral("*"), Qt::MatchWildcard | Qt::MatchRecursive)) {
      if (item->data(0, Qt::UserRole + 2).toString() == QLatin1String("seismic_section_marker") &&
          item->data(0, Qt::UserRole + 4).toString() == mk.id) {
        QCOMPARE(item->checkState(1), Qt::Unchecked);
      }
    }

    bool zoneLeaf = false;
    for (auto *item : items) {
      const QString kind = item->data(0, Qt::UserRole + 2).toString();
      if (kind.contains(QLatin1String("zone"))) zoneLeaf = true;
    }
    QVERIFY(!zoneLeaf);
  }

  void dataListSeismicSectionTrailingToggleEmitsVisibilityWithoutActivation() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataImportService importer;
    importer.setProjectDir(tmp.path());
    PreviewDocService doc(&importer);
    DataListPanel panel(nullptr, nullptr);
    panel.setDocService(&doc);
    panel.setViewMode(0);
    panel.refreshAssetTable();

    SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-vis-toggle");
    sec.name = QStringLiteral("ToggleSec");
    sec.planar.polyline = {{0.0, 0.0}, {100.0, 0.0}};
    sec.planar.visibleOnMap = true;
    sec.planar.recomputeMetrics();
    panel.setSeismicSections({sec});

    auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree != nullptr);
    QTreeWidgetItem *secItem = nullptr;
    for (auto *item : tree->findItems(QStringLiteral("*"), Qt::MatchWildcard | Qt::MatchRecursive)) {
      if (item->data(0, Qt::UserRole + 2).toString() == QLatin1String("seismic_section_object") &&
          item->data(0, Qt::UserRole + 3).toString() == sec.id) {
        secItem = item;
        break;
      }
    }
    QVERIFY(secItem != nullptr);
    QVERIFY(secItem->flags().testFlag(Qt::ItemIsUserCheckable));
    QCOMPARE(secItem->checkState(1), Qt::Checked);

    QSignalSpy visSpy(&panel, &DataListPanel::seismicSectionToggleMapVisibleRequested);
    QSignalSpy actSpy(&panel, &DataListPanel::seismicSectionActivated);
    secItem->setCheckState(1, Qt::Unchecked);
    QCOMPARE(visSpy.count(), 1);
    QCOMPARE(visSpy.at(0).at(0).toString(), sec.id);
    QCOMPARE(visSpy.at(0).at(1).toBool(), false);
    QCOMPARE(actSpy.count(), 0);
  }

  void sectionAnd3DViewsPublishCompanionFootprintsAndSlimOverlay() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("comp_sec.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    paleo::workspace::ViewLinkageHub hub;
    SpatialCompanionLayerRegistry reg(&projectSvc);
    connect(&hub, &paleo::workspace::ViewLinkageHub::footprintUpserted,
            &reg, &SpatialCompanionLayerRegistry::upsertFootprint);
    connect(&hub, &paleo::workspace::ViewLinkageHub::footprintRemoved,
            &reg, &SpatialCompanionLayerRegistry::removeFootprint);

    metadata::SeismicSectionObjectStore store(
        tmp.filePath(QStringLiteral("sec_comp.sqlite")), nullptr);
    const auto opened = store.open();
    QVERIFY2(opened.hasValue(), qPrintable(opened.message()));
    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec1;
    sec1.id = QStringLiteral("sec-c1");
    sec1.name = QStringLiteral("联测 L1");
    sec1.lineCode = QStringLiteral("L1");
    sec1.planar.polyline = {{100.0, 200.0}, {1100.0, 200.0}};
    sec1.planar.recomputeMetrics();
    SectionPointMarker mk;
    mk.id = QStringLiteral("mk-c1");
    mk.name = QStringLiteral("物源点");
    mk.mapX = 600.0;
    mk.mapY = 200.0;
    mk.traceFrac = 0.5;
    mk.twtMs = 1480.0;
    mk.strat.unitId = QStringLiteral("sfu-9");
    sec1.markers.append(mk);
    const auto r1 = ctl.createSection(sec1);
    QVERIFY2(r1.hasValue(), qPrintable(r1.message()));

    SeismicSectionObject sec2 = sec1;
    sec2.id = QStringLiteral("sec-c2");
    sec2.name = QStringLiteral("联测 L2");
    sec2.lineCode = QStringLiteral("L2");
    sec2.planar.polyline = {{100.0, 500.0}, {1100.0, 500.0}};
    sec2.planar.recomputeMetrics();
    const auto r2 = ctl.createSection(sec2);
    QVERIFY2(r2.hasValue(), qPrintable(r2.message()));

    QString lineLayerId;
    {
      seismic::SeismicSectionView view(QStringLiteral("ssv-test-1"), &ctl);
      view.setLinkageHub(&hub);
      view.bindSectionId(sec1.id);

      lineLayerId = reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                         QStringLiteral("section_line"));
      const QString mkLayerId = reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                                     QStringLiteral("section_markers"));
      QVERIFY(!lineLayerId.isEmpty() && !mkLayerId.isEmpty());
      auto *lineVl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(lineLayerId));
      auto *mkVl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(mkLayerId));
      QVERIFY(lineVl && lineVl->featureCount() == 1);
      QVERIFY(mkVl && mkVl->featureCount() == 1);

      QgsFeature f;
      QVERIFY(mkVl->getFeatures().nextFeature(f));
      QCOMPARE(f.attribute(QStringLiteral("sectionId")).toString(), sec1.id);
      QCOMPARE(f.attribute(QStringLiteral("markerId")).toString(), mk.id);
      QCOMPARE(f.attribute(QStringLiteral("unitId")).toString(), QStringLiteral("sfu-9"));
      QCOMPARE(f.attribute(QStringLiteral("twtMs")).toDouble(), 1480.0);

      // Update marker in place without recreating layer.
      sec1.markers[0].twtMs = 1525.0;
      const auto ru = ctl.updateSection(sec1);
      QVERIFY2(ru.hasValue(), qPrintable(ru.message()));
      QCOMPARE(reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                    QStringLiteral("section_markers")),
               mkLayerId);
      QVERIFY(mkVl->getFeatures().nextFeature(f));
      QCOMPARE(f.attribute(QStringLiteral("twtMs")).toDouble(), 1525.0);

      // Hiding the section line removes section_line companion layer while keeping visible markers.
      sec1.planar.visibleOnMap = false;
      QVERIFY2(ctl.updateSection(sec1).hasValue(), "hide section line");
      QVERIFY(reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                   QStringLiteral("section_line")).isEmpty());
      QCOMPARE(reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                    QStringLiteral("section_markers")),
               mkLayerId);
      QCOMPARE(mkVl->featureCount(), 1);

      // Hiding the marker itself removes section_markers companion layer.
      sec1.markers[0].visible = false;
      QVERIFY2(ctl.updateSection(sec1).hasValue(), "hide marker");
      QVERIFY(reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                   QStringLiteral("section_markers")).isEmpty());

      // Restore visibility for subsequent overlay assertions.
      sec1.planar.visibleOnMap = true;
      sec1.markers[0].visible = true;
      QVERIFY2(ctl.updateSection(sec1).hasValue(), "restore sec1 visibility");
      lineLayerId = reg.companionLayerId(QStringLiteral("ssv-test-1"),
                                         QStringLiteral("section_line"));
    }
    // View destruction clears live companion layers.
    QVERIFY(projectSvc.project()->mapLayer(lineLayerId) == nullptr);

    // Overlay suppression checks (selective section id & full companion mode).
    QgsMapCanvas mapCanvas;
    mapCanvas.resize(600, 400);
    mapCanvas.setDestinationCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
    mapCanvas.setExtent(QgsRectangle(0.0, 0.0, 1500.0, 1000.0));
    SeismicSectionMapOverlay overlay(&mapCanvas);
    overlay.setCompanionSectionIds({sec1.id});
    overlay.setSections(ctl.collection(), sec1.id);
    QCOMPARE(overlay.sectionBandCount(), 1); // only sec2 rendered statically

    overlay.setCompanionLayerMode(true);
    overlay.setSections(ctl.collection(), sec1.id);
    QCOMPARE(overlay.sectionBandCount(), 0);
    QCOMPARE(overlay.markerItemCount(), 0);
    overlay.setSectionCursor(true, 600.0, 200.0, sec1.planar.crs);
    QVERIFY(overlay.cursorMarkerVisible());

    // Seismic3DView survey_bbox polygon footprint lifecycle.
    QString bboxLayerId;
    {
      seismic::Seismic3DViewHooks s3dHooks;
      s3dHooks.linkageHub = &hub;
      seismic::Seismic3DView v3d(QStringLiteral("s3d-test-1"), s3dHooks);
      v3d.setCustomSurveyFootprint({{0, 0}, {500, 0}, {500, 400}, {0, 400}},
                                   QStringLiteral("3D 工区"));
      bboxLayerId = reg.companionLayerId(QStringLiteral("s3d-test-1"),
                                         QStringLiteral("survey_bbox"));
      QVERIFY(!bboxLayerId.isEmpty());
      auto *bVl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(bboxLayerId));
      QVERIFY(bVl && bVl->geometryType() == Qgis::GeometryType::Polygon &&
              bVl->featureCount() == 1);
    }
    QVERIFY(projectSvc.project()->mapLayer(bboxLayerId) == nullptr);
  }

  void dataListPanelWellSectionsTreeAndPlanarToggle() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService importer;
    importer.setProjectDir(dir.path());
    PreviewDocService doc(&importer);
    DataListPanel panel(nullptr, nullptr);
    panel.setDocService(&doc);
    panel.setViewMode(0);
    panel.refreshAssetTable();

    DataListPanel::WellSectionNavEntry e;
    e.sectionId = QStringLiteral("sec-well-1");
    e.displayName = QStringLiteral("南北连井剖面");
    e.wellIds = {QStringLiteral("W1"), QStringLiteral("W2")};
    e.wellNames = {QStringLiteral("井1"), QStringLiteral("井2")};
    e.hasPlanarCoords = true;
    e.visibleOnMap = true;
    panel.setWellSections({e});

    auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("dataTree"));
    QVERIFY(tree != nullptr);
    QTreeWidgetItem *found = nullptr;
    QTreeWidgetItemIterator it(tree);
    while (*it) {
      if ((*it)->data(0, Qt::UserRole + 2).toString() == QLatin1String("well_section_object") &&
          (*it)->data(0, Qt::UserRole + 3).toString() == QLatin1String("sec-well-1")) {
        found = *it;
        break;
      }
      ++it;
    }
    QVERIFY(found != nullptr);
    QVERIFY(found->flags().testFlag(Qt::ItemIsUserCheckable));
    QCOMPARE(found->checkState(1), Qt::Checked);

    QSignalSpy actSpy(&panel, &DataListPanel::wellSectionActivated);
    QSignalSpy visSpy(&panel, &DataListPanel::wellSectionToggleMapVisibleRequested);
    emit tree->itemActivated(found, 0);
    QCOMPARE(actSpy.count(), 1);
    QCOMPARE(actSpy.first().first().toString(), QStringLiteral("sec-well-1"));
    found->setCheckState(1, Qt::Unchecked);
    QCOMPARE(visSpy.count(), 1);
    QCOMPARE(visSpy.first().at(0).toString(), QStringLiteral("sec-well-1"));
    QCOMPARE(visSpy.first().at(1).toBool(), false);
  }

};

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  TstSeismicSectionObjectUi tc;
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_seismicsectionobjectui.moc"
