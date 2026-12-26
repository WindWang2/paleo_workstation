// 层：测试壳
// tst_j2_map_observation_atoms — J2：受管地图只读观测与空间证据原子单元测试与独立 Oracle 矩阵。
#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "../src/ai/chat/domaintools.h"
#include "../src/ai/chat/mapobservationtools.h"
#include "../src/catalog/datacatalog.h"
#include "../src/linkage/selectioncontext.h"
#include "../src/metadata/layermanifest.h"
#include "../src/qgis/agentmapobservationadapter.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/services/hostcallcontext.h"
#include "../src/domain/mapobservationcontract.h"
#include "../src/services/paleotaskservice.h"
#include "../src/workflow/aichattoolrunner.h"
#include "../src/workflow/capabilityhost.h"

#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsdistancearea.h>
#include <qgsgeometry.h>
#include <qgsmapcanvas.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsrasterrange.h>
#include <qgsvectorlayer.h>

#include <gdal.h>
#include <ogr_api.h>
#include <ogr_srs_api.h>

#include <cmath>
#include <cstring>

using namespace paleo;

namespace {

QByteArray fileSha256(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return {};
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(&f);
  return hash.result().toHex();
}

bool writeGeoPackageVector(const QString &gpkgPath,
                           const QString &epsgCode,
                           bool includeUidField,
                           bool duplicateUidWithNbsp,
                           QString *err) {
  GDALDriverH drv = GDALGetDriverByName("GPKG");
  if (!drv) {
    if (err) *err = QStringLiteral("Missing GPKG driver");
    return false;
  }
  GDALDatasetH ds = GDALCreate(drv, gpkgPath.toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr);
  if (!ds) {
    if (err) *err = QStringLiteral("Failed to create GPKG");
    return false;
  }
  OGRSpatialReferenceH srs = OSRNewSpatialReference(nullptr);
  OSRSetFromUserInput(srs, epsgCode.toUtf8().constData());
  OGRLayerH layer = GDALDatasetCreateLayer(ds, "features", srs, wkbPolygon, nullptr);
  OSRDestroySpatialReference(srs);
  if (!layer) {
    GDALClose(ds);
    if (err) *err = QStringLiteral("Failed to create layer");
    return false;
  }

  auto addField = [&](const char *name, OGRFieldType type) {
    OGRFieldDefnH fd = OGR_Fld_Create(name, type);
    OGR_L_CreateField(layer, fd, TRUE);
    OGR_Fld_Destroy(fd);
  };
  if (includeUidField)
    addField("paleo_feature_uid", OFTString);
  addField("name", OFTString);
  addField("big_id", OFTInteger64);
  addField("score", OFTReal);
  addField("notes", OFTString);
  addField("api_key", OFTString);
  addField("password", OFTString);

  OGRFeatureDefnH defn = OGR_L_GetLayerDefn(layer);
  auto addPoly = [&](const QString &uid, const QString &name, qint64 bigId, double score,
                     const QString &notes, double cx, double cy, double halfSize) {
    OGRFeatureH f = OGR_F_Create(defn);
    if (includeUidField && !uid.isNull())
      OGR_F_SetFieldString(f, OGR_FD_GetFieldIndex(defn, "paleo_feature_uid"), uid.toUtf8().constData());
    OGR_F_SetFieldString(f, OGR_FD_GetFieldIndex(defn, "name"), name.toUtf8().constData());
    OGR_F_SetFieldInteger64(f, OGR_FD_GetFieldIndex(defn, "big_id"), bigId);
    OGR_F_SetFieldDouble(f, OGR_FD_GetFieldIndex(defn, "score"), score);
    OGR_F_SetFieldString(f, OGR_FD_GetFieldIndex(defn, "notes"), notes.toUtf8().constData());
    OGR_F_SetFieldString(f, OGR_FD_GetFieldIndex(defn, "api_key"), "SECRET_KEY_VALUE");
    OGR_F_SetFieldString(f, OGR_FD_GetFieldIndex(defn, "password"), "SECRET_PASS_VALUE");

    OGRGeometryH poly = OGR_G_CreateGeometry(wkbPolygon);
    OGRGeometryH ring = OGR_G_CreateGeometry(wkbLinearRing);
    OGR_G_AddPoint_2D(ring, cx - halfSize, cy - halfSize);
    OGR_G_AddPoint_2D(ring, cx + halfSize, cy - halfSize);
    OGR_G_AddPoint_2D(ring, cx + halfSize, cy + halfSize);
    OGR_G_AddPoint_2D(ring, cx - halfSize, cy + halfSize);
    OGR_G_AddPoint_2D(ring, cx - halfSize, cy - halfSize);
    OGR_G_AddGeometryDirectly(poly, ring);
    OGR_F_SetGeometryDirectly(f, poly);
    OGR_L_CreateFeature(layer, f);
    OGR_F_Destroy(f);
  };

  const QString longNote = QString(700, QLatin1Char('Z'));
  if (epsgCode == QLatin1String("EPSG:32650")) {
    addPoly(QStringLiteral("patch-alpha"), QStringLiteral("Alpha"), 9007199254740995LL, 0.875,
            longNote, 500100.0, 3900100.0, 50.0);
    addPoly(duplicateUidWithNbsp ? QStringLiteral("patch-alpha\u00A0") : QStringLiteral("patch-beta"),
            QStringLiteral("Beta"), 42LL, 0.0, QStringLiteral("clean"), 500300.0, 3900300.0, 40.0);
  } else {
    // EPSG:4326 around (117.0, 35.0)
    addPoly(QStringLiteral("geo-1"), QStringLiteral("GeoOne"), 100LL, 1.5, QStringLiteral("ok"),
            117.0, 35.0, 0.001);
  }
  GDALClose(ds);
  return true;
}

bool writeAxisAlignedGeoTiff(const QString &tifPath,
                             const QString &epsgCode,
                             bool rotated,
                             bool omitGeoTransform,
                             bool withPalette) {
  GDALDriverH drv = GDALGetDriverByName("GTiff");
  if (!drv)
    return false;
  const int bands = withPalette ? 1 : 2;
  const GDALDataType dtype = withPalette ? GDT_Byte : GDT_Float64;
  GDALDatasetH ds = GDALCreate(drv, tifPath.toUtf8().constData(), 4, 4, bands, dtype, nullptr);
  if (!ds)
    return false;
  if (!epsgCode.isEmpty()) {
    const QgsCoordinateReferenceSystem crs(epsgCode);
    const QByteArray wkt = crs.toWkt(Qgis::CrsWktVariant::Preferred).toUtf8();
    GDALSetProjection(ds, wkt.constData());
  }
  if (!omitGeoTransform) {
    // origin (500000, 3900400), pixel 100 x -100 (rows go downward in Y)
    double gt[6] = {500000.0, 100.0, rotated ? 12.5 : 0.0, 3900400.0, rotated ? -7.5 : 0.0, -100.0};
    GDALSetGeoTransform(ds, gt);
  }
  if (withPalette) {
    GDALRasterBandH b1 = GDALGetRasterBand(ds, 1);
    GDALColorTableH ct = GDALCreateColorTable(GPI_RGB);
    GDALColorEntry c0{10, 20, 30, 255};
    GDALColorEntry c1{200, 50, 40, 255};
    GDALSetColorEntry(ct, 0, &c0);
    GDALSetColorEntry(ct, 1, &c1);
    GDALSetRasterColorTable(b1, ct);
    GDALDestroyColorTable(ct);
    unsigned char pixels[16]{};
    pixels[0] = 0;
    pixels[1] = 1;
    (void)GDALRasterIO(b1, GF_Write, 0, 0, 4, 4, pixels, 4, 4, GDT_Byte, 0, 0);
  } else {
    GDALRasterBandH b1 = GDALGetRasterBand(ds, 1);
    GDALSetRasterNoDataValue(b1, -9999.0);
    GDALSetRasterScale(b1, 0.25);
    GDALSetRasterOffset(b1, 10.0);
    GDALSetRasterUnitType(b1, "m/s");
    double p1[16];
    for (int i = 0; i < 16; ++i) p1[i] = static_cast<double>(i + 1);
    p1[0] = 0.0;        // pixel (0,0): valid zero -> scaled 10.0!
    p1[1] = -9999.0;    // pixel (1,0): GDAL NoData!
    p1[2] = 55.0;       // pixel (2,0): fits userNoData range [50,60]!
    (void)GDALRasterIO(b1, GF_Write, 0, 0, 4, 4, p1, 4, 4, GDT_Float64, 0, 0);

    GDALRasterBandH b2 = GDALGetRasterBand(ds, 2);
    GDALSetRasterNoDataValue(b2, -9999.0);
    GDALSetRasterUnitType(b2, "frac");
    double p2[16];
    for (int i = 0; i < 16; ++i) p2[i] = 100.0 + i;
    (void)GDALRasterIO(b2, GF_Write, 0, 0, 4, 4, p2, 4, 4, GDT_Float64, 0, 0);
  }
  GDALClose(ds);
  return true;
}

struct ObsFixture {
  QTemporaryDir root;
  QgisProjectService projectSvc;
  std::unique_ptr<LayerManifest> manifest;
  std::unique_ptr<QgisLayerService> layerSvc;
  std::unique_ptr<QgisCanvasController> canvasCtl;
  PaleoTaskService taskSvc;
  DataCatalog catalog;
  capability::CapabilityHost host;
  AiChatToolRunner runner;
  std::unique_ptr<AgentMapObservationAdapter> adapter;

