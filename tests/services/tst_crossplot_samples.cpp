// 层：测试壳
#include "io/perffixtures.h"
#include "services/crossplotsamples.h"
#include "services/crossplotsources.h"
#include <QDataStream>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <gdal.h>
#include <algorithm>
#include <iterator>
#include <cmath>
using namespace paleo::crossplot;
class TestSamples : public QObject {
  Q_OBJECT
private slots:
  void depthAlignment();
  void rasterPairs();
  void float32NodataWithExplicitMask();
  void projections();
  void attributeHorizon();
  void satrSource();
  void unifiedWellSourcesNormalizeMdAndRejectUnsafeAxes();
  void samplingBudgetGate(); // B-05/A-15（full-audit-20261020）
};
void TestSamples::depthAlignment() {
  Channel a{"GR", "API", "well-A", "ver-a", {0, 1, 2, 3, 4}, {1, 2, 3, 4, 5},
            100,  200,   true};
  Channel b{"PHI", "v/v", "well-A", "ver-b", {0, 2, 4}, {10, 20, 30}};
  Channel c = b;
  c.name = "SW";
  c.values = {0, 1, qQNaN()};
  auto r = CrossplotSamples::well({a, b, c});
  QVERIFY2(r.ok, qPrintable(r.error));
  QCOMPARE(r.samples.rows(), std::size_t(3));
  QCOMPARE(r.samples.rejected, 2);
  QCOMPARE(r.samples.values[4], 15.);
  QCOMPARE(r.samples.locations[1].depth, 1.);
  QCOMPARE(r.samples.parentVersionIds.size(), 2);
  paleo::cluster::Matrix matrix{3, r.samples.values};
  QVERIFY(paleo::cluster::kmeans(matrix).ok);
  b.depths = {1, 1, 2};
  QVERIFY(!CrossplotSamples::well({a, b}).ok);
  b.depths = {1, 2, 3};
  b.values = {10, 20, 30};
  r = CrossplotSamples::well({a, b});
  QVERIFY(r.ok);
  QCOMPARE(r.samples.rows(), std::size_t(3));
  QCOMPARE(r.samples.locations[0].depth, 1.);
  auto cancelled = CrossplotSamples::well({a, b}, {[] { return true; }, {}});
  QVERIFY(cancelled.cancelled);
  QVERIFY(cancelled.samples.values.empty());
}
void TestSamples::rasterPairs() {
  QTemporaryDir dir;
  GDALAllRegister();
  double gt[]{100, 2, 0, 200, 0, -2};
  for (int b = 0; b < 2; ++b) {
    auto path = dir.filePath(QString("%1.tif").arg(b));
    auto ds =
        GDALCreate(GDALGetDriverByName("GTiff"), path.toUtf8().constData(), 4,
                   3, 1, GDT_Float32, nullptr);
    QVERIFY(ds);
    QCOMPARE(GDALSetGeoTransform(ds, gt), CE_None);
    float data[12];
    for (int i = 0; i < 12; ++i)
      data[i] = float(i + b * 100);
    data[b] = -9999;
    auto band = GDALGetRasterBand(ds, 1);
    GDALSetRasterNoDataValue(band, -9999);
    QCOMPARE(
        GDALRasterIO(band, GF_Write, 0, 0, 4, 3, data, 4, 3, GDT_Float32, 0, 0),
        CE_None);
    GDALClose(ds);
  }
  auto r = CrossplotSamples::rasters(
      {{dir.filePath("0.tif"), "attribute", "v0", "layer0"},
       {dir.filePath("1.tif"), "horizon", "v1", "layer1"}});
  QVERIFY2(r.ok, qPrintable(r.error));
  QCOMPARE(r.samples.rows(), std::size_t(10));
  QCOMPARE(r.samples.rejected, 2);
  QCOMPARE(r.samples.locations[0].pixel, 2);
  QCOMPARE(r.samples.locations[0].x, 105.);
  QCOMPARE(r.samples.locations[0].y, 199.);
  for (std::size_t i = 0; i < r.samples.rows(); ++i)
    QCOMPARE(r.samples.values[i * 2 + 1] - r.samples.values[i * 2], 100.);
  // A georeferenced seismic attribute plane is accepted unchanged, >=3
  // channels.
  Plane a{"RMS", "va", r.samples.grid, std::vector<double>(12, 1)}, b = a,
                                                                    c = a;
  b.name = "TWT";
  c.name = "coherence";
  a.values[3] = qQNaN();
  auto p = CrossplotSamples::planes({a, b, c});
  QVERIFY(p.ok);
  QCOMPARE(p.samples.rows(), std::size_t(11));
  QCOMPARE(p.samples.locations[3].pixel, 4);
  b.grid.spatial = false;
  QVERIFY(!CrossplotSamples::planes({a, b}).ok);
}
void TestSamples::projections() {
  SampleSet s;
  s.names = {"X", "Y", "Z"};
  s.units = {"", "", ""};
  s.values = {0, 0, 0, 1, 1, 1, .5, .5, .5};
  s.locations = {{"a"}, {"b"}, {"a"}};
  auto f = CrossplotSamples::project(s, {});
  QCOMPARE(f.points.size(), 3);
  auto sel =
      CrossplotSamples::select(s, f, {{0, 0}, {.6, 0}, {.6, .6}, {0, .6}});
  QCOMPARE(sel.indices.size(), 2);
  QCOMPARE(sel.means[0], .25);
  QCOMPARE(sel.fraction, 2. / 3);
  QCOMPARE(sel.wellIds, QStringList{"a"});
  QCOMPARE(CrossplotSamples::nearest(f, {1, 1}, .02), 1);
  Axes axes;
  axes.z = 2;
  f = CrossplotSamples::project(s, axes);
  QVERIFY(f.is3d);
  QCOMPARE(f.points.size(), 3);
  axes.yaw = qQNaN();
  QVERIFY(CrossplotSamples::project(s, axes).points.isEmpty());
  s.locations[0].hasXY = true;
  s.locations[0].x = qQNaN();
  QVERIFY(!CrossplotSamples::validate(s));
}
void TestSamples::float32NodataWithExplicitMask() {
  // #220：Float32 波段的 nodata（-99999.9 不能被 float 精确表示）以 Float64 读
  // 出后是 (double)(float) 值；外部/内部 mask 不反映 nodata 时，兜底比较必须按
  // float 口径，否则 nodata 像元作为有限值漏进交会样本。
  QTemporaryDir dir;
  GDALAllRegister();
  const double nodata = -99999.9;
  double gt[]{100, 2, 0, 200, 0, -2};
  for (int b = 0; b < 2; ++b) {
    auto path = dir.filePath(QString("m%1.tif").arg(b));
    auto ds =
        GDALCreate(GDALGetDriverByName("GTiff"), path.toUtf8().constData(), 4,
                   3, 1, GDT_Float32, nullptr);
    QVERIFY(ds);
    QCOMPARE(GDALSetGeoTransform(ds, gt), CE_None);
    float data[12];
    for (int i = 0; i < 12; ++i)
      data[i] = float(i + b * 100);
    if (b == 0)
      data[0] = static_cast<float>(nodata);
    auto band = GDALGetRasterBand(ds, 1);
    GDALSetRasterNoDataValue(band, nodata);
    QCOMPARE(
        GDALRasterIO(band, GF_Write, 0, 0, 4, 3, data, 4, 3, GDT_Float32, 0, 0),
        CE_None);
    // 显式全有效 mask：mask band 不再由 nodata 派生。
    QCOMPARE(GDALCreateMaskBand(band, GMF_PER_DATASET), CE_None);
    unsigned char valid[12];
    std::fill(std::begin(valid), std::end(valid), 255);
    QCOMPARE(GDALRasterIO(GDALGetMaskBand(band), GF_Write, 0, 0, 4, 3, valid, 4,
                          3, GDT_Byte, 0, 0),
             CE_None);
    GDALClose(ds);
  }
  auto r = CrossplotSamples::rasters({{dir.filePath("m0.tif"), "a", "v0", "l0"},
                                      {dir.filePath("m1.tif"), "b", "v1", "l1"}});
  QVERIFY2(r.ok, qPrintable(r.error));
  QCOMPARE(r.samples.rejected, 1);
  QCOMPARE(r.samples.rows(), std::size_t(11));
  for (double v : r.samples.values)
    QVERIFY(v > -1000.0);
}
void TestSamples::attributeHorizon() {
  Grid grid;
  grid.rows = 1;
  grid.cols = 4;
  grid.spatial = true;
  Plane horizon{"TWT", "vh", grid, {0, 2, 4, qQNaN()}};
  AttributeSection a;
  a.plane = {"RMS", "va", {}, {20, 21, 22, 23, 10, 11, 12, 13, 0, 1, 2, 3}};
  a.plane.grid.rows = 3;
  a.plane.grid.cols = 4;
  a.stepMs = 2;
  a.traceXY = {{.5, -.5}, {1.5, -.5}, {2.5, -.5}, {3.5, -.5}};
  auto r = CrossplotSamples::attributeHorizon({a}, {horizon});
  QVERIFY2(r.ok, qPrintable(r.error));
  QCOMPARE(r.samples.rows(), std::size_t(3));
  QCOMPARE(r.samples.rejected, 1);
  QCOMPARE(r.samples.values[0], 0.);
  QCOMPARE(r.samples.values[2], 11.);
  QCOMPARE(r.samples.values[4], 22.);
  QCOMPARE(r.samples.locations[2].pixel, 2);
  // Coarse horizon: two traces in one cell become one finite mean vector.
  a.traceXY[1] = {.7, -.5};
  auto coarse = CrossplotSamples::attributeHorizon({a}, {horizon});
  QVERIFY2(coarse.ok, qPrintable(coarse.error));
  QCOMPARE(coarse.samples.rows(), std::size_t(2));
  QCOMPARE(coarse.samples.values[0], .5);
  QCOMPARE(coarse.samples.locations[0].x, .5);
  QCOMPARE(
      coarse.samples.samplingMetadata.value("collapsedTraces").toLongLong(), 1);
  QCOMPARE(coarse.samples.samplingMetadata.value("validTraces").toLongLong(),
           3);
  // #221：道坐标全部落在层位网格外 → 全拒样本必须报错，不能空集报成功。
  AttributeSection away = a;
  away.traceXY = {{100.5, -.5}, {101.5, -.5}, {102.5, -.5}, {103.5, -.5}};
  const auto none = CrossplotSamples::attributeHorizon({away}, {horizon});
  QVERIFY(!none.ok);
  QVERIFY(!none.error.isEmpty());
  a.stepMs = 0;
  QVERIFY(!CrossplotSamples::attributeHorizon({a}, {horizon}).ok);
}
void TestSamples::satrSource() {
  QTemporaryDir dir;
  const auto source = dir.filePath("survey.sgy");
  QCOMPARE(PerfFixtures::makeSyntheticSegy(source, 2, 4, 3), 8);
  const auto attrPath = dir.filePath("rms.sattr");
  QFile file(attrPath);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QDataStream stream(&file);
  stream.setByteOrder(QDataStream::LittleEndian);
  stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
  const auto json = QJsonDocument(QJsonObject{{"section", "il"},
                                              {"sectionIndex", 1000},
                                              {"attrId", "RMS"},
                                              {"sourceSgyPath", source}})
                        .toJson(QJsonDocument::Compact);
  stream.writeRawData("SATR", 4);
  stream << quint32(1) << qint32(4) << qint32(3) << quint32(json.size());
  stream.writeRawData(json.constData(), json.size());
  for (int row = 0; row < 3; ++row)
    for (int col = 0; col < 4; ++col)
      stream << float(row * 10 + col);
  file.close();
  AttributeSection section;
  QString error;
  QVERIFY2(CrossplotSources::attributeSection(attrPath, &section, &error),
           qPrintable(error));
  QCOMPARE(section.traceXY.size(), 4);
  // Existing survey fit accepts residuals up to 25m; 50m trace bins here.
  QVERIFY(std::abs(section.traceXY[0].x() - 500000) < 25.);
  qInfo("BASELINE satr_mapper_dy_m = %.9f", section.traceXY[0].y() - 4000000);
  QVERIFY(std::abs(section.traceXY[0].y() - 4000000) < 25.);
  QCOMPARE(section.stepMs, 2.);
  const auto horizonPath = dir.filePath("horizon.tif");
  GDALAllRegister();
  auto ds =
      GDALCreate(GDALGetDriverByName("GTiff"), horizonPath.toUtf8().constData(),
                 4, 1, 1, GDT_Float32, nullptr);
  QVERIFY(ds);
  double gt[]{499975, 50, 0, 4000050, 0, -100};
  QCOMPARE(GDALSetGeoTransform(ds, gt), CE_None);
  float time[]{0, 2, 4, -9999};
  auto band = GDALGetRasterBand(ds, 1);
  GDALSetRasterNoDataValue(band, -9999);
  QCOMPARE(
      GDALRasterIO(band, GF_Write, 0, 0, 4, 1, time, 4, 1, GDT_Float32, 0, 0),
      CE_None);
  GDALClose(ds);
  SourceSpec attr;
  attr.choice = {"a", "RMS", "attribute"};
  attr.path = attrPath;
  attr.versionId = "va";
  SourceSpec horizon;
  horizon.choice = {"h", "TWT", "raster"};
  horizon.path = horizonPath;
  horizon.versionId = "vh";
  horizon.timeHorizon = true;
  auto r = CrossplotSources::load({attr, horizon});
  QVERIFY2(r.ok, qPrintable(r.error));
  QCOMPARE(r.samples.rows(), std::size_t(3));
  QCOMPARE(r.samples.values[0], 20.);
  QCOMPARE(r.samples.values[2], 11.);
  QCOMPARE(r.samples.values[4], 2.);
  // #221：无投影层位放行但如实标注未校验。
  QCOMPARE(r.samples.samplingMetadata.value("horizonCrs").toString(),
           QStringLiteral("unknown_unverified"));
  QFile truncated(attrPath);
  QVERIFY(truncated.open(QIODevice::WriteOnly));
  truncated.write("SATR");
  truncated.close();
  QVERIFY(!CrossplotSources::attributeSection(attrPath, &section, &error));
}
void TestSamples::unifiedWellSourcesNormalizeMdAndRejectUnsafeAxes() {
  QTemporaryDir dir;
  const auto write = [](const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
  };
  const QString metres = dir.filePath(QStringLiteral("metres.las"));
  const QString feet = dir.filePath(QStringLiteral("feet.csv"));
  QVERIFY(write(metres, "~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nDEPT.M :\nRT.ohm.m :\n~A\n0 1\n304.8 2\n609.6 3\n"));
  QVERIFY(write(feet, "MD[ft],GR[API]\n0,10\n1000,20\n2000,30\n"));
  SourceSpec a;
  a.choice.kind = QStringLiteral("well");
  a.path = feet;
  a.curve = QStringLiteral("GR");
  a.well.wellId = QStringLiteral("W");
  a.versionId = QStringLiteral("feet-v");
  SourceSpec b = a;
  b.path = metres;
  b.curve = QStringLiteral("RT");
  b.versionId = QStringLiteral("metres-v");
  const auto aligned = CrossplotSources::load({a, b});
  QVERIFY2(aligned.ok, qPrintable(aligned.error));
  QCOMPARE(aligned.samples.rows(), std::size_t(3));
  QVERIFY(std::abs(aligned.samples.locations.at(1).depth - 304.8) < 1e-8);
  QCOMPARE(aligned.samples.values[2], 20.0);
  QCOMPARE(aligned.samples.values[3], 2.0);
  for (const auto &axis : {QByteArray("TIME[ms]"), QByteArray("TVD[m]"), QByteArray("DEPTH[m]"), QByteArray("MD"), QByteArray("MD[league]")}) {
    const QString path = dir.filePath(QString::fromLatin1(axis) + QStringLiteral(".csv"));
    QVERIFY(write(path, axis + ",GR[API]\n0,10\n1000,20\n2000,30\n"));
    a.path = path;
    const auto rejected = CrossplotSources::load({a, b});
    QVERIFY(!rejected.ok);
    QVERIFY(rejected.error.contains(QStringLiteral("MD")));
  }
  const QString xml = dir.filePath(QStringLiteral("curve.xml"));
  QVERIFY(write(xml, QStringLiteral("<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\" xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\"><Worksheet ss:Name=\"测井曲线-W井\"><Table><Row><Cell><Data>TIME[ms]</Data></Cell><Cell><Data>GR[API]</Data></Cell></Row><Row><Cell><Data>0</Data></Cell><Cell><Data>1</Data></Cell></Row></Table></Worksheet></Workbook>").toUtf8()));
  a.path = xml;
  const auto rejectedXml = CrossplotSources::load({a, b});
  QVERIFY(!rejectedXml.ok);
  QVERIFY(rejectedXml.error.contains(QStringLiteral("MD")));
  const QString timeLas = dir.filePath(QStringLiteral("time.las"));
  QVERIFY(write(timeLas, QByteArray("~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nTIME.ms :\nGR.API :\n~A\n0 10\n1000 20\n2000 30\n")));
  a.path = timeLas;
  const auto rejectedLas = CrossplotSources::load({a, b});
  QVERIFY(!rejectedLas.ok);
  QVERIFY2(rejectedLas.error.contains(QStringLiteral("MD")) ||
               rejectedLas.error.contains(QStringLiteral("TIME")),
           qPrintable(rejectedLas.error));
}

