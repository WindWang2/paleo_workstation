#include "helpers/workflowfixture.h"
#include "services/stratigraphicsubintervals.h"
#include "services/seismicunitinput.h"
#include "qgis/unitraster.h"
#include "io/areamodel.h"
#include <paleo_data/service.h>
#include "../src/qgis/layervocabulary.h"
#include <QtTest>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QElapsedTimer>
#include <atomic>

#include <qgsapplication.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

#include <gdal.h>
#include <cpl_conv.h>

#include "../src/catalog/datacatalog.h"
#include "../src/domain/types.h"
#include "../src/metadata/layermanifest.h"
#include "../src/metadata/paleoprojectstore.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprocessingservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/workflow/workflows.h"
#include "../src/workflow/workflows_internal.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/projectdata.h"
#include <limits>

// Workflow-orchestrator acceptance: real services end to end — a prediction
// run lands a declared "predict.<h>.<ts>" layer, constraints accumulate into a
// "constraints.<h>" declaration, ConstraintIDW declares "factor.<h>.idw",
// FaciesFusion declares "composite.<h>", and validation reports missing
// sources / busy layers / duplicate horizon names.

using paleo::tests::initFixture;
using paleo::tests::writePointsGeoJson;
using paleo::tests::derivedVersionRegistered;

class TestWorkflows : public QObject
{
  Q_OBJECT

private:
  using Fixture = paleo::tests::WorkflowFixture;
  // Write a w x h Float32 GTiff; returns "" on failure (same pattern as
  // tst_algorithms.cpp).
  static QString makeRaster( const QString &path, int w, int h, const QVector<float> &px )
  {
    GDALDriverH drv = GDALGetDriverByName( "GTiff" );
    GDALDatasetH ds = GDALCreate( drv, path.toUtf8().constData(), w, h, 1, GDT_Float32, nullptr );
    if ( !ds )
      return QString();
    const double gt[6] = { 0.0, 1.0, 0.0, static_cast<double>( h ), 0.0, -1.0 };
    GDALSetGeoTransform( ds, const_cast<double *>( gt ) );
    GDALRasterBandH band = GDALGetRasterBand( ds, 1 );
    GDALSetRasterNoDataValue( band, -9999.0 );
    const CPLErr err = GDALRasterIO( band, GF_Write, 0, 0, w, h, const_cast<float *>( px.constData() ),
                                     w, h, GDT_Float32, 0, 0 );
    GDALClose( ds );
    return err == CE_None ? path : QString();
  }

  static LayerDeclaration decl( const QString &layerId, const QString &horizon,
                                const QString &type, const QString &source,
                                const QString &group = QStringLiteral( "00_Test" ) )
  {
    LayerDeclaration d;
    d.layerId = layerId;
    d.horizon = horizon;
    d.type = type;
    d.source = source;
    d.group = group;
    return d;
  }

  static const LayerDeclaration *findDecl( QgisLayerService &layers, const QString &layerId )
  {
    const QVector<LayerDeclaration> decls = layers.declared();
    for ( const LayerDeclaration &d : decls )
      if ( d.layerId == layerId )
        return new LayerDeclaration( d );
    return nullptr;
  }

private slots:
  void predictionSeparatesInputBoundaryFromResultUnit()
  {
    Fixture f;
    QVERIFY(initFixture(f));
    auto path = makeRaster(f.dir.filePath("unit-input.tif"), 2, 2, {1, 2, 1, 2});
    QVERIFY(!path.isEmpty());
    QString error;
    QVERIFY(f.layers.declare(decl("horizon.T1", "T1", "raster", path), &error));
    auto *input = f.layers.instantiate("horizon.T1", &error);
    QVERIFY(input);
    PredictionWorkflow workflow(&f.proc, &f.layers);
    workflow.setCatalog(&f.catalog, f.dir.path());
    paleo::data::DataService ds;std::string detail;
    const auto modelRoot=paleo::area_model::directory(f.dir.path());
    QVERIFY2(QFileInfo::exists(modelRoot+"/data.sqlite")?ds.openProject(modelRoot.toStdString(),detail):ds.createProject(modelRoot.toStdString(),"test",detail),detail.c_str());
    auto draft=paleo::strat::draftScheme("scheme","test",{"T1","T2"},{});
    paleo::data::StratigraphicScheme stored;std::vector<paleo::data::FrameworkIssue> issues;
    QVERIFY(ds.commitStratigraphicScheme(draft,{},stored,issues,detail));
    const auto selection=paleo::strat::makeSelection(stored,paleo::strat::selectorOptions(stored).first().intervalId,1);
    const auto unit=paleo::strat::toMap(selection);const auto key=paleo::strat::analysisLayerKey(selection);
    DerivedAssetRegistrar registrar(&f.catalog,f.dir.path());
    const auto stage=registrar.stage("seismic_unit_rms","unit-input","input.tif",&error);QVERIFY2(stage.isValid(),qPrintable(error));
    QVERIFY(QFile::copy(path,stage.absolutePath));QVERIFY2(registrar.commit(stage,{},path,{{"unitSelection",unit}},&error),qPrintable(error));
    path=stage.absolutePath;QVERIFY(f.layers.declare(decl("horizon.T1","T1","raster",path),&error));
    input=f.layers.instantiate("horizon.T1",&error);QVERIFY(input);
    const QVariantMap params{{"INPUT", QVariant::fromValue(input)}, {"analysisLayerKey", key},
                             {"unitSelection", unit}};
    PredictionWorkflow::PredictionJob job;
    QVERIFY2(workflow.preparePredictionJob("T1", "paleo:paleo_geological_smoothing", params, &job, &error), qPrintable(error));
    QCOMPARE(job.horizon,key);
    QVERIFY(job.layerId.startsWith("predict."+key+"."));
    QCOMPARE(job.inputUri, path);
    QCOMPARE(job.commitExtra.value("unitSelection").toMap(), unit);
    QVERIFY(!job.commitExtra.value("algorithm_parameters").toMap().contains("INPUT"));
    workflow.setCatalog(&f.catalog, f.dir.path()); // even same path reopened is a new session
    QVERIFY(!workflow.publishPredictionJob(job, &error));
    QVERIFY(error.contains(QStringLiteral("工程已切换")));
    PaleoWorkflowDiscardPredictionStagingDir(job.staging.versionId, job.staging.absolutePath);
  }
  void scopedRasterPreservesCoverageAndRejectsChangedGrid() {
    QTemporaryDir dir;paleo::strat::SeismicUnitInput input;input.rows=2;input.columns=2;
    input.extent=QRectF(500000,4000000,20,20);input.crs=QgsCoordinateReferenceSystem("EPSG:32650").toWkt();input.samples={1,NAN,2,3};
    QString error;const auto source=dir.filePath("input.tif"),output=dir.filePath("output.tif");
    QVERIFY2(UnitRaster::writeInput(input,source,&error),qPrintable(error));QVERIFY(QFile::copy(source,output));
    auto ds=GDALOpen(output.toUtf8().constData(),GA_Update);QVERIFY(ds);float values[4]={9,9,9,9};
    QCOMPARE(GDALRasterIO(GDALGetRasterBand(ds,1),GF_Write,0,0,2,2,values,2,2,GDT_Float32,0,0),CE_None);GDALClose(ds);
    QVERIFY2(UnitRaster::maskOutputLikeInput(source,output,&error),qPrintable(error));
    ds=GDALOpen(output.toUtf8().constData(),GA_Update);QVERIFY(ds);
    QCOMPARE(GDALRasterIO(GDALGetRasterBand(ds,1),GF_Read,0,0,2,2,values,2,2,GDT_Float32,0,0),CE_None);
    QCOMPARE(values[0],9.f);QCOMPARE(values[1],-9999.f);QCOMPARE(values[2],9.f);
    double gt[6];QCOMPARE(GDALGetGeoTransform(ds,gt),CE_None);gt[0]+=1;QCOMPARE(GDALSetGeoTransform(ds,gt),CE_None);GDALClose(ds);
    QVERIFY(!UnitRaster::maskOutputLikeInput(source,output,&error));
  }