  QString vecGpkg;
  QString rasTif;
  QString vecLayerId = QStringLiteral("vec-utm");
  QString rasLayerId = QStringLiteral("ras-utm");

  bool init() {
    if (!root.isValid())
      return false;
    QString err;
    if (!catalog.open(root.path(), &err))
      return false;
    if (!projectSvc.createProject(root.filePath(QStringLiteral("test.qgz"))))
      return false;
    manifest = std::make_unique<LayerManifest>(root.filePath(QStringLiteral("metadata/project.sqlite")));
    if (!manifest->open(&err))
      return false;
    layerSvc = std::make_unique<QgisLayerService>(&projectSvc, manifest.get());
    canvasCtl = std::make_unique<QgisCanvasController>(&projectSvc);
    adapter = std::make_unique<AgentMapObservationAdapter>(
        &projectSvc, layerSvc.get(), canvasCtl.get(), &taskSvc);

    vecGpkg = root.filePath(QStringLiteral("vec_utm.gpkg"));
    if (!writeGeoPackageVector(vecGpkg, QStringLiteral("EPSG:32650"), true, false, &err))
      return false;
    rasTif = root.filePath(QStringLiteral("ras_utm.tif"));
    if (!writeAxisAlignedGeoTiff(rasTif, QStringLiteral("EPSG:32650"), false, false, false))
      return false;

    LayerDeclaration vdecl;
    vdecl.layerId = vecLayerId;
    vdecl.title = QStringLiteral("UTM Patches");
    vdecl.horizon = QStringLiteral("D61");
    vdecl.type = QStringLiteral("vector");
    vdecl.source = vecGpkg;
    if (!layerSvc->declare(vdecl, &err) || !layerSvc->instantiate(vecLayerId, &err))
      return false;

    LayerDeclaration rdecl;
    rdecl.layerId = rasLayerId;
    rdecl.title = QStringLiteral("Velocity Grid");
    rdecl.horizon = QStringLiteral("D61");
    rdecl.type = QStringLiteral("raster");
    rdecl.source = rasTif;
    if (!layerSvc->declare(rdecl, &err) || !layerSvc->instantiate(rasLayerId, &err))
      return false;

    auto *rlayer = qobject_cast<QgsRasterLayer *>(layerSvc->layer(rasLayerId));
    if (rlayer && rlayer->dataProvider())
      rlayer->dataProvider()->setUserNoDataValue(1, {QgsRasterRange(50.0, 60.0)});

    capability::HostBinding binding;
    binding.context.open = true;
    binding.context.documentId = QStringLiteral("doc-j2");
    binding.context.epoch = 1;
    binding.context.readOnly = true;
    binding.context.allowedEffects = host::Read | host::ExternalTransfer;
    binding.projectDir = root.path();
    binding.catalog = &catalog;
    host.setBindingProvider([binding]() { return binding; });

    bindValidContext();
    runner.setMapObservation(adapter.get(), adapter.get());
    return true;
  }

  void bindValidContext() {
    AiChatToolContext ctx;
    ctx.capabilityHost = &host;
    ctx.requireCapabilityHost = true;
    ctx.documentId = QStringLiteral("doc-j2");
    ctx.documentEpoch = 1;
    ctx.projectDir = root.path();
    ctx.catalog = &catalog;
    runner.setContext(ctx);
  }

