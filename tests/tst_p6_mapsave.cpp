#include <QtTest>
#include <algorithm>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUndoStack>

#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransformcontext.h>
#include <qgsfeature.h>
#include <qgsfields.h>
#include <qgsgeometry.h>
#include <qgsproject.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <QVector>

#include "../src/catalog/datacatalog.h"
#include "../src/metadata/layermanifest.h"
#include "../src/metadata/mapversionstore.h"
#include "../src/metadata/paleoprojectstore.h"
#include "../src/qgis/faciespartitioneditor.h"
#include "../src/qgis/faciespartitionstate.h"
#include "../src/qgis/mappingartifactwriter.h"
#include "../src/qgis/mappingfeatureidentity.h"
#include "../src/qgis/qgiseditingservice.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprocessingservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/services/paleotaskservice.h"
#include "../src/ui/pages/mappingworkbenchpage.h"
#include "../src/workflow/workflows.h"
#include "../src/qgis/mappinglocalgrid.h"
#include "../src/workflow/workflows_internal.h"
#include "../src/workflow/mapediteventhistory.h"
#include "../src/workflow/mappingworkbench.h"
#include "../src/workflow/mapversioncontroller.h"

namespace {
QVariantMap eventAt(const QString &id, const QString &uid, const QString &stamp) {
  return {{"event_id", id}, {"before_uid", uid}, {"after_uid", uid}, {"action", "revise_geometry"},
          {"timestamp", stamp}, {"target_object_id", uid}, {"before_geometry", stamp}};
}
CatalogVersion versionWith(const QString &id, const QVariantList &events, const QString &parent, bool delta) {
  CatalogVersion version;
  version.id = id;
  version.extra.insert("spatial_edit_events", events);
  if (delta) {
    version.extra.insert("spatial_edit_history", QVariantMap{
        {"schema", QString::fromLatin1(paleo::mapedit::kSpatialHistorySchema)},
        {"parent_version_id", parent}, {"parent_encoding", parent.isEmpty() ? "cumulative" : "delta"}});
  }
  return version;
}
QVariantList hierarchySchema() {
  QVariantList schema;
  const QStringList parents{"河流", "河流", "三角洲", "三角洲", "湖泊"};
  const QStringList children{"河道", "河道", "河道", "河道", "浅湖"};
  const QStringList leaves{"主槽", "边滩", "主槽", "边滩", "湖泥"};
  for (int i = 0; i < 5; ++i)
    schema << QVariantMap{{"code", i + 1},
                          {"name", parents[i] + leaves[i]},
                          {"facies", parents[i]},
                          {"subfacies", children[i]},
                          {"microfacies", leaves[i]},
                          {"color", i < 2 ? "#97B4CE" : "#F2D28B"}};
  return schema;
}
struct EditBench {
  QTemporaryDir dir;
  DataCatalog catalog;
  QgisProjectService project;
  PaleoProjectStore store;
  LayerManifest manifest{dir.filePath(QStringLiteral("project.sqlite"))};
  QgisLayerService layers{&project, &manifest};
  QgisProcessingService processing{&store};
  ConstraintWorkflow constraints{&processing, &layers};
  MappingWorkbench work{&layers, &processing, &project, &constraints};
  bool open() {
    if (!dir.isValid() || !catalog.open(dir.path()) || !project.createProject(dir.filePath(QStringLiteral("project.qgz"))) ||
        !manifest.open())
      return false;
    store.setProjectPaths(project.projectPath(), dir.filePath(QStringLiteral("project.gpkg")),
                          dir.filePath(QStringLiteral("project.sqlite")));
    constraints.setStore(&store);
    constraints.setCatalog(&catalog, dir.path());
    project.setDeclarationProvider([this](QVector<LayerDeclaration> *out, QString *error) {
      return layers.tryDeclared(out, error);
    });
    processing.setProject(project.project());
    work.bindCatalog(&catalog, dir.path());
    return true;
  }
};
struct GridCase {
  const char *name;
  QgsCoordinateReferenceSystem crs;
  bool accept;
  bool projectGrid;
};
QVector<GridCase> localGridCases() {
  QgsCoordinateReferenceSystem other;
  other.createFromWkt(QStringLiteral(
      "ENGCRS[\"Shifted metre grid\",EDATUM[\"Other engineering datum\"],CS[Cartesian,2],"
      "AXIS[\"easting\",east,ORDER[1],LENGTHUNIT[\"metre\",1]],"
      "AXIS[\"northing\",north,ORDER[2],LENGTHUNIT[\"metre\",1]]]"));
  return {{"project", QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()), true, true},
          {"engineering", other, true, false},
          {"geographic", QgsCoordinateReferenceSystem::fromEpsgId(4326), false, false},
          {"projected", QgsCoordinateReferenceSystem::fromEpsgId(3857), false, false},
          {"invalid", QgsCoordinateReferenceSystem(), false, false}};
}
bool saveOneGeometry(EditBench &bench, QgsVectorLayer *layer, const QString &draft, const QString &wkt,
                     QString *versionId, QString *eventId, QString *error) {
  if (!layer->startEditing()) {
    if (error) *error = QStringLiteral("无法开始编辑");
    return false;
  }
  QgsFeature feature;
  if (!layer->getFeatures().nextFeature(feature)) {
    if (error) *error = QStringLiteral("工作副本没有图斑");
    return false;
  }
  layer->beginEditCommand(QStringLiteral("revise"));
  QgsGeometry geometry = QgsGeometry::fromWkt(wkt);
  if (!layer->changeGeometry(feature.id(), geometry)) {
    if (error) *error = QStringLiteral("无法修改几何");
    return false;
  }
  layer->endEditCommand();
  auto *observer = MappingFeatureIdentity::Observer::of(layer);
  if (!observer || observer->changes().size() != 1) {
    if (error)
      *error = QStringLiteral("本轮空间变更数 %1").arg(observer ? observer->changes().size() : -1);
    return false;
  }
  if (!layer->commitChanges()) {
    if (error) *error = layer->commitErrors().join(';');
    return false;
  }
  if (!bench.work.saveEditingVersion(draft, error)) return false;
  const auto saved = bench.work.versionForLayer(draft);
  const auto events = saved.extra.value(QStringLiteral("spatial_edit_events")).toList();
  if (events.size() != 1 || saved.id.isEmpty()) {
    if (error) *error = QStringLiteral("本轮事件数 %1").arg(events.size());
    return false;
  }
  if (versionId) *versionId = saved.id;
  if (eventId) *eventId = events.first().toMap().value(QStringLiteral("event_id")).toString();
  return eventId && !eventId->isEmpty();
}
bool roundStoresOnlyItself(const DataCatalog &catalog, const QString &versionId, const QString &eventId,
                           const QString &parentId, QString *error) {
  const auto saved = catalog.versionById(versionId);
  const auto events = saved.extra.value(QStringLiteral("spatial_edit_events")).toList();
  if (events.size() != 1 || events.first().toMap().value(QStringLiteral("event_id")).toString() != eventId) {
    if (error) *error = QStringLiteral("版本 %1 的本轮事件不是 1 条").arg(versionId);
    return false;
  }
  const auto link = saved.extra.value(QStringLiteral("spatial_edit_history")).toMap();
  if (link.value(QStringLiteral("schema")).toString() != QLatin1String(paleo::mapedit::kSpatialHistorySchema)) {
    if (error) *error = QStringLiteral("版本 %1 不是增量编辑历史").arg(versionId);
    return false;
  }
  if (!parentId.isEmpty() && link.value(QStringLiteral("parent_version_id")).toString() != parentId) {
    if (error) *error = QStringLiteral("版本 %1 的父版本不是上一轮").arg(versionId);
    return false;
  }
  return true;
}
bool writeBoundary(const QString &path, const QgsCoordinateReferenceSystem &crs, QString *error) {
  QgsVectorLayer memory(QStringLiteral("Polygon?field=name:string"), QStringLiteral("boundary"), QStringLiteral("memory"));
  if (!memory.isValid() || !memory.dataProvider()) return false;
  if (crs.isValid()) memory.setCrs(crs);
  QgsFeature feature(memory.fields());
  feature.setAttribute(0, QStringLiteral("edge"));
  feature.setGeometry(QgsGeometry::fromWkt(QStringLiteral("POLYGON((0 0, 10 0, 10 10, 0 10, 0 0))")));
  QgsFeatureList features{feature};
  if (!memory.dataProvider()->addFeatures(features)) return false;
  QgsVectorFileWriter::SaveVectorOptions options;
  options.driverName = QStringLiteral("GPKG");
  options.layerName = QStringLiteral("boundary");
  return QgsVectorFileWriter::writeAsVectorFormatV3(
             &memory, path, QgsProject::instance()->transformContext(), options, error) ==
         QgsVectorFileWriter::NoError;
}
}

