// 层：测试壳
#include <QtTest>

#include "catalog/datacatalog.h"
#include "domain/workspace/spatialcompanionfootprint.h"
#include "linkage/viewlinkagehub.h"
#include "metadata/layermanifest.h"
#include "qgis/qgislayerorganizer.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/spatialcompanionlayerregistry.h"

#include <qgsapplication.h>
#include <qgsfeature.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <cmath>

using namespace paleo::workspace;

namespace {

SpatialCompanionFootprint makeLineFootprint(const QString &viewId,
                                            const QString &fpId,
                                            const QString &title,
                                            LinkageChannel ch,
                                            const QVector<QPointF> &pts,
                                            const QVariantMap &attrs = {}) {
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = viewId;
  fp.footprintId = fpId;
  fp.title = title;
  fp.sourceViewType = QStringLiteral("seismic_section");
  fp.channel = ch;
  fp.geometryKind = CompanionGeometryKind::Polyline;
  fp.crsWktOrAuthId = DataCatalog::localGridCrsWkt();
  fp.dashed = true;
  fp.snappable = true;
  fp.visibleByDefault = true;
  fp.features.append({QStringLiteral("main"), title, pts, QStringLiteral("section_line"), attrs});
  return fp;
}

QgsLayerTreeGroup *findGroupByProp(QgsLayerTree *root, const QString &prop) {
  if (!root) {
    return nullptr;
  }
  for (QgsLayerTreeNode *n : root->children()) {
    if (QgsLayerTree::isGroup(n) && n->customProperty(prop).toBool()) {
      return QgsLayerTree::toGroup(n);
    }
  }
  return nullptr;
}

} // namespace