  bool runTool(const QString &name, const QJsonObject &args, bool *ok, QJsonObject *payload) {
    QSignalSpy done(&runner, &AiChatToolRunner::toolFinished);
    runner.run({QStringLiteral("call-1"), name,
                QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))});
    if (!done.wait(15000))
      return false;
    *ok = done.first()[1].toBool();
    *payload = QJsonDocument::fromJson(done.first()[2].toString().toUtf8()).object();
    return true;
  }
};

} // namespace

class TestJ2MapObservationAtoms : public QObject {
  Q_OBJECT
private slots:
  void schemaAndStrictValidation();
  void unmaterializedAndDirtyAndStaleRejections();
  void vectorSchemaIdentifyAndZeroDiskMutationOracle();
  void featureGetStrictUidIdentityAndAmbiguity();
  void rasterSchemaAndSamplingOracleAndRejectedGeometries();
  void cacheInvalidationReadOnlyInvarianceAndCancel();
};

void TestJ2MapObservationAtoms::schemaAndStrictValidation() {
  const QVector<AiToolSpec> tools = builtinAiToolSpecs();
  QStringList j2Names;
  for (const AiToolSpec &spec : tools) {
    if (paleo::agent::mapobs::isMapObservationTool(spec.name)) {
      j2Names.append(spec.name);
      QCOMPARE(spec.effects, static_cast<unsigned>(paleo::host::Read));
      QCOMPARE(spec.requiresLocalOrt, false);
      const QJsonObject schema = spec.toJsonSchema();
      QCOMPARE(schema.value(QStringLiteral("type")).toString(), QStringLiteral("object"));
      QCOMPARE(schema.value(QStringLiteral("additionalProperties")).toBool(), false);
    }
  }
  QCOMPARE(j2Names.size(), 4);

  // 路由精确隔离：绝不用 paleo.map_ 前缀误吞 I3/I4 或未注册名
  QCOMPARE(dispatchAiTool(QStringLiteral("paleo.map_observation_schema"),
                          {{QStringLiteral("layer_id"), QStringLiteral("L1")}})
               .status,
           AiToolDispatchStatus::Routed);
  QCOMPARE(dispatchAiTool(QStringLiteral("paleo.map_layers"), {}).target,
           QStringLiteral("qgis/agentmapdisplayadapter + workflow/aichattoolrunner_display"));
  QCOMPARE(dispatchAiTool(QStringLiteral("paleo.map_unknown"), {}).status,
           AiToolDispatchStatus::NotFound);

  // 严格参数检验（直接过 AiToolSpec::validateExternalArguments）
  const auto identify = aiToolSpec(QStringLiteral("paleo.map_identify_features"));
  QVERIFY(!identify.validateExternalArguments({{QStringLiteral("layer_id"), QStringLiteral("L1")},
                                               {QStringLiteral("mode"), QStringLiteral("point")},
                                               {QStringLiteral("point"), QJsonObject{{QStringLiteral("x"), 1}, {QStringLiteral("y"), 2}}}})
               .isEmpty()); // 缺 crs
  QVERIFY(!identify.validateExternalArguments({{QStringLiteral("layer_id"), QStringLiteral("L1")},
                                               {QStringLiteral("mode"), QStringLiteral("current_viewport")},
                                               {QStringLiteral("crs"), QStringLiteral("EPSG:32650")}})
               .isEmpty()); // current_viewport 禁传 crs
  QVERIFY(!identify.validateExternalArguments({{QStringLiteral("layer_id"), QStringLiteral("L1")},
                                               {QStringLiteral("mode"), QStringLiteral("bbox")},
                                               {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                                               {QStringLiteral("bbox"), QJsonObject{{QStringLiteral("xmin"), 10}, {QStringLiteral("ymin"), 0}, {QStringLiteral("xmax"), 5}, {QStringLiteral("ymax"), 10}}}})
               .isEmpty()); // xmin > xmax
  QVERIFY(!identify.validateExternalArguments({{QStringLiteral("layer_id"), QStringLiteral("L1")},
                                               {QStringLiteral("mode"), QStringLiteral("polygon")},
                                               {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                                               {QStringLiteral("polygon"), QJsonArray{QJsonArray{0, 0}, QJsonArray{1, 0}}}})
               .isEmpty()); // < 3 顶点

  const auto sample = aiToolSpec(QStringLiteral("paleo.map_sample_raster"));
  QString field;
  const QString bilinearErr = sample.validateExternalArguments(
      {{QStringLiteral("layer_id"), QStringLiteral("R1")},
       {QStringLiteral("bands"), QJsonArray{1}},
       {QStringLiteral("points"), QJsonArray{QJsonObject{{QStringLiteral("x"), 1.0}, {QStringLiteral("y"), 2.0}}}},
       {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
       {QStringLiteral("method"), QStringLiteral("bilinear")}},
      &field);
  QCOMPARE(bilinearErr, QStringLiteral("unsupported_sampling_method"));
}

void TestJ2MapObservationAtoms::unmaterializedAndDirtyAndStaleRejections() {
  ObsFixture fx;
  QVERIFY(fx.init());

  // 1. 未声明图层
  bool ok = true;
  QJsonObject out;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), QStringLiteral("missing-layer")}}, &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("layer_not_declared"));

  // 2. 已声明但未物化（绝不静默懒加载）
  QString err;
  LayerDeclaration unmat;
  unmat.layerId = QStringLiteral("unmat-vec");
  unmat.type = QStringLiteral("vector");
  unmat.source = fx.vecGpkg;
  QVERIFY(fx.layerSvc->declare(unmat, &err));
  QVERIFY(!fx.layerSvc->isInstantiated(QStringLiteral("unmat-vec")));
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), QStringLiteral("unmat-vec")}}, &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("layer_not_materialized"));
  QVERIFY(!fx.layerSvc->isInstantiated(QStringLiteral("unmat-vec")));

  // 3. 正在编辑（dirty）矢量拒绝，不代为提交也不回滚
  auto *vlayer = qobject_cast<QgsVectorLayer *>(fx.layerSvc->layer(fx.vecLayerId));
  QVERIFY(vlayer);
  QVERIFY(vlayer->startEditing());
  QVERIFY(vlayer->changeAttributeValue(1, vlayer->fields().indexOf(QStringLiteral("name")), QStringLiteral("TempDirty")));
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("mode"), QStringLiteral("point")},
                      {QStringLiteral("point"), QJsonObject{{QStringLiteral("x"), 500100.0}, {QStringLiteral("y"), 3900100.0}}},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:32650")}},
                     &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("layer_dirty_editing"));
  QVERIFY(vlayer->isEditable());
  QVERIFY(vlayer->rollBack());

  // 4. 伪造宿主会话拒绝
  AiChatToolContext forged;
  forged.capabilityHost = &fx.host;
  forged.requireCapabilityHost = true;
  forged.documentId = QStringLiteral("forged-doc");
  forged.documentEpoch = 1;
  forged.catalog = &fx.catalog;
  fx.runner.setContext(forged);
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId}}, &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("stale_session"));
  fx.bindValidContext();

  // 5. 过时 observation_token 拒绝
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("observation_token"), QStringLiteral("deadbeef")}},
                     &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("stale_observation_token"));

  // 6. 版本来源失配拒绝
  vlayer->setCustomProperty(QStringLiteral("paleoVersionId"), QStringLiteral("ver-missing"));
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId}}, &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("version_binding_not_found"));
  vlayer->removeCustomProperty(QStringLiteral("paleoVersionId"));
}