PALEO_QTEST_APPLESS_MAIN(TestSamples)

// B-05/A-15（full-audit-20261020）：采样内存预算闸——VRT 可用极小磁盘声明
// 巨网格（30000² ≈ 单源 values+mask 8.1 GB，超 4 GiB 预算），必须在分配前
// 拒绝并报数，而不是 bad_alloc 整进程崩溃。
void TestSamples::samplingBudgetGate() {
  QTemporaryDir dir;
  GDALAllRegister();
  QFile vrt(dir.filePath("huge.vrt"));
  QVERIFY(vrt.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QVERIFY(vrt.write(
              "<VRTDataset rasterXSize=\"30000\" rasterYSize=\"30000\">"
              "<GeoTransform>100, 2, 0, 200, 0, -2</GeoTransform>"
              "<VRTRasterBand dataType=\"Float32\" band=\"1\">"
              "<NoDataValue>-9999</NoDataValue></VRTRasterBand>"
              "</VRTDataset>") > 0);
  vrt.close();
  const auto r = CrossplotSamples::rasters(
      {{dir.filePath("huge.vrt"), "attribute", "v0", "layer0"},
       {dir.filePath("huge.vrt"), "horizon", "v1", "layer1"}});
  QVERIFY(!r.ok);
  QVERIFY2(r.error.contains(QStringLiteral("预算超限")), qPrintable(r.error));
  // 对照：小栅格照常通过（闸不误伤正常路径，rasterPairs 已覆盖正向）。
}
#include "tst_crossplot_samples.moc"