class TestP6MapSave : public QObject {
  Q_OBJECT
  struct Fixture {
    QTemporaryDir dir;
    QgisProjectService projectSvc;
    PaleoProjectStore store;
    LayerManifest manifest{dir.filePath("project.sqlite")};
    QgisLayerService layers{&projectSvc, &manifest};
    MapVersionStore versions{dir.filePath("project.sqlite")};
    MapVersionController controller{&versions, &layers};
    bool init() {
      if (!dir.isValid() || !projectSvc.createProject(dir.filePath("proj.qgz")) || !manifest.open()) return false;
      store.setProjectPaths(dir.filePath("proj.qgz"), dir.filePath("proj.gpkg"), dir.filePath("project.sqlite"));
      controller.setProjectStore(&store);
      QString error;
      return versions.open(&error);
    }
  };
  static QString writePolygons(const QString &path, int count) {
    QgsVectorLayer mem(QStringLiteral("Polygon?crs=EPSG:4326&field=facies_code:integer"),
                       QStringLiteral("facies"), QStringLiteral("memory"));
    if (!mem.isValid() || !mem.dataProvider()) return {};
    QgsFeatureList batch;
    batch.reserve(count);
    for (int n = 0; n < count; ++n) {
      QgsFeature feature(mem.fields());
      const double x = n % 100;
      const double y = n / 100;
      feature.setAttribute(0, 1 + (n % 3));
      feature.setGeometry(QgsGeometry::fromWkt(
          QString("POLYGON((%1 %2, %3 %2, %3 %4, %1 %2))").arg(x).arg(y).arg(x + 0.4).arg(y + 0.4)));
      batch << feature;
    }
    if (!mem.dataProvider()->addFeatures(batch)) return {};
    QgsVectorFileWriter::SaveVectorOptions options;
    options.driverName = "GPKG";
    options.layerName = "facies_polygons";
    QString writeError;
    if (QgsVectorFileWriter::writeAsVectorFormatV3(
            &mem, path, QgsProject::instance()->transformContext(), options, &writeError)
        != QgsVectorFileWriter::NoError)
      return {};
    return path;
  }
  static bool declare(Fixture &f, const QString &id, const QString &path) {
    LayerDeclaration decl;
    decl.layerId = id;
    decl.horizon = "D61";
    decl.type = "vector";
    decl.source = path + "|layername=facies_polygons";
    QString error;
    return f.layers.declare(decl, &error);
  }
  static int snapshotFeatures(const QString &projectDir, const MapVersion &version) {
    const auto provenance = QJsonDocument::fromJson(version.provenance.toUtf8()).object();
    const auto layers = provenance.value("saved_layers").toArray();
    if (layers.isEmpty()) return -1;
    const auto relative = layers.first().toObject().value("path").toString();
    QgsVectorLayer layer(QDir(projectDir).filePath(relative) + "|layername=features", "snap", "ogr");
    return layer.isValid() ? int(layer.featureCount()) : -1;
  }
private slots:
  void deltaHistoryPagesAndDiagnoses() {
    QHash<QString, CatalogVersion> versions;
    QVariantList cumulative;
    for (int n = 0; n < 5; ++n) cumulative << eventAt(QString("c%1").arg(n), "feat", QString::number(n));
    versions.insert("v1", versionWith("v1", cumulative, {}, false));
    versions.insert("v2", versionWith("v2", {eventAt("d2", "feat", "20")}, "v1", true));
    versions.insert("v3", versionWith("v3", {}, "v2", true));
    versions.insert("v4", versionWith("v4", {eventAt("d4", "gone", "40")}, "v3", true));
    const auto lookup = [&](const QString &id) { return versions.value(id); };
    paleo::mapedit::SpatialEditHistoryQuery query;
    query.versionId = "v4";
    query.pageSize = 10;
    const auto all = paleo::mapedit::readSpatialEditHistory(lookup, query);
    QCOMPARE(all.value("events").toList().size(), 7);
    QVERIFY(all.value("complete").toBool());
    QStringList ids;
    for (const auto &entry : all.value("events").toList()) ids << entry.toMap().value("event_id").toString();
    QCOMPARE(ids, QStringList({"d4", "d2", "c4", "c3", "c2", "c1", "c0"})); // 新→旧
    query.pageSize = 2;
    QStringList paged;
    QString cursor;
    int pages = 0;
    do {
      query.cursor = cursor;
      const auto page = paleo::mapedit::readSpatialEditHistory(lookup, query);
      const auto rows = page.value("events").toList();
      QVERIFY(rows.size() <= 2);
      QVERIFY(page.value("visited_versions").toInt() > 0);
      if (pages == 0 && !rows.isEmpty())
        QCOMPARE(rows.first().toMap().value("event_id").toString(), QString("d4"));
      for (const auto &entry : rows) paged << entry.toMap().value("event_id").toString();
      cursor = page.value("next_cursor").toString();
      ++pages;
    } while (!cursor.isEmpty() && pages < 10);
    paged.removeDuplicates();
    QCOMPARE(paged, ids); // 跨页拼接与单页同为 新→旧 单调序
    QVERIFY(pages > 1);
    query.featureUid = "gone";
    query.cursor.clear();
    query.pageSize = 10;
    const auto deleted = paleo::mapedit::readSpatialEditHistory(lookup, query);
    QCOMPARE(deleted.value("events").toList().size(), 1);
    versions.insert("loop-a", versionWith("loop-a", {eventAt("la", "f", "1")}, "loop-b", true));
    versions.insert("loop-b", versionWith("loop-b", {eventAt("lb", "f", "2")}, "loop-a", true));
    query.versionId = "loop-a";
    query.featureUid.clear();
    const auto loop = paleo::mapedit::readSpatialEditHistory(lookup, query);
    QVERIFY(!loop.value("complete").toBool());
    QVERIFY(loop.value("diagnostics").toStringList().join(" ").contains("循环"));
    versions.insert("orphan", versionWith("orphan", {eventAt("o", "f", "1")}, "missing", true));
    query.versionId = "orphan";
    const auto orphan = paleo::mapedit::readSpatialEditHistory(lookup, query);
    QVERIFY(orphan.value("diagnostics").toStringList().join(" ").contains("缺少父版本"));
    CatalogVersion legacy;
    legacy.id = "legacy";
    legacy.extra.insert("spatial_edit_events", QVariantList{
        QVariantMap{{"timestamp", "t1"}, {"before_uid", "a"}, {"action", "revise_geometry"}},
        QVariantMap{{"timestamp", "t2"}, {"before_uid", "b"}, {"action", "delete_geometry"}}});
    versions.insert("legacy", legacy);
    query.versionId = "legacy";
    const auto unlabeled = paleo::mapedit::readSpatialEditHistory(lookup, query);
    QCOMPARE(unlabeled.value("events").toList().size(), 2);
    QVERIFY(unlabeled.value("diagnostics").toStringList().join(" ").contains("稳定标识") ||
            unlabeled.value("complete").toBool());
    CatalogVersion ambiguous;
    ambiguous.id = "ambiguous";
    ambiguous.extra.insert("spatial_edit_events", QVariantList{
        QVariantMap{{"event_id", "same"}, {"before_geometry", "A"}, {"timestamp", "1"}, {"action", "revise_geometry"}},
        QVariantMap{{"event_id", "same"}, {"before_geometry", "B"}, {"timestamp", "2"}, {"action", "revise_geometry"}}});
    versions.insert("ambiguous", ambiguous);
    query.versionId = "ambiguous";
    const auto clash = paleo::mapedit::readSpatialEditHistory(lookup, query);
    QCOMPARE(clash.value("events").toList().size(), 2);
    QVERIFY(!clash.value("complete").toBool());
    QVERIFY(clash.value("diagnostics").toStringList().join(" ").contains("不一致"));

    // #1099：同一 event_id 跨版本出现时，分页游标必须携带已见集，下一页不再重复。
    versions.insert("dup1", versionWith("dup1",
        {eventAt("e0", "feat", "0"), eventAt("e1", "feat", "1")}, {}, false));
    versions.insert("dup2", versionWith("dup2", {eventAt("e1", "feat", "1")}, "dup1", true));
    query.versionId = "dup2";
    query.featureUid.clear();
    query.cursor.clear();
    query.pageSize = 1;
    QStringList crossPage;
    cursor.clear();
    pages = 0;
    QStringList crossDiag;
    do {
      query.cursor = cursor;
      const auto page = paleo::mapedit::readSpatialEditHistory(lookup, query);
      QVERIFY2(page.value("diagnostics").toStringList().isEmpty() || page.value("complete").toBool()
                   || !page.value("events").toList().isEmpty(),
               qPrintable(page.value("diagnostics").toStringList().join(" ")));
      for (const auto &entry : page.value("events").toList())
        crossPage << entry.toMap().value("event_id").toString();
      crossDiag += page.value("diagnostics").toStringList();
      cursor = page.value("next_cursor").toString();
      if (!cursor.isEmpty())
        QVERIFY2(cursor.startsWith(QLatin1String("v2|")), qPrintable(cursor));
      ++pages;
    } while (!cursor.isEmpty() && pages < 10);
    QCOMPARE(crossPage, QStringList({"e1", "e0"}));

    versions.insert("clash1", versionWith("clash1", {eventAt("same", "feat", "old")}, {}, false));
    versions.insert("clash2", versionWith("clash2", {eventAt("same", "feat", "new")}, "clash1", true));
    query.versionId = "clash2";
    query.cursor.clear();
    query.pageSize = 1;
    QStringList clashIds;
    QStringList clashDiagnostics;
    cursor.clear();
    pages = 0;
    do {
      query.cursor = cursor;
      const auto page = paleo::mapedit::readSpatialEditHistory(lookup, query);
      for (const auto &entry : page.value("events").toList())
        clashIds << entry.toMap().value("event_id").toString();
      clashDiagnostics += page.value("diagnostics").toStringList();
      cursor = page.value("next_cursor").toString();
      ++pages;
    } while (!cursor.isEmpty() && pages < 10);
    QCOMPARE(clashIds.size(), 2);
    QCOMPARE(clashIds, QStringList({"same", "same"}));
    QVERIFY(clashDiagnostics.join(" ").contains("不一致"));
  }

