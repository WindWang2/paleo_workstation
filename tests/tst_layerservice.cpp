#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>

#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmapsettings.h>
#include <qgsproject.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <qgspointxy.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>

#include "../src/catalog/datacatalog.h"
#include "../src/qgis/qgiseditingservice.h"
#include "../src/metadata/paleoprojectstore.h"
#include "../src/metadata/layermanifest.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/services/errorhub.h"

// Fixture path: prefer the build-provided define, else derive from this file's
// location so standalone g++ builds work too.
static QString fixtureGpkg()
{
#ifdef FIXTURE_GPKG
  return QStringLiteral(FIXTURE_GPKG);
#else
  const QString testsDir = QFileInfo(QString::fromUtf8(__FILE__)).absolutePath();
  return QDir(testsDir).absoluteFilePath(QStringLiteral("../testdata/fixture.gpkg"));
#endif
}

static LayerDeclaration decl(const QString &layerId, const QString &horizon,
                             const QString &type = QStringLiteral("vector"))
{
  LayerDeclaration d;
  d.layerId = layerId;
  d.horizon = horizon;
  d.type = type;
  d.source = fixtureGpkg() + QStringLiteral("|layername=basin");
  d.styleRef = QStringLiteral("styles/%1.qml").arg(layerId);
  d.group = QStringLiteral("04_SingleFactor");
  return d;
}