  void unitRasterMaskRejectsExternalCrsInput() {
    // #1125：maskOutput 比较 CRS 必须带 SET_FROM_USER_INPUT_LIMITATIONS，
    // 拒绝 http / 文件路径 / ogr 定位器，且不触发网络或文件访问。
    QTemporaryDir dir;
    paleo::strat::SeismicUnitInput input;
    input.rows = 2;
    input.columns = 2;
    input.extent = QRectF(500000, 4000000, 20, 20);
    input.crs = QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")).toWkt();
    input.samples = {1, 2, 3, 4};
    QString error;
    const auto source = dir.filePath(QStringLiteral("input.tif"));
    const auto output = dir.filePath(QStringLiteral("output.tif"));
    QVERIFY2(UnitRaster::writeInput(input, source, &error), qPrintable(error));
    QVERIFY(QFile::copy(source, output));
    auto *ds = GDALOpen(output.toUtf8().constData(), GA_Update);
    QVERIFY(ds);
    float values[4] = {9, 9, 9, 9};
    QCOMPARE(GDALRasterIO(GDALGetRasterBand(ds, 1), GF_Write, 0, 0, 2, 2, values, 2, 2, GDT_Float32, 0, 0), CE_None);
    GDALClose(ds);

    const auto wktPath = dir.filePath(QStringLiteral("realcrs.wkt"));
    {
      QFile file(wktPath);
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(input.crs.toUtf8()), qsizetype(input.crs.toUtf8().size()));
    }
    const QFileInfo probe(wktPath);
    const auto mtime = probe.lastModified();
    const auto size = probe.size();
    const QStringList rejected{
        QStringLiteral("http://example.com/x"),
        QStringLiteral("/etc/passwd"),
        QStringLiteral("ogr://memory"),
        wktPath};
    for (const auto &crs : rejected) {
      input.crs = crs;
      error.clear();
      QVERIFY2(!UnitRaster::maskOutput(input, output, &error), qPrintable(crs));
      QVERIFY2(error.contains(QStringLiteral("坐标")), qPrintable(error + QLatin1Char(' ') + crs));
    }
    QCOMPARE(QFileInfo(wktPath).lastModified(), mtime);
    QCOMPARE(QFileInfo(wktPath).size(), size);
    input.crs = QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")).toWkt();
    QVERIFY2(UnitRaster::maskOutput(input, output, &error), qPrintable(error));
  }

  void initTestCase()
  {
    QVERIFY( QgsApplication::instance() != nullptr );
    // Fixture::proc registers PaleoProvider with the real algorithms.
    Fixture f;
    QVERIFY( initFixture( f ) );
    QVERIFY( f.proc.paleoAlgorithmIds().contains( QStringLiteral( "paleo:paleo_geological_smoothing" ) ) );
    QVERIFY( f.proc.paleoAlgorithmIds().contains( QStringLiteral( "paleo:paleo_constraint_idw" ) ) );
    QVERIFY( f.proc.paleoAlgorithmIds().contains( QStringLiteral( "paleo:paleo_facies_fusion" ) ) );
  }

  void cleanup()
  {
    // Fusion/IDW instantiate into the fixture project (its own QgsProject,
    // dies with the fixture), but the singleton may still hold leftovers if a
    // fallback path was exercised — keep it clean for the next slot.
    QgsProject::instance()->removeAllMapLayers();
  }

  // ① prediction: geological smoothing on a tiny raster → declared layer + signal.
  void predictionRunDeclaresLayer()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> px = { 1, 1, 1,
                                1, 2, 1,
                                1, 1, 1 };
    const QString inPath = makeRaster( f.dir.filePath( QStringLiteral( "coded_in.tif" ) ), 3, 3, px );
    QVERIFY( !inPath.isEmpty() );

    QString err;
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "input.T1" ), QStringLiteral( "T1" ),
                                    QStringLiteral( "raster" ), inPath ), &err ), qPrintable( err ) );
    QgsMapLayer *input = f.layers.instantiate( QStringLiteral( "input.T1" ), &err );
    QVERIFY2( input != nullptr, qPrintable( err ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() ); // T26
    QSignalSpy doneSpy( &wf, &PredictionWorkflow::predictionDone );
    QSignalSpy failSpy( &wf, &PredictionWorkflow::predictionFailed );

    QVariantMap params;
    params.insert( QStringLiteral( "INPUT" ), QVariant::fromValue( input ) );
    params.insert( QStringLiteral( "PASSES" ), 1 );

    QVERIFY2( wf.runPrediction( QStringLiteral( "T1" ),
                                QStringLiteral( "paleo:paleo_geological_smoothing" ),
                                params, &err ), qPrintable( err ) );
    QCOMPARE( failSpy.count(), 0 );
    QCOMPARE( doneSpy.count(), 1 );
    QCOMPARE( doneSpy.at( 0 ).at( 0 ).toString(), QStringLiteral( "T1" ) );

    const QString resultId = doneSpy.at( 0 ).at( 1 ).toString();
    QVERIFY2( resultId.startsWith( QStringLiteral( "predict.T1." ) ), qPrintable( resultId ) );

    const LayerDeclaration *d = findDecl( f.layers, resultId );
    QVERIFY( d != nullptr );
    QCOMPARE( d->horizon, QStringLiteral( "T1" ) );
    QCOMPARE( d->type, QStringLiteral( "raster" ) );
    QCOMPARE( d->group, QStringLiteral( "01_Prediction" ) );
    QVERIFY2( QFile::exists( d->source ), qPrintable( d->source ) );
    // T26：产物在 artifacts/derived 下并登记 DERIVED 版本（不再进进程临时池）。
    QVERIFY2( d->source.contains( QStringLiteral( "artifacts/derived/" ) ),
              qPrintable( d->source ) );
    QVERIFY2( derivedVersionRegistered( f.catalog, QStringLiteral( "prediction_raster" ), d->source ),
              qPrintable( d->source ) );

    // Declared source loads back as a valid raster layer.
    QVERIFY( f.layers.instantiate( resultId ) != nullptr );

    delete d;
  }

  // Failure path: unknown algorithm id → predictionFailed + false.
  void predictionFailureSignals()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    QSignalSpy doneSpy( &wf, &PredictionWorkflow::predictionDone );
    QSignalSpy failSpy( &wf, &PredictionWorkflow::predictionFailed );

    QString err;
    QVERIFY( !wf.runPrediction( QStringLiteral( "T2" ),
                                QStringLiteral( "paleo:does_not_exist" ),
                                QVariantMap(), &err ) );
    QVERIFY( !err.isEmpty() );
    QCOMPARE( doneSpy.count(), 0 );
    QCOMPARE( failSpy.count(), 1 );
    QCOMPARE( failSpy.at( 0 ).at( 0 ).toString(), QStringLiteral( "T2" ) );
    QCOMPARE( failSpy.at( 0 ).at( 1 ).toString(), err );
  }

  // m2/mapping-pages(A)：重跑幂等——同一 horizon+algorithmId 再次运行复用同一
  // layerId，manifest 不新增重复行（upsert），source 指向最新一次产物；历史
  // 分组 01_Prediction 保持不动。且无置信度伴生层声明（当前算法栈无置信度
  // 输出——见 PredictionWorkflow::confidenceCompanionAvailable 调查注释）。
  void predictionRerunIsIdempotentAndDeclaresNoConfidence()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> px = { 1, 1, 1,
                                1, 2, 1,
                                1, 1, 1 };
    const QString inPath = makeRaster( f.dir.filePath( QStringLiteral( "coded_in.tif" ) ), 3, 3, px );
    QVERIFY( !inPath.isEmpty() );

    QString err;
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "input.T1" ), QStringLiteral( "T1" ),
                                      QStringLiteral( "raster" ), inPath ), &err ), qPrintable( err ) );
    QgsMapLayer *input = f.layers.instantiate( QStringLiteral( "input.T1" ), &err );
    QVERIFY2( input != nullptr, qPrintable( err ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() );
    QSignalSpy doneSpy( &wf, &PredictionWorkflow::predictionDone );
    QSignalSpy failSpy( &wf, &PredictionWorkflow::predictionFailed );

    QVariantMap params;
    params.insert( QStringLiteral( "INPUT" ), QVariant::fromValue( input ) );
    params.insert( QStringLiteral( "PASSES" ), 1 );

    QVERIFY2( wf.runPrediction( QStringLiteral( "T1" ),
                                QStringLiteral( "paleo:paleo_geological_smoothing" ),
                                params, &err ), qPrintable( err ) );
    QString firstSource;
    {
      const LayerDeclaration *d = nullptr;
      const QString id = doneSpy.at( 0 ).at( 1 ).toString();
      d = findDecl( f.layers, id );
      QVERIFY2( d != nullptr, qPrintable( id ) );
      firstSource = d->source;
      delete d;
    }
    QVERIFY2( wf.runPrediction( QStringLiteral( "T1" ),
                                QStringLiteral( "paleo:paleo_geological_smoothing" ),
                                params, &err ), qPrintable( err ) );
    QCOMPARE( failSpy.count(), 0 );
    QCOMPARE( doneSpy.count(), 2 );

    // 同一 horizon+algorithmId → 同一 layerId（稳定段 = 净化后的 algorithmId）。
    const QString id1 = doneSpy.at( 0 ).at( 1 ).toString();
    const QString id2 = doneSpy.at( 1 ).at( 1 ).toString();
    QCOMPARE( id1, id2 );
    QVERIFY2( id1.startsWith( QStringLiteral( "predict.T1." ) ), qPrintable( id1 ) );
    QVERIFY2( id1.contains( QStringLiteral( "paleo_geological_smoothing" ) ), qPrintable( id1 ) );

    // manifest 里该 layerId 只有一行（upsert，不重复），source 为最新产物。
    int rows = 0;
    const QVector<LayerDeclaration> decls = f.layers.declared();
    for ( const LayerDeclaration &d : decls )
      if ( d.layerId == id1 )
        ++rows;
    QCOMPARE( rows, 1 );

    const LayerDeclaration *d = findDecl( f.layers, id1 );
    QVERIFY( d != nullptr );
    QCOMPARE( d->horizon, QStringLiteral( "T1" ) );
    QCOMPARE( d->group, QStringLiteral( "01_Prediction" ) ); // 历史分组保持
    QVERIFY2( QFile::exists( d->source ), qPrintable( d->source ) );
    QVERIFY( d->source != firstSource ); // 重跑产出新版本目录，声明行已更新
    delete d;

    // 置信度伴生层降级分支：无 confidence.* 声明、无 02_Prediction 分组行。
    int confidenceRows = 0, group02Rows = 0;
    for ( const LayerDeclaration &dd : decls )
    {
      if ( dd.layerId.startsWith( QStringLiteral( "confidence." ) ) )
        ++confidenceRows;
      if ( dd.group == QStringLiteral( "02_Prediction" ) )
        ++group02Rows;
    }
    QCOMPARE( confidenceRows, 0 );
    QCOMPARE( group02Rows, 0 );
  }

  // m2(A)：不同算法各自稳定 id——同层位两个算法互不挤占同一 layerId。
  void predictionDistinctAlgorithmsGetDistinctLayerIds()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> px = { 1, 2, 3, 4 };
    const QString top = makeRaster( f.dir.filePath( QStringLiteral( "top.tif" ) ), 2, 2, px );
    const QString base = makeRaster( f.dir.filePath( QStringLiteral( "base.tif" ) ), 2, 2, px );
    QVERIFY( !top.isEmpty() && !base.isEmpty() );

    QString err;
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "top.T1" ), QStringLiteral( "T1" ),
                                      QStringLiteral( "raster" ), top ), &err ), qPrintable( err ) );
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "base.T1" ), QStringLiteral( "T1" ),
                                      QStringLiteral( "raster" ), base ), &err ), qPrintable( err ) );
    QgsMapLayer *topL = f.layers.instantiate( QStringLiteral( "top.T1" ), &err );
    QgsMapLayer *baseL = f.layers.instantiate( QStringLiteral( "base.T1" ), &err );
    QVERIFY2( topL && baseL, qPrintable( err ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() );
    QSignalSpy doneSpy( &wf, &PredictionWorkflow::predictionDone );

    QVariantMap iso;
    iso.insert( QStringLiteral( "INPUT_TOP" ), QVariant::fromValue( topL ) );
    iso.insert( QStringLiteral( "INPUT_BASE" ), QVariant::fromValue( baseL ) );
    iso.insert( QStringLiteral( "NEGATIVE_TO_NODATA" ), false );
    QVERIFY2( wf.runPrediction( QStringLiteral( "T1" ),
                                QStringLiteral( "paleo:paleo_isopach" ), iso, &err ),
              qPrintable( err ) );
    QCOMPARE( doneSpy.count(), 1 );
    const QString isoId = doneSpy.at( 0 ).at( 1 ).toString();
    QVERIFY2( isoId.startsWith( QStringLiteral( "predict.T1." ) ), qPrintable( isoId ) );
    QVERIFY2( isoId != QStringLiteral( "predict.T1.paleo.paleo_geological_smoothing" ),
              qPrintable( isoId ) );

    // 不同层位同样分离。
    QVERIFY2( wf.runPrediction( QStringLiteral( "T2" ),
                                QStringLiteral( "paleo:paleo_isopach" ), iso, &err ),
              qPrintable( err ) );
    const QString t2Id = doneSpy.at( 1 ).at( 1 ).toString();
    QVERIFY( t2Id.startsWith( QStringLiteral( "predict.T2." ) ) );
    QVERIFY( t2Id != isoId );
  }

  // #277：三段式装配缝——prepare（catalog 所属线程）→ compute（worker 线程）
  // → publish（catalog 所属线程）。修复前 runPrediction 整体进 worker，
  // stage 的 addAsset 被 catalog 线程闸拒绝（成品应用恒失败）；这里用真
  // worker 线程重放装配形状，钉住「compute 不碰 catalog、线程闸零违规」。
  void predictionThreeStageKeepsCatalogWritesOnOwnerThread()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> px = { 1, 1, 1,
                                1, 2, 1,
                                1, 1, 1 };
    const QString inPath = makeRaster( f.dir.filePath( QStringLiteral( "coded_in.tif" ) ), 3, 3, px );
    QVERIFY( !inPath.isEmpty() );

    QString err;
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "input.T1" ), QStringLiteral( "T1" ),
                                      QStringLiteral( "raster" ), inPath ), &err ), qPrintable( err ) );
    QgsMapLayer *input = f.layers.instantiate( QStringLiteral( "input.T1" ), &err );
    QVERIFY2( input != nullptr, qPrintable( err ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() );
    QSignalSpy doneSpy( &wf, &PredictionWorkflow::predictionDone );
    QSignalSpy failSpy( &wf, &PredictionWorkflow::predictionFailed );

    const int violationsBefore = DataCatalog::threadViolationCount();

    QVariantMap params;
    params.insert( QStringLiteral( "INPUT" ), QVariant::fromValue( input ) );
    params.insert( QStringLiteral( "PASSES" ), 1 );

    // prepare：GUI 线程段——stage 只预留（A-R4 延迟建资产后，catalog 写
    // 从 prepare 段挪到同属 GUI 线程的 publish 段结算；#277 的「catalog 写
    // 全在所属线程、compute 零违规」契约不变，下方 threadViolationCount
    // 断言仍钉住）。compute 取消/失败时不再有 prepare 期幽灵资产。
    PredictionWorkflow::PredictionJob job;
    QVERIFY2( wf.preparePredictionJob( QStringLiteral( "T1" ),
                                       QStringLiteral( "paleo:paleo_geological_smoothing" ),
                                       params, &job, &err ),
              qPrintable( err ) );
    QVERIFY( job.prepared );
    // FC-001：prepare（GUI 线程段）必须把活 QgsMapLayer 冻结成 URI 快照——
    // worker 线程的 compute 只收值类型，不得触碰主线程拥有的图层对象
    // （qgisprocessingservice.cpp 自述契约）。下方 compute 在 worker 上执行，
    // 全链成功即证快照回放等价。
    QVERIFY2( !job.params.contains( QStringLiteral( "INPUT" ) ),
              "prepare 后 params 不得携带活 QgsMapLayer（应冻结为 inputUri 快照）" );
    QVERIFY( !job.inputUri.isEmpty() );
    QVERIFY( job.inputIsRaster );
    QVERIFY( job.staging.isValid() );
    QVERIFY2( f.catalog.assetById( job.staging.assetId ).id.isEmpty(),
              "prepare 的 stage 只预留不落库——资产由 publish 段结算" );

    // compute：worker 线程段——只跑 Processing + 落盘，不碰 catalog。
    std::atomic<bool> computeDone{ false };
    QThread *worker = QThread::create( [&] {
      job.ok = wf.computePredictionJob( &job );
      computeDone.store( true );
    } );
    worker->start();
    {
      QElapsedTimer clock;
      clock.start();
      while ( !computeDone.load() )
      {
        if ( clock.elapsed() > 60000 )
          QFAIL( "computePredictionJob 在 worker 线程上超时" );
        QCoreApplication::processEvents( QEventLoop::AllEvents, 10 );
        QThread::msleep( 2 );
      }
    }
    worker->wait();
    delete worker;
    QVERIFY2( job.ok, qPrintable( job.error ) );
    QVERIFY( !job.outputPath.isEmpty() );
    QVERIFY2( QFile::exists( job.outputPath ), qPrintable( job.outputPath ) );

    // publish：回 GUI 线程段——commitExternal（addVersion）+ 图层声明 + 信号。
    QVERIFY2( wf.publishPredictionJob( job, &err ), qPrintable( err ) );
    QCOMPARE( failSpy.count(), 0 );
    QCOMPARE( doneSpy.count(), 1 );
    QCOMPARE( doneSpy.at( 0 ).at( 1 ).toString(),
              QStringLiteral( "predict.T1.paleo.paleo_geological_smoothing" ) );
    QVERIFY( derivedVersionRegistered( f.catalog, QStringLiteral( "prediction_raster" ),
                                       job.staging.absolutePath ) );
    // 装配全程 catalog 写都在所属线程：线程闸零新增违规（修复前 worker 直调
    // runPrediction 时 stage/commit 双双被拒，计数 > 0 且任务恒失败）。
    QCOMPARE( DataCatalog::threadViolationCount(), violationsBefore );
  }

  // #277：失败原因如实传——compute 失败时 job.error 必须带具体原因（修复前
  // 任务路径 outErr 从不写入，界面恒为空的「预测失败：」）；compute 在
  // worker 线程也不许发 predictionFailed（信号由 GUI 线程的调用侧上屏）。
  void predictionComputeFailureCarriesConcreteReason()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() );
    QSignalSpy failSpy( &wf, &PredictionWorkflow::predictionFailed );

    // 未知算法：prepare 只做登记与参数准备（不查算法表），失败发生在 compute。
    PredictionWorkflow::PredictionJob job;
    QString err;
    QVERIFY2( wf.preparePredictionJob( QStringLiteral( "T1" ),
                                       QStringLiteral( "paleo:no_such_algorithm" ), {}, &job, &err ),
              qPrintable( err ) );
    QVERIFY( job.prepared );
    QVERIFY( !wf.computePredictionJob( &job ) );
    QVERIFY2( !job.error.isEmpty(), "compute 失败必须带具体原因（供任务 errorText 上屏）" );
    // worker 段不发信号（GUI 线程调用侧负责如实上屏）。
    QCOMPARE( failSpy.count(), 0 );
    // 未产出 → publish 如实拒绝且不登记版本。
    QVERIFY( !wf.publishPredictionJob( job, &err ) );
    QVERIFY( !err.isEmpty() );
    QCOMPARE( failSpy.count(), 1 );
    QVERIFY2( !derivedVersionRegistered( f.catalog, QStringLiteral( "prediction_raster" ),
                                         job.staging.absolutePath ),
              "compute 失败的产物不得登记 DERIVED 版本" );
  }

  void writeOnnxRasterMultiClassWithNaNDoesNotConvertToClass0()
  {
#if !PALEO_HAVE_ORT
    QSKIP( "writeOnnxRaster 仅在 PALEO_HAVE_ORT 构建中存在（本地未 vendored onnxruntime）" );
#else
    QTemporaryDir dir;
    QVERIFY( dir.isValid() );
    const QString outPath = dir.filePath( QStringLiteral( "multiclass_nan.tif" ) );

    paleo::workflow_detail::OnnxAreaGrid grid;
    grid.gt[0] = 0.0;
    grid.gt[1] = 1.0;
    grid.gt[2] = 0.0;
    grid.gt[3] = 2.0;
    grid.gt[4] = 0.0;
    grid.gt[5] = -1.0;
    grid.projection = DataCatalog::localGridCrsWkt();

    const int rows = 1, cols = 2;
    const int pixels = rows * cols;
    const int C = 3;
    const float nanVal = std::numeric_limits<float>::quiet_NaN();

    // Pixel 0: NaN in channels -> Must be written as -9999.0f (NoData), NOT 0.0f (class 0)
    // Pixel 1: Valid logits: class 0 = 1.0f, class 1 = 10.0f, class 2 = 2.0f -> argmax = 1
    QVector<float> values( C * pixels );
    values[0 * pixels + 0] = nanVal;
    values[0 * pixels + 1] = 1.0f;
    values[1 * pixels + 0] = nanVal;
    values[1 * pixels + 1] = 10.0f;
    values[2 * pixels + 0] = nanVal;
    values[2 * pixels + 1] = 2.0f;

    QString err;
    const QString written = paleo::workflow_detail::writeOnnxRaster(
        outPath, values, rows, cols, grid, {}, QStringLiteral( "test_model" ),
        { 1, C, rows, cols }, &err );
    QVERIFY2( !written.isEmpty(), qPrintable( err ) );
    QVERIFY( QFile::exists( outPath ) );

    GDALDatasetH ds = GDALOpen( outPath.toUtf8().constData(), GA_ReadOnly );
    QVERIFY( ds != nullptr );
    GDALRasterBandH band = GDALGetRasterBand( ds, 1 );
    float px[2] = { 0.0f, 0.0f };
    QCOMPARE( GDALRasterIO( band, GF_Read, 0, 0, 2, 1, px, 2, 1, GDT_Float32, 0, 0 ), CE_None );
    GDALClose( ds );

    // Pixel 0 MUST be -9999.0f, NOT 0.0f
    QCOMPARE( px[0], -9999.0f );
    // Pixel 1 MUST be 1.0f (argmax class 1)
    QCOMPARE( px[1], 1.0f );
#endif
  }

  void publishPredictionJobCleansStagingOnFailure()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    PredictionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() );

    PredictionWorkflow::PredictionJob job;
    job.prepared = true;
    job.ok = true;
    job.horizon = QStringLiteral( "T1" );
    job.algorithmId = QStringLiteral( "onnx:dummy" );
    const QString stagingDir = f.dir.filePath( QStringLiteral( "artifacts/derived/onnx_prediction/v1" ) );
    QVERIFY( QDir().mkpath( stagingDir ) );
    const QString stagedFile = stagingDir + QStringLiteral( "/staged_raster.tif" );
    job.staging.absolutePath = stagedFile;
    job.outputPath = stagedFile;

    QFile file( stagedFile );
    QVERIFY( file.open( QIODevice::WriteOnly ) );
    file.write( "dummy raster data" );
    file.close();
    QVERIFY( QFile::exists( stagedFile ) );

    // Intentionally omit layerId to cause layer declaration failure:
    job.layerId = QString();

    QString err;
    const bool published = wf.publishPredictionJob( job, &err );
    QVERIFY( !published );
    QVERIFY2( !QFile::exists( stagedFile ), "Staged raster must be removed when publish fails" );
  }

  // ②a addConstraint: ids c-1, c-2; per-horizon "constraints.<h>" decl holds WKT.
  void addConstraintDeclaresAndSignals()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    ConstraintWorkflow wf( &f.proc, &f.layers );
    QSignalSpy spy( &wf, &ConstraintWorkflow::constraintAdded );

    QString err;
    QVERIFY2( wf.addConstraint( QStringLiteral( "T1" ), QStringLiteral( "LINESTRING(0 0, 10 0)" ),
                                QStringLiteral( "line" ), 3, &err ), qPrintable( err ) );
    QCOMPARE( spy.count(), 1 );
    QCOMPARE( spy.at( 0 ).at( 0 ).toString(), QStringLiteral( "c-1" ) );

    QVERIFY2( wf.addConstraint( QStringLiteral( "T1" ), QStringLiteral( "LINESTRING(0 0, 0 10)" ),
                                QStringLiteral( "line" ), 4, &err ), qPrintable( err ) );
    QCOMPARE( spy.count(), 2 );
    QCOMPARE( spy.at( 1 ).at( 0 ).toString(), QStringLiteral( "c-2" ) );

    const LayerDeclaration *d = findDecl( f.layers, QStringLiteral( "constraints.T1" ) );
    QVERIFY( d != nullptr );
    QCOMPARE( d->horizon, QStringLiteral( "T1" ) );
    QCOMPARE( d->type, QStringLiteral( "vector" ) );
    QCOMPARE( d->group, PaleoLayerVocabulary::kConstraintsGroup );
    QVERIFY( d->source.startsWith( QStringLiteral( "memory|" ) ) );
    QVERIFY( d->source.contains( QStringLiteral( "LINESTRING(0 0, 10 0)" ) ) );
    QVERIFY( d->source.contains( QStringLiteral( "LINESTRING(0 0, 0 10)" ) ) );
    delete d;

    // A second horizon gets its own declaration and does not leak WKT.
    QVERIFY( wf.addConstraint( QStringLiteral( "T2" ), QStringLiteral( "POINT(1 1)" ),
                               QStringLiteral( "point" ), 1 ) );
    QCOMPARE( spy.at( 2 ).at( 0 ).toString(), QStringLiteral( "c-3" ) );
    const LayerDeclaration *d2 = findDecl( f.layers, QStringLiteral( "constraints.T2" ) );
    QVERIFY( d2 != nullptr );
    QVERIFY( d2->source.contains( QStringLiteral( "POINT(1 1)" ) ) );
    QVERIFY( !d2->source.contains( QStringLiteral( "LINESTRING" ) ) );
    delete d2;

    // Empty WKT is rejected, does not consume an id, does not signal.
    QVERIFY( !wf.addConstraint( QStringLiteral( "T1" ), QStringLiteral( "  " ),
                                QStringLiteral( "line" ), 5, &err ) );
    QVERIFY( !err.isEmpty() );
    QCOMPARE( spy.count(), 3 );
  }

  // QGIS_NATIVE_ADOPTION：约束几何经原生 QgsGeometryValidator 拓扑门——
  // 自相交蝴蝶结多边形如实拒收（id 不消耗、constraintAdded 不发），
  // 合法多边形照常通过。
  void addConstraintRejectsInvalidGeometry()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    ConstraintWorkflow wf( &f.proc, &f.layers );
    QSignalSpy spy( &wf, &ConstraintWorkflow::constraintAdded );

    QString err;
    const QString bowtie = QStringLiteral( "POLYGON((0 0, 2 2, 2 0, 0 2, 0 0))" );
    QVERIFY2( !wf.addConstraint( QStringLiteral( "T1" ), bowtie,
                                 QStringLiteral( "polygon" ), 3, &err ),
              "self-intersecting ring must not enter the constraint store" );
    QVERIFY( !err.isEmpty() );
    QVERIFY( err.contains( QLatin1String( "invalid" ) ) );
    QCOMPARE( spy.count(), 0 );

    // 合法几何照常（同一 horizon，id 从 c-1 起——拒绝不消耗序号）。
    QVERIFY2( wf.addConstraint( QStringLiteral( "T1" ),
                                QStringLiteral( "POLYGON((0 0, 4 0, 4 4, 0 4, 0 0))" ),
                                QStringLiteral( "polygon" ), 3, &err ),
              qPrintable( err ) );
    QCOMPARE( spy.count(), 1 );
    QCOMPARE( spy.at( 0 ).at( 0 ).toString(), QStringLiteral( "c-1" ) );

    // 空但合法的退化几何（空多边形）也如实放行——空 ≠ 拓扑违例；
    // 「空 WKT」这一档由上面的 trimmed-empty 检查承载。
    QVERIFY2( wf.addConstraint( QStringLiteral( "T1" ),
                                QStringLiteral( "POLYGON EMPTY" ),
                                QStringLiteral( "polygon" ), 3, &err ),
              qPrintable( err ) );
    QCOMPARE( spy.count(), 2 );
  }

  // ②b runConstraintIDW: resolves the declared points layer, declares factor.
  void constraintIdwDeclaresFactor()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QString ptsPath = f.dir.filePath( QStringLiteral( "pts.geojson" ) );
    QVERIFY( writePointsGeoJson( ptsPath ) );

    QString err;
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "points.T1" ), QStringLiteral( "T1" ),
                                    QStringLiteral( "vector" ), ptsPath ), &err ), qPrintable( err ) );

    ConstraintWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() ); // T26
    QSignalSpy spy( &wf, &ConstraintWorkflow::factorDone );

    QVERIFY2( wf.runConstraintIDW( QStringLiteral( "T1" ), QStringLiteral( "points.T1" ),
                                   QStringLiteral( "z" ), 1.0, &err ), qPrintable( err ) );
    QCOMPARE( spy.count(), 1 );
    QCOMPARE( spy.at( 0 ).at( 0 ).toString(), QStringLiteral( "T1" ) );
    QCOMPARE( spy.at( 0 ).at( 1 ).toString(), QStringLiteral( "factor.T1.idw" ) );

    const LayerDeclaration *d = findDecl( f.layers, QStringLiteral( "factor.T1.idw" ) );
    QVERIFY( d != nullptr );
    QCOMPARE( d->type, QStringLiteral( "raster" ) );
    QVERIFY2( QFile::exists( d->source ), qPrintable( d->source ) );
    QVERIFY2( d->source.contains( QStringLiteral( "artifacts/derived/" ) ),
              qPrintable( d->source ) );
    QVERIFY2( derivedVersionRegistered( f.catalog, QStringLiteral( "constraint_idw_raster" ), d->source ),
              qPrintable( d->source ) );
    QVERIFY( f.layers.instantiate( d->layerId ) != nullptr );
    delete d;

    // Unknown points layer id fails cleanly (no factor declared, no signal).
    QVERIFY( !wf.runConstraintIDW( QStringLiteral( "T1" ), QStringLiteral( "ghost.layer" ),
                                   QStringLiteral( "z" ), 1.0, &err ) );
    QVERIFY( !err.isEmpty() );
    QCOMPARE( spy.count(), 1 );
  }

  // ③ fuse two declared factor rasters → "composite.<h>" declared + signal.
  void fusionDeclaresComposite()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> a = { 0, 5, 0,
                               0, 5, 0,
                               0, 0, 0 };
    const QVector<float> b = { 9, 9, 9,
                               9, 0, 9,
                               0, 7, 7 };
    const QString pA = makeRaster( f.dir.filePath( QStringLiteral( "fa.tif" ) ), 3, 3, a );
    const QString pB = makeRaster( f.dir.filePath( QStringLiteral( "fb.tif" ) ), 3, 3, b );
    QVERIFY( !pA.isEmpty() && !pB.isEmpty() );

    QString err;
    QVERIFY( f.layers.declare( decl( QStringLiteral( "factor.a.T1" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "raster" ), pA,
                                     QStringLiteral( "04_SingleFactor" ) ), &err ) );
    QVERIFY( f.layers.declare( decl( QStringLiteral( "factor.b.T1" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "raster" ), pB,
                                     QStringLiteral( "04_SingleFactor" ) ), &err ) );

    CompositionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() ); // T26
    QSignalSpy spy( &wf, &CompositionWorkflow::compositionDone );

    QVERIFY2( wf.fuseFactors( QStringLiteral( "T1" ),
                              { QStringLiteral( "factor.a.T1" ), QStringLiteral( "factor.b.T1" ) },
                              &err ), qPrintable( err ) );
    QCOMPARE( spy.count(), 1 );
    QCOMPARE( spy.at( 0 ).at( 0 ).toString(), QStringLiteral( "T1" ) );
    QCOMPARE( spy.at( 0 ).at( 1 ).toString(), QStringLiteral( "composite.T1" ) );

    const LayerDeclaration *d = findDecl( f.layers, QStringLiteral( "composite.T1" ) );
    QVERIFY( d != nullptr );
    QCOMPARE( d->type, QStringLiteral( "raster" ) );
    QCOMPARE( d->group, QStringLiteral( "03_Composite" ) );
    QVERIFY2( QFile::exists( d->source ), qPrintable( d->source ) );
    QVERIFY2( d->source.contains( QStringLiteral( "artifacts/derived/" ) ),
              qPrintable( d->source ) );
    QVERIFY2( derivedVersionRegistered( f.catalog, QStringLiteral( "facies_fusion_raster" ), d->source ),
              qPrintable( d->source ) );

    QgsMapLayer *composite = f.layers.instantiate( d->layerId );
    QVERIFY( composite != nullptr );
    QVERIFY( composite->isValid() );
    delete d;

    // Undeclared input → false, no new signal.
    QVERIFY( !wf.fuseFactors( QStringLiteral( "T1" ),
                              { QStringLiteral( "factor.a.T1" ), QStringLiteral( "ghost.layer" ) },
                              &err ) );
    QCOMPARE( spy.count(), 1 );

    // 制图工作场是独立图层，不能进入连续融合或转面。
    QVERIFY( f.layers.declare( decl( QStringLiteral( "cartographic.T1.sand" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "raster" ), pA,
                                     QStringLiteral( "04_SingleFactor/Cartographic" ) ), &err ) );
    QVERIFY( !wf.fuseFactors( QStringLiteral( "T1" ),
                              { QStringLiteral( "factor.a.T1" ), QStringLiteral( "cartographic.T1.sand" ) },
                              &err ) );
    QVERIFY( err.contains( QStringLiteral( "解释性制图" ) ) );
    QCOMPARE( spy.count(), 1 );
    QSignalSpy polyFailed( &wf, &CompositionWorkflow::faciesPolygonsFailed );
    QVERIFY( !wf.deriveFaciesPolygons( QStringLiteral( "T1" ),
                                       QStringLiteral( "cartographic.T1.sand" ),
                                       QVariantMap(), &err ) );
    QVERIFY( err.contains( QStringLiteral( "解释性制图" ) ) );
    QCOMPARE( polyFailed.count(), 1 );
  }

  // opt-05：融合产物按层位登记（composite.<h>）——空层位会产 "composite."
  // 畸形声明，跨层位输入会把别的层位面片混进本层位成果。两种都必须拒绝
  // 并具名原因（此前只查「已声明」与「非制图工作场」）。
  void fusionRejectsEmptyAndCrossHorizon()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> a = { 1, 1, 1,
                               1, 1, 1,
                               1, 1, 1 };
    const QString pA = makeRaster( f.dir.filePath( QStringLiteral( "fx_t1.tif" ) ), 3, 3, a );
    const QString pB = makeRaster( f.dir.filePath( QStringLiteral( "fx_t2.tif" ) ), 3, 3, a );
    QVERIFY( !pA.isEmpty() && !pB.isEmpty() );

    QString err;
    QVERIFY( f.layers.declare( decl( QStringLiteral( "factor.a.T1" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "raster" ), pA,
                                     QStringLiteral( "04_SingleFactor" ) ), &err ) );
    QVERIFY( f.layers.declare( decl( QStringLiteral( "factor.b.T2" ), QStringLiteral( "T2" ),
                                     QStringLiteral( "raster" ), pB,
                                     QStringLiteral( "04_SingleFactor" ) ), &err ) );

    CompositionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() );
    QSignalSpy spy( &wf, &CompositionWorkflow::compositionDone );

    // 空层位 → 拒绝（否则登记 "composite." 畸形声明）。
    QVERIFY( !wf.fuseFactors( QString(), { QStringLiteral( "factor.a.T1" ) }, &err ) );
    QVERIFY2( err.contains( QStringLiteral( "层位" ) ), qPrintable( err ) );

    // 跨层位输入 → 拒绝并点名层位归属（T2 因子不能进 T1 产物）。
    QVERIFY( !wf.fuseFactors( QStringLiteral( "T1" ),
                              { QStringLiteral( "factor.a.T1" ),
                                QStringLiteral( "factor.b.T2" ) },
                              &err ) );
    QVERIFY2( err.contains( QStringLiteral( "factor.b.T2" ) ) &&
                  err.contains( QStringLiteral( "T2" ) ),
              qPrintable( err ) );
    QCOMPARE( spy.count(), 0 ); // 拒绝在前：无半成品声明、无信号

    // 同层位仍然放行（负向门禁不掐正常路径）。
    QVERIFY2( wf.fuseFactors( QStringLiteral( "T1" ),
                              { QStringLiteral( "factor.a.T1" ) }, &err ),
              qPrintable( err ) );
    QCOMPARE( spy.count(), 1 );
  }

  // ④ validation: SRC_MISSING error on a bogus source, BUSY info on a marked
  // layer, DUP_HORIZON warning on colliding horizon spellings.
  void validationFlagsIssues()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    const QVector<float> px = { 1, 2, 3, 4 };
    const QString okPath = makeRaster( f.dir.filePath( QStringLiteral( "ok.tif" ) ), 2, 2, px );
    QVERIFY( !okPath.isEmpty() );
    const QString bogusPath = f.dir.filePath( QStringLiteral( "nope.geojson" ) );

    QString err;
    QVERIFY( f.layers.declare( decl( QStringLiteral( "ok.T1" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "raster" ), okPath ), &err ) );
    QVERIFY( f.layers.declare( decl( QStringLiteral( "ghost.T1" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "vector" ), bogusPath ), &err ) );
    // "t1" collides with "T1" after normalization → DUP_HORIZON.
    QVERIFY( f.layers.declare( decl( QStringLiteral( "other.t1" ), QStringLiteral( "t1" ),
                                     QStringLiteral( "raster" ), okPath ), &err ) );
    // memory-sourced constraint decl must NOT count as a missing file.
    QVERIFY( f.layers.declare( decl( QStringLiteral( "constraints.T1" ), QStringLiteral( "T1" ),
                                     QStringLiteral( "vector" ), QStringLiteral( "memory|LINESTRING(0 0, 1 1)" ),
                                     PaleoLayerVocabulary::kConstraintsGroup ), &err ) );

    f.store.markLayerBusy( QStringLiteral( "ok.T1" ), QStringLiteral( "task-1" ),
                           QStringLiteral( "exporting" ) );

    ValidationWorkflow wf( &f.layers, &f.store );
    QSignalSpy spy( &wf, &ValidationWorkflow::validationDone );

    const QList<ValidationIssue> issues = wf.validate();
    QCOMPARE( spy.count(), 1 );
    QCOMPARE( spy.at( 0 ).at( 0 ).toInt(), issues.size() );

    int missing = 0, busy = 0, dup = 0;
    for ( const ValidationIssue &v : issues )
    {
      if ( v.code == QStringLiteral( "SRC_MISSING" ) )
      {
        ++missing;
        QCOMPARE( v.severity, ValidationIssue::Error );
        QCOMPARE( v.layerId, QStringLiteral( "ghost.T1" ) );
        QVERIFY( v.message.contains( bogusPath ) );
      }
      else if ( v.code == QStringLiteral( "BUSY" ) )
      {
        ++busy;
        QCOMPARE( v.severity, ValidationIssue::Info );
        QCOMPARE( v.layerId, QStringLiteral( "ok.T1" ) );
        QVERIFY( v.message.contains( QStringLiteral( "exporting" ) ) );
      }
      else if ( v.code == QStringLiteral( "DUP_HORIZON" ) )
      {
        ++dup;
        QCOMPARE( v.severity, ValidationIssue::Warning );
        QVERIFY( v.message.contains( QStringLiteral( "T1" ) ) );
        QVERIFY( v.message.contains( QStringLiteral( "t1" ) ) );
      }
    }
    QCOMPARE( missing, 1 );
    QCOMPARE( busy, 1 );
    QCOMPARE( dup, 1 );

    // Freeing the busy layer and removing the bad declaration clears them.
    f.store.markLayerFree( QStringLiteral( "ok.T1" ) );
    QVERIFY( f.manifest.remove( QStringLiteral( "ghost.T1" ) ) );
    const QList<ValidationIssue> again = wf.validate();
    for ( const ValidationIssue &v : again )
      QVERIFY( v.code != QStringLiteral( "SRC_MISSING" ) && v.code != QStringLiteral( "BUSY" ) );
    QCOMPARE( spy.count(), 2 );
  }

  // 异步验证的三重守卫（会话号 / 门面身份 / catalog 世代）此前零驱动：
  // 「老结果绝不发布到新工程」在这里以确定性闸门（占池 blocker + 事件序）钉死。
  void validationAsyncDiscardsStaleResults()
  {
    paleo::tests::WorkflowFixture f;
    QVERIFY( initFixture( f ) );
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads( 1 );
    ValidationWorkflow wf( &f.layers, &f.store );
    wf.setTaskService( &tasks );

    ProjectDataFacade facade;
    facade.setCatalog( &f.catalog, f.dir.path() );
    wf.setProjectData( &facade );

    QSignalSpy done( &wf, &ValidationWorkflow::validationDone );
    QSignalSpy finished( &wf, &ValidationWorkflow::validationFinished );

    // ---- 场景 1：会话切换（工程重开）——排队中的验证不得发布
    std::atomic_bool release1{ false };
    tasks.start( QStringLiteral( "blocker-1" ), [&release1]( PaleoTask * ) {
      while ( !release1.load() )
        QThread::msleep( 5 );
      return QString();
    } );
    QVERIFY( wf.startValidation() );
    tasks.beginNewSession();
    release1.store( true );
    QTRY_COMPARE( finished.count(), 1 );
    QCOMPARE( finished.at( 0 ).at( 0 ).toBool(), false );
    QCOMPARE( done.count(), 0 );

    // ---- 场景 2：catalog 世代变化（worker 持旧快照）——完成后也不得发布
    finished.clear();
    done.clear();
    std::atomic_bool release2{ false };
    tasks.start( QStringLiteral( "blocker-2" ), [&release2]( PaleoTask * ) {
      while ( !release2.load() )
        QThread::msleep( 5 );
      return QString();
    } );
    const quint64 seqBefore = f.catalog.mutationSeq();
    QVERIFY( wf.startValidation() );
    CatalogEntity entity;
    entity.id = QStringLiteral( "well-stale" );
    entity.entityType = QStringLiteral( "well" );
    entity.name = QStringLiteral( "StaleW" );
    QVERIFY( f.catalog.addEntity( entity ) );
    QVERIFY( f.catalog.mutationSeq() != seqBefore );
    release2.store( true );
    QTRY_COMPARE( finished.count(), 1 );
    QCOMPARE( finished.at( 0 ).at( 0 ).toBool(), false );
    QCOMPARE( done.count(), 0 );

    // ---- 对照：无扰动时异步验证正常完成并发布
    finished.clear();
    done.clear();
    QVERIFY( wf.startValidation() );
    QTRY_COMPARE( finished.count(), 1 );
    QCOMPARE( finished.at( 0 ).at( 0 ).toBool(), true );
    QCOMPARE( done.count(), 1 );
    QVERIFY( tasks.shutdown() );
  }

  // A classified raster becomes an editable facies-polygon layer on the manifest.
  void faciesPolygonsDeclaredFromRaster()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );
    // 4×4 上下两半：默认 MIN_CELLS=4 下每类 8 像元才不被小图斑聚合吃掉。
    const QVector<float> px = { 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2 };
    const QString path = makeRaster( f.dir.filePath( QStringLiteral( "coded.tif" ) ), 4, 4, px );
    QVERIFY( !path.isEmpty() );

    QString err;
    QVERIFY2( f.layers.declare( decl( QStringLiteral( "composite.T1" ), QStringLiteral( "T1" ),
                                      QStringLiteral( "raster" ), path,
                                      QStringLiteral( "03_Composite" ) ), &err ),
              qPrintable( err ) );

    CompositionWorkflow wf( &f.proc, &f.layers );
    wf.setCatalog( &f.catalog, f.dir.path() ); // T26
    QSignalSpy ready( &wf, &CompositionWorkflow::faciesPolygonsReady );
    QSignalSpy failed( &wf, &CompositionWorkflow::faciesPolygonsFailed );
    QVERIFY2( wf.deriveFaciesPolygons( QStringLiteral( "T1" ), QStringLiteral( "composite.T1" ),
                                       QVariantMap(), &err ),
              qPrintable( err ) );
    QCOMPARE( failed.count(), 0 );
    QCOMPARE( ready.count(), 1 );
    QCOMPARE( ready.at( 0 ).at( 1 ).toString(), QStringLiteral( "facies.T1" ) );

    const LayerDeclaration *d = findDecl( f.layers, QStringLiteral( "facies.T1" ) );
    QVERIFY( d != nullptr );
    QCOMPARE( d->type, QStringLiteral( "vector" ) );
    QCOMPARE( d->group, QStringLiteral( "05_PaleoMap" ) );
    QCOMPARE( d->horizon, QStringLiteral( "T1" ) );
    const QString gpkg = d->source.section( QLatin1Char( '|' ), 0, 0 );
    QVERIFY2( QFile::exists( gpkg ), qPrintable( d->source ) );
    QVERIFY2( gpkg.contains( QStringLiteral( "artifacts/derived/" ) ), qPrintable( gpkg ) );
    QVERIFY2( derivedVersionRegistered( f.catalog, QStringLiteral( "facies_polygons" ), gpkg ),
              qPrintable( gpkg ) );

    QgsVectorLayer vl( d->source, QStringLiteral( "faces" ), QStringLiteral( "ogr" ) );
    QVERIFY2( vl.isValid(), qPrintable( vl.error().message() ) );
    int n = 0;
    QgsFeature feat;
    QgsFeatureIterator it = vl.getFeatures();
    while ( it.nextFeature( feat ) )
      ++n;
    QCOMPARE( n, 2 );
    delete d;
  }

  // A manifest that cannot be read reports the read failure — the empty
  // declaration set is not authoritative, so "not declared" must not fire.
  void faciesPolygonsManifestReadFailure()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );
    // Manifest path under a regular file: ensureOpen cannot mkpath through it.
    QFile blocker( f.dir.filePath( QStringLiteral( "blocker" ) ) );
    QVERIFY( blocker.open( QIODevice::WriteOnly ) );
    blocker.close();
    LayerManifest broken( f.dir.filePath( QStringLiteral( "blocker/m.sqlite" ) ) );
    QgisLayerService brokenLayers( nullptr, &broken );
    CompositionWorkflow wf( &f.proc, &brokenLayers );
    QString err;
    QVERIFY( !wf.deriveFaciesPolygons( QStringLiteral( "T1" ), QStringLiteral( "composite.T1" ),
                                       QVariantMap(), &err ) );
    QVERIFY( !err.isEmpty() );
    QVERIFY2( !err.contains( QStringLiteral( "is not declared" ) ), qPrintable( err ) );
  }

  // An unreadable manifest must surface as a validation finding — a corrupt
  // store must not validate as "no issues".
  void validateReportsManifestReadFailure()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );
    QFile blocker( f.dir.filePath( QStringLiteral( "blocker" ) ) );
    QVERIFY( blocker.open( QIODevice::WriteOnly ) );
    blocker.close();
    LayerManifest broken( f.dir.filePath( QStringLiteral( "blocker/m.sqlite" ) ) );
    QgisLayerService brokenLayers( nullptr, &broken );
    ValidationWorkflow wf( &brokenLayers, &f.store );
    const QList<ValidationIssue> issues = wf.validate();
    bool saw = false;
    for ( const ValidationIssue &v : issues )
      if ( v.code == QLatin1String( "MANIFEST_READ_FAILED" ) )
        saw = v.severity == ValidationIssue::Error;
    QVERIFY( saw );
  }

  // Empirical stress-testing: WorkflowExecutionContext default-initialized and workflows with null context fields
  void workflowExecutionContextNullAndUninitializedStress()
  {
    // 1. Verify WorkflowExecutionContext struct default initialization
    WorkflowExecutionContext ctx;
    QVERIFY( ctx.proc.isNull() );
    QVERIFY( ctx.layers.isNull() );
    QVERIFY( ctx.store.isNull() );
    QVERIFY( ctx.catalog.isNull() );
#if PALEO_HAVE_ORT
    QVERIFY( ctx.onnx.isNull() );
#endif
    QVERIFY( ctx.projectDir.isEmpty() );

    // 2. PredictionWorkflow with null services
    {
      PredictionWorkflow pw( ctx.proc.data(), ctx.layers.data() );
      QVERIFY( pw.processingService() == nullptr );
      QVERIFY( pw.layerService() == nullptr );
      QVERIFY( pw.catalog() == nullptr );
#if PALEO_HAVE_ORT
      QVERIFY( pw.onnxService() == nullptr );
#endif
      QVERIFY( pw.availableAlgorithms().isEmpty() );

      QSignalSpy doneSpy( &pw, &PredictionWorkflow::predictionDone );
      QSignalSpy failSpy( &pw, &PredictionWorkflow::predictionFailed );
      QString err;
      bool res = pw.runPrediction( QStringLiteral( "T1" ),
                                   QStringLiteral( "paleo:paleo_geological_smoothing" ),
                                   {}, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );
      QCOMPARE( doneSpy.count(), 0 );
      QCOMPARE( failSpy.count(), 1 );
      QCOMPARE( failSpy.at( 0 ).at( 1 ).toString(), err );

#if PALEO_HAVE_ORT
      failSpy.clear();
      err.clear();
      res = pw.runPrediction( QStringLiteral( "T1" ),
                              QStringLiteral( "onnx:dummy_model" ),
                              {}, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );
      QCOMPARE( failSpy.count(), 1 );
#endif
    }

    // 3. ConstraintWorkflow with null services
    {
      ConstraintWorkflow cw( ctx.proc.data(), ctx.layers.data() );
      QVERIFY( cw.processingService() == nullptr );
      QVERIFY( cw.layerService() == nullptr );
      QVERIFY( cw.projectStore() == nullptr );
      QVERIFY( cw.constraintStore() == nullptr );
      QVERIFY( cw.catalog() == nullptr );

      QString err;
      QString idOut;
      bool res = cw.addConstraint( QStringLiteral( "T1" ), QStringLiteral( "POINT(0 0)" ),
                                   QStringLiteral( "boundary" ), 1, &err, &idOut );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );

      QVector<QVariantMap> loaded = cw.loadConstraints( QStringLiteral( "T1" ) );
      QVERIFY( loaded.isEmpty() );

      err.clear();
      res = cw.runConstraintIDW( QStringLiteral( "T1" ), QStringLiteral( "wells" ),
                                 QStringLiteral( "z" ), 10.0, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );

      err.clear();
      res = cw.generateFactor( QStringLiteral( "T1" ), QStringLiteral( "strathick" ),
                               {}, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );

      err.clear();
      res = cw.generateContours( QStringLiteral( "T1" ), QStringLiteral( "factor.T1.strathick" ),
                                 10.0, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );
    }

    // 4. CompositionWorkflow with null services
    {
      CompositionWorkflow comp( ctx.proc.data(), ctx.layers.data() );
      QVERIFY( comp.processingService() == nullptr );
      QVERIFY( comp.layerService() == nullptr );
      QVERIFY( comp.catalog() == nullptr );

      QSignalSpy doneSpy( &comp, &CompositionWorkflow::compositionDone );
      QString err;
      bool res = comp.fuseFactors( QStringLiteral( "T1" ), { QStringLiteral( "f1" ), QStringLiteral( "f2" ) }, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );
      QCOMPARE( doneSpy.count(), 0 );

      QSignalSpy readySpy( &comp, &CompositionWorkflow::faciesPolygonsReady );
      QSignalSpy failSpy( &comp, &CompositionWorkflow::faciesPolygonsFailed );
      err.clear();
      res = comp.deriveFaciesPolygons( QStringLiteral( "T1" ), QStringLiteral( "composite.T1" ), {}, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );
      QCOMPARE( readySpy.count(), 0 );
      QCOMPARE( failSpy.count(), 1 );

      err.clear();
      QString editRes = comp.prepareFaciesForEditing( QStringLiteral( "facies.T1" ), &err );
      QVERIFY( editRes.isEmpty() );
      QVERIFY( !err.isEmpty() );

      err.clear();
      res = comp.saveFaciesAttributes( QStringLiteral( "facies.T1" ), {}, &err );
      QVERIFY( !res );
      QVERIFY( !err.isEmpty() );
    }

    // 5. ValidationWorkflow with null services
    {
      ValidationWorkflow vw( ctx.layers.data(), ctx.store.data() );
      QVERIFY( vw.layerService() == nullptr );
      QVERIFY( vw.projectStore() == nullptr );
      QVERIFY( vw.projectData() == nullptr );

      QSignalSpy valSpy( &vw, &ValidationWorkflow::validationDone );
      const QList<ValidationIssue> issues = vw.validate();
      QCOMPARE( valSpy.count(), 1 );
      QCOMPARE( issues.size(), 0 );
    }
  }

  // Empirical stress-testing: Services destroyed while workflow instances hold QPointer
  void workflowExecutionContextLifecycleTeardownStress()
  {
    Fixture f;
    QVERIFY( initFixture( f ) );

    // Heap-allocate services and bind to workflows
    auto *proc = new QgisProcessingService( &f.store );
    auto *layers = new QgisLayerService( &f.projectSvc, &f.manifest );

    PredictionWorkflow pw( proc, layers );
    ConstraintWorkflow cw( proc, layers );
    CompositionWorkflow comp( proc, layers );
    ValidationWorkflow vw( layers, &f.store );

    QVERIFY( pw.processingService() == proc );
    QVERIFY( pw.layerService() == layers );
    QVERIFY( cw.processingService() == proc );
    QVERIFY( cw.layerService() == layers );
    QVERIFY( comp.processingService() == proc );
    QVERIFY( comp.layerService() == layers );
    QVERIFY( vw.layerService() == layers );

    // Now abruptly delete proc and layers to simulate mid-session teardown
    delete proc;
    delete layers;

    // QPointer must automatically clear to nullptr
    QVERIFY( pw.processingService() == nullptr );
    QVERIFY( pw.layerService() == nullptr );
    QVERIFY( cw.processingService() == nullptr );
    QVERIFY( cw.layerService() == nullptr );
    QVERIFY( comp.processingService() == nullptr );
    QVERIFY( comp.layerService() == nullptr );
    QVERIFY( vw.layerService() == nullptr );

    // Now test that invoking workflow methods on these stale objects fails safely without crashing
    QString err;
    QVERIFY( !pw.runPrediction( QStringLiteral( "T1" ), QStringLiteral( "paleo:paleo_geological_smoothing" ), {}, &err ) );
    QVERIFY( !cw.runConstraintIDW( QStringLiteral( "T1" ), QStringLiteral( "wells" ), QStringLiteral( "z" ), 10.0, &err ) );
    QVERIFY( !comp.fuseFactors( QStringLiteral( "T1" ), { QStringLiteral( "f1" ) }, &err ) );
    QVERIFY( !comp.deriveFaciesPolygons( QStringLiteral( "T1" ), QStringLiteral( "comp" ), {}, &err ) );
    const QList<ValidationIssue> issues = vw.validate();
    // 契约：图层服务已销毁 → validate() 走空快照，返回空且不崩。
    QVERIFY( issues.isEmpty() );
  }
};

int main( int argc, char *argv[] )
{
  QgsApplication app( argc, argv, false );
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  QgsApplication::processingRegistry(); // ensure registry alive
  GDALAllRegister();
  TestWorkflows tc;
  const int rc = QTest::qExec( &tc, argc, argv );
  QgsApplication::exitQgis();
  return rc;
}

#include "tst_workflows.moc"