void TestJ2MapObservationAtoms::vectorSchemaIdentifyAndZeroDiskMutationOracle() {
  ObsFixture fx;
  QVERIFY(fx.init());

  const QByteArray preHash = fileSha256(fx.vecGpkg);
  QVERIFY(!preHash.isEmpty());

  // Schema 检查（敏感列屏蔽、分页、primary_identity 不伪造唯一性证明）
  bool ok = false;
  QJsonObject schema;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("page"), 1},
                      {QStringLiteral("page_size"), 4}},
                     &ok, &schema));
  QVERIFY(ok);
  QCOMPARE(schema.value(QStringLiteral("contract")).toString(), QStringLiteral("paleo.map-observation.v1"));
  QCOMPARE(schema.value(QStringLiteral("layer_kind")).toString(), QStringLiteral("vector"));
  QCOMPARE(schema.value(QStringLiteral("has_more")).toBool(), true);
  const QString token = schema.value(QStringLiteral("observation_token")).toString();
  QVERIFY(!token.isEmpty());
  QCOMPARE(schema.value(QStringLiteral("primary_identity")).toObject().value(QStringLiteral("present")).toBool(), true);
  QCOMPARE(schema.value(QStringLiteral("primary_identity")).toObject().value(QStringLiteral("uniqueness_verified")).toBool(), false);
  const QJsonArray omitted = schema.value(QStringLiteral("omitted_sensitive_fields")).toArray();
  QVERIFY(omitted.contains(QStringLiteral("api_key")));
  QVERIFY(omitted.contains(QStringLiteral("password")));

  // Identify point + tolerance_meters + 无损 int64 + >512 string 截断 + 屏蔽敏感字段
  QJsonObject idOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("mode"), QStringLiteral("point")},
                      {QStringLiteral("point"), QJsonObject{{QStringLiteral("x"), 500160.0}, {QStringLiteral("y"), 3900100.0}}},
                      {QStringLiteral("tolerance_meters"), 15.0},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                      {QStringLiteral("include_geometry"), true},
                      {QStringLiteral("observation_token"), token}},
                     &ok, &idOut));
  QVERIFY(ok);
  QCOMPARE(idOut.value(QStringLiteral("matched_count")).toInt(), 1);
  const QJsonObject f0 = idOut.value(QStringLiteral("features")).toArray().first().toObject();
  QCOMPARE(f0.value(QStringLiteral("feature_uid")).toString(), QStringLiteral("patch-alpha"));
  const QJsonObject attrs = f0.value(QStringLiteral("attributes")).toObject();
  QVERIFY(!attrs.contains(QStringLiteral("api_key")));
  QVERIFY(!attrs.contains(QStringLiteral("password")));
  // 2^53+3 无损编码为 int64_string
  QCOMPARE(attrs.value(QStringLiteral("big_id")).toString(), QStringLiteral("9007199254740995"));
  QCOMPARE(f0.value(QStringLiteral("attribute_encodings")).toObject().value(QStringLiteral("big_id")).toString(),
           QStringLiteral("int64_string"));
  // >512 字符截断明示
  QCOMPARE(attrs.value(QStringLiteral("notes")).toString().size(), 512);
  QCOMPARE(f0.value(QStringLiteral("attribute_truncations")).toObject()
               .value(QStringLiteral("notes")).toObject()
               .value(QStringLiteral("truncated")).toBool(),
           true);

  // 请求屏蔽字段被显式拒绝
  QJsonObject badField;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("mode"), QStringLiteral("bbox")},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                      {QStringLiteral("bbox"), QJsonObject{{QStringLiteral("xmin"), 499900}, {QStringLiteral("ymin"), 3899900}, {QStringLiteral("xmax"), 500500}, {QStringLiteral("ymax"), 3900500}}},
                      {QStringLiteral("fields"), QJsonArray{QStringLiteral("password")}}},
                     &ok, &badField));
  QVERIFY(!ok);
  QCOMPARE(badField.value(QStringLiteral("code")).toString(), QStringLiteral("restricted_field"));

  // current_viewport：未创建画布前报错，创建画布后使用冻结范围
  QJsonObject noView;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("mode"), QStringLiteral("current_viewport")}},
                     &ok, &noView));
  QVERIFY(!ok);
  QCOMPARE(noView.value(QStringLiteral("code")).toString(), QStringLiteral("viewport_unavailable"));

  QgsMapCanvas *canvas = fx.canvasCtl->canvas();
  QVERIFY(canvas);
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")));
  canvas->setExtent(QgsRectangle(500250.0, 3900250.0, 500350.0, 3900350.0));
  QJsonObject viewId;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("mode"), QStringLiteral("current_viewport")}},
                     &ok, &viewId));
  QVERIFY(ok);
  QCOMPARE(viewId.value(QStringLiteral("matched_count")).toInt(), 1);
  QCOMPARE(viewId.value(QStringLiteral("features")).toArray().first().toObject()
               .value(QStringLiteral("feature_uid")).toString(),
           QStringLiteral("patch-beta"));

  // 地理坐标 EPSG:4326 图层的米级容差（用独立 QgsDistanceArea Oracle 验证并非度数）
  const QString geoPath = fx.root.filePath(QStringLiteral("vec_geo.gpkg"));
  QString err;
  QVERIFY(writeGeoPackageVector(geoPath, QStringLiteral("EPSG:4326"), true, false, &err));
  LayerDeclaration gdecl;
  gdecl.layerId = QStringLiteral("vec-geo");
  gdecl.type = QStringLiteral("vector");
  gdecl.source = geoPath;
  QVERIFY(fx.layerSvc->declare(gdecl, &err) && fx.layerSvc->instantiate(gdecl.layerId, &err));

  // poly centered at (117.0, 35.0) +- 0.001 deg; query 50m east of east edge (117.001 + ~0.00055 deg)
  const double queryLon = 117.00155;
  QgsDistanceArea oracleDa;
  oracleDa.setSourceCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:4326")),
                        fx.projectSvc.project()->transformContext());
  oracleDa.setEllipsoid(QStringLiteral("WGS84"));
  const double edgeDistM = oracleDa.measureLine(QgsPointXY(117.001, 35.0), QgsPointXY(queryLon, 35.0));

  QJsonObject geoFar, geoNear;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), gdecl.layerId},
                      {QStringLiteral("mode"), QStringLiteral("point")},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:4326")},
                      {QStringLiteral("point"), QJsonObject{{QStringLiteral("x"), queryLon}, {QStringLiteral("y"), 35.0}}},
                      {QStringLiteral("tolerance_meters"), edgeDistM - 5.0}},
                     &ok, &geoFar));
  QVERIFY(ok);
  QCOMPARE(geoFar.value(QStringLiteral("matched_count")).toInt(), 0);

  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), gdecl.layerId},
                      {QStringLiteral("mode"), QStringLiteral("point")},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:4326")},
                      {QStringLiteral("point"), QJsonObject{{QStringLiteral("x"), queryLon}, {QStringLiteral("y"), 35.0}}},
                      {QStringLiteral("tolerance_meters"), edgeDistM + 5.0}},
                     &ok, &geoNear));
  QVERIFY(ok);
  QCOMPARE(geoNear.value(QStringLiteral("matched_count")).toInt(), 1);

  // 冷路径绝对零写盘：GPKG SHA-256 严格一致且无 -wal 文件产生
  QCOMPARE(fileSha256(fx.vecGpkg), preHash);
  QVERIFY(!QFileInfo::exists(fx.vecGpkg + QStringLiteral("-wal")));
}