// §37 spine acceptance: manifest is the layer-SET authority; the service
// materializes only the active horizon's declared layers into QgsProject.
class TestLayerService : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase()
  {
    QVERIFY(QgsApplication::instance() != nullptr);
    QVERIFY2(QFile::exists(fixtureGpkg()),
             qPrintable(QStringLiteral("fixture missing: %1").arg(fixtureGpkg())));
  }

  void cleanup()
  {
    // Tests share the QgsProject singleton via the null-projectSvc fallback.
    QgsProject::instance()->removeAllMapLayers();
  }

  // (a) declare 3 layers on 2 horizons → all()==3, forHorizon splits correctly
  void declaredSetSplitsByHorizon()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QString err;
    QVERIFY2(manifest.open(&err), qPrintable(err));

    QgisLayerService svc(nullptr, &manifest);
    QVERIFY2(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1")), &err), qPrintable(err));
    QVERIFY(svc.declare(decl(QStringLiteral("faults.T1"), QStringLiteral("T1"))));
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));
    // upsert of an existing id must not duplicate the declaration
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));

    QCOMPARE(manifest.all().size(), 3);
    QCOMPARE(svc.declared().size(), 3);

    const QVector<LayerDeclaration> t1 = manifest.forHorizon(QStringLiteral("T1"));
    QCOMPARE(t1.size(), 2);
    QCOMPARE(manifest.forHorizon(QStringLiteral("T2")).size(), 1);
    QCOMPARE(manifest.forHorizon(QStringLiteral("T9")).size(), 0);
    QCOMPARE(manifest.horizons(), QStringList({QStringLiteral("T1"), QStringLiteral("T2")}));

    // remove drops the declaration
    QVERIFY(manifest.remove(QStringLiteral("faults.T1")));
    QCOMPARE(manifest.all().size(), 2);
    QCOMPARE(manifest.forHorizon(QStringLiteral("T1")).size(), 1);
  }

  // (b) instantiateHorizon("T1") materializes only T1 layers
  void instantiateHorizonMaterializesOnlyTarget()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));
    QVERIFY(svc.declare(decl(QStringLiteral("faults.T1"), QStringLiteral("T1"))));
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));

    QCOMPARE(svc.instantiateHorizon(QStringLiteral("T1")), 2);

    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T1")));
    QVERIFY(svc.isInstantiated(QStringLiteral("faults.T1")));
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T2")));

    QgsMapLayer *l = svc.layer(QStringLiteral("facies.T1"));
    QVERIFY(l != nullptr);
    QVERIFY2(l->isValid(), "instantiated layer must be valid");
    QVERIFY(svc.layer(QStringLiteral("facies.T2")) == nullptr);
    QCOMPARE(QgsProject::instance()->mapLayers().size(), 2);

    // on-demand instantiation of an undeclared id fails with an error
    QString err;
    QVERIFY(svc.instantiate(QStringLiteral("ghost.layer"), &err) == nullptr);
    QVERIFY(!err.isEmpty());
    QCOMPARE(QgsProject::instance()->mapLayers().size(), 2);
  }

  // (b2) 坏源声明：setActiveHorizon/instantiateHorizon 的失败层不进工程，
  // 计数只算成功层，失败原因经 horizonInstantiationFailed 上抛——修复前
  // 失败被无声吞掉（nullptr error），层位切换后缺源图层直接消失无迹。
  void instantiateHorizonSurfacesFailures()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));
    LayerDeclaration bad = decl(QStringLiteral("faults.T1"), QStringLiteral("T1"));
    bad.title = QStringLiteral("T1 断层线");
    bad.source = QStringLiteral("/nonexistent-dir-42/ghost.gpkg|layername=x");
    QVERIFY(svc.declare(bad));

    QSignalSpy failures(&svc, &QgisLayerService::horizonInstantiationFailed);
    svc.setActiveHorizon(QStringLiteral("T1"));
    QCOMPARE(failures.size(), 1);
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T1")));
    QVERIFY(!svc.isInstantiated(QStringLiteral("faults.T1"))); // 坏层不进工程
    const QVariantList args = failures.first();
    QCOMPARE(args.value(0).toString(), QStringLiteral("T1"));
    const QStringList reasons = args.value(1).toStringList();
    QCOMPARE(reasons.size(), 1);
    QVERIFY2(reasons.first().contains(QStringLiteral("T1 断层线")),
             qPrintable(reasons.first()));
    QVERIFY(!reasons.first().isEmpty());

    // 全部成功的层位不发信号（无噪音）。
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));
    failures.clear();
    svc.setActiveHorizon(QStringLiteral("T2"));
    QCOMPARE(failures.size(), 0);
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T2")));
  }

  // (c) setActiveHorizon T1→T2 swaps instances; T1 declarations persist
  void activeHorizonSwapsInstances()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));
    QVERIFY(svc.declare(decl(QStringLiteral("faults.T1"), QStringLiteral("T1"))));
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));

    svc.setActiveHorizon(QStringLiteral("T1"));
    QCOMPARE(svc.activeHorizon(), QStringLiteral("T1"));
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T1")));
    QVERIFY(svc.isInstantiated(QStringLiteral("faults.T1")));
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T2")));
    QCOMPARE(QgsProject::instance()->mapLayers().size(), 2);

    svc.setActiveHorizon(QStringLiteral("T2"));
    QCOMPARE(svc.activeHorizon(), QStringLiteral("T2"));
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T1")));
    QVERIFY(!svc.isInstantiated(QStringLiteral("faults.T1")));
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T2")));
    QVERIFY(svc.layer(QStringLiteral("facies.T1")) == nullptr);
    QCOMPARE(QgsProject::instance()->mapLayers().size(), 1);

    // declarations survive instance release — manifest is the authority
    QCOMPARE(manifest.all().size(), 3);
    QCOMPARE(manifest.forHorizon(QStringLiteral("T1")).size(), 2);

    // explicit release also drops only instances
    svc.releaseHorizon(QStringLiteral("T2"));
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T2")));
    QCOMPARE(QgsProject::instance()->mapLayers().size(), 0);
    QCOMPARE(manifest.all().size(), 3);
  }

  // (h) releaseHorizon 遇编辑中图层：经编辑服务回滚——busy 标记随会话释放，
  //     图层仍被工程正常注销。未注入服务的裸用路径维持旧行为（rollback 照做）。
  void releaseHorizonRollsBackThroughEditingService()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    // 编辑会话会在源文件上开写句柄——用夹具副本，不动共享 testdata。
    const QString gpkgCopy = tmp.filePath(QStringLiteral("facies_copy.gpkg"));
    QVERIFY2(QFile::copy(fixtureGpkg(), gpkgCopy), qPrintable(gpkgCopy));
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    LayerDeclaration editable = decl(QStringLiteral("facies.T1"), QStringLiteral("T1"));
    editable.source = gpkgCopy + QStringLiteral("|layername=basin");
    QVERIFY(svc.declare(editable));
    QCOMPARE(svc.instantiateHorizon(QStringLiteral("T1")), 1);
    auto *vl = qobject_cast<QgsVectorLayer *>(svc.layer(QStringLiteral("facies.T1")));
    QVERIFY(vl != nullptr && vl->isValid());

    PaleoProjectStore store;
    QgisEditingService editSvc(&store);
    svc.setEditingService(&editSvc);

    QString err;
    QVERIFY2(editSvc.beginEdit(vl, &err), qPrintable(err));
    QVERIFY(store.layerBusy(QStringLiteral("facies.T1"))); // busyKey = paleoLayerId 盖章值
    QVERIFY(vl->isEditable());

    QSignalSpy rolledSpy(&editSvc, &QgisEditingService::editRolledBack);
    svc.releaseHorizon(QStringLiteral("T1"));

    QVERIFY(!store.layerBusy(QStringLiteral("facies.T1"))); // busy 随会话释放
    QCOMPARE(rolledSpy.count(), 1);
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T1")));
    QCOMPARE(QgsProject::instance()->mapLayers().size(), 0);
    QCOMPARE(manifest.all().size(), 1); // 声明仍是权威
  }

  // (d) manifest roundtrip: a fresh LayerManifest over the same sqlite file
  // sees the previously declared set intact
  void manifestSurvivesReopen()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("project.sqlite"));

    {
      LayerManifest manifest(dbPath);
      QString err;
      QVERIFY2(manifest.open(&err), qPrintable(err));
      QVERIFY(manifest.upsert(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));
      QVERIFY(manifest.upsert(decl(QStringLiteral("faults.T1"), QStringLiteral("T1"))));
      QVERIFY(manifest.upsert(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));
    }

    {
      LayerManifest reopened(dbPath);
      QString err;
      QVERIFY2(reopened.open(&err), qPrintable(err));
      const QVector<LayerDeclaration> all = reopened.all();
      QCOMPARE(all.size(), 3);
      QCOMPARE(reopened.forHorizon(QStringLiteral("T1")).size(), 2);
      QCOMPARE(reopened.forHorizon(QStringLiteral("T2")).size(), 1);

      // fields roundtrip exactly; instantiated stays a runtime-only false
      const LayerDeclaration &f = all.at(0); // ordered by layer_id: facies.T1
      QCOMPARE(f.layerId, QStringLiteral("facies.T1"));
      QCOMPARE(f.horizon, QStringLiteral("T1"));
      QCOMPARE(f.type, QStringLiteral("vector"));
      QCOMPARE(f.source, fixtureGpkg() + QStringLiteral("|layername=basin"));
      QCOMPARE(f.styleRef, QStringLiteral("styles/facies.T1.qml"));
      QCOMPARE(f.group, QStringLiteral("04_SingleFactor"));
      QCOMPARE(f.instantiated, false);
    }
  }

  // (e) project->clear() deletes layers out from under the service — the
  // m_instances cache must purge so re-instantiate returns a fresh live layer
  // (review: dangling m_instances crash).
  void projectClearPurgesInstances()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));

    QgsMapLayer *first = svc.instantiate(QStringLiteral("facies.T1"));
    QVERIFY(first);
    QVERIFY(first->isValid());
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T1")));

    // clear() deletes every layer — cached pointers must die with them.
    QgsProject::instance()->clear();
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T1")));
    QVERIFY(svc.layer(QStringLiteral("facies.T1")) == nullptr);

    // Re-instantiate must hand back a live layer, never the stale pointer.
    // (A recycled heap address is legal — what matters is validity, and that
    // the layer is actually registered in the project.)
    QString err;
    QgsMapLayer *second = svc.instantiate(QStringLiteral("facies.T1"), &err);
    QVERIFY2(second && second->isValid(), qPrintable(err));
    QVERIFY(QgsProject::instance()->mapLayers().values().contains(second));
    QCOMPARE(svc.layer(QStringLiteral("facies.T1")), second);
  }

  // (f) canvas bound to the project: instantiate() lands on
  // mapSettings().layers(), release removes it (review: canvas never bound).
  void canvasTracksInstantiatedLayers()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));

    // Bare controller — no sibling QgisProjectService — binds the
    // QgsProject::instance() fallback, same project the service writes to.
    QgisCanvasController ctl;
    QgsMapCanvas *canvas = ctl.canvas();
    QVERIFY(canvas);

    QVERIFY(svc.instantiate(QStringLiteral("facies.T1")));
    // QgsLayerTreeMapCanvasBridge defers its layer-set sync onto the event
    // loop — wait for it rather than asserting on the pending state.
    QTRY_VERIFY(canvas->mapSettings().layers().contains(
        svc.layer(QStringLiteral("facies.T1"))));

    // Canvas destination CRS is the pinned datum-free engineering grid —
    // not the fixture layer's EPSG:4326.
    const QgsCoordinateReferenceSystem dest = canvas->mapSettings().destinationCrs();
    QVERIFY(dest.isValid());
    QVERIFY2(dest.authid().isEmpty(), qPrintable(dest.authid()));
    QVERIFY(!dest.isGeographic());

    svc.releaseHorizon(QStringLiteral("T1"));
    QTRY_VERIFY(canvas->mapSettings().layers().isEmpty());
  }

  // (g) local grid CRS is a datum-free engineering CRS (PROJECT_AREA_PLAN
  // autoplan-eng): metre axes, empty authid, non-geographic, and NO
  // QgsCoordinateTransform path to EPSG:4326.
  void localGridCrsIsDatumFreeEngineering()
  {
    const QgsCoordinateReferenceSystem local =
        QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
    QVERIFY2(local.isValid(), "local grid WKT must parse into a valid CRS");
    QVERIFY2(local.authid().isEmpty(), qPrintable(local.authid()));
    QVERIFY(!local.isGeographic());
    QCOMPARE(local.mapUnits(), Qgis::DistanceUnit::Meters);

    QgsCoordinateTransform toWgs(local,
                                 QgsCoordinateReferenceSystem(QStringLiteral("EPSG:4326")),
                                 QgsProject::instance());
    QVERIFY2(!toWgs.isValid(),
             "engineering CRS must NOT transform to EPSG:4326");
  }

  // (h) manifest read failure must surface as a READ failure, not the
  // misleading "no layer declaration" (review: error text misattribution).
  void instantiateReportsManifestReadFailure()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    // A manifest path rooted under a regular FILE can never open its sqlite.
    const QString blocker = tmp.filePath(QStringLiteral("blocker"));
    {
      QFile f(blocker);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("x");
    }
    LayerManifest manifest(blocker + QStringLiteral("/project.sqlite"));
    QgisLayerService svc(nullptr, &manifest);

    QString err;
    QVERIFY(svc.instantiate(QStringLiteral("facies.T1"), &err) == nullptr);
    QVERIFY2(!err.isEmpty(), "a manifest read failure must produce an error");
    QVERIFY2(!err.contains(QStringLiteral("no layer declaration")),
             qPrintable(err));
  }

  // (i) P1-07 / MEM-04: destroyed layer does not crash isEditingAnyLayer()
  void destroyedLayerDoesNotCrashIsEditingAnyLayer()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString copyGpkg = tmp.filePath(QStringLiteral("fixture.gpkg"));
    QVERIFY(QFile::copy(fixtureGpkg(), copyGpkg));

    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QString err;
    QVERIFY2(manifest.open(&err), qPrintable(err));

    LayerDeclaration d = decl(QStringLiteral("facies.T1"), QStringLiteral("T1"));
    d.source = copyGpkg + QStringLiteral("|layername=basin");

    QgisLayerService svc(nullptr, &manifest);
    QVERIFY2(svc.declare(d, &err), qPrintable(err));

    QgsMapLayer *ml = svc.instantiate(QStringLiteral("facies.T1"), &err);
    QVERIFY2(ml, qPrintable(err));
    auto *vl = qobject_cast<QgsVectorLayer *>(ml);
    QVERIFY(vl);
    QVERIFY(vl->startEditing());
    QVERIFY(vl->isEditable());

    QString editingName;
    QVERIFY(svc.isEditingAnyLayer(&editingName));
    QCOMPARE(svc.layer(QStringLiteral("facies.T1")), ml);
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T1")));

    // Externally remove / destroy the layer from QgsProject
    QgsProject::instance()->removeMapLayer(ml->id());
    // In QGIS, removeMapLayer deletes the QObject.
    // QPointer automatically resets to nullptr.

    // Calling isEditingAnyLayer() must NOT dereference dangling memory or crash
    QVERIFY(!svc.isEditingAnyLayer(&editingName));
    QCOMPARE(svc.layer(QStringLiteral("facies.T1")), nullptr);
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T1")));
  }

  // (#483) refreshBasemaps 只读分支的卸除失败不得被吞——编辑中的底图层挡住
  // removeDeclaration 时，必须经 ErrorHub 入账（此前静默失败，旧底图残留
  // 且无人知晓）。
  void refreshBasemapsSurfacesRemovalFailure()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString copyGpkg = tmp.filePath(QStringLiteral("fixture.gpkg"));
    QVERIFY(QFile::copy(fixtureGpkg(), copyGpkg));

    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QString err;
    QVERIFY2(manifest.open(&err), qPrintable(err));

    QgisProjectService projectSvc;
    QVERIFY2(projectSvc.createProject(tmp.filePath(QStringLiteral("proj.qgz"))),
             qPrintable(projectSvc.lastErrors().join(QLatin1Char(';'))));

    QgisLayerService svc(&projectSvc, &manifest);
    LayerDeclaration d;
    d.layerId = QStringLiteral("basemap.hillshade");
    d.type = QStringLiteral("mbtiles");
    d.source = copyGpkg;
    QVERIFY2(svc.declare(d, &err), qPrintable(err));
    // 工程内放一个带同 paleoLayerId 的编辑中矢量层——removeDeclaration 的
    // 「编辑中不可静默销毁」防线必然拒绝。
    auto *vl = new QgsVectorLayer(
        copyGpkg + QStringLiteral("|layername=basin"),
        QStringLiteral("stale-basemap"), QStringLiteral("ogr"));
    vl->setCustomProperty(QStringLiteral("paleoLayerId"),
                          QStringLiteral("basemap.hillshade"));
    QVERIFY(vl->isValid());
    projectSvc.project()->addMapLayer(vl);
    QVERIFY(vl->startEditing());

    ErrorHub hub;
    ErrorHub::installGlobal(&hub);
    struct HubGuard
    {
      ~HubGuard() { ErrorHub::installGlobal(nullptr); }
    } hubGuard;

    // 底图未启用（缺省 mapConfiguration）→ 走卸除分支 → removeDeclaration
    // 因编辑中被拒 → 必须入账（修复前：静默吞掉，hub 空）。
    svc.refreshBasemaps();
    QVERIFY2(hub.size() >= 1, "removal failure swallowed");
    bool sawBasemapRemoval = false;
    for (const ErrorHub::Entry &e : hub.entries())
      if (e.title == QStringLiteral("离线底图卸除失败") &&
          e.text.contains(QStringLiteral("编辑")))
        sawBasemapRemoval = true;
    QVERIFY2(sawBasemapRemoval, "no basemap removal entry in error hub");
    // 声明仍在（拒绝卸除，非误删）。
    QVERIFY(!svc.declaration(QStringLiteral("basemap.hillshade")).layerId.isEmpty());
  }

  void crsLessLayerStaysUnlabeledOnEngineeringGrid()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QgisProjectService projectSvc;
    QVERIFY2(projectSvc.createProject(tmp.filePath(QStringLiteral("proj.qgz"))),
             qPrintable(projectSvc.lastErrors().join(QLatin1Char(';'))));
    QVERIFY(projectSvc.project()->crs().type() == Qgis::CrsType::Engineering);

    QgsVectorLayer memory(QStringLiteral("Point"), QStringLiteral("nosrs"), QStringLiteral("memory"));
    QVERIFY(memory.isValid());
    memory.setCrs(QgsCoordinateReferenceSystem());
    QVERIFY(!memory.crs().isValid());
    QgsFeature feature(memory.fields());
    feature.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(10, 20)));
    QVERIFY(memory.dataProvider()->addFeature(feature));
    const QString path = tmp.filePath(QStringLiteral("nosrs.gpkg"));
    QString writeError;
    QgsVectorFileWriter::SaveVectorOptions options;
    options.driverName = QStringLiteral("GPKG");
    options.layerName = QStringLiteral("wells");
    QCOMPARE(QgsVectorFileWriter::writeAsVectorFormatV3(
                 &memory, path, QgsCoordinateTransformContext(), options, &writeError),
             QgsVectorFileWriter::NoError);

    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QString err;
    QVERIFY2(manifest.open(&err), qPrintable(err));
    QgisLayerService svc(&projectSvc, &manifest);
    LayerDeclaration d;
    d.layerId = QStringLiteral("wells.NOSRS");
    d.type = QStringLiteral("vector");
    d.source = path + QStringLiteral("|layername=wells");
    QVERIFY2(svc.declare(d, &err), qPrintable(err));
    auto *layer = svc.instantiate(d.layerId, &err);
    QVERIFY2(layer, qPrintable(err));
    QVERIFY(!layer->crs().isValid());
    QCOMPARE(layer->crs().authid(), QString());
    QVERIFY(layer->customProperty(QStringLiteral("paleoCrsProvenance")).toString()
            != QLatin1String("confirmed_project_crs"));

    PaleoGeoreference reference;
    reference.kind = QStringLiteral("crs");
    reference.sourceCrs = QStringLiteral("EPSG:3857");
    reference.targetCrs = QStringLiteral("EPSG:4326");
    projectSvc.setGeoreference(reference);
    QVERIFY(projectSvc.project()->crs().isValid());
    QVERIFY(projectSvc.project()->crs().type() != Qgis::CrsType::Engineering);
    LayerDeclaration confirmedDecl = d;
    confirmedDecl.layerId = QStringLiteral("wells.CONFIRMED");
    QVERIFY2(svc.declare(confirmedDecl, &err), qPrintable(err));
    auto *confirmed = svc.instantiate(confirmedDecl.layerId, &err);
    QVERIFY2(confirmed, qPrintable(err));
    QCOMPARE(confirmed->crs().authid(), QStringLiteral("EPSG:3857"));
    QCOMPARE(confirmed->customProperty(QStringLiteral("paleoCrsProvenance")).toString(),
             QStringLiteral("confirmed_project_crs"));
  }

  // QGS-14：缓存中的无效层必须被丢弃并按清单重建。
  void instantiateRebuildsInvalidCachedLayer()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T1"), QStringLiteral("T1"))));
    QString err;
    auto *first = svc.instantiate(QStringLiteral("facies.T1"), &err);
    QVERIFY2(first && first->isValid(), qPrintable(err));
    first->setDataSource(QStringLiteral("/nonexistent/missing-qgs14.gpkg|layername=basin"),
                         QStringLiteral("broken"), QStringLiteral("ogr"));
    QVERIFY(!first->isValid());
    const QString brokenId = first->id();
    auto *rebuilt = svc.instantiate(QStringLiteral("facies.T1"), &err);
    QVERIFY2(rebuilt && rebuilt->isValid(), qPrintable(err));
    QVERIFY(!rebuilt->source().contains(QStringLiteral("missing-qgs14")));
    QVERIFY(!QgsProject::instance()->mapLayer(brokenId));
    QCOMPARE(QgsProject::instance()->mapLayer(rebuilt->id()), rebuilt);
  }

  // QGS-15：setActiveHorizon 不得静默回滚未保存编辑。
  void setActiveHorizonRefusesUnsavedEdits()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString gpkgCopy = tmp.filePath(QStringLiteral("facies_copy.gpkg"));
    QVERIFY(QFile::copy(fixtureGpkg(), gpkgCopy));
    LayerManifest manifest(tmp.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(manifest.open());
    QgisLayerService svc(nullptr, &manifest);
    LayerDeclaration t1 = decl(QStringLiteral("facies.T1"), QStringLiteral("T1"));
    t1.source = gpkgCopy + QStringLiteral("|layername=basin");
    QVERIFY(svc.declare(t1));
    QVERIFY(svc.declare(decl(QStringLiteral("facies.T2"), QStringLiteral("T2"))));
    svc.setActiveHorizon(QStringLiteral("T1"));
    auto *vl = qobject_cast<QgsVectorLayer *>(svc.layer(QStringLiteral("facies.T1")));
    QVERIFY(vl && vl->isValid());
    QVERIFY(vl->startEditing());
    QVERIFY(vl->isEditable());
    svc.setActiveHorizon(QStringLiteral("T2"));
    QCOMPARE(svc.activeHorizon(), QStringLiteral("T1"));
    QVERIFY(vl->isEditable());
    QVERIFY(svc.isInstantiated(QStringLiteral("facies.T1")));
    QVERIFY(vl->rollBack());
    svc.setActiveHorizon(QStringLiteral("T2"));
    QCOMPARE(svc.activeHorizon(), QStringLiteral("T2"));
    QVERIFY(!svc.isInstantiated(QStringLiteral("facies.T1")));
  }
};

int main(int argc, char *argv[])
{
  QgsApplication app(argc, argv, false);
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  TestLayerService tc;
  const int rc = QTest::qExec(&tc, argc, argv);
  QgsApplication::exitQgis();
  return rc;
}

#include "tst_layerservice.moc"