class TstSpatialCompanionRegistry : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() {
    const QString prefix =
        qEnvironmentVariable("QGIS_PREFIX_PATH", QStringLiteral(PALEO_QGIS_PREFIX_DEFAULT));
    QgsApplication::setPrefixPath(prefix, true);
    QgsApplication::initQgis();
  }

  void cleanupTestCase() {
    QgsProject::instance()->clear();
    QgsApplication::exitQgis();
  }

  void upsertCreatesAndUpdatesInPlaceWithoutLayerDeletion() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("inplace.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    SpatialCompanionLayerRegistry reg(&projectSvc);
    reg.setTargetChannel(LinkageChannel::A);

    QSignalSpy upSpy(&reg, &SpatialCompanionLayerRegistry::companionLayerUpserted);
    QSignalSpy rmSpy(&reg, &SpatialCompanionLayerRegistry::companionLayerRemoved);

    const auto fp1 = makeLineFootprint(QStringLiteral("sec-1"), QStringLiteral("line"),
                                       QStringLiteral("剖面 L1"), LinkageChannel::A,
                                       {{0, 0}, {100, 0}},
                                       {{QStringLiteral("sectionId"), QStringLiteral("sec-1")},
                                        {QStringLiteral("twtMs"), 1234.5}});
    reg.upsertFootprint(fp1);
    QCOMPARE(reg.activeCompanionLayerCount(), 1);
    QCOMPARE(upSpy.count(), 1);

    const QString layerId = reg.companionLayerId(QStringLiteral("sec-1"), QStringLiteral("line"));
    auto *vl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(layerId));
    QVERIFY(vl != nullptr);
    QCOMPARE(vl->featureCount(), 1LL);
    QVERIFY(vl->readOnly());
    QVERIFY(vl->customProperty(QStringLiteral("paleo.companionLayer")).toBool());
    QVERIFY(vl->customProperty(QStringLiteral("paleo.locked")).toBool());
    QVERIFY(vl->customProperty(QStringLiteral("paleo.snapEnabled")).toBool());

    // Simulate user customizing opacity and visibility checkbox.
    vl->setOpacity(0.42);
    QgsLayerTreeLayer *node = projectSvc.project()->layerTreeRoot()->findLayer(layerId);
    QVERIFY(node != nullptr);
    node->setItemVisibilityChecked(false);

    // Update footprint geometry/title/snappable in place.
    auto fp2 = makeLineFootprint(QStringLiteral("sec-1"), QStringLiteral("line"),
                                 QStringLiteral("剖面 L1 更新"), LinkageChannel::A,
                                 {{0, 0}, {250, 100}},
                                 {{QStringLiteral("sectionId"), QStringLiteral("sec-1")},
                                  {QStringLiteral("twtMs"), 1500.0}});
    fp2.snappable = false;
    reg.upsertFootprint(fp2);

    QCOMPARE(reg.companionLayerId(QStringLiteral("sec-1"), QStringLiteral("line")), layerId);
    QCOMPARE(qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(layerId)), vl);
    QCOMPARE(rmSpy.count(), 0);
    QCOMPARE(vl->name(), QStringLiteral("剖面 L1 更新"));
    QCOMPARE(vl->featureCount(), 1LL);
    QVERIFY(qAbs(vl->opacity() - 0.42) < 1e-6);
    QCOMPARE(projectSvc.project()->layerTreeRoot()->findLayer(layerId)->itemVisibilityChecked(),
             false);
    QVERIFY(!vl->customProperty(QStringLiteral("paleo.snapEnabled")).toBool());

    QgsFeature f;
    QVERIFY(vl->getFeatures().nextFeature(f));
    QCOMPARE(f.attribute(QStringLiteral("sectionId")).toString(), QStringLiteral("sec-1"));
    QCOMPARE(f.attribute(QStringLiteral("twtMs")).toDouble(), 1500.0);
    QVERIFY(qAbs(f.geometry().length() - std::hypot(250.0, 100.0)) < 1e-3);
  }

  void channelSwitchAndViewCloseControlLiveLayerLifecycle() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("lifecycle.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    ViewLinkageHub hub;
    SpatialCompanionLayerRegistry reg(&projectSvc);
    reg.setTargetChannel(LinkageChannel::A);
    connect(&hub, &ViewLinkageHub::footprintUpserted,
            &reg, &SpatialCompanionLayerRegistry::upsertFootprint);
    connect(&hub, &ViewLinkageHub::footprintRemoved,
            &reg, &SpatialCompanionLayerRegistry::removeFootprint);

    QVERIFY(hub.registerView(QStringLiteral("sec-a"), LinkageChannel::A,
                             ViewCapability::SupportsCursorSync, nullptr));
    QVERIFY(hub.registerView(QStringLiteral("sec-b"), LinkageChannel::B,
                             ViewCapability::SupportsCursorSync, nullptr));

    QVERIFY(hub.publishFootprint(makeLineFootprint(QStringLiteral("sec-a"), QStringLiteral("ln"),
                                                   QStringLiteral("A 线"), LinkageChannel::A,
                                                   {{0, 0}, {10, 10}})));
    QVERIFY(hub.publishFootprint(makeLineFootprint(QStringLiteral("sec-b"), QStringLiteral("ln"),
                                                   QStringLiteral("B 线"), LinkageChannel::B,
                                                   {{0, 0}, {20, 20}})));
    QCOMPARE(reg.activeCompanionLayerCount(), 1);
    QVERIFY(!reg.companionLayerId(QStringLiteral("sec-a"), QStringLiteral("ln")).isEmpty());
    QVERIFY(reg.companionLayerId(QStringLiteral("sec-b"), QStringLiteral("ln")).isEmpty());

    // Switch target channel to B -> A layer removed, B layer materialized.
    reg.setTargetChannel(LinkageChannel::B);
    QCOMPARE(reg.activeCompanionLayerCount(), 1);
    QVERIFY(reg.companionLayerId(QStringLiteral("sec-a"), QStringLiteral("ln")).isEmpty());
    QVERIFY(!reg.companionLayerId(QStringLiteral("sec-b"), QStringLiteral("ln")).isEmpty());

    // Unregister view B -> removes layer and prunes empty companion group.
    QVERIFY(hub.unregisterView(QStringLiteral("sec-b")));
    QCOMPARE(reg.activeCompanionLayerCount(), 0);
    QVERIFY(findGroupByProp(projectSvc.project()->layerTreeRoot(),
                            QStringLiteral("paleo.companionGroup")) == nullptr);

    // Channel None disables companion layer creation even if footprints exist.
    reg.setTargetChannel(LinkageChannel::None);
    QCOMPARE(reg.activeCompanionLayerCount(), 0);
  }

  void pinLayerToReferenceSurvivesViewCloseAndPreservesGeometry() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("pin.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    ViewLinkageHub hub;
    SpatialCompanionLayerRegistry reg(&projectSvc);
    connect(&hub, &ViewLinkageHub::footprintUpserted,
            &reg, &SpatialCompanionLayerRegistry::upsertFootprint);
    connect(&hub, &ViewLinkageHub::footprintRemoved,
            &reg, &SpatialCompanionLayerRegistry::removeFootprint);

    QVERIFY(hub.registerView(QStringLiteral("sec-pin"), LinkageChannel::A,
                             ViewCapability::SupportsCursorSync, nullptr));
    QVERIFY(hub.publishFootprint(makeLineFootprint(QStringLiteral("sec-pin"), QStringLiteral("ln"),
                                                   QStringLiteral("核心测线"), LinkageChannel::A,
                                                   {{10, 20}, {110, 20}},
                                                   {{QStringLiteral("markerId"),
                                                     QStringLiteral("mk-9")}})));

    const QString liveId = reg.companionLayerId(QStringLiteral("sec-pin"), QStringLiteral("ln"));
    QVERIFY(!liveId.isEmpty());

    const auto pinRes = reg.pinLayerToReference(liveId);
    QVERIFY2(pinRes.hasValue(), qPrintable(pinRes.message()));
    const QString pinnedId = pinRes.value();
    QVERIFY(!pinnedId.isEmpty());
    QVERIFY(pinnedId != liveId);

    // Close source view: companion layer disappears, pinned reference layer stays intact.
    QVERIFY(hub.unregisterView(QStringLiteral("sec-pin")));
    QVERIFY(projectSvc.project()->mapLayer(liveId) == nullptr);
    auto *pinned = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(pinnedId));
    QVERIFY(pinned != nullptr);
    QCOMPARE(pinned->featureCount(), 1LL);
    QVERIFY(!pinned->customProperty(QStringLiteral("paleo.companionLayer")).toBool());
    QVERIFY(pinned->customProperty(QStringLiteral("paleo.auxiliaryOverlay")).toBool());
    QVERIFY(pinned->customProperty(QStringLiteral("paleo.pinnedFromCompanion")).toBool());
    QVERIFY(pinned->readOnly());

    QgsFeature feat;
    QVERIFY(pinned->getFeatures().nextFeature(feat));
    QCOMPARE(feat.attribute(QStringLiteral("markerId")).toString(), QStringLiteral("mk-9"));
    QVERIFY(qAbs(feat.geometry().length() - 100.0) < 1e-3);

    QgsLayerTreeGroup *refGroup =
        projectSvc.project()->layerTreeRoot()->findGroup(QStringLiteral("06_Reference"));
    QVERIFY(refGroup != nullptr && refGroup->findLayer(pinnedId) != nullptr);

    // Pinning non-companion layer must fail cleanly.
    const auto pinFail = reg.pinLayerToReference(pinnedId);
    QVERIFY(!pinFail.hasValue());
    QVERIFY(!pinFail.message().isEmpty());
  }

  void companionLayersStayAboveOpaqueHorizonLayerInCustomOrder() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("order.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    LayerManifest manifest(tmp.filePath(QStringLiteral("order_manifest.sqlite")));
    QString err;
    QVERIFY2(manifest.open(&err), qPrintable(err));
    QgisLayerService layerSvc(&projectSvc, &manifest);
    QgisLayerOrganizer organizer(&projectSvc, &layerSvc);

    const QString gj = tmp.filePath(QStringLiteral("poly.geojson"));
    QFile f(gj);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(
        R"({"type":"FeatureCollection","features":[{"type":"Feature",)"
        R"("properties":{},"geometry":{"type":"Polygon",)"
        R"("coordinates":[[[0,0],[10,0],[10,10],[0,10],[0,0]]]}}]})");
    f.close();

    auto makeDecl = [&gj](const QString &id, const QString &horizon, const QString &group) {
      LayerDeclaration d;
      d.layerId = id;
      d.horizon = horizon;
      d.type = QStringLiteral("vector");
      d.source = gj;
      d.group = group;
      d.title = id;
      return d;
    };
    QVERIFY(layerSvc.declare(makeDecl(QStringLiteral("wells"), QString(), QStringLiteral("00_Data"))));
    QVERIFY(layerSvc.declare(makeDecl(QStringLiteral("d61.opaque"), QStringLiteral("D61"),
                                      QStringLiteral("02_Prediction"))));
    QVERIFY(layerSvc.declare(makeDecl(QStringLiteral("base.opaque"), QString(),
                                      QStringLiteral("01_Base"))));
    QgsMapLayer *wells = layerSvc.instantiate(QStringLiteral("wells"), &err);
    QgsMapLayer *horizonOpaque = layerSvc.instantiate(QStringLiteral("d61.opaque"), &err);
    QgsMapLayer *baseOpaque = layerSvc.instantiate(QStringLiteral("base.opaque"), &err);
    QVERIFY2(wells && horizonOpaque && baseOpaque, qPrintable(err));

    organizer.reorganize();
    QgsLayerTree *root = projectSvc.project()->layerTreeRoot();
    root->setCustomLayerOrder(root->layerOrder());
    root->setHasCustomLayerOrder(true);

    SpatialCompanionLayerRegistry reg(&projectSvc);
    reg.upsertFootprint(makeLineFootprint(QStringLiteral("sec-1"), QStringLiteral("ln"),
                                          QStringLiteral("伴生测线"), LinkageChannel::A,
                                          {{0, 0}, {50, 50}}));
    const QString compId = reg.companionLayerId(QStringLiteral("sec-1"), QStringLiteral("ln"));
    QgsMapLayer *comp = projectSvc.project()->mapLayer(compId);
    QVERIFY(comp != nullptr);

    auto checkOrder = [&]() {
      const auto order = root->customLayerOrder();
      const int ci = order.indexOf(comp);
      const int wi = order.indexOf(wells);
      const int hi = order.indexOf(horizonOpaque);
      const int bi = order.indexOf(baseOpaque);
      QVERIFY(ci >= 0 && wi >= 0 && hi >= 0 && bi >= 0);
      QVERIFY2(ci < wi && wi < hi && hi < bi,
               "expected companion < wells < horizonOpaque < baseOpaque");
    };
    checkOrder();
    organizer.reorganize();
    checkOrder();
  }

  void polygonAndEmptyFeatureUpdatesWorkCleanly() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("poly.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    SpatialCompanionLayerRegistry reg(&projectSvc);
    SpatialCompanionFootprint polyFp;
    polyFp.viewInstanceId = QStringLiteral("s3d-1");
    polyFp.footprintId = QStringLiteral("box");
    polyFp.title = QStringLiteral("三维工区框");
    polyFp.sourceViewType = QStringLiteral("seismic3d");
    polyFp.channel = LinkageChannel::A;
    polyFp.geometryKind = CompanionGeometryKind::Polygon;
    polyFp.crsWktOrAuthId = DataCatalog::localGridCrsWkt();
    polyFp.features.append({QStringLiteral("survey"), QStringLiteral("框"),
                            {{0, 0}, {100, 0}, {100, 80}, {0, 80}},
                            QStringLiteral("survey_box"), {}});
    reg.upsertFootprint(polyFp);

    const QString id = reg.companionLayerId(QStringLiteral("s3d-1"), QStringLiteral("box"));
    auto *vl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(id));
    QVERIFY(vl != nullptr);
    QCOMPARE(vl->geometryType(), Qgis::GeometryType::Polygon);
    QCOMPARE(vl->featureCount(), 1LL);

    QgsFeature feat;
    QVERIFY(vl->getFeatures().nextFeature(feat));
    QVERIFY(qAbs(feat.geometry().area() - 8000.0) < 1e-2);

    // Updating to empty features clears features in place without destroying layer.
    polyFp.features.clear();
    reg.upsertFootprint(polyFp);
    QCOMPARE(reg.companionLayerId(QStringLiteral("s3d-1"), QStringLiteral("box")), id);
    QCOMPARE(vl->featureCount(), 0LL);
  }

  void objectKeyDeduplicationThreeStatesAndPickReverseLookup() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("obj_dedup.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    SpatialCompanionLayerRegistry reg(&projectSvc);
    reg.setTargetChannel(LinkageChannel::A);

    const DataItemRef secRef{QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                             QStringLiteral("sec-99"), {}, {}};
    auto objFp = makeLineFootprint(QStringLiteral("object.seismic_section:sec-99"),
                                   QStringLiteral("section_line"),
                                   QStringLiteral("剖面 L99"), LinkageChannel::A,
                                   {{0, 0}, {200, 0}},
                                   {{QStringLiteral("sectionId"), QStringLiteral("sec-99")}});
    objFp.objectRef = secRef;
    objFp.visualState = CompanionVisualState::ReferenceVisible;
    reg.upsertFootprint(objFp);
    QCOMPARE(reg.activeCompanionLayerCount(), 1);

    const QString layerId = reg.companionLayerIdForObject(secRef, QStringLiteral("section_line"));
    QVERIFY(!layerId.isEmpty());
    auto *vl = qobject_cast<QgsVectorLayer *>(projectSvc.project()->mapLayer(layerId));
    QVERIFY(vl != nullptr);
    QCOMPARE(vl->customProperty(QStringLiteral("paleo.companionVisualState")).toString(),
             QStringLiteral("reference_visible"));

    // Second publisher (open active view) shares the SAME object key -> no duplicate layer, upgrades to Active!
    auto activeFp = objFp;
    activeFp.viewInstanceId = QStringLiteral("seismic_section:sec-99:view1");
    activeFp.visualState = CompanionVisualState::Active;
    reg.upsertFootprint(activeFp);
    QCOMPARE(reg.activeCompanionLayerCount(), 1);
    QCOMPARE(reg.companionLayerIdForObject(secRef, QStringLiteral("section_line")), layerId);
    QCOMPARE(vl->customProperty(QStringLiteral("paleo.companionVisualState")).toString(),
             QStringLiteral("active"));

    // Feature carries paleo_object_kind & paleo_object_id and reverse pick hits it.
    QgsFeature feat;
    QVERIFY(vl->getFeatures().nextFeature(feat));
    QCOMPARE(feat.attribute(QStringLiteral("paleo_object_kind")).toString(),
             QString::fromLatin1(DataItemKinds::kSeismicSectionObject));
    QCOMPARE(feat.attribute(QStringLiteral("paleo_object_id")).toString(), QStringLiteral("sec-99"));

    const auto hit = reg.pickCompanionObjectAt(100.0, 2.0, DataCatalog::localGridCrsWkt(), 10.0);
    QVERIFY(hit.has_value());
    QCOMPARE(hit->objectRef, secRef);
    const auto miss = reg.pickCompanionObjectAt(100.0, 80.0, DataCatalog::localGridCrsWkt(), 10.0);
    QVERIFY(!miss.has_value());

    // Closing the active view downgrades cleanly back to ReferenceVisible instead of deleting the layer.
    reg.removeFootprint(activeFp.viewInstanceId, QStringLiteral("section_line"));
    QCOMPARE(reg.activeCompanionLayerCount(), 1);
    QCOMPARE(vl->customProperty(QStringLiteral("paleo.companionVisualState")).toString(),
             QStringLiteral("reference_visible"));
  }

  void crossCrsNormalizedPickPrefersCloserNormalizedDistance() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY(projectSvc.createProject(tmp.filePath(QStringLiteral("cross_crs_pick.qgz"))));
    const auto cleanupProj = qScopeGuard([&] { projectSvc.project()->clear(); });

    SpatialCompanionLayerRegistry reg(&projectSvc);
    reg.setTargetChannel(LinkageChannel::A);

    // Layer 1 in EPSG:4326 (degrees): line at lat=0.0005 (~55m north of query at lat=0).
    // Raw distance in degrees (~0.0005) is numerically tiny compared to meters (~5m),
    // so unnormalized comparison would wrongly pick EPSG:4326 over a much closer EPSG:3857 line.
    const DataItemRef geoRef{QString::fromLatin1(DataItemKinds::kWellSection),
                             QStringLiteral("geo-far"), {}, {}};
    SpatialCompanionFootprint geoFp;
    geoFp.viewInstanceId = QStringLiteral("ws:geo-far");
    geoFp.footprintId = QStringLiteral("well_section_line");
    geoFp.title = QStringLiteral("地理坐标连井");
    geoFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kWellSection);
    geoFp.objectRef = geoRef;
    geoFp.channel = LinkageChannel::A;
    geoFp.geometryKind = CompanionGeometryKind::Polyline;
    geoFp.crsWktOrAuthId = QStringLiteral("EPSG:4326");
    geoFp.features.append({QStringLiteral("geo-far"), QStringLiteral("geo"),
                           {{-0.01, 0.0005}, {0.01, 0.0005}}, QStringLiteral("well_section_line"),
                           {{QStringLiteral("paleo_object_kind"), geoRef.kind},
                            {QStringLiteral("paleo_object_id"), geoRef.id}}});
    reg.upsertFootprint(geoFp);

    // Layer 2 in EPSG:3857 (meters): line at y=5m north of query at (0, 0).
    const DataItemRef projRef{QString::fromLatin1(DataItemKinds::kSeismicSectionObject),
                              QStringLiteral("proj-near"), {}, {}};
    SpatialCompanionFootprint projFp;
    projFp.viewInstanceId = QStringLiteral("ss:proj-near");
    projFp.footprintId = QStringLiteral("section_line");
    projFp.title = QStringLiteral("投影坐标剖面");
    projFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    projFp.objectRef = projRef;
    projFp.channel = LinkageChannel::A;
    projFp.geometryKind = CompanionGeometryKind::Polyline;
    projFp.crsWktOrAuthId = QStringLiteral("EPSG:3857");
    projFp.features.append({QStringLiteral("proj-near"), QStringLiteral("proj"),
                            {{-1000.0, 5.0}, {1000.0, 5.0}}, QStringLiteral("section_line"),
                            {{QStringLiteral("paleo_object_kind"), projRef.kind},
                             {QStringLiteral("paleo_object_id"), projRef.id}}});
    reg.upsertFootprint(projFp);

    // Query at (0, 0) in EPSG:3857 with tolerance 100m: both are within tolerance,
    // but proj-near (5/100 = 0.05) MUST win over geo-far (~55/100 = 0.55).
    const auto hit = reg.pickCompanionObjectAt(0.0, 0.0, QStringLiteral("EPSG:3857"), 100.0);
    QVERIFY(hit.has_value());
    QCOMPARE(hit->objectRef, projRef);
  }
};

QTEST_MAIN(TstSpatialCompanionRegistry)
#include "tst_spatialcompanionregistry.moc"