void TestJ2MapObservationAtoms::featureGetStrictUidIdentityAndAmbiguity() {
  ObsFixture fx;
  QVERIFY(fx.init());

  bool ok = false;
  QJsonObject out;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_feature_get"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("feature_uid"), QStringLiteral("patch-alpha")},
                      {QStringLiteral("output_crs"), QStringLiteral("EPSG:4326")},
                      {QStringLiteral("fields"), QJsonArray{QStringLiteral("name"), QStringLiteral("big_id")}}},
                     &ok, &out));
  QVERIFY(ok);
  QCOMPARE(out.value(QStringLiteral("feature_uid")).toString(), QStringLiteral("patch-alpha"));
  QCOMPARE(out.value(QStringLiteral("uniqueness_verified")).toBool(), true);
  QCOMPARE(out.value(QStringLiteral("crs")).toObject().value(QStringLiteral("authid")).toString(),
           QStringLiteral("EPSG:4326"));
  QCOMPARE(out.value(QStringLiteral("attributes")).toObject().value(QStringLiteral("big_id")).toString(),
           QStringLiteral("9007199254740995"));

  // 不存在的 UID
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_feature_get"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("feature_uid"), QStringLiteral("non-existent")}},
                     &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("feature_not_found"));

  // 几何顶点截断显式声明
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_feature_get"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("feature_uid"), QStringLiteral("patch-alpha")},
                      {QStringLiteral("max_geometry_vertices"), 2}},
                     &ok, &out));
  QVERIFY(ok);
  QCOMPARE(out.value(QStringLiteral("geometry_truncated")).toBool(), true);
  QVERIFY(!out.contains(QStringLiteral("geometry")));

  // Unicode NBSP 重复 UID → ambiguous_feature_uid
  QString err;
  const QString dupPath = fx.root.filePath(QStringLiteral("dup_uid.gpkg"));
  QVERIFY(writeGeoPackageVector(dupPath, QStringLiteral("EPSG:32650"), true, true, &err));
  LayerDeclaration dupDecl;
  dupDecl.layerId = QStringLiteral("vec-dup");
  dupDecl.type = QStringLiteral("vector");
  dupDecl.source = dupPath;
  QVERIFY(fx.layerSvc->declare(dupDecl, &err) && fx.layerSvc->instantiate(dupDecl.layerId, &err));
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_feature_get"),
                     {{QStringLiteral("layer_id"), dupDecl.layerId},
                      {QStringLiteral("feature_uid"), QStringLiteral("patch-alpha")}},
                     &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("ambiguous_feature_uid"));

  // 缺 paleo_feature_uid 字段拒绝（不自动补字段）
  const QString noUidPath = fx.root.filePath(QStringLiteral("no_uid.gpkg"));
  QVERIFY(writeGeoPackageVector(noUidPath, QStringLiteral("EPSG:32650"), false, false, &err));
  LayerDeclaration noUidDecl;
  noUidDecl.layerId = QStringLiteral("vec-nouid");
  noUidDecl.type = QStringLiteral("vector");
  noUidDecl.source = noUidPath;
  QVERIFY(fx.layerSvc->declare(noUidDecl, &err) && fx.layerSvc->instantiate(noUidDecl.layerId, &err));
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_feature_get"),
                     {{QStringLiteral("layer_id"), noUidDecl.layerId},
                      {QStringLiteral("feature_uid"), QStringLiteral("1")}},
                     &ok, &out));
  QVERIFY(!ok);
  QCOMPARE(out.value(QStringLiteral("code")).toString(), QStringLiteral("missing_feature_uid_field"));
}