  void prepareFailureKeepsNativeUndo() {
    Fixture f;
    QVERIFY(f.init());
    const auto path = writePolygons(f.dir.filePath("edit.gpkg"), 1);
    QVERIFY(!path.isEmpty());
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer);
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setAttribute("facies_code", 2);
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((5 5, 6 5, 6 6, 5 5))"));
    QVERIFY(layer->addFeature(added));
    const int undo = layer->undoStack()->count();
    QVERIFY(undo > 0);
    const auto reject = [&](MapVersionController::SaveFault fault) {
      error.clear();
      f.controller.setSaveFaultForTest(fault);
      const auto saved = f.controller.saveVersion("D61", {{"saved_from", "test"}}, &error);
      QCOMPARE(saved.version, 0);
      QVERIFY(!error.isEmpty());
      QVERIFY(layer->isEditable());
      QCOMPARE(layer->undoStack()->count(), undo);
      QCOMPARE(f.versions.currentVersion("D61"), 0);
      QVERIFY(layer->undoStack()->canUndo());
      f.controller.setSaveFaultForTest(MapVersionController::SaveFault::None);
    };
    reject(MapVersionController::SaveFault::Export);
    reject(MapVersionController::SaveFault::Verify);
    reject(MapVersionController::SaveFault::Sql);
  }

  void durableSaveThenWorkCommitCanResumeWithoutNewVersion() {
    Fixture f;
    QVERIFY(f.init());
    const auto path = writePolygons(f.dir.filePath("partial.gpkg"), 1);
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((8 8, 9 8, 9 9, 8 8))"));
    QVERIFY(layer->addFeature(added));
    const int undo = layer->undoStack()->count();
    f.controller.setSaveFaultForTest(MapVersionController::SaveFault::WorkCommit);
    const auto saved = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(saved.version == 1, qPrintable(error));
    QVERIFY(error.contains("后续"));
    QCOMPARE(f.controller.lastSaveOutcome().kind, MapVersionController::SaveOutcome::Kind::SavedFollowUpPending);
    QCOMPARE(snapshotFeatures(f.dir.path(), saved), 2);
    QCOMPARE(layer->dataProvider()->featureCount(), qint64(1));
    QVERIFY(layer->isEditable());
    QCOMPARE(layer->undoStack()->count(), undo);
    f.controller.setSaveFaultForTest(MapVersionController::SaveFault::None);
    error.clear();
    const auto retry = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(retry.version, 1);
    QCOMPARE(f.versions.versions("D61").size(), 1);
    QVERIFY(!layer->isEditable());
    QCOMPARE(layer->undoStack()->count(), 0);
    QCOMPARE(layer->featureCount(), qint64(2));
  }

  void retainCitationFailureRetriesWithoutNewVersion() {
    // #1087：retainMapCitations 失败后不得把下次保存当成完成并吞掉新版本。
    Fixture f;
    QVERIFY(f.init());
    const auto path = writePolygons(f.dir.filePath("retain.gpkg"), 1);
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((8 8, 9 8, 9 9, 8 8))"));
    QVERIFY(layer->addFeature(added));
    const int undo = layer->undoStack()->count();
    QVERIFY(undo > 0);
    f.controller.setSaveFaultForTest(MapVersionController::SaveFault::RetainCitations);
    const auto saved = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(saved.version == 1, qPrintable(error));
    QVERIFY(error.contains(QStringLiteral("引用保留")));
    QCOMPARE(f.controller.lastSaveOutcome().kind, MapVersionController::SaveOutcome::Kind::SavedFollowUpPending);
    QCOMPARE(f.controller.lastSaveOutcome().stage, QStringLiteral("retain"));
    // #1006：引用保留未完成前不得提交工作副本、不得清空撤销栈。
    QVERIFY(layer->isEditable());
    QCOMPARE(layer->undoStack()->count(), undo);
    QVERIFY(layer->undoStack()->canUndo());
    f.controller.setSaveFaultForTest(MapVersionController::SaveFault::None);
    error.clear();
    const auto retry = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(retry.version, 1);
    QCOMPARE(f.versions.versions("D61").size(), 1);
    QCOMPARE(f.controller.lastSaveOutcome().kind, MapVersionController::SaveOutcome::Kind::Saved);
    QCOMPARE(f.controller.lastSaveOutcome().stage, QStringLiteral("complete"));
    QVERIFY(!layer->isEditable());
    QCOMPARE(layer->undoStack()->count(), 0);
    error.clear();
    const auto next = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(next.version, 2);
    QCOMPARE(f.versions.versions("D61").size(), 2);
  }

  void replacementAndReopenDoNotResumeOldSession() {
    Fixture f;
    QVERIFY(f.init());
    const auto path = writePolygons(f.dir.filePath("session.gpkg"), 1);
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((3 3, 4 3, 4 4, 3 3))"));
    QVERIFY(layer->addFeature(added));
    f.controller.setSaveFaultForTest(MapVersionController::SaveFault::WorkCommit);
    const auto first = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(first.version == 1, qPrintable(error));
    PaleoProjectStore replacement;
    f.controller.setProjectStore(&replacement);
    f.controller.setSaveFaultForTest(MapVersionController::SaveFault::None);
    error.clear();
    const auto next = f.controller.saveVersion("D61", {}, &error);
    QVERIFY2(next.version == 2, qPrintable(error));
    QCOMPARE(f.versions.versions("D61").size(), 2);
    auto *editing = new QgisEditingService(&f.store, &f.controller);
    f.controller.setEditingService(editing);
    delete editing;
    QVERIFY(f.controller.saveVersion("D61", {}, &error).version == 3);
    f.controller.abandonForProjectClose();
    QVERIFY(f.controller.saveVersion("D61", {}, &error).version == 4);
  }

  void cancelBeforeDurableKeepsUndo() {
    Fixture f;
    QVERIFY(f.init());
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    f.controller.setTaskService(&tasks);
    const auto path = writePolygons(f.dir.filePath("cancel.gpkg"), 1);
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((7 1, 8 1, 8 2, 7 1))"));
    QVERIFY(layer->addFeature(added));
    const int undo = layer->undoStack()->count();
    connect(&f.controller, &MapVersionController::snapshotQueryProgress, &f.controller,
            [&] { f.controller.cancelSnapshot(); });
    QSignalSpy finished(&f.controller, &MapVersionController::snapshotFinished);
    QVERIFY(f.controller.startSaveVersion("D61", {}, &error));
    QTRY_VERIFY_WITH_TIMEOUT(!f.controller.snapshotBusy(), 15000);
    QCOMPARE(finished.size(), 1);
    QVERIFY(!finished.first().at(2).toBool());
    QVERIFY(finished.first().at(3).toBool());
    QCOMPARE(f.versions.currentVersion("D61"), 0);
    QVERIFY(layer->isEditable());
    QCOMPARE(layer->undoStack()->count(), undo);
    QVERIFY(layer->undoStack()->canUndo());
    const int undoIndex = layer->undoStack()->index();
    layer->undoStack()->undo();
    QCOMPARE(layer->undoStack()->index(), undoIndex - 1);
    QVERIFY(layer->undoStack()->canRedo());
    layer->undoStack()->redo();
    QCOMPARE(layer->undoStack()->index(), undoIndex);
    QVERIFY(tasks.shutdown());
  }

  void repeatedSaveReusesUnchangedSource() {
    Fixture f;
    QVERIFY(f.init());
    const auto path = writePolygons(f.dir.filePath("repeat.gpkg"), 10000);
    QVERIFY(!path.isEmpty());
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    QVERIFY(f.layers.instantiate("facies.D61", &error));
    QElapsedTimer timer;
    timer.start();
    const auto first = f.controller.saveVersion("D61", {{"pass", "first"}}, &error);
    const auto firstMs = timer.elapsed();
    QVERIFY2(first.version == 1, qPrintable(error));
    QCOMPARE(snapshotFeatures(f.dir.path(), first), 10000);
    const auto firstExports = f.controller.lastSaveMetrics().providerExports;
    QVERIFY(firstExports >= 1);
    timer.restart();
    const auto second = f.controller.saveVersion("D61", {{"pass", "repeat"}}, &error);
    const auto secondMs = timer.elapsed();
    QVERIFY2(second.version == 2, qPrintable(error));
    QCOMPARE(snapshotFeatures(f.dir.path(), second), 10000);
    const auto repeatMetrics = f.controller.lastSaveMetrics();
    QCOMPARE(repeatMetrics.providerExports, 0);
    QVERIFY(repeatMetrics.reusedImmutableAssets >= 1);
    QVERIFY(repeatMetrics.sourceHashes >= 1);
    QVERIFY(repeatMetrics.destinationHashes >= 1);
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((200 200, 201 200, 201 201, 200 200))"));
    QVERIFY(layer->addFeature(added));
    QVERIFY(layer->commitChanges());
    const auto edited = f.controller.saveVersion("D61", {{"pass", "edited"}}, &error);
    QVERIFY2(edited.version == 3, qPrintable(error));
    QVERIFY(f.controller.lastSaveMetrics().providerExports >= 1);
    QCOMPARE(snapshotFeatures(f.dir.path(), edited), 10001);
    qInfo().noquote() << "P6_SCALE" << "first_ms" << firstMs << "repeat_ms" << secondMs
                      << "first_exports" << firstExports
                      << "repeat_reused" << repeatMetrics.reusedImmutableAssets
                      << "repeat_bytes" << repeatMetrics.bytesCopied
                      << "repeat_source_hashes" << repeatMetrics.sourceHashes
                      << "repeat_dest_hashes" << repeatMetrics.destinationHashes
                      << "edited_exports" << f.controller.lastSaveMetrics().providerExports;
  }

  void editingVersionStoresDeltaAndKeepsOldBytes() {
    QTemporaryDir dir;
    DataCatalog catalog;
    QgisProjectService project;
    PaleoProjectStore store;
    LayerManifest manifest{dir.filePath("project.sqlite")};
    QgisLayerService layers{&project, &manifest};
    QgisProcessingService processing{&store};
    ConstraintWorkflow constraints{&processing, &layers};
    MappingWorkbench work{&layers, &processing, &project, &constraints};
    QVERIFY(catalog.open(dir.path()));
    QVERIFY(project.createProject(dir.filePath("project.qgz")));
    QVERIFY(manifest.open());
    store.setProjectPaths(project.projectPath(), dir.filePath("project.gpkg"), dir.filePath("project.sqlite"));
    constraints.setStore(&store);
    constraints.setCatalog(&catalog, dir.path());
    project.setDeclarationProvider([&layers](QVector<LayerDeclaration> *out, QString *error) {
      return layers.tryDeclared(out, error);
    });
    processing.setProject(project.project());
    work.bindCatalog(&catalog, dir.path());
    QString error;
    const auto draft = work.createBlankMap("D61", &error);
    QVERIFY2(!draft.isEmpty(), qPrintable(error));
    auto *layer = qobject_cast<QgsVectorLayer *>(layers.instantiate(draft, &error));
    QVERIFY(layer);
    work.styleLayer(draft);
    QVERIFY(MappingFeatureIdentity::Observer::attach(layer, &error));
    const auto schema = work.versionForLayer(draft).extra.value("facies").toList();
    QVERIFY(!schema.isEmpty());
    const int code = schema.first().toMap().value("code").toInt();
    QVERIFY2(work.setEditEvidence("D61", {{"text", "砂厚高值区与井相支持河道展布"},
                                           {"reason", "调整河道边界"}}, &error), qPrintable(error));
    QVERIFY(layer->startEditing());
    const auto outline = QgsGeometry::fromWkt("POLYGON((0 0, 20 0, 20 20, 0 20, 0 0))");
    QVERIFY2(FaciesPartitionEditor::paint(layer, outline, code, &error), qPrintable(error));
    QVERIFY2(layer->commitChanges(), qPrintable(layer->commitErrors().join(';')));
    QVERIFY(layer->startEditing());
    QgsFeature painted;
    QVERIFY(layer->getFeatures().nextFeature(painted));
    layer->selectByIds({painted.id()});
    layer->beginEditCommand(QStringLiteral("move boundary"));
    auto moved = QgsGeometry::fromWkt(QStringLiteral("POLYGON((1 0, 21 0, 21 20, 1 20, 1 0))"));
    QVERIFY(layer->changeGeometry(painted.id(), moved));
    layer->endEditCommand();
    auto *observer = MappingFeatureIdentity::Observer::of(layer);
    QVERIFY(observer);
    QCOMPARE(observer->changes().size(), 1);
    QVERIFY2(layer->commitChanges(), qPrintable(layer->commitErrors().join(';')));
    const auto previous = work.versionForLayer(draft);
    const auto previousBytes = QJsonDocument::fromVariant(previous.extra).toJson(QJsonDocument::Compact);
    QVERIFY2(work.saveEditingVersion(draft, &error), qPrintable(error));
    const auto saved = work.versionForLayer(draft);
    QCOMPARE(saved.extra.value("spatial_edit_events").toList().size(), 1);
    QCOMPARE(saved.extra.value("spatial_edit_history").toMap().value("schema").toString(),
             QString::fromLatin1(paleo::mapedit::kSpatialHistorySchema));
    QCOMPARE(saved.extra.value("spatial_edit_history").toMap().value("parent_version_id").toString(), previous.id);
    QCOMPARE(QJsonDocument::fromVariant(catalog.versionById(previous.id).extra).toJson(QJsonDocument::Compact),
             previousBytes);
    error.clear();
    QVERIFY2(work.saveEditingVersion(draft, &error), qPrintable(error));
    const auto attributeOnly = work.versionForLayer(draft);
    QCOMPARE(attributeOnly.id, saved.id);
    // Simulate termination after catalog commit and before clearing the durable retry record.
    QFile journal(dir.filePath(QStringLiteral("artifacts/working/%1/pending-save").arg(draft)));
    QVERIFY(journal.open(QIODevice::WriteOnly));
    QVERIFY(journal.write(saved.extra.value("edit_save_token").toString().toLatin1()) > 0);
    journal.close();
    {
      MappingWorkbench reopened{&layers, &processing, &project, &constraints};
      reopened.bindCatalog(&catalog, dir.path());
      QCOMPARE(reopened.pendingEditSave(draft), MappingWorkbench::EditSaveStage::WellSync);
      QVERIFY2(reopened.saveEditingVersion(draft, &error), qPrintable(error));
      QCOMPARE(reopened.versionForLayer(draft).id, saved.id);
      QCOMPARE(reopened.pendingEditSave(draft), MappingWorkbench::EditSaveStage::Idle);
    }
    const auto history = work.spatialEditHistory(attributeOnly.id, {}, 50, {});
    QCOMPARE(history.value("events").toList().size(), 1);
    QVERIFY(history.value("complete").toBool());
    MappingWorkbenchPage page("compose", &work);
    page.setHorizon("D61");
    page.selectLayer(draft);
    auto evidence = work.featureEvidence(draft, {});
    QVERIFY(evidence.value("spatial_edit_history").toMap().contains("events"));
    page.setEvidenceSnapshot(evidence);
    auto *historyView = page.findChild<QPlainTextEdit *>("spatialEditHistory");
    QVERIFY(historyView);
    QVERIFY(historyView->toPlainText().contains("图件空间编辑历史"));
    QVERIFY(!page.findChild<QPlainTextEdit *>("faciesEvidenceHistory")->toPlainText().contains("图件空间编辑历史"));
  }

  // #1014：连续几轮各改一次几何。每一版 spatial_edit_events 只含本轮，
  // 沿 parent_version_id 能拼回全部事件；登记成功后的失败重试不追加。
  void successiveEditsStoreOnlyTheRound() {
    EditBench bench;
    QVERIFY(bench.open());
    QString error;
    const auto draft = bench.work.createBlankMap(QStringLiteral("D61"), &error);
    QVERIFY2(!draft.isEmpty(), qPrintable(error));
    auto *layer = qobject_cast<QgsVectorLayer *>(bench.layers.instantiate(draft, &error));
    QVERIFY(layer);
    bench.work.styleLayer(draft);
    QVERIFY(MappingFeatureIdentity::Observer::attach(layer, &error));
    const auto schema = bench.work.versionForLayer(draft).extra.value(QStringLiteral("facies")).toList();
    QVERIFY(!schema.isEmpty());
    const int code = schema.first().toMap().value(QStringLiteral("code")).toInt();
    QVERIFY2(bench.work.setEditEvidence(QStringLiteral("D61"),
                                         {{QStringLiteral("text"), QStringLiteral("砂厚高值区与井相支持河道展布")},
                                          {QStringLiteral("reason"), QStringLiteral("调整河道边界")}},
                                         &error),
             qPrintable(error));
    QVERIFY(layer->startEditing());
    QVERIFY2(FaciesPartitionEditor::paint(
                 layer, QgsGeometry::fromWkt(QStringLiteral("POLYGON((0 0, 20 0, 20 20, 0 20, 0 0))")), code, &error),
             qPrintable(error));
    QVERIFY2(layer->commitChanges(), qPrintable(layer->commitErrors().join(';')));
    const QStringList shapes{QStringLiteral("POLYGON((1 0, 21 0, 21 20, 1 20, 1 0))"),
                             QStringLiteral("POLYGON((1 0, 11 0, 21 0, 21 20, 1 20, 1 0))"),
                             QStringLiteral("POLYGON((1 0, 11 0, 21 0, 21 10, 21 20, 1 20, 1 0))")};
    QStringList versionIds;
    QStringList eventIds;
    for (int round = 0; round < 2; ++round) {
      QString versionId;
      QString eventId;
      QVERIFY2(saveOneGeometry(bench, layer, draft, shapes.at(round), &versionId, &eventId, &error), qPrintable(error));
      QVERIFY2(roundStoresOnlyItself(bench.catalog, versionId, eventId,
                                    versionIds.isEmpty() ? QString() : versionIds.last(), &error),
               qPrintable(error));
      versionIds << versionId;
      eventIds << eventId;
    }
    // 第二轮已经落盘、持久重试记录还在：重放不得再写一版，也不得复制上一轮事件。
    const auto mid = bench.catalog.versionById(versionIds.last());
    QFile journal(bench.dir.filePath(QStringLiteral("artifacts/working/%1/pending-save").arg(draft)));
    QVERIFY(journal.open(QIODevice::WriteOnly));
    QVERIFY(journal.write(mid.extra.value(QStringLiteral("edit_save_token")).toString().toLatin1()) > 0);
    journal.close();
    {
      MappingWorkbench reopened{&bench.layers, &bench.processing, &bench.project, &bench.constraints};
      reopened.bindCatalog(&bench.catalog, bench.dir.path());
      QCOMPARE(reopened.pendingEditSave(draft), MappingWorkbench::EditSaveStage::WellSync);
      QVERIFY2(reopened.saveEditingVersion(draft, &error), qPrintable(error));
      QCOMPARE(reopened.versionForLayer(draft).id, versionIds.last());
      QCOMPARE(reopened.versionForLayer(draft).extra.value(QStringLiteral("spatial_edit_events")).toList().size(), 1);
      QCOMPARE(reopened.versionForLayer(draft).extra.value(QStringLiteral("spatial_edit_events")).toList().first().toMap()
                   .value(QStringLiteral("event_id")).toString(),
               eventIds.last());
      QCOMPARE(reopened.pendingEditSave(draft), MappingWorkbench::EditSaveStage::Idle);
    }
    QCOMPARE(bench.catalog.versionById(versionIds.first()).extra.value(QStringLiteral("spatial_edit_events")).toList().size(), 1);
    {
      QString versionId;
      QString eventId;
      QVERIFY2(saveOneGeometry(bench, layer, draft, shapes.at(2), &versionId, &eventId, &error), qPrintable(error));
      QVERIFY2(roundStoresOnlyItself(bench.catalog, versionId, eventId, versionIds.last(), &error), qPrintable(error));
      versionIds << versionId;
      eventIds << eventId;
    }
    QCOMPARE(bench.catalog.versionById(versionIds.at(1)).extra.value(QStringLiteral("spatial_edit_events")).toList().size(), 1);
    const auto history = bench.work.spatialEditHistory(versionIds.last(), {}, 50, {});
    const auto rows = history.value(QStringLiteral("events")).toList();
    QCOMPARE(rows.size(), eventIds.size());
    QStringList rebuilt;
    for (const auto &row : rows) rebuilt << row.toMap().value(QStringLiteral("event_id")).toString();
    QStringList expected = eventIds;
    std::reverse(expected.begin(), expected.end()); // 历史接口新→旧
    QCOMPARE(rebuilt, expected);
    QVERIFY2(history.value(QStringLiteral("complete")).toBool(),
             qPrintable(history.value(QStringLiteral("diagnostics")).toStringList().join(QStringLiteral(" | "))));
  }

  // #1015：安装成功后把覆盖范围 sidecar 换成垃圾。再次 styleLayer、编辑命令
  // 结束和撤销/重做都不得因为重读 sidecar 报错，已安装的编辑器保持有效。
  void styleLayerIgnoresUnreadableFootprintSidecar() {
    EditBench bench;
    QVERIFY(bench.open());
    QString error;
    QVERIFY2(bench.work.saveFacies(QStringLiteral("D61"), hierarchySchema(), &error), qPrintable(error));
    QgsVectorLayer grid(QStringLiteral("Polygon?field=facies_code:integer"), QStringLiteral("grid"), QStringLiteral("memory"));
    grid.setCrs(QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
    QgsFeatureList features;
    for (int i = 0; i < 2; ++i) {
      QgsFeature feature(grid.fields());
      feature.setAttribute(QStringLiteral("facies_code"), i + 1);
      feature.setGeometry(QgsGeometry::fromRect(QgsRectangle(i * 100, 0, (i + 1) * 100, 100)));
      features << feature;
    }
    QVERIFY(grid.dataProvider()->addFeatures(features));
    const QString path = bench.dir.filePath(QStringLiteral("grid.gpkg"));
    QVERIFY2(MappingArtifactWriter::vectorSnapshot(&grid, path, &error), qPrintable(error));
    LayerDeclaration declaration;
    declaration.layerId = QStringLiteral("input.grid");
    declaration.horizon = QStringLiteral("D61");
    declaration.type = QStringLiteral("vector");
    declaration.group = QStringLiteral("05_Composition");
    declaration.title = QStringLiteral("grid");
    declaration.source = path + QStringLiteral("|layername=features");
    QVERIFY2(bench.layers.declare(declaration, &error), qPrintable(error));
    const QString draft = bench.work.copyForEditing(declaration.layerId, {}, &error);
    QVERIFY2(!draft.isEmpty(), qPrintable(error));
    auto *copy = qobject_cast<QgsVectorLayer *>(bench.layers.instantiate(draft, &error));
    QVERIFY2(copy, qPrintable(error));
    bench.work.styleLayer(draft);
    QVERIFY(FaciesPartitionState::hasFrozenFootprint(copy));
    QVERIFY(FaciesPartitionEditor::isPartition(copy));
    const auto signature = FaciesPartitionState::bindingSignature(copy);
    const auto frozen = FaciesPartitionState::frozenFootprint(copy);
    QVERIFY(!signature.isEmpty());
    QVERIFY(!frozen.isEmpty());
    const auto sidecar = bench.dir.filePath(
        bench.work.versionForLayer(draft).extra.value(QString::fromLatin1(FaciesPartitionState::kFootprintPathKey)).toString());
    QVERIFY2(QFile::exists(sidecar), qPrintable(sidecar));
    const int installs = FaciesPartitionEditor::installCount();
    const int reads = FaciesPartitionState::footprintReadCount();
    {
      QFile junk(sidecar);
      QVERIFY(junk.open(QIODevice::WriteOnly | QIODevice::Truncate));
      QCOMPARE(junk.write("not-a-footprint"), qint64(15));
    }
    QSignalSpy errors(&bench.work, &MappingWorkbench::errorOccurred);
    const auto footprintErrors = [&] {
      QStringList texts;
      for (const auto &row : errors) {
        const auto text = row.at(0).toString();
        if (text.contains(QStringLiteral("覆盖")) || text.contains(QStringLiteral("footprint"), Qt::CaseInsensitive))
          texts << text;
      }
      return texts;
    };
    bench.work.styleLayer(draft);
    QCOMPARE(footprintErrors(), QStringList{});
    QCOMPARE(FaciesPartitionEditor::installCount(), installs);
    QCOMPARE(FaciesPartitionState::footprintReadCount(), reads);
    QVERIFY(copy->startEditing());
    const auto fid = copy->allFeatureIds().values().first();
    const int field = copy->fields().indexOf(QStringLiteral("facies_code"));
    QVERIFY(field >= 0);
    const int beforeCode = copy->getFeature(fid).attribute(field).toInt();
    copy->beginEditCommand(QStringLiteral("retouch"));
    QVERIFY(copy->changeAttributeValue(fid, field, beforeCode == 1 ? 2 : 1));
    copy->endEditCommand();
    QCoreApplication::processEvents();
    QCOMPARE(footprintErrors(), QStringList{});
    QCOMPARE(FaciesPartitionEditor::installCount(), installs);
    QCOMPARE(FaciesPartitionState::footprintReadCount(), reads);
    QVERIFY(copy->undoStack()->canUndo());
    copy->undoStack()->undo();
    QCoreApplication::processEvents();
    QVERIFY(copy->undoStack()->canRedo());
    copy->undoStack()->redo();
    QCoreApplication::processEvents();
    QCOMPARE(footprintErrors(), QStringList{});
    QCOMPARE(FaciesPartitionEditor::installCount(), installs);
    QCOMPARE(FaciesPartitionState::footprintReadCount(), reads);
    QCOMPARE(FaciesPartitionState::bindingSignature(copy), signature);
    QCOMPARE(FaciesPartitionState::frozenFootprint(copy), frozen);
    QVERIFY(FaciesPartitionState::hasFrozenFootprint(copy));
    QVERIFY(FaciesPartitionEditor::isPartition(copy));
    QVERIFY(copy->rollBack());
  }

  // #1016：同一组 CRS 与同一组井段同时走编辑导入、证据复核和预测/编辑写井。
  void sharedLocalGridAndWellAttributeVector() {
    const auto cases = localGridCases();
    QCOMPARE(cases.size(), 5);
    for (const auto &item : cases) {
      if (QLatin1String(item.name) != QLatin1String("invalid"))
        QVERIFY2(item.crs.isValid(), item.name);
      QCOMPARE(paleo::qgis::isLocalGridCrs(item.crs), item.accept);
      QCOMPARE(paleo::qgis::isProjectLocalGridCrs(item.crs), item.projectGrid);
      QCOMPARE(paleo::qgis::acceptsLocalGrid(item.crs), item.accept);
    }
    const QVariantList schema{QVariantMap{{QStringLiteral("code"), 1},
                                          {QStringLiteral("name"), QStringLiteral("主槽")},
                                          {QStringLiteral("facies"), QStringLiteral("河流")},
                                          {QStringLiteral("subfacies"), QStringLiteral("河道")},
                                          {QStringLiteral("microfacies"), QStringLiteral("主槽")}}};
    const QString intervals = QStringLiteral("[{\"code\":1,\"top\":10,\"bottom\":20}]");
    const QVariantList points{QVariantMap{{QStringLiteral("id"), QStringLiteral("W-real")},
                                          {QStringLiteral("depth_mock"), false},
                                          {QStringLiteral("facies_intervals"), intervals}},
                              QVariantMap{{QStringLiteral("id"), QStringLiteral("W-mock")},
                                          {QStringLiteral("depth_mock"), true},
                                          {QStringLiteral("facies_intervals"), intervals}}};
    const auto edited = paleo::workflow_detail::wellAttributeUpdates(points, schema, QStringLiteral("D61"), false);
    const auto predicted = paleo::workflow_detail::wellAttributeUpdates(
        points, schema, QStringLiteral("D61"), true, QStringLiteral("knn"), QStringLiteral("job-7"));
    QCOMPARE(edited.size(), 1);
    QCOMPARE(predicted.size(), 1);
    QCOMPARE(edited.first().toMap().value(QStringLiteral("well_id")).toString(), QStringLiteral("W-real"));
    QCOMPARE(predicted.first().toMap().value(QStringLiteral("well_id")).toString(), QStringLiteral("W-real"));
    QCOMPARE(edited.first().toMap().value(QStringLiteral("facies_code")).toInt(), 1);
    QCOMPARE(predicted.first().toMap().value(QStringLiteral("facies_code")).toInt(), 1);
    QVERIFY(!edited.first().toMap().contains(QStringLiteral("predicted_facies")));
    QVERIFY(!edited.first().toMap().contains(QStringLiteral("job_id")));
    QCOMPARE(predicted.first().toMap().value(QStringLiteral("predicted_facies")).toString(), QStringLiteral("主槽"));
    QCOMPARE(predicted.first().toMap().value(QStringLiteral("model")).toString(), QStringLiteral("knn"));
    QCOMPARE(predicted.first().toMap().value(QStringLiteral("job_id")).toString(), QStringLiteral("job-7"));

    EditBench bench;
    QVERIFY(bench.open());
    QString error;
    const auto draft = bench.work.createBlankMap(QStringLiteral("D61"), &error);
    QVERIFY2(!draft.isEmpty(), qPrintable(error));
    auto *layer = qobject_cast<QgsVectorLayer *>(bench.layers.instantiate(draft, &error));
    QVERIFY(layer);
    bench.work.styleLayer(draft);
    const auto facies = bench.work.versionForLayer(draft).extra.value(QStringLiteral("facies")).toList();
    QVERIFY(!facies.isEmpty());
    const int code = facies.first().toMap().value(QStringLiteral("code")).toInt();
    QVERIFY(layer->startEditing());
    QVERIFY2(FaciesPartitionEditor::paint(
                 layer, QgsGeometry::fromWkt(QStringLiteral("POLYGON((0 0, 30 0, 30 30, 0 30, 0 0))")), code, &error),
             qPrintable(error));
    QVERIFY2(layer->commitChanges(), qPrintable(layer->commitErrors().join(';')));
    QgsFeature painted;
    QVERIFY(layer->getFeatures().nextFeature(painted));
    for (const auto &item : cases) {
      const QString path = bench.dir.filePath(QStringLiteral("boundary-%1.gpkg").arg(QLatin1String(item.name)));
      QVERIFY2(writeBoundary(path, item.crs, &error), qPrintable(error));
      error.clear();
      const bool imported = bench.work.importBoundaryLayer(path, &error);
      QCOMPARE(imported, item.accept);
      if (!item.accept)
        QVERIFY2(error.contains(QStringLiteral("局部米制")), qPrintable(QLatin1String(item.name) + ": " + error));
      layer->setCrs(item.crs);
      const auto evidence = bench.work.featureEvidence(draft, {painted.id()});
      QCOMPARE(evidence.contains(QStringLiteral("wells_in_feature_unavailable")), !item.accept);
    }
  }

  void editableAsyncSaveKeepsFeaturesAndLocalCrs() {
    Fixture f;
    QVERIFY(f.init());
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(1);
    f.controller.setTaskService(&tasks);
    const auto path = writePolygons(f.dir.filePath("async-edit.gpkg"), 1);
    QVERIFY(declare(f, "facies.D61", path));
    QString error;
    auto *layer = qobject_cast<QgsVectorLayer *>(f.layers.instantiate("facies.D61", &error));
    QVERIFY(layer);
    const auto local = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
    QVERIFY(local.isValid());
    QVERIFY(local.authid().isEmpty());
    layer->setCrs(local);
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromWkt("POLYGON((5 5, 6 5, 6 6, 5 5))"));
    QVERIFY(layer->addFeature(added));
    QSignalSpy finished(&f.controller, &MapVersionController::snapshotFinished);
    QVERIFY(f.controller.startSaveVersion("D61", {}, &error));
    QTRY_VERIFY_WITH_TIMEOUT(!f.controller.snapshotBusy(), 15000);
    QCOMPARE(finished.size(), 1);
    QVERIFY2(finished.first().at(2).toBool(), qPrintable(finished.first().at(4).toString()));
    QVERIFY(!finished.first().at(3).toBool());
    const auto saved = f.versions.versions("D61");
    QCOMPARE(saved.size(), 1);
    QCOMPARE(snapshotFeatures(f.dir.path(), saved.first()), 2);
    const auto provenance = QJsonDocument::fromJson(saved.first().provenance.toUtf8()).object();
    const auto relative = provenance.value("saved_layers").toArray().first().toObject().value("path").toString();
    QgsVectorLayer snap(QDir(f.dir.path()).filePath(relative) + "|layername=features", "snap", "ogr");
    QVERIFY(snap.isValid());
    QVERIFY2(snap.crs().isValid(), qPrintable(snap.crs().toWkt()));
    QVERIFY(snap.crs().toWkt().contains("Paleo local engineering grid") ||
            snap.crs().toWkt().contains("Local engineering datum") ||
            snap.crs().toWkt().contains("ENGINEERING"));
    QVERIFY(tasks.shutdown());
  }
};

int main(int argc, char *argv[]) {
  if (qgetenv("QT_QPA_PLATFORM").isEmpty()) qputenv("QT_QPA_PLATFORM", "offscreen");
  QgsApplication app(argc, argv, false);
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  TestP6MapSave test;
  const int rc = QTest::qExec(&test, argc, argv);
  QgsApplication::exitQgis();
  return rc;
}

#include "tst_p6_mapsave.moc"