void TestJ2MapObservationAtoms::rasterSchemaAndSamplingOracleAndRejectedGeometries() {
  ObsFixture fx;
  QVERIFY(fx.init());

  // 1. 栅格 schema
  bool ok = false;
  QJsonObject rSchema;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.rasLayerId}}, &ok, &rSchema));
  QVERIFY(ok);
  QCOMPARE(rSchema.value(QStringLiteral("layer_kind")).toString(), QStringLiteral("raster"));
  QCOMPARE(rSchema.value(QStringLiteral("supported_methods")).toArray(), QJsonArray{QStringLiteral("nearest")});
  const QJsonObject b1Meta = rSchema.value(QStringLiteral("bands")).toArray().first().toObject();
  QCOMPARE(b1Meta.value(QStringLiteral("scale")).toDouble(), 0.25);
  QCOMPARE(b1Meta.value(QStringLiteral("offset")).toDouble(), 10.0);
  QCOMPARE(b1Meta.value(QStringLiteral("unit")).toString(), QStringLiteral("m/s"));

  // 2. 栅格采样（含 0 有效值、GDAL NoData、userNoData、跨 CRS 变换、越界点）+ 独立 GDAL Oracle 比对
  QgsCoordinateTransform toWgs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")),
                              QgsCoordinateReferenceSystem(QStringLiteral("EPSG:4326")),
                              fx.projectSvc.project()->transformContext());
  const QgsPointXY wgsPt = toWgs.transform(QgsPointXY(500350.0, 3900350.0)); // pixel (3, 0)

  QJsonObject smpOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_sample_raster"),
                     {{QStringLiteral("layer_id"), fx.rasLayerId},
                      {QStringLiteral("bands"), QJsonArray{1, 2}},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:4326")},
                      {QStringLiteral("points"),
                       QJsonArray{
                           QJsonObject{{QStringLiteral("x"), toWgs.transform(QgsPointXY(500050.0, 3900350.0)).x()},
                                       {QStringLiteral("y"), toWgs.transform(QgsPointXY(500050.0, 3900350.0)).y()},
                                       {QStringLiteral("id"), QStringLiteral("zero-px")}},
                           QJsonObject{{QStringLiteral("x"), toWgs.transform(QgsPointXY(500150.0, 3900350.0)).x()},
                                       {QStringLiteral("y"), toWgs.transform(QgsPointXY(500150.0, 3900350.0)).y()},
                                       {QStringLiteral("id"), QStringLiteral("gdal-nd")}},
                           QJsonObject{{QStringLiteral("x"), toWgs.transform(QgsPointXY(500250.0, 3900350.0)).x()},
                                       {QStringLiteral("y"), toWgs.transform(QgsPointXY(500250.0, 3900350.0)).y()},
                                       {QStringLiteral("id"), QStringLiteral("user-nd")}},
                           QJsonObject{{QStringLiteral("x"), wgsPt.x()},
                                       {QStringLiteral("y"), wgsPt.y()},
                                       {QStringLiteral("id"), QStringLiteral("valid-px")}},
                           QJsonObject{{QStringLiteral("x"), toWgs.transform(QgsPointXY(499950.0, 3900350.0)).x()},
                                       {QStringLiteral("y"), toWgs.transform(QgsPointXY(499950.0, 3900350.0)).y()},
                                       {QStringLiteral("id"), QStringLiteral("oob")}},
                       }}},
                     &ok, &smpOut));
  QVERIFY(ok);
  const QJsonArray samples = smpOut.value(QStringLiteral("samples")).toArray();
  QCOMPARE(samples.size(), 5);

  // pixel (0,0): valid zero raw=0.0, scaled=0.0*0.25+10.0 = 10.0
  const QJsonObject s0v0 = samples[0].toObject().value(QStringLiteral("values")).toArray()[0].toObject();
  QCOMPARE(s0v0.value(QStringLiteral("is_nodata")).toBool(), false);
  QCOMPARE(s0v0.value(QStringLiteral("raw_value")).toDouble(), 0.0);
  QCOMPARE(s0v0.value(QStringLiteral("value")).toDouble(), 10.0);

  // pixel (1,0): GDAL NoData
  const QJsonObject s1v0 = samples[1].toObject().value(QStringLiteral("values")).toArray()[0].toObject();
  QCOMPARE(s1v0.value(QStringLiteral("is_nodata")).toBool(), true);
  QVERIFY(s1v0.value(QStringLiteral("value")).isNull());

  // pixel (2,0): userNoData [50,60]
  const QJsonObject s2v0 = samples[2].toObject().value(QStringLiteral("values")).toArray()[0].toObject();
  QCOMPARE(s2v0.value(QStringLiteral("is_nodata")).toBool(), true);

  // pixel (3,0): valid value (raw=4.0 -> 11.0 on band 1; raw=103.0 on band 2) verified vs GDAL directly
  GDALDatasetH oracleDs = GDALOpenEx(fx.rasTif.toUtf8().constData(), GDAL_OF_RASTER | GDAL_OF_READONLY,
                                     nullptr, nullptr, nullptr);
  QVERIFY(oracleDs);
  double oracleRaw = -1.0;
  QCOMPARE(GDALRasterIO(GDALGetRasterBand(oracleDs, 1), GF_Read, 3, 0, 1, 1, &oracleRaw, 1, 1, GDT_Float64, 0, 0),
           CE_None);
  GDALClose(oracleDs);
  const QJsonObject s3v0 = samples[3].toObject().value(QStringLiteral("values")).toArray()[0].toObject();
  QCOMPARE(s3v0.value(QStringLiteral("raw_value")).toDouble(), oracleRaw);
  QCOMPARE(s3v0.value(QStringLiteral("value")).toDouble(), oracleRaw * 0.25 + 10.0);

  // out-of-bounds
  QCOMPARE(samples[4].toObject().value(QStringLiteral("in_bounds")).toBool(), false);
  QCOMPARE(samples[4].toObject().value(QStringLiteral("status")).toString(), QStringLiteral("out_of_bounds"));

  // 3. 调色板/类别栅格语义暴露
  QString err;
  const QString palPath = fx.root.filePath(QStringLiteral("ras_pal.tif"));
  QVERIFY(writeAxisAlignedGeoTiff(palPath, QStringLiteral("EPSG:32650"), false, false, true));
  LayerDeclaration pdecl{QStringLiteral("ras-pal"), QStringLiteral("D61"), QStringLiteral("raster"), palPath};
  QVERIFY(fx.layerSvc->declare(pdecl, &err) && fx.layerSvc->instantiate(pdecl.layerId, &err));
  QJsonObject palOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), pdecl.layerId}}, &ok, &palOut));
  QVERIFY(ok);
  QCOMPARE(palOut.value(QStringLiteral("bands")).toArray()[0].toObject()
               .value(QStringLiteral("semantics")).toObject()
               .value(QStringLiteral("kind")).toString(),
           QStringLiteral("categorical"));

  // 4. 旋转仿射变换 & 缺投影栅格拒绝
  const QString rotPath = fx.root.filePath(QStringLiteral("ras_rot.tif"));
  QVERIFY(writeAxisAlignedGeoTiff(rotPath, QStringLiteral("EPSG:32650"), true, false, false));
  LayerDeclaration rotDecl{QStringLiteral("ras-rot"), QStringLiteral("D61"), QStringLiteral("raster"), rotPath};
  QVERIFY(fx.layerSvc->declare(rotDecl, &err) && fx.layerSvc->instantiate(rotDecl.layerId, &err));
  QJsonObject rotOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_sample_raster"),
                     {{QStringLiteral("layer_id"), rotDecl.layerId},
                      {QStringLiteral("bands"), QJsonArray{1}},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                      {QStringLiteral("points"), QJsonArray{QJsonObject{{QStringLiteral("x"), 500050.0}, {QStringLiteral("y"), 3900350.0}}}}},
                     &ok, &rotOut));
  QVERIFY(!ok);
  QCOMPARE(rotOut.value(QStringLiteral("code")).toString(), QStringLiteral("unsupported_raster_geotransform"));

  // 仅缺 CRS、geotransform 有效：精确命中 invalid_layer_crs（旋转/无仿射由上一例覆盖）
  const QString noCrsPath = fx.root.filePath(QStringLiteral("ras_nocrs.tif"));
  QVERIFY(writeAxisAlignedGeoTiff(noCrsPath, QString(), false, false, false));
  LayerDeclaration noCrsDecl{QStringLiteral("ras-nocrs"), QStringLiteral("D61"), QStringLiteral("raster"), noCrsPath};
  QVERIFY(fx.layerSvc->declare(noCrsDecl, &err) && fx.layerSvc->instantiate(noCrsDecl.layerId, &err));
  QJsonObject noCrsOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), noCrsDecl.layerId}}, &ok, &noCrsOut));
  QVERIFY(!ok);
  QCOMPARE(noCrsOut.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_layer_crs"));

  // 5. 多栅格 GeoPackage 按 sublayerName 读取指定表，避免读错首表（QG-01-F05）
  {
    GDALDriverH memDrv = GDALGetDriverByName("MEM");
    GDALDriverH gpkgDrv = GDALGetDriverByName("GPKG");
    QVERIFY(memDrv && gpkgDrv);
    const auto makeMemRaster = [&](unsigned char fill) -> GDALDatasetH {
      GDALDatasetH mds = GDALCreate(memDrv, "", 4, 4, 1, GDT_Byte, nullptr);
      if (!mds) return nullptr;
      const QByteArray wkt = QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650"))
                                 .toWkt(Qgis::CrsWktVariant::Preferred)
                                 .toUtf8();
      GDALSetProjection(mds, wkt.constData());
      double gt[6]{500000.0, 100.0, 0.0, 3900400.0, 0.0, -100.0};
      GDALSetGeoTransform(mds, gt);
      QVector<unsigned char> px(16, fill);
      if (GDALRasterIO(GDALGetRasterBand(mds, 1), GF_Write, 0, 0, 4, 4, px.data(), 4, 4, GDT_Byte, 0, 0) != CE_None) {
        GDALClose(mds);
        return nullptr;
      }
      return mds;
    };
    const QString multiGpkg = fx.root.filePath(QStringLiteral("multi_rasters.gpkg"));
    GDALDatasetH dsA = makeMemRaster(11);
    GDALDatasetH dsB = makeMemRaster(22);
    QVERIFY(dsA && dsB);
    const char *optsA[] = {"RASTER_TABLE=raster_a", "TILE_FORMAT=PNG", nullptr};
    GDALDatasetH outA = GDALCreateCopy(gpkgDrv, multiGpkg.toUtf8().constData(), dsA, FALSE,
                                       const_cast<char **>(optsA), nullptr, nullptr);
    QVERIFY(outA != nullptr);
    GDALClose(outA);
    const char *optsB[] = {"APPEND_SUBDATASET=YES", "RASTER_TABLE=raster_b", "TILE_FORMAT=PNG", nullptr};
    GDALDatasetH outB = GDALCreateCopy(gpkgDrv, multiGpkg.toUtf8().constData(), dsB, FALSE,
                                       const_cast<char **>(optsB), nullptr, nullptr);
    QVERIFY(outB != nullptr);
    GDALClose(outB);
    GDALClose(dsA);
    GDALClose(dsB);

    const QString subUri = QStringLiteral("GPKG:%1:raster_b").arg(multiGpkg);
    LayerDeclaration gpkgDecl{QStringLiteral("ras-gpkg-b"), QStringLiteral("D61"),
                              QStringLiteral("raster"), subUri};
    QVERIFY(fx.layerSvc->declare(gpkgDecl, &err) && fx.layerSvc->instantiate(gpkgDecl.layerId, &err));
    QJsonObject subOut;
    QVERIFY(fx.runTool(QStringLiteral("paleo.map_sample_raster"),
                       {{QStringLiteral("layer_id"), gpkgDecl.layerId},
                        {QStringLiteral("bands"), QJsonArray{1}},
                        {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                        {QStringLiteral("points"),
                         QJsonArray{QJsonObject{{QStringLiteral("x"), 500050.0},
                                                {QStringLiteral("y"), 3900350.0}}}}},
                       &ok, &subOut));
    QVERIFY(ok);
    const QJsonObject firstSample = subOut.value(QStringLiteral("samples")).toArray()[0].toObject();
    QCOMPARE(firstSample.value(QStringLiteral("status")).toString(), QStringLiteral("ok"));
    QCOMPARE(firstSample.value(QStringLiteral("values")).toArray()[0].toObject()
                 .value(QStringLiteral("raw_value")).toDouble(),
             22.0);
  }
}

void TestJ2MapObservationAtoms::cacheInvalidationReadOnlyInvarianceAndCancel() {
  ObsFixture fx;
  QVERIFY(fx.init());

  const int catRevBefore = fx.catalog.catalogRevision();
  bool ok = false;
  QJsonObject s1, s2;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId}}, &ok, &s1));
  QVERIFY(ok);
  const QString oldToken = s1.value(QStringLiteral("observation_token")).toString();

  // 进入编辑使图层变脏：绝不从缓存命中返回旧成果
  auto *vlayer = qobject_cast<QgsVectorLayer *>(fx.layerSvc->layer(fx.vecLayerId));
  QVERIFY(vlayer->startEditing());
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("observation_token"), oldToken}},
                     &ok, &s2));
  QVERIFY(!ok);
  QCOMPARE(s2.value(QStringLiteral("code")).toString(), QStringLiteral("layer_dirty_editing"));
  QVERIFY(vlayer->rollBack());

  // 提交真实属性修改：旧 observation_token 失效，重新观测得到新值
  QVERIFY(vlayer->startEditing());
  const int nameIdx = vlayer->fields().indexOf(QStringLiteral("name"));
  QVERIFY(nameIdx >= 0);
  QgsFeatureIterator featIt = vlayer->getFeatures();
  QgsFeature feat;
  QVERIFY(featIt.nextFeature(feat));
  QVERIFY(vlayer->changeAttributeValue(feat.id(), nameIdx, QStringLiteral("Renamed")));
  QVERIFY(vlayer->commitChanges());
  QJsonObject stale;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("observation_token"), oldToken}},
                     &ok, &stale));
  QVERIFY(!ok);
  QCOMPARE(stale.value(QStringLiteral("code")).toString(), QStringLiteral("stale_observation_token"));
  QJsonObject fresh;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId}}, &ok, &fresh));
  QVERIFY(ok);
  const QString newToken = fresh.value(QStringLiteral("observation_token")).toString();
  QVERIFY(!newToken.isEmpty());
  QVERIFY(newToken != oldToken);
  QJsonObject renamed;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_feature_get"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("feature_uid"), QStringLiteral("patch-alpha")},
                      {QStringLiteral("fields"), QJsonArray{QStringLiteral("name")}},
                      {QStringLiteral("observation_token"), newToken}},
                     &ok, &renamed));
  QVERIFY(ok);
  QCOMPARE(renamed.value(QStringLiteral("attributes")).toObject()
               .value(QStringLiteral("name")).toString(),
           QStringLiteral("Renamed"));

  // 取消在途请求不崩溃，且不迟到 toolFinished、runner 立即恢复空闲
  QSignalSpy done(&fx.runner, &AiChatToolRunner::toolFinished);
  fx.runner.run({QStringLiteral("call-cancel"), QStringLiteral("paleo.map_identify_features"),
                 QStringLiteral(R"({"layer_id":"vec-utm","mode":"bbox","crs":"EPSG:32650","bbox":{"xmin":500000,"ymin":3900000,"xmax":500500,"ymax":3900500}})")});
  fx.runner.cancel();
  QTest::qWait(50);
  QCOMPARE(done.count(), 0);
  QVERIFY(!fx.runner.busy());

  QCOMPARE(fx.catalog.catalogRevision(), catRevBefore);
  QVERIFY(!fx.layerSvc->layer(fx.vecLayerId)->isModified());

  // 严格枚举/必填参数经 Runner 返回结构化机器错误码 + field
  QJsonObject badModeOut, missingIdOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_identify_features"),
                     {{QStringLiteral("layer_id"), fx.vecLayerId},
                      {QStringLiteral("mode"), QStringLiteral("bad_mode")}},
                     &ok, &badModeOut));
  QVERIFY(!ok);
  QCOMPARE(badModeOut.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_parameter_enum"));
  QCOMPARE(badModeOut.value(QStringLiteral("field")).toString(), QStringLiteral("mode"));

  QVERIFY(fx.runTool(QStringLiteral("paleo.map_observation_schema"), QJsonObject{}, &ok, &missingIdOut));
  QVERIFY(!ok);
  QCOMPARE(missingIdOut.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_parameter_value"));
  QCOMPARE(missingIdOut.value(QStringLiteral("field")).toString(), QStringLiteral("layer_id"));

  // 远越界栅格点（超出 int 范围）安全判为 out_of_bounds，不产生 float->int UB
  QJsonObject farOut;
  QVERIFY(fx.runTool(QStringLiteral("paleo.map_sample_raster"),
                     {{QStringLiteral("layer_id"), fx.rasLayerId},
                      {QStringLiteral("bands"), QJsonArray{1}},
                      {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
                      {QStringLiteral("points"), QJsonArray{QJsonObject{{QStringLiteral("x"), 1e20}, {QStringLiteral("y"), -1e20}}}}},
                     &ok, &farOut));
  QVERIFY(ok);
  QCOMPARE(farOut.value(QStringLiteral("samples")).toArray()[0].toObject().value(QStringLiteral("status")).toString(),
           QStringLiteral("out_of_bounds"));

  // 在途观测期间 invalidateContext()（切换 documentEpoch）不得卡死 runner，须以 stale_session 结算并释放队列
  {
    fx.adapter->clearCache();
    QSignalSpy staleSpy(&fx.runner, &AiChatToolRunner::toolFinished);
    fx.runner.run({QStringLiteral("call-stale"), QStringLiteral("paleo.map_identify_features"),
                   QStringLiteral(R"({"layer_id":"vec-utm","mode":"bbox","crs":"EPSG:32650","bbox":{"xmin":500000,"ymin":3900000,"xmax":500500,"ymax":3900500}})")});
    AiChatToolContext bumpedCtx;
    bumpedCtx.capabilityHost = &fx.host;
    bumpedCtx.requireCapabilityHost = true;
    bumpedCtx.documentId = QStringLiteral("doc-j2");
    bumpedCtx.documentEpoch = 2;
    bumpedCtx.projectDir = fx.root.path();
    bumpedCtx.catalog = &fx.catalog;
    fx.runner.setContext(bumpedCtx);
    QVERIFY(staleSpy.wait(5000));
    QCOMPARE(staleSpy.first()[1].toBool(), false);
    const QJsonObject staleObj = QJsonDocument::fromJson(staleSpy.first()[2].toString().toUtf8()).object();
    QCOMPARE(staleObj.value(QStringLiteral("code")).toString(), QStringLiteral("stale_session"));
    QVERIFY(!fx.runner.busy());
  }
}

int main(int argc, char *argv[]) {
  QTemporaryDir profile;
  qputenv("QGIS_CUSTOM_CONFIG_PATH", profile.path().toUtf8());
  QgsApplication app(argc, argv, false);
  app.setPrefixPath(QString::fromLatin1(qgetenv("QGIS_PREFIX_PATH")), true);
  app.initQgis();
  TestJ2MapObservationAtoms tc;
  const int result = QTest::qExec(&tc, argc, argv);
  app.exitQgis();
  return result;
}

#include "tst_j2_map_observation_atoms.moc"
