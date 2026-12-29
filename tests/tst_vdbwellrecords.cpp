// tst_vdbwellrecords — VDB 线格式记录 → Paleo 表格文本（PR-C Task 2，下载方向）。
// 尺子是导入链对 .dat 实际使用的解析器：文本写进临时文件再读回，逐项相等才算承载。
// 上传方向（PR-D Task 1）反过来：Paleo 行 → 线格式记录，尺子是真正的编解码器
// （VdbGateway::encode / decode）：写得出去、读回来逐字段相等才算承载。
#include "../src/io/horizongridexchange.h"
#include "../src/io/vdb3dfaultrecords.h"
#include "../src/io/vdbgeologyrecords.h"
#include "../src/io/vdbpropertyrecords.h"
#include "../src/io/vdbwellrecords.h"
#include "../src/io/wellfileparsers.h"
#include "../src/io/welltable.h"
#include "../src/services/vdbgateway.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <limits>

using paleo::vdb::VdbWireRecord;
using paleo::vdb::VdbWireValue;
using namespace paleo::io::vdbrecords;

namespace {

using Field = QPair<QString, VdbWireValue>;

bool encodeGatewayForTest(const QString &typeCode, const QVector<VdbWireRecord> &records, const QString &path,
                          QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = paleo::vdb::VdbGateway::encode(typeCode, records, path);
  if (!result && error) *error = result.message();
  return result.hasValue();
}

bool decodeGatewayForTest(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records,
                          QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = paleo::vdb::VdbGateway::decode(typeCode, path, records);
  if (!result && error) *error = result.message();
  return result.hasValue();
}

bool wellHeadTableForTest(const QVector<WellHeadRow> &rows, const QString &source, const QString &destination,
                          QByteArray *out, QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = wellHeadTable(rows, source, destination, out);
  if (!result && error) *error = result.message();
  return result.hasValue();
}

VdbWireRecord record(std::initializer_list<Field> fields) {
  VdbWireRecord out;
  for (const Field &field : fields) out.set(field.first, field.second);
  return out;
}

Field raw(const char *wireCode, const VdbWireValue &value) {
  return {QString::fromLatin1(wireCode), value};
}

Field txt(const char *wireCode, const char *value) {
  return raw(wireCode, VdbWireValue::fromString(QString::fromUtf8(value)));
}

Field num(const char *wireCode, double value) {
  return raw(wireCode, VdbWireValue::fromNumber(value));
}

Field nil(const char *wireCode) { return raw(wireCode, VdbWireValue::null()); }

QByteArray readAll(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString writeDat(const QTemporaryDir &dir, const char *name, const QByteArray &bytes) {
  const QString path = dir.filePath(QString::fromLatin1(name));
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return {};
  file.write(bytes);
  return path;
}

// 第 line 行（0 起）按制表符切开的各列。
QStringList tokens(const QByteArray &table, int line) {
  return QString::fromUtf8(table.split('\n').value(line)).split(QLatin1Char('\t'));
}

// 同一批记录换一种来路：数字经 JSON 文本绕一圈（fromJson("1.0") 和 fromNumber(1) 是同一个值——
// VdbWireValue 只存 double，写法进不了类型），字段顺序倒过来。输出只由值决定，和来路无关。
QVector<VdbWireRecord> respelled(const QVector<VdbWireRecord> &records) {
  QVector<VdbWireRecord> out;
  for (const VdbWireRecord &source : records) {
    VdbWireRecord flipped;
    for (auto field = source.fields.crbegin(); field != source.fields.crend(); ++field) {
      VdbWireValue value = field->second;
      if (value.kind == VdbWireValue::Kind::Number)
        value = VdbWireValue::fromJson(QString::number(value.number, 'f', 1));
      flipped.set(field->first, value);
    }
    out << flipped;
  }
  return out;
}

// 表里的数据行数：不计 '#' 开头的表头、注释行和空行。
QVector<int> lineCounts(const QVector<QByteArray> &tables) {
  QVector<int> out;
  for (const QByteArray &table : tables) {
    int lines = 0;
    for (const QByteArray &line : table.split('\n'))
      if (!line.isEmpty() && !line.startsWith('#')) ++lines;
    out << lines;
  }
  return out;
}

// 一批记录各转成一张表；rejected 不看，能不能承载由别的用例管。
const auto wellHeadBytes = [](const QVector<VdbWireRecord> &records) {
  QVector<WellHeadRow> rows;
  QStringList rejected;
  wellHeadRows(records, &rows, &rejected);
  return wellHeadTable(rows);
};

const auto stratigraphyBytes = [](const QVector<VdbWireRecord> &records) {
  QVector<StratigraphyRow> rows;
  QStringList rejected;
  stratigraphyRows(records, &rows, &rejected);
  return stratigraphyTable(rows);
};

const auto surveyBytes = [](const QVector<VdbWireRecord> &records) {
  QVector<SurveyStation> stations;
  QStringList rejected;
  surveyRows(records, &stations, &rejected);
  return surveyTable(QStringLiteral("A-1"), stations);
};

const auto timeDepthBytes = [](const QVector<VdbWireRecord> &records) {
  QVector<TimeDepthRow> rows;
  QStringList rejected;
  timeDepthRows(records, &rows, &rejected);
  return timeDepthTable(QStringLiteral("A-1"), rows);
};
} // namespace

class TestVdbWellRecords : public QObject {
  Q_OBJECT
private slots:
  void wellHeadTableParsesBack();
  void wellHeadTableConvertsToTheProjectGrid();
  void conversionNoLongerNeedsAResourceLevelCrs();
  void conversionWithoutAnySourceCrsFails();
  void wellHeadTableConversionFailureLeavesOutputUntouched();
  void stratigraphyTableParsesBack();
  void surveyAndTimeDepthTablesParseBack();
  void outputIsDeterministic();
  void tablesHaveThePinnedLayout();
  void missingRequiredValuesAreRejected();
  void namesTheTablesCannotCarryAreRejected();
  void invertedAndDuplicateLayersAreRejected();
  void valuesThatWouldReadBackAsNullAreRejected();
  void nullTokensAreDropped();
  void numbersUseTheCataloguePrecision();
  // 上传方向（PR-D Task 1）
  void wellHeadRecordsCarryRequiredFields();
  void wellHeadWithoutCoordinatesIsRefused();
  void stratigraphyRecordsPrefillBottomAndLevel();
  void surveyRecordsDropIncompleteStations();
  void timeDepthRecordsDropIncompleteRows();
  void recordsRoundTripThroughTheCodec();
  void uploadOutputIsDeterministic();
  void wellHeadRowsAcceptNumericCoordinateStrings();
  void v28NumericStringsAcceptedAcrossWellDatasets();
  void wellHeadBottomCoordinatesSurviveRoundTrip();
  void faultParserRejectsNullSentinelCoordinates();
  void propertyTablesRoundTripOfficialAndGeoScopeCodes();
  void horizonsRoundTrip2D3DAndTimeDepth();
  void faultsRoundTrip2D3DAndTimeDepth();
  void faultPolygonsCloseAndRoundTripGeoJson();
  void horizonGridsSupportTimeAndDepthDomains();
  void wellHeadRowsRejectOutOfRangeLatLonAndPreferProjectedXY();
  void v2CompletedContractsAndWavelet();
};

void TestVdbWellRecords::wellHeadTableParsesBack() {
  const QVector<VdbWireRecord> records = {
      record({txt("Well_Name", "A-1"), num("X", 500000.1234), num("Y", 4123456.789), num("KB", 30.5),
              num("Drilled_MD", 2450.25), num("Bottom_X", 500100.5), num("Bottom_Y", 4123500.25),
              txt("Well_Path_Type", "DEV")}),
      // 第二口井只给经纬度（X/Y 缺），KB、TD、井底、井型都缺；井名带空格。
      record({txt("Well_Name", "B 2"), num("Longitude", 120.123456), num("Latitude", 30.654321)})};
  QVector<WellHeadRow> rows;
  QStringList rejected;
  QVERIFY(wellHeadRows(records, &rows, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(rows.size(), 2);
  QVERIFY(rows[0].hasKb && rows[0].hasTd && rows[0].hasBottom && rows[0].hasWellType);
  QVERIFY(!rows[1].hasKb && !rows[1].hasTd && !rows[1].hasBottom && !rows[1].hasWellType);
  // 第一口井用的是投影坐标，第二口井回退到了经纬度：行里记得来源。
  QVERIFY(!rows[0].geographic);
  QVERIFY(rows[1].geographic);

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QByteArray text = wellHeadTable(rows);
  QVERIFY(!text.startsWith("#")); // 不带表头：首行就是数据
  QCOMPARE(text.count('\n'), 2);
  const QString path = writeDat(dir, "heads.dat", text);
  const QVector<WellHeadRecord> heads = parseWellHeadText(readAll(path));
  QCOMPARE(heads.size(), 2);
  QCOMPARE(heads[0].name, QString("A-1"));
  QCOMPARE(heads[0].x, 500000.1234);
  QCOMPARE(heads[0].y, 4123456.789);
  QCOMPARE(heads[0].kb, 30.5);
  QCOMPARE(heads[0].td, 2450.25);
  QVERIFY(heads[0].hasBottomX && heads[0].hasBottomY);
  QCOMPARE(heads[0].bottomX, 500100.5);
  QCOMPARE(heads[0].bottomY, 4123500.25);
  QCOMPARE(heads[0].wellType, QString("DEV"));
  QCOMPARE(heads[1].name, QString("B 2"));
  QCOMPARE(heads[1].x, 120.123456);
  QCOMPARE(heads[1].y, 30.654321);
  QVERIFY(std::isnan(heads[1].kb)); // 缺 KB、TD 读回是 NaN
  QVERIFY(std::isnan(heads[1].td));
  QVERIFY(!heads[1].hasBottomX && !heads[1].hasBottomY);
  QCOMPARE(heads[1].wellType, QString());
}

void TestVdbWellRecords::wellHeadTableConvertsToTheProjectGrid() {
  WellHeadRow geographic;
  geographic.name = "GEO";
  geographic.x = 120.0;
  geographic.y = 30.0;
  geographic.geographic = true;
  geographic.hasBottom = true;
  geographic.bottomX = 120.001;
  geographic.bottomY = 30.001;
  WellHeadRow declared = geographic;
  declared.name = "DECLARED";
  declared.x = 121.0;
  declared.y = 31.0;
  declared.coordinateSystem = "EPSG:4326";
  declared.bottomX = 121.001;
  declared.bottomY = 31.001;
  WellHeadRow alreadyProjected = geographic;
  alreadyProjected.name = "PROJECTED";
  alreadyProjected.geographic = false;
  alreadyProjected.x = 500000.0;
  alreadyProjected.y = 4100000.0;
  alreadyProjected.coordinateSystem = "EPSG:32650";
  alreadyProjected.bottomX = 500100.0;
  alreadyProjected.bottomY = 4100100.0;
  WellHeadRow fallback = geographic;
  fallback.name = "FALLBACK";
  fallback.geographic = false;
  fallback.x = 500200.0;
  fallback.y = 4100200.0;
  fallback.bottomX = 500300.0;
  fallback.bottomY = 4100300.0;
  const QVector<WellHeadRow> rows{geographic, declared, alreadyProjected, fallback};

  QByteArray converted("sentinel");
  QString error;
  QVERIFY2(wellHeadTableForTest(rows, "EPSG:32650", "EPSG:32650", &converted, &error), qPrintable(error));
  QVERIFY(error.isEmpty());
  const auto heads = parseWellHeadText(converted);
  QCOMPARE(heads.size(), rows.size());

  // 每行按自己的声明选择来源；井口和井底必须落在同一目标网格，顺序不变。
  for (int i = 0; i < rows.size(); ++i) {
    const WellHeadRow &row = rows[i];
    const QString source = row.coordinateSystem.isEmpty() ? (row.geographic ? "EPSG:4326" : "EPSG:32650")
                                                          : row.coordinateSystem;
    QVector<WellHeadRecord> expected;
    expected.append({row.name, row.x, row.y, 0, 0, row.bottomX, row.bottomY, true, true, QString()});
    QString projectionError;
    QVERIFY2(paleo::io::projectWellCoordinates(&expected, source, "EPSG:32650", &projectionError),
             qPrintable(projectionError));
    QVector<WellHeadRecord> expectedBottoms;
    expectedBottoms.append({row.name, row.bottomX, row.bottomY, 0, 0, 0, 0, false, false, QString()});
    QVERIFY2(paleo::io::projectWellCoordinates(&expectedBottoms, source, "EPSG:32650", &projectionError),
             qPrintable(projectionError));
    QCOMPARE(heads[i].name, row.name);
    QVERIFY(std::abs(heads[i].x - expected[0].x) < 0.000001);
    QVERIFY(std::abs(heads[i].y - expected[0].y) < 0.000001);
    QVERIFY(heads[i].hasBottomX && heads[i].hasBottomY);
    QVERIFY2(std::abs(heads[i].bottomX - expectedBottoms[0].x) < 0.005,
             qPrintable(QStringLiteral("row %1 bottomX actual=%2 expected=%3 table=%4")
                            .arg(i).arg(heads[i].bottomX, 0, 'g', 17).arg(expectedBottoms[0].x, 0, 'g', 17)
                            .arg(QString::fromUtf8(converted.split('\n').value(i)))));
    QVERIFY2(std::abs(heads[i].bottomY - expectedBottoms[0].y) < 0.005,
             qPrintable(QStringLiteral("row %1 bottomY actual=%2 expected=%3")
                            .arg(i).arg(heads[i].bottomY, 0, 'g', 17).arg(expectedBottoms[0].y, 0, 'g', 17)));
  }

  // 没有大地参考（两个 CRS 都为空）时保持原重载的逐字节输出。
  QByteArray unchanged;
  QVERIFY2(wellHeadTableForTest(rows, {}, {}, &unchanged, &error), qPrintable(error));
  QCOMPARE(unchanged, wellHeadTable(rows));
}

// 选了目标坐标系就逐行换算，不再要求资源行带坐标系：来源取行自己的声明，经纬度行按 EPSG:4326
// （设计 §6.4）。
void TestVdbWellRecords::conversionNoLongerNeedsAResourceLevelCrs() {
  WellHeadRow declared;
  declared.name = "DECLARED";
  declared.x = 500000.0;
  declared.y = 4100000.0;
  declared.coordinateSystem = "EPSG:32650";
  WellHeadRow geographic;
  geographic.name = "GEO";
  geographic.x = 120.0;
  geographic.y = 30.0;
  geographic.geographic = true;
  const QVector<WellHeadRow> rows{declared, geographic};
  QByteArray converted("sentinel");
  QString error;
  QVERIFY2(wellHeadTableForTest(rows, {}, "EPSG:4326", &converted, &error), qPrintable(error));
  QVERIFY(error.isEmpty());
  const auto heads = parseWellHeadText(converted);
  QCOMPARE(heads.size(), 2);
  // EPSG:32650 的中央经线是 117°E：X 正好 500000，换算后经度就是 117；纬度落在 37° 附近。
  QCOMPARE(heads[0].name, QString("DECLARED"));
  QVERIFY(std::abs(heads[0].x - 117.0) < 0.0001);
  QVERIFY(heads[0].y > 36.5 && heads[0].y < 37.5);
  QCOMPARE(heads[1].name, QString("GEO"));
  QVERIFY(std::abs(heads[1].x - 120.0) < 0.0001); // 已经是目标坐标系：原样
  QVERIFY(std::abs(heads[1].y - 30.0) < 0.0001);
}

// 目标坐标系选了、这一行却没有任何来源可依据：明确失败并写出是哪口井，不能悄悄按原坐标放行。
void TestVdbWellRecords::conversionWithoutAnySourceCrsFails() {
  WellHeadRow projected;
  projected.name = "NO-CRS";
  projected.x = 500000.0;
  projected.y = 4100000.0; // 投影坐标，没声明坐标系，资源行也没给
  QByteArray converted("sentinel");
  QString error;
  QVERIFY(!wellHeadTableForTest({projected}, {}, "EPSG:32650", &converted, &error));
  QVERIFY(error.contains(QStringLiteral("NO-CRS")));
  QVERIFY(error.contains(QStringLiteral("坐标系")));
  QCOMPARE(converted, QByteArray("sentinel"));
}

void TestVdbWellRecords::wellHeadTableConversionFailureLeavesOutputUntouched() {
  WellHeadRow row;
  row.name = "BAD-CRS";
  row.x = 120.0;
  row.y = 30.0;
  row.geographic = true;
  row.coordinateSystem = "not-a-crs";
  row.hasBottom = true;
  row.bottomX = 120.001;
  row.bottomY = 30.001;
  QByteArray output("keep-this");
  QString error;
  QVERIFY(!wellHeadTableForTest({row}, "EPSG:4326", "EPSG:32650", &output, &error));
  QVERIFY(!error.isEmpty());
  QCOMPARE(output, QByteArray("keep-this"));
}

void TestVdbWellRecords::stratigraphyTableParsesBack() {
  const QVector<VdbWireRecord> records = {
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 1250.12),
              num("Bottom_MD", 1380.5), num("TOP_TVD", 1240.33), num("Reflex_Duration", 1010.5)}),
      // 第二层没有 TOP_TVD：回退取 True_Vertical_Depth；没有时间。
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3X"), num("MD", 1380.5),
              num("Bottom_MD", 1500), num("True_Vertical_Depth", 1375.5)}),
      record({txt("Well_Name", "B2"), txt("Strata_Name", "S3S"), num("MD", 980), num("Bottom_MD", 1100.25)})};
  QVector<StratigraphyRow> rows;
  QStringList rejected;
  QVERIFY(stratigraphyRows(records, &rows, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(rows.size(), 3);

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = writeDat(dir, "tops.dat", stratigraphyTable(rows));
  // 读回分两步，和 .dat 的读法一致：顶界 parseWellTopsText，底界 readWellTableBases。
  const QVector<WellTopRecord> tops = parseWellTopsText(readAll(path));
  QString error = QStringLiteral("unset");
  const QVector<WellTopRecord> bases = paleo::io::readWellTableBases(path, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QCOMPARE(tops.size(), 3);
  QCOMPARE(bases.size(), 3);
  const double tvd[3] = {1240.33, 1375.5, 0}, timeMs[3] = {1010.5, 0, 0};
  const bool hasTvd[3] = {true, true, false}, hasTime[3] = {true, false, false};
  for (int i = 0; i < 3; ++i) {
    const StratigraphyRow &row = rows[i];
    QCOMPARE(row.well, QString::fromUtf8(i == 2 ? "B2" : "A-1"));
    QCOMPARE(tops[i].wellName, row.well);
    QCOMPARE(tops[i].topName, row.horizon);
    QVERIFY(tops[i].hasMd);
    QCOMPARE(tops[i].md, row.topMd);
    QCOMPARE(tops[i].hasTvd, hasTvd[i]);
    QCOMPARE(tops[i].tvd, tvd[i]);
    QCOMPARE(tops[i].hasTime, hasTime[i]);
    QCOMPARE(tops[i].timeMs, timeMs[i]);
    QCOMPARE(bases[i].wellName, row.well);
    QCOMPARE(bases[i].topName, row.horizon);
    QVERIFY(bases[i].hasMd);
    QCOMPARE(bases[i].md, row.bottomMd);
  }
  QCOMPARE(bases[0].md, 1380.5);
  QCOMPARE(bases[1].md, 1500);
  QCOMPARE(bases[2].md, 1100.25);
}

void TestVdbWellRecords::surveyAndTimeDepthTablesParseBack() {
  const QVector<VdbWireRecord> survey = {
      record({txt("Well_Name", "A 1"), num("MD", 0), num("INCL", 0), num("AZIM", 0)}),
      record({txt("Well_Name", "A 1"), num("MD", 1000.12), num("INCL", 12.3456789), num("AZIM", 245.123456)}),
      record({txt("Well_Name", "A 1"), num("MD", 2450), num("INCL", 90), num("AZIM", 180.5)})};
  QVector<SurveyStation> stations;
  QStringList rejected;
  QVERIFY(surveyRows(survey, &stations, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(stations.size(), 3);
  // 一个文件一口井（按井分组由编排做）：井名在首行。
  const DeviationTable deviation = parseDeviationText(surveyTable(QStringLiteral("A 1"), stations));
  QCOMPARE(deviation.wellName, QString("A 1"));
  QCOMPARE(deviation.stations.size(), 3);
  const double md[3] = {0, 1000.12, 2450}, incl[3] = {0, 12.345679, 90}, azim[3] = {0, 245.123456, 180.5};
  for (int i = 0; i < 3; ++i) {
    QCOMPARE(deviation.stations[i].md, md[i]);
    QCOMPARE(deviation.stations[i].inclinationDeg, incl[i]);
    QCOMPARE(deviation.stations[i].azimuthDeg, azim[i]);
  }

  const QVector<VdbWireRecord> timeDepth = {
      record({txt("Well_Name", "A 1"), num("TWT", 0), num("TVDSS", 0), num("TVD", 0), num("MD", 0)}),
      record({txt("Well_Name", "A 1"), num("TWT", 100.1234), num("TVDSS", -1250.12), num("TVD", 1250.12),
              num("MD", 1260.5)}),
      // 第三行只有 TWT 和 TVDSS：TVD、MD 缺。
      record({txt("Well_Name", "A 1"), num("TWT", 2000.5), num("TVDSS", -2400)})};
  QVector<TimeDepthRow> rows;
  QVERIFY(timeDepthRows(timeDepth, &rows, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(rows.size(), 3);
  const QByteArray text = timeDepthTable(QStringLiteral("A 1"), rows);
  QVERIFY2(!text.contains("Petrel checkshots format"), text.constData());
  const TimeDepthTable table = parseTimeDepthText(text);
  QCOMPARE(table.wellName, QString("A 1"));
  QCOMPARE(table.rows.size(), 3);
  const double twt[3] = {0, 100.1234, 2000.5}, tvdss[3] = {0, -1250.12, -2400};
  const bool hasTvd[3] = {true, true, false}, hasMd[3] = {true, true, false};
  for (int i = 0; i < 3; ++i) {
    QCOMPARE(table.rows[i].timeMs, twt[i]);
    QCOMPARE(table.rows[i].tvdss, tvdss[i]);
    QCOMPARE(table.rows[i].hasTvd, hasTvd[i]);
    QCOMPARE(table.rows[i].hasMd, hasMd[i]);
  }
  QCOMPARE(table.rows[1].tvd, 1250.12);
  QCOMPARE(table.rows[1].md, 1260.5);
}

void TestVdbWellRecords::outputIsDeterministic() {
  const QVector<VdbWireRecord> records = {
      // 数字都只有一位小数：下面按一位小数改写不改变数值；VdbWireValue 只存 double，
      // “1”与“1.0”进不到类型里，验证的是值与字段顺序无关。
      record({txt("Well_Name", "A-1"), txt("Well_Path_Type", "DEV"), num("X", 500000.1), num("Y", 4000000.5),
              num("KB", 30), num("Drilled_MD", 2450), num("Bottom_X", 500000.3), num("Bottom_Y", 4000100.5),
              txt("Strata_Name", "S3S"), num("MD", 1), num("Bottom_MD", 2.5), num("INCL", 0.5),
              num("AZIM", 1), num("TWT", 100.5), num("TVDSS", -1200), num("TVD", 1200)}),
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3X"), num("MD", 2.5), num("Bottom_MD", 3.5),
              num("INCL", 1), num("AZIM", 180.5), num("TWT", 200), num("TVDSS", -1300), num("TVD", 1300)})};
  const QVector<QByteArray> first = {wellHeadBytes(records), stratigraphyBytes(records),
                                     surveyBytes(records), timeDepthBytes(records)};
  const QVector<QByteArray> again = {wellHeadBytes(records), stratigraphyBytes(records),
                                     surveyBytes(records), timeDepthBytes(records)};
  const QVector<QByteArray> respelledBytes = {wellHeadBytes(respelled(records)),
                                              stratigraphyBytes(respelled(records)),
                                              surveyBytes(respelled(records)),
                                              timeDepthBytes(respelled(records))};
  // 四张表都转出了东西（不是空对空），下面的比较才有意义。井头只有第一条记录齐全（第二条没有坐标）。
  const QVector<int> rowsPerTable = {1, 2, 2, 2};
  QCOMPARE(lineCounts(first), rowsPerTable);
  QCOMPARE(lineCounts(respelledBytes), rowsPerTable);
  QCOMPARE(first, again);
  QCOMPARE(first, respelledBytes); // 同值换一种来路、另一种字段顺序：输出相同
}

void TestVdbWellRecords::tablesHaveThePinnedLayout() {
  // 四张表的字节原样：表头行、分隔符、列序、缺值的写法。读回用例从解析那一头验同一件事。
  WellHeadRow dev;
  dev.name = QStringLiteral("A-1");
  dev.x = 500000.1234;
  dev.y = 4123456.789;
  dev.kb = 30.5;
  dev.td = 2450.25;
  dev.bottomX = 500100.5;
  dev.bottomY = 4123500.25;
  dev.wellType = QStringLiteral("DEV");
  dev.hasKb = dev.hasTd = dev.hasBottom = dev.hasWellType = true;
  WellHeadRow geo; // 只有经纬度：可缺的列写 -99999，井型缺了不留悬空的制表符
  geo.name = QStringLiteral("B 2");
  geo.x = 120.123456;
  geo.y = 30.654321;
  geo.geographic = true;
  const QVector<WellHeadRow> heads = {dev, geo};
  QCOMPARE(wellHeadTable(heads),
           QByteArray("A-1\t500000.1234\t4123456.789\t30.5\t2450.25\t500100.5\t4123500.25\tDEV\n"
                      "B 2\t120.123456\t30.654321\t-99999\t-99999\t-99999\t-99999\n"));

  StratigraphyRow layer;
  layer.well = QStringLiteral("A-1");
  layer.horizon = QStringLiteral("S3S");
  layer.topMd = 1250.12;
  layer.bottomMd = 1380.5;
  layer.hasTvd = true;
  layer.tvd = 1240.33;
  const QVector<StratigraphyRow> layers = {layer};
  const QByteArray tops = stratigraphyTable(layers);
  QVERIFY(tops.startsWith("#WellTops File From Paleo\r\n"));
  // 分层表按空白对齐、行内没有制表符——名字不能带空白（见 namesTheTablesCannotCarryAreRejected）靠的就是它。
  QVERIFY(!tops.contains('\t'));
  QCOMPARE(QString::fromUtf8(tops.split('\n').value(2)).trimmed()
               .split(QRegularExpression(QStringLiteral("\\s+"))).mid(0, 3),
           QStringList({"A-1", "S3S", "1250.120"})); // 深度由 WellTopsEdit::formatDepth 写，从 3 位小数起
  // 每层一条底界注释行：井、层、顶界 MD、顶界 TVD、底界 MD，和顶界的数据行对得上。
  const QByteArray prefix("# PaleoLayerInterval: ");
  int intervalLines = 0;
  for (const QByteArray &line : tops.split('\n')) {
    if (!line.startsWith(prefix)) continue;
    ++intervalLines;
    const QJsonObject interval = QJsonDocument::fromJson(line.mid(prefix.size())).object();
    QCOMPARE(interval.size(), 5);
    QCOMPARE(interval.value("well").toString(), QString("A-1"));
    QCOMPARE(interval.value("layer").toString(), QString("S3S"));
    QCOMPARE(interval.value("topMd").toDouble(), 1250.12);
    QCOMPARE(interval.value("topTvd").toDouble(), 1240.33);
    QCOMPARE(interval.value("baseMd").toDouble(), 1380.5);
  }
  QCOMPARE(intervalLines, 1);

  const QVector<SurveyStation> stations = {SurveyStation{0, 0, 0}, SurveyStation{1000.12, 12.3456789, 245.123456},
                                           SurveyStation{2450, 90, 180.5}};
  QCOMPARE(surveyTable(QStringLiteral("A 1"), stations),
           QByteArray("# Well : A 1\n0\t0\t0\n1000.12\t12.345679\t245.123456\n2450\t90\t180.5\n"));

  const QVector<TimeDepthRow> rows = {TimeDepthRow{0, 0, 0, 0, true, true},
                                      TimeDepthRow{100.1234, -1250.12, 1250.12, 1260.5, true, true},
                                      TimeDepthRow{2000.5, -2400, 0, 0, false, false}};
  QCOMPARE(timeDepthTable(QStringLiteral("A 1"), rows),
           QByteArray("# Well : A 1\n0\t0\t0\t0\n100.1234\t-1250.12\t1250.12\t1260.5\n"
                      "2000.5\t-2400\t-99999\t-99999\n"));
}

void TestVdbWellRecords::missingRequiredValuesAreRejected() {
  QVector<StratigraphyRow> rows;
  QStringList rejected;
  const QVector<VdbWireRecord> records = {
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 10), num("Bottom_MD", 20)}),
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3X"), num("Bottom_MD", 30)}), // 缺层顶 MD
      record({txt("Strata_Name", "S3X"), num("MD", 20), num("Bottom_MD", 30)}),           // 缺井名
      record({txt("Well_Name", "A-1"), num("MD", 20), num("Bottom_MD", 30)}),           // 缺层名
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3X"), num("MD", 20)})};     // 缺层底 MD
  QVERIFY(stratigraphyRows(records, &rows, &rejected));
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 2 条：缺 MD"), QStringLiteral("第 3 条：缺 Well_Name"),
                                  QStringLiteral("第 4 条：缺 Strata_Name"),
                                  QStringLiteral("第 5 条：缺 Bottom_MD")}));
  // 全部缺失：返回 false、行数组为空，rejected 里每条记录都有一个原因。
  rejected.clear();
  QVERIFY(!stratigraphyRows(records.mid(1), &rows, &rejected));
  QVERIFY(rows.isEmpty());
  QCOMPARE(rejected.size(), 4);

  // 井头、测斜、时深一样：必填值缺了整条拒收，不拿 0 顶替。
  QVector<WellHeadRow> heads;
  QVector<SurveyStation> stations;
  QVector<TimeDepthRow> tdRows;
  QVERIFY(!wellHeadRows({record({txt("Well_Name", "A-1")}), record({num("X", 1), num("Y", 2)})}, &heads,
                        &rejected));
  QVERIFY(heads.isEmpty());
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：缺可用的 X/Y 或 Longitude/Latitude"),
                                  QStringLiteral("第 2 条：缺 Well_Name")}));
  QVERIFY(!surveyRows({record({txt("Well_Name", "A-1"), num("MD", 1), num("AZIM", 2)}),
                      record({txt("Well_Name", "A-1"), num("MD", 1), num("INCL", 2)})},
                     &stations, &rejected));
  QVERIFY(stations.isEmpty());
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：缺 INCL"), QStringLiteral("第 2 条：缺 AZIM")}));
  QVERIFY(!timeDepthRows({record({txt("Well_Name", "A-1"), num("TVDSS", 1), num("TVD", 1)}),
                         record({txt("Well_Name", "A-1"), num("TWT", 1), num("MD", 1)})},
                        &tdRows, &rejected));
  QVERIFY(tdRows.isEmpty());
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：缺 TWT"), QStringLiteral("第 2 条：缺 TVDSS")}));
}

void TestVdbWellRecords::namesTheTablesCannotCarryAreRejected() {
  // 分层表按空白对齐、行内没有制表符，读回按空白切（见逗号按逗号切）；'#' 开头的行是注释。
  // 名字带上这些字符，读回的是另一组合法的值，或者整行丢，都不报错。所以不进表，原因写明哪个字段、什么毛病。
  QVector<StratigraphyRow> tops;
  QStringList rejected;
  const QVector<VdbWireRecord> strata = {
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 1250.12), num("Bottom_MD", 1380.5)}),
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "盒 8"), num("MD", 1250.12), num("Bottom_MD", 1380.5)}),
      record({txt("Well_Name", "A 1"), txt("Strata_Name", "S3S"), num("MD", 1250.12), num("Bottom_MD", 1380.5)}),
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "a,b"), num("MD", 1250.12), num("Bottom_MD", 1380.5)}),
      record({txt("Well_Name", "#A-1"), txt("Strata_Name", "S3S"), num("MD", 1250.12), num("Bottom_MD", 1380.5)}),
      record({txt("Well_Name", "A\t1"), txt("Strata_Name", "S3S"), num("MD", 1250.12), num("Bottom_MD", 1380.5)}),
      record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3\r\nS"), num("MD", 1250.12), num("Bottom_MD", 1380.5)})};
  QVERIFY(stratigraphyRows(strata, &tops, &rejected));
  QCOMPARE(tops.size(), 1);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 2 条：Strata_Name 含空白或逗号"),
                                  QStringLiteral("第 3 条：Well_Name 含空白或逗号"),
                                  QStringLiteral("第 4 条：Strata_Name 含空白或逗号"),
                                  QStringLiteral("第 5 条：Well_Name 以 # 开头"),
                                  QStringLiteral("第 6 条：Well_Name 含制表符"),
                                  QStringLiteral("第 7 条：Strata_Name 含换行")}));
  // 留下的那一条照常读回。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = writeDat(dir, "tops.dat", stratigraphyTable(tops));
  QCOMPARE(parseWellTopsText(readAll(path)).size(), 1);

  // 井头表按制表符分列：井名里的空格没事，制表符、换行、'#' 开头不行。
  QVector<WellHeadRow> heads;
  const QVector<VdbWireRecord> headRecords = {
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2)}),
      record({txt("Well_Name", "A\t1"), num("X", 1), num("Y", 2)}),
      record({txt("Well_Name", "A\n1"), num("X", 1), num("Y", 2)}),
      record({txt("Well_Name", "#A-1"), num("X", 1), num("Y", 2)}),
      record({txt("Well_Name", "\"A-1\""), num("X", 1), num("Y", 2)}),
      record({txt("Well_Name", "\"A-1"), num("X", 1), num("Y", 2)}),
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2), txt("Well_Path_Type", "DEV\tEVIL")}),
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2),
              txt("Well_Path_Type", "DEV\nEVIL\t1\t2\t3\t4\t5\t6\t8")}),
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2), txt("Well_Path_Type", "\"DEV")}),
      record({txt("Well_Name", "A 1"), num("X", 1), num("Y", 2)})};
  QVERIFY(wellHeadRows(headRecords, &heads, &rejected));
  QCOMPARE(heads.size(), 2);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 2 条：Well_Name 含制表符"),
                                  QStringLiteral("第 3 条：Well_Name 含换行"),
                                  QStringLiteral("第 4 条：Well_Name 以 # 开头"),
                                  QStringLiteral("第 5 条：Well_Name 以引号开头"),
                                  QStringLiteral("第 6 条：Well_Name 以引号开头"),
                                  QStringLiteral("第 7 条：Well_Path_Type 含制表符"),
                                  QStringLiteral("第 8 条：Well_Path_Type 含换行"),
                                  QStringLiteral("第 9 条：Well_Path_Type 以引号开头")}));
  QCOMPARE(heads[1].name, QString("A 1"));

  // 测斜、时深的井名写在“# Well :”行里（一个文件一口井，按井分组由编排做）：换行会把后半截变成数据行。
  QVector<SurveyStation> stations;
  QVERIFY(!surveyRows({record({txt("Well_Name", "A\n1"), num("MD", 1), num("INCL", 2), num("AZIM", 3)})},
                      &stations, &rejected));
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：Well_Name 含换行")}));
  QVector<TimeDepthRow> tdRows;
  QVERIFY(!timeDepthRows({record({txt("Well_Name", "A\r\n1"), num("TWT", 1), num("TVDSS", 2)})},
                         &tdRows, &rejected));
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：Well_Name 含换行")}));
}

void TestVdbWellRecords::invertedAndDuplicateLayersAreRejected() {
  // 顶底写反的层：writeWellLayerTable 不写不大于顶界的底界，读回只剩一个顶点——悄悄改了数，拒收。
  // 顶底相等的层（零厚度）读回同样只有顶点，但信息没少，照常进表。
  QVector<StratigraphyRow> rows;
  QStringList rejected;
  QVERIFY(stratigraphyRows(
      {record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 20), num("Bottom_MD", 15)}),
       record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3X"), num("MD", 20), num("Bottom_MD", 20)}),
       record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3Y"), num("MD", 20), num("Bottom_MD", 30)})},
      &rows, &rejected));
  QCOMPARE(rows.size(), 2);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：Bottom_MD 小于 MD")}));
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = writeDat(dir, "tops.dat", stratigraphyTable(rows));
  QCOMPARE(parseWellTopsText(readAll(path)).size(), 2);
  QString error;
  const QVector<WellTopRecord> bases = paleo::io::readWellTableBases(path, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QCOMPARE(bases.size(), 1); // 只有 S3Y 带回了底界
  QCOMPARE(bases[0].topName, QString("S3Y"));

  // 同一口井的同名层出现两次（多井筒、不同层位级别都会这样）：分层表按“井名 + 层名”配对顶底，
  // 两条底界都会挂到第一条顶界上。留第一条，后面的拒收并指明和哪一条重名。
  QVERIFY(stratigraphyRows(
      {record({txt("Well_Name", "A-1"), txt("Wellbore_Name", "B1"), txt("Strata_Name", "S3S"), num("MD", 10),
               num("Bottom_MD", 20)}),
       record({txt("Well_Name", "B2"), txt("Strata_Name", "S3S"), num("MD", 10), num("Bottom_MD", 20)}),
       record({txt("Well_Name", "A-1"), txt("Wellbore_Name", "B2"), txt("Strata_Name", "S3S"), num("MD", 10),
               num("Bottom_MD", 20)}),
       record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 12), num("Bottom_MD", 22)})},
      &rows, &rejected));
  QCOMPARE(rows.size(), 2);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 3 条：与第 1 条是同一口井的同名层"),
                                  QStringLiteral("第 4 条：与第 1 条是同一口井的同名层")}));
}

void TestVdbWellRecords::valuesThatWouldReadBackAsNullAreRejected() {
  // Paleo 井文本的缺值哨兵是 -99999、-999.25、-9999、-999（domain/wellnumeric.h）。必填的数按实际输出精度
  // 处理后正好是其中一个（海拔垂深 -999、局部网格坐标 -9999 都是会出现的真值），读回就成了缺失：
  // 拒收并写明，不悄悄少一列。
  QVector<TimeDepthRow> tdRows;
  QVector<WellHeadRow> heads;
  QStringList rejected;
  QVERIFY(timeDepthRows({record({txt("Well_Name", "A-1"), num("TWT", 100), num("TVDSS", -999)}),
                        record({txt("Well_Name", "A-1"), num("TWT", 100), num("TVDSS", -998.996)}), // 保留 2 位后是 -999
                        record({txt("Well_Name", "A-1"), num("TWT", 100), num("TVDSS", -999.5)})},
                       &tdRows, &rejected));
  QCOMPARE(tdRows.size(), 1);
  QCOMPARE(tdRows[0].tvdss, -999.5);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：TVDSS = -999 是缺值约定"),
                                  QStringLiteral("第 2 条：TVDSS = -999 是缺值约定")}));
  // 坐标一样：等于哨兵的坐标读回是缺失，和没给一样，走“没有可用的坐标”拒收。
  QVERIFY(!wellHeadRows({record({txt("Well_Name", "A-1"), num("X", 1200), num("Y", -999)})}, &heads, &rejected));
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：缺可用的 X/Y 或 Longitude/Latitude")}));

  // 分层表的 MD 由 WellTopsEdit::formatDepth 写 3..9 位精确值，不按目录的 2 位舍入：
  // -998.996 实际写 -998.996，不能误当成 -999 拒收；精确的 -999 才是缺值。
  QVector<StratigraphyRow> layers;
  QVERIFY(stratigraphyRows(
      {record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", -1000), num("Bottom_MD", -998.996)}),
       record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3X"), num("MD", -999), num("Bottom_MD", -998)})},
      &layers, &rejected));
  QCOMPARE(layers.size(), 1);
  QCOMPARE(layers[0].topMd, -1000.0);
  QCOMPARE(layers[0].bottomMd, -998.996);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 2 条：MD = -999 是缺值约定")}));
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = writeDat(dir, "tops.dat", stratigraphyTable(layers));
  const QVector<WellTopRecord> tops = parseWellTopsText(readAll(path));
  QCOMPARE(tops.size(), 1);
  QCOMPARE(tops[0].md, -1000.0);
  QString error;
  const QVector<WellTopRecord> bases = paleo::io::readWellTableBases(path, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QCOMPARE(bases.size(), 1);
  QCOMPARE(bases[0].md, -998.996);

  // 可选数值写成哨兵也会读回缺失：明确置空，不留下 has*=true 的假值。
  QVERIFY(wellHeadRows({record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2), num("KB", -999),
                               num("Drilled_MD", -9999), num("Bottom_X", -999), num("Bottom_Y", -999.25)})},
                       &heads, &rejected));
  QCOMPARE(rejected, QStringList());
  QVERIFY(!heads[0].hasKb && !heads[0].hasTd && !heads[0].hasBottom);
  QVERIFY(stratigraphyRows({record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 10),
                                   num("Bottom_MD", 20), num("TOP_TVD", -999), num("Reflex_Duration", -9999)})},
                          &layers, &rejected));
  QCOMPARE(rejected, QStringList());
  QVERIFY(!layers[0].hasTvd && !layers[0].hasTime);
  QVERIFY(timeDepthRows({record({txt("Well_Name", "A-1"), num("TWT", 100), num("TVDSS", -1200),
                                num("TVD", -999), num("MD", -9999)})},
                       &tdRows, &rejected));
  QCOMPARE(rejected, QStringList());
  QVERIFY(!tdRows[0].hasTvd && !tdRows[0].hasMd);
}

void TestVdbWellRecords::nullTokensAreDropped() {
  // 可选字段给 JSON null：当缺失处理——标志位为 false，表里写缺值约定 -99999，不写成 0 或空串。
  QVector<WellHeadRow> heads;
  QStringList rejected;
  QVERIFY(wellHeadRows({record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2), nil("KB"),
                               nil("Drilled_MD"), nil("Bottom_X"), nil("Bottom_Y"), nil("Well_Path_Type")})},
                       &heads, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(heads.size(), 1);
  QVERIFY(!heads[0].hasKb && !heads[0].hasTd && !heads[0].hasBottom && !heads[0].hasWellType);
  // 井型缺了不留行尾的悬空制表符：7 列，读回井型为空。
  QCOMPARE(tokens(wellHeadTable(heads), 0),
           QStringList({"A-1", "1", "2", "-99999", "-99999", "-99999", "-99999"}));

  QVector<StratigraphyRow> tops;
  QVERIFY(stratigraphyRows({record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), num("MD", 10),
                                   num("Bottom_MD", 20), nil("TOP_TVD"), nil("True_Vertical_Depth"),
                                   nil("Reflex_Duration")})},
                           &tops, &rejected));
  QVERIFY(!tops[0].hasTvd && !tops[0].hasTime);

  QVector<TimeDepthRow> tdRows;
  QVERIFY(timeDepthRows({record({txt("Well_Name", "A-1"), num("TWT", 1), num("TVDSS", 2), nil("TVD"),
                                nil("MD")})},
                        &tdRows, &rejected));
  QCOMPARE(tokens(timeDepthTable(QStringLiteral("A-1"), tdRows), 1), QStringList({"1", "2", "-99999", "-99999"}));

  // 类型不符（数字字段给字符串、文本字段给数字）同样当缺失：落在必填项上就是拒收。
  // 每次调用只收本次的原因：进去先把输出清空。
  QVERIFY(!stratigraphyRows({record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), txt("MD", "not-a-number"),
                                     num("Bottom_MD", 20)})},
                            &tops, &rejected));
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：缺 MD")}));
  QVERIFY(!wellHeadRows({record({num("Well_Name", 123), num("X", 1), num("Y", 2)})}, &heads, &rejected));
  QCOMPARE(rejected, QStringList({QStringLiteral("第 1 条：缺 Well_Name")}));
}

void TestVdbWellRecords::numbersUseTheCataloguePrecision() {
  // 深度 2 位、经纬 6 位、角度 6 位（字段目录）：定点输出后去掉末尾的 0，整数不带小数点。
  QCOMPARE(formatNumber(1234.5678, 2), QStringLiteral("1234.57"));
  QCOMPARE(formatNumber(12.5, 2), QStringLiteral("12.5"));
  QCOMPARE(formatNumber(2450, 2), QStringLiteral("2450"));
  QCOMPARE(formatNumber(100.1, 2), QStringLiteral("100.1"));
  QCOMPARE(formatNumber(120.1234567, 6), QStringLiteral("120.123457"));
  QCOMPARE(formatNumber(30.1, 6), QStringLiteral("30.1"));
  QCOMPARE(formatNumber(12.3456789, 6), QStringLiteral("12.345679"));
  QCOMPARE(formatNumber(-0.001, 2), QStringLiteral("0"));
  // 不限位数：取最短精确表示（复用线格式值的写法），不按目录取整。
  QCOMPARE(formatNumber(1234.5678, -1), QStringLiteral("1234.5678"));
  QCOMPARE(formatNumber(1000, -1), QStringLiteral("1000"));
  QCOMPARE(formatNumber(0.1 + 0.2, -1), QStringLiteral("0.30000000000000004"));

  // 表里的每一列按各自的目录精度落笔；真正的 0 是值，不当缺失。
  QVector<WellHeadRow> heads;
  QVector<SurveyStation> stations;
  QVector<TimeDepthRow> tdRows;
  QStringList rejected;
  QVERIFY(wellHeadRows({record({txt("Well_Name", "A-1"), num("Longitude", 120.1234567),
                               num("Latitude", -30.0000001), num("KB", 30.126), num("Drilled_MD", 2450.126),
                               num("Bottom_X", 500100.567), num("Bottom_Y", 0)})},
                       &heads, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(tokens(wellHeadTable(heads), 0),
           QStringList({"A-1", "120.123457", "-30", "30.13", "2450.13", "500100.57", "0"}));
  QVERIFY(surveyRows({record({txt("Well_Name", "A-1"), num("MD", 1000.126), num("INCL", 12.3456789),
                             num("AZIM", 0.0000001)})},
                     &stations, &rejected));
  const QByteArray survey = surveyTable(QStringLiteral("A-1"), stations);
  QCOMPARE(QString::fromUtf8(survey.left(survey.indexOf('\n'))), QStringLiteral("# Well : A-1"));
  QCOMPARE(tokens(survey, 1), QStringList({"1000.13", "12.345679", "0"}));
  QVERIFY(timeDepthRows({record({txt("Well_Name", "A-1"), num("TWT", 100.12345), num("TVDSS", -1250.126),
                                num("TVD", 1250.126), num("MD", 1260)})},
                        &tdRows, &rejected));
  QCOMPARE(tokens(timeDepthTable(QStringLiteral("A-1"), tdRows), 1),
           QStringList({"100.1235", "-1250.13", "1250.13", "1260"}));
}

// ---- 上传方向（PR-D Task 1）----

namespace {
using LonLat = QPair<double, double>;
LonLat lonLat(double lon, double lat) { return {lon, lat}; }
const LonLat noLonLat(qQNaN(), qQNaN());

const VdbWireValue *field(const VdbWireRecord &record, const char *wireCode) {
  return record.value(QString::fromLatin1(wireCode));
}
double number(const VdbWireRecord &record, const char *wireCode) {
  const auto *value = field(record, wireCode);
  return value && value->kind == VdbWireValue::Kind::Number ? value->number : qQNaN();
}
QString text(const VdbWireRecord &record, const char *wireCode) {
  const auto *value = field(record, wireCode);
  return value && value->kind == VdbWireValue::Kind::String ? value->text : QString();
}

WellHeadRow head(const char *name) {
  WellHeadRow row;
  row.name = QString::fromUtf8(name);
  row.x = 500000.1234;
  row.y = 4123456.789;
  return row;
}
StratigraphyRow layer(const char *well, const char *horizon, double topMd) {
  StratigraphyRow row;
  row.well = QString::fromUtf8(well);
  row.wellbore = row.well; // 井筒名由编排预填（井名），适配器只管它有没有
  row.horizon = QString::fromUtf8(horizon);
  row.topMd = topMd;
  row.bottomMd = qQNaN();
  return row;
}
SurveyStation station(double md, double incl, double azim) { return {md, incl, azim}; }
TimeDepthRow sample(double twt, double tvdss, double tvd, double md) {
  TimeDepthRow row;
  row.twtMs = twt;
  row.tvdss = tvdss;
  row.hasTvd = std::isfinite(tvd);
  row.tvd = tvd;
  row.hasMd = std::isfinite(md);
  row.md = md;
  return row;
}

// 四类数据集各一份能过编解码器的样本（必填齐全）。
QVector<VdbWireRecord> uploadSample(const char *code, QStringList *missing) {
  const QString crs = QStringLiteral("EPSG:32650");
  if (QString::fromLatin1(code) == QLatin1String("VDB_1")) {
    WellHeadRow row = head("A-1");
    row.hasKb = true; row.kb = 30.5;
    row.hasTd = true; row.td = 2450.25;
    return wellHeadRecords({row}, crs, {lonLat(120.123456, 30.654321)}, missing);
  }
  if (QString::fromLatin1(code) == QLatin1String("VDB_3")) {
    QVector<StratigraphyRow> rows{layer("A-1", "S1", 100.5), layer("A-1", "S2", 200.25)};
    prefillBottomMd(&rows);
    rows[1].bottomMd = 260;
    rows[0].hasTvd = true; rows[0].tvd = 99.5;
    return stratigraphyRecords(rows, {{"A-1", lonLat(120.123456, 30.654321)}}, missing);
  }
  if (QString::fromLatin1(code) == QLatin1String("VDB_4"))
    return surveyRecords(QStringLiteral("A-1"), QStringLiteral("A-1"),
                         {station(0, 0.5, 20.123456), station(100.13, 12.3456789, 40)}, missing);
  if (QString::fromLatin1(code) == QLatin1String("VDB_16"))
    return timeDepthRecords(QStringLiteral("A-1"), QStringLiteral("A-1"),
                            {sample(100.123456, -1250.126, 1250.126, 1260), sample(200, -1300.5, qQNaN(), 1310)},
                            missing);
  return {};
}
} // namespace

void TestVdbWellRecords::wellHeadRecordsCarryRequiredFields() {
  WellHeadRow full = head("A-1");
  full.hasKb = true; full.kb = 30.126;
  full.hasTd = true; full.td = 2450.25;
  full.hasBottom = true; full.bottomX = 500100.567; full.bottomY = 4123500.25;
  full.hasWellType = true; full.wellType = "DEV";
  WellHeadRow bare = head("B 2"); // 只有必填项
  WellHeadRow geographic = head("GEO"); // 行上的 X/Y 是经纬度：没有投影坐标可写
  geographic.geographic = true;
  WellHeadRow declared = head("OWN"); // 行自己声明了坐标系
  declared.coordinateSystem = "EPSG:4326";
  QStringList missing;
  const auto records = wellHeadRecords({full, bare, geographic, declared}, QStringLiteral("EPSG:32650"),
                                       {lonLat(120.1234567, 30.6543214), lonLat(121, 31), lonLat(122, 32),
                                        lonLat(123, 33)}, &missing);
  QCOMPARE(missing, QStringList());
  QCOMPARE(records.size(), 4);
  QCOMPARE(text(records[0], "Well_Name"), QString("A-1"));
  QCOMPARE(number(records[0], "Longitude"), 120.123457); // 经纬 6 位
  QCOMPARE(number(records[0], "Latitude"), 30.654321);
  QCOMPARE(number(records[0], "X"), 500000.1234); // 投影 X/Y 4 位
  QCOMPARE(number(records[0], "Y"), 4123456.789);
  QCOMPARE(number(records[0], "KB"), 30.13); // 深度 2 位
  QCOMPARE(number(records[0], "Drilled_MD"), 2450.25);
  QCOMPARE(number(records[0], "Bottom_X"), 500100.57);
  QCOMPARE(number(records[0], "Bottom_Y"), 4123500.25);
  QCOMPARE(text(records[0], "Well_Path_Type"), QString("DEV"));
  QCOMPARE(text(records[0], "Horizontal_coordinate_system"), QString("EPSG:32650"));
  QCOMPARE(text(records[0], "Coord_Units"), QString("m"));
  // 可选项没有就不写：不留 null 占位（必填检查把 null 当缺失，可选项的 null 没有意义）
  for (const char *code : {"KB", "Drilled_MD", "Bottom_X", "Bottom_Y", "Well_Path_Type"})
    QVERIFY2(!field(records[1], code), code);
  QCOMPARE(records[1].fields.size(), 7); // 井名、经纬度、X/Y、坐标系、单位
  QVERIFY(!field(records[2], "X"));
  QVERIFY(!field(records[2], "Y"));
  QVERIFY(!field(records[2], "Coord_Units"));
  QVERIFY(!field(records[2], "Horizontal_coordinate_system"));
  QCOMPARE(number(records[2], "Longitude"), 122.0);
  QCOMPARE(text(records[3], "Horizontal_coordinate_system"), QString("EPSG:4326"));
  // 真正的 0 是值，不当缺失
  WellHeadRow zero = head("ZERO");
  zero.x = 0;
  zero.y = 0;
  zero.hasKb = true; zero.kb = 0;
  const auto zeros = wellHeadRecords({zero}, QStringLiteral("EPSG:32650"), {lonLat(0, 0)}, &missing);
  QCOMPARE(zeros.size(), 1);
  QCOMPARE(number(zeros[0], "X"), 0.0);
  QCOMPARE(number(zeros[0], "KB"), 0.0);
  QCOMPARE(number(zeros[0], "Longitude"), 0.0);
}

void TestVdbWellRecords::wellHeadWithoutCoordinatesIsRefused() {
  WellHeadRow first = head("A-1");
  WellHeadRow second = head("B 2");
  WellHeadRow third = head("C 3");
  QStringList missing;
  // 第二口井没有经纬度，第三口井根本没给：都不生成记录，原因写明是哪一口
  const auto records = wellHeadRecords({first, second, third}, QStringLiteral("EPSG:32650"),
                                       {lonLat(120, 30), noLonLat}, &missing);
  QCOMPARE(records.size(), 1);
  QCOMPARE(text(records[0], "Well_Name"), QString("A-1"));
  QCOMPARE(missing, QStringList({QStringLiteral("第 2 口井：缺经纬度"), QStringLiteral("第 3 口井：缺经纬度")}));
  // 投影坐标没有坐标系可写：同样拒收（写出去的 X/Y 没有单位基准）
  missing.clear();
  QCOMPARE(wellHeadRecords({first}, QString(), {lonLat(120, 30)}, &missing).size(), 0);
  QCOMPARE(missing, QStringList{QStringLiteral("第 1 口井：缺 Horizontal_coordinate_system")});
  // 井位本身没有坐标、井名为空
  WellHeadRow noPosition = head("D 4");
  noPosition.x = qQNaN();
  WellHeadRow unnamed = head("  ");
  missing.clear();
  QCOMPARE(wellHeadRecords({noPosition, unnamed}, QStringLiteral("EPSG:32650"),
                           {lonLat(120, 30), lonLat(120, 30)}, &missing).size(), 0);
  QCOMPARE(missing, QStringList({QStringLiteral("第 1 口井：缺井位坐标"), QStringLiteral("第 2 口井：缺井名")}));
  // 每次调用先清空：上一次的原因不带进来
  QCOMPARE(wellHeadRecords({first}, QStringLiteral("EPSG:32650"), {lonLat(120, 30)}, &missing).size(), 1);
  QCOMPARE(missing, QStringList());
}

void TestVdbWellRecords::stratigraphyRecordsPrefillBottomAndLevel() {
  // 两层的层底都没给：第一层取其下最近一个层顶，最后一层没有可取的层底
  QVector<StratigraphyRow> rows{layer("A-1", "S1", 100.5), layer("A-1", "S2", 200.25)};
  QVERIFY(!prefillBottomMd(&rows));
  QCOMPARE(rows[0].bottomMd, 200.25);
  QVERIFY(std::isnan(rows[1].bottomMd));
  // 显式层底不动；乱序给的层按深度找“其下”；多口井各算各的；同一深度不算“其下”
  rows = {layer("A-1", "S3", 300), layer("B 2", "T1", 10), layer("A-1", "S1", 100),
          layer("A-1", "S2", 200), layer("B 2", "T1b", 10)};
  rows[0].bottomMd = 350;
  QVERIFY(!prefillBottomMd(&rows));
  QCOMPARE(rows[0].bottomMd, 350.0);
  QCOMPARE(rows[2].bottomMd, 200.0);
  QCOMPARE(rows[3].bottomMd, 300.0);
  QVERIFY(std::isnan(rows[1].bottomMd));
  QVERIFY(std::isnan(rows[4].bottomMd));
  rows[1].bottomMd = 15;
  rows[4].bottomMd = 15;
  QVERIFY(prefillBottomMd(&rows));
  QVERIFY(!prefillBottomMd(nullptr));

  // 适配器：最后一层没有层底，不生成记录；级别没给时预填“组”
  rows = {layer("A-1", "S1", 100.5), layer("A-1", "S2", 200.25)};
  rows[0].level = "";
  rows[1].level = "段";
  prefillBottomMd(&rows);
  QStringList missing;
  const auto records = stratigraphyRecords(rows, {{"A-1", lonLat(120.1234567, 30)}}, &missing);
  QCOMPARE(records.size(), 1);
  QCOMPARE(missing, QStringList{QStringLiteral("第 2 层：缺层底 MD")});
  QCOMPARE(text(records[0], "Well_Name"), QString("A-1"));
  QCOMPARE(text(records[0], "Wellbore_Name"), QString("A-1"));
  QCOMPARE(text(records[0], "Strata_Name"), QString("S1"));
  QCOMPARE(text(records[0], "STRATA_LEVEL"), QString("组"));
  QCOMPARE(number(records[0], "MD"), 100.5);
  QCOMPARE(number(records[0], "Bottom_MD"), 200.25);
  QCOMPARE(number(records[0], "Longitude"), 120.123457);
  QVERIFY(!field(records[0], "TOP_TVD")); // 没给的垂深、时间不写
  QVERIFY(!field(records[0], "Reflex_Duration"));

  // 级别不在 界、系、统、组、段、亚段 之内：拒收（编解码器同样会拒，“层”不行）
  rows = {layer("A-1", "S1", 100)};
  rows[0].bottomMd = 200;
  rows[0].level = "层";
  QCOMPARE(stratigraphyRecords(rows, {{"A-1", lonLat(120, 30)}}, &missing).size(), 0);
  QCOMPARE(missing, QStringList{QStringLiteral("第 1 层：STRATA_LEVEL 只能是 界、系、统、组、段、亚段")});
  // 层顶、层名、井筒名、经纬度：缺一个都不生成
  rows = {layer("A-1", "S1", qQNaN()), layer("", "S2", 10), layer("A-1", " ", 10), layer("A-1", "S4", 10),
          layer("B 2", "T1", 10), layer("C 3", "U1", 10)};
  for (auto &row : rows) row.bottomMd = row.topMd + 50;
  rows[3].wellbore = " ";
  missing.clear();
  QCOMPARE(stratigraphyRecords(rows, {{"A-1", lonLat(120, 30)}, {"B 2", noLonLat}}, &missing).size(), 0);
  QCOMPARE(missing, QStringList({QStringLiteral("第 1 层：缺层顶 MD"), QStringLiteral("第 2 层：缺井名"),
                                 QStringLiteral("第 3 层：缺层名"), QStringLiteral("第 4 层：缺井筒名"),
                                 QStringLiteral("第 5 层：缺经纬度"), QStringLiteral("第 6 层：缺经纬度")}));
  // 层底比层顶浅：拒收（预填不会造成这种情形，手填会）
  rows = {layer("A-1", "S1", 100)};
  rows[0].bottomMd = 90;
  QCOMPARE(stratigraphyRecords(rows, {{"A-1", lonLat(120, 30)}}, &missing).size(), 0);
  QCOMPARE(missing, QStringList{QStringLiteral("第 1 层：层底 MD 小于层顶 MD")});
}

void TestVdbWellRecords::surveyRecordsDropIncompleteStations() {
  QStringList missing;
  const auto records = surveyRecords(QStringLiteral("A-1"), QStringLiteral("A-1"),
                                     {station(0, 0.5, 20.1234567), station(100, qQNaN(), 30),
                                      station(qQNaN(), 1, 2), station(200.25, 12.3456789, qQNaN()),
                                      station(300, 1, 2)}, &missing);
  QCOMPARE(records.size(), 2);
  QCOMPARE(missing, QStringList({QStringLiteral("第 2 站：缺 INCL"), QStringLiteral("第 3 站：缺 MD"),
                                 QStringLiteral("第 4 站：缺 AZIM")}));
  QCOMPARE(records[0].fields.size(), 5); // 井名、井筒名、MD、INCL、AZIM
  QCOMPARE(text(records[0], "Well_Name"), QString("A-1"));
  QCOMPARE(text(records[0], "Wellbore_Name"), QString("A-1"));
  QCOMPARE(number(records[0], "MD"), 0.0);
  QCOMPARE(number(records[0], "INCL"), 0.5);
  QCOMPARE(number(records[0], "AZIM"), 20.123457); // 角度 6 位
  QCOMPARE(number(records[1], "MD"), 300.0);
  // 井筒名是 VDB_4 的必填：没给就一条都写不出去
  missing.clear();
  QCOMPARE(surveyRecords(QStringLiteral("A-1"), QString(), {station(0, 0, 0)}, &missing).size(), 0);
  QCOMPARE(missing, QStringList{QStringLiteral("第 1 站：缺井筒名")});
  missing.clear();
  QCOMPARE(surveyRecords(QString(), QStringLiteral("A-1"), {station(0, 0, 0)}, &missing).size(), 0);
  QCOMPARE(missing, QStringList{QStringLiteral("第 1 站：缺井名")});
}

void TestVdbWellRecords::timeDepthRecordsDropIncompleteRows() {
  const TimeDepthRow good = sample(100.123456, -1250.126, 1250.126, 1260);
  TimeDepthRow noTvdss = good;
  noTvdss.tvdss = qQNaN();
  TimeDepthRow noTwt = good;
  noTwt.twtMs = qQNaN();
  TimeDepthRow noMd = good;
  noMd.hasMd = false;
  QStringList missing;
  const auto records = timeDepthRecords(QStringLiteral("A-1"), QString(""),
                                        {good, noTvdss, noTwt, noMd}, &missing);
  QCOMPARE(records.size(), 1);
  QCOMPARE(missing, QStringList({QStringLiteral("第 2 行：缺 TVDSS"), QStringLiteral("第 3 行：缺 TWT"),
                                 QStringLiteral("第 4 行：缺 MD")}));
  QCOMPARE(text(records[0], "Well_Name"), QString("A-1"));
  QVERIFY(!field(records[0], "Wellbore_Name")); // VDB_16 的井筒名可省
  QCOMPARE(number(records[0], "TWT"), 100.1235); // TWT 4 位
  QCOMPARE(number(records[0], "TVDSS"), -1250.13); // 深度 2 位
  QCOMPARE(number(records[0], "TVD"), 1250.13);
  QCOMPARE(number(records[0], "MD"), 1260.0);
  QCOMPARE(records[0].fields.size(), 5);
  // 垂深没给就不写；井筒名给了才写
  TimeDepthRow noTvd = good;
  noTvd.hasTvd = false;
  const auto withBore = timeDepthRecords(QStringLiteral("A-1"), QStringLiteral("A-1"), {noTvd}, &missing);
  QCOMPARE(missing, QStringList());
  QCOMPARE(withBore.size(), 1);
  QVERIFY(!field(withBore[0], "TVD"));
  QCOMPARE(text(withBore[0], "Wellbore_Name"), QString("A-1"));
  missing.clear();
  QCOMPARE(timeDepthRecords(QString(), QString(), {good}, &missing).size(), 0);
  QCOMPARE(missing, QStringList{QStringLiteral("第 1 行：缺井名")});
}

void TestVdbWellRecords::recordsRoundTripThroughTheCodec() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QStringList missing;
  for (const char *code : {"VDB_1", "VDB_3", "VDB_4", "VDB_16"}) {
    const auto records = uploadSample(code, &missing);
    QVERIFY2(missing.isEmpty(), qPrintable(missing.join(QStringLiteral("; "))));
    QVERIFY(!records.isEmpty());
    const QString path = dir.filePath(QString::fromLatin1(code) + ".json");
    QString error;
    QVERIFY2(encodeGatewayForTest(QString::fromLatin1(code), records, path, &error),
             qPrintable(QString::fromLatin1(code) + QStringLiteral(": ") + error));
    QVector<VdbWireRecord> back;
    QVERIFY2(decodeGatewayForTest(QString::fromLatin1(code), path, &back, &error), qPrintable(error));
    QCOMPARE(back.size(), records.size());
    for (int i = 0; i < records.size(); ++i) {
      // 适配器写出去的每个字段读回来逐一相等。编解码器自己补的字段（VDB_1 的 Wellbore_Name、
      // VDB_3 的 Measure_Thickness）不在比较之列。
      for (const auto &written : records.at(i).fields) {
        const auto *value = back.at(i).value(written.first);
        QVERIFY2(value, qPrintable(written.first));
        QCOMPARE(value->toJson(), written.second.toJson());
      }
    }
  }
  // 适配器放过去的都写得出去；它拒掉的原因和编解码器拒的理由对得上：层底没补的记录，编解码器
  // 拒于 VdbMissingField，级别写“层”拒于 VdbFieldEnum。
  QVector<StratigraphyRow> rows{layer("A-1", "S1", 100)};
  prefillBottomMd(&rows);
  QCOMPARE(stratigraphyRecords(rows, {{"A-1", lonLat(120, 30)}}, &missing).size(), 0);
  QVERIFY(missing.first().contains(QStringLiteral("缺层底 MD")));
  VdbWireRecord naked;
  naked.set(QStringLiteral("Well_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  naked.set(QStringLiteral("Wellbore_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  naked.set(QStringLiteral("Strata_Name"), VdbWireValue::fromString(QStringLiteral("S1")));
  naked.set(QStringLiteral("STRATA_LEVEL"), VdbWireValue::fromString(QStringLiteral("组")));
  naked.set(QStringLiteral("MD"), VdbWireValue::fromNumber(100));
  QString error;
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_3"), {naked},
                                          dir.filePath(QStringLiteral("naked.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbMissingField: Bottom_MD")), qPrintable(error));
  naked.set(QStringLiteral("Bottom_MD"), VdbWireValue::fromNumber(200));
  naked.set(QStringLiteral("Longitude"), VdbWireValue::fromNumber(120));
  naked.set(QStringLiteral("Latitude"), VdbWireValue::fromNumber(30));
  naked.set(QStringLiteral("STRATA_LEVEL"), VdbWireValue::fromString(QStringLiteral("层")));
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_3"), {naked},
                                          dir.filePath(QStringLiteral("level.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbFieldEnum: STRATA_LEVEL")), qPrintable(error));
  // 超出小数位的值编解码器也拒：适配器取整正是为了这个
  naked.set(QStringLiteral("STRATA_LEVEL"), VdbWireValue::fromString(QStringLiteral("组")));
  naked.set(QStringLiteral("Bottom_MD"), VdbWireValue::fromNumber(200.126));
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_3"), {naked},
                                          dir.filePath(QStringLiteral("precision.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbFieldPrecision: Bottom_MD")), qPrintable(error));
  // 目标文件已存在：编解码器不覆盖，适配器的调用方要先清掉旧文件
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_4"),
                                          uploadSample("VDB_4", &missing),
                                          dir.filePath(QStringLiteral("VDB_4.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbOutputPublishFailed")), qPrintable(error));
}

void TestVdbWellRecords::uploadOutputIsDeterministic() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto encodeTo = [&](const QString &name, const char *code) {
    QStringList missing;
    const auto records = uploadSample(code, &missing);
    QString error;
    const QString path = dir.filePath(name);
    if (missing.isEmpty() && !records.isEmpty() &&
        encodeGatewayForTest(QString::fromLatin1(code), records, path, &error))
      return readAll(path);
    return QByteArray();
  };
  for (const char *code : {"VDB_1", "VDB_3", "VDB_4", "VDB_16"}) {
    const QByteArray first = encodeTo(QStringLiteral("first.json"), code);
    QVERIFY2(!first.isEmpty(), code);
    QFile::remove(dir.filePath(QStringLiteral("first.json")));
    QCOMPARE(encodeTo(QStringLiteral("second.json"), code), first);
    QFile::remove(dir.filePath(QStringLiteral("second.json")));
  }
}

void TestVdbWellRecords::wellHeadRowsAcceptNumericCoordinateStrings() {
  // 实测 VDB V2.8（VDB_1）可能将 X/Y 以 JSON 字符串回传（如 "303512.5"）。
  const QVector<VdbWireRecord> records = {
      record({txt("Well_Name", "HZ19-1-1A"), txt("X", "303512.5"), txt("Y", "2361325.3"),
              num("KB", 22.0), num("Drilled_MD", 4452.1)}),
      record({txt("Well_Name", "BAD-TEXT"), txt("X", "abc"), txt("Y", "2361325.3")}),
      record({txt("Well_Name", "BAD-NULL"), txt("X", "-99999"), txt("Y", "2361325.3")}),
      record({txt("Well_Name", "BAD-NAN"), txt("X", "NaN"), txt("Y", "2361325.3")}),
      record({txt("Well_Name", "BAD-EMPTY"), txt("X", "   "), txt("Y", "2361325.3")})};
  QVector<WellHeadRow> rows;
  QStringList rejected;
  QVERIFY(wellHeadRows(records, &rows, &rejected));
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows[0].name, QStringLiteral("HZ19-1-1A"));
  QVERIFY(!rows[0].geographic);
  QVERIFY(std::abs(rows[0].x - 303512.5) < 1e-6);
  QVERIFY(std::abs(rows[0].y - 2361325.3) < 1e-6);
  QCOMPARE(rejected.size(), 4);
}

void TestVdbWellRecords::v28NumericStringsAcceptedAcrossWellDatasets() {
  QStringList rejected;

  // 井头：Bottom_X/Bottom_Y 与 KB/Drilled_MD 兼容十进制字符串。Bottom_X/Y 的哨兵判定按写出精度
  //（kDepthDecimals=2）：-999.004 按 2 位写出就是 "-999"，读回必被归空，所以在读取侧就当缺失，
  // 不留下 hasBottom=true 的假值（#1647）。
  QVector<WellHeadRow> heads;
  QVERIFY(wellHeadRows({record({txt("Well_Name", "HZ19-1-1A"), txt("X", "303512.5"), txt("Y", "2361325.3"),
                                txt("KB", "22.5"), txt("Drilled_MD", "4452.1"),
                                txt("Bottom_X", "-999.004"), txt("Bottom_Y", "2361400.125")})},
                       &heads, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(heads.size(), 1);
  QVERIFY(heads[0].hasKb && std::abs(heads[0].kb - 22.5) < 1e-6);
  QVERIFY(heads[0].hasTd && std::abs(heads[0].td - 4452.1) < 1e-6);
  QVERIFY(!heads[0].hasBottom);
  // 能在 2 位精度内忠实表示的井底坐标正常接受。
  QVERIFY(wellHeadRows({record({txt("Well_Name", "HZ19-1-2A"), txt("X", "303512.5"), txt("Y", "2361325.3"),
                                txt("Bottom_X", "303600.25"), txt("Bottom_Y", "2361400.5")})},
                       &heads, &rejected));
  QVERIFY(heads[0].hasBottom);
  QVERIFY(std::abs(heads[0].bottomX - 303600.25) < 1e-6);
  QVERIFY(std::abs(heads[0].bottomY - 2361400.5) < 1e-6);

  // 分层：MD/Bottom_MD/TOP_TVD/Reflex_Duration 兼容十进制字符串。
  QVector<StratigraphyRow> tops;
  QVERIFY(stratigraphyRows({record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"),
                                    txt("MD", "1000.5"), txt("Bottom_MD", "1050.25"),
                                    txt("TOP_TVD", "980.1"), txt("Reflex_Duration", "620.5")})},
                           &tops, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(tops.size(), 1);
  QVERIFY(std::abs(tops[0].topMd - 1000.5) < 1e-6);
  QVERIFY(std::abs(tops[0].bottomMd - 1050.25) < 1e-6);
  QVERIFY(tops[0].hasTvd && std::abs(tops[0].tvd - 980.1) < 1e-6);
  QVERIFY(tops[0].hasTime && std::abs(tops[0].timeMs - 620.5) < 1e-6);

  // 测斜：MD/INCL/AZIM 兼容十进制字符串。
  QVector<SurveyStation> stations;
  QVERIFY(surveyRows({record({txt("Well_Name", "A-1"), txt("MD", "1500.25"),
                              txt("INCL", "12.345"), txt("AZIM", "210.5")})},
                     &stations, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(stations.size(), 1);
  QVERIFY(std::abs(stations[0].md - 1500.25) < 1e-6);
  QVERIFY(std::abs(stations[0].incl - 12.345) < 1e-6);
  QVERIFY(std::abs(stations[0].azim - 210.5) < 1e-6);

  // 时深：TWT/TVDSS/TVD/MD 兼容十进制字符串。
  QVector<TimeDepthRow> tdRows;
  QVERIFY(timeDepthRows({record({txt("Well_Name", "A-1"), txt("TWT", "512.25"),
                                 txt("TVDSS", "-1100.5"), txt("TVD", "1120.5"), txt("MD", "1130.0")})},
                        &tdRows, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(tdRows.size(), 1);
  QVERIFY(std::abs(tdRows[0].twtMs - 512.25) < 1e-6);
  QVERIFY(std::abs(tdRows[0].tvdss - (-1100.5)) < 1e-6);
  QVERIFY(tdRows[0].hasTvd && std::abs(tdRows[0].tvd - 1120.5) < 1e-6);
  QVERIFY(tdRows[0].hasMd && std::abs(tdRows[0].md - 1130.0) < 1e-6);
}

void TestVdbWellRecords::wellHeadBottomCoordinatesSurviveRoundTrip() {
  // #1647：读取侧哨兵判定精度必须与写出精度一致。往返尺子：
  // wellHeadRows → wellHeadTable → parseWellHeadText（导入链实际使用的解析器）。
  // 能在 2 位精度内忠实表示的井底坐标逐字段读回；表示不了的（-999.004 写出即 "-999"）
  // 在读取侧就当缺失，表里落缺值约定 -99999——任何路径都不得让底坐标静默变成空值哨兵。
  const QVector<VdbWireRecord> records = {
      record({txt("Well_Name", "A-1"), num("X", 500000.12), num("Y", 4123456.79),
              num("Bottom_X", 500100.5), num("Bottom_Y", 4123500.25)}),
      record({txt("Well_Name", "A-2"), num("X", 500000.12), num("Y", 4123456.79),
              num("Bottom_X", -999.004), num("Bottom_Y", 4123500.25)})};
  QVector<WellHeadRow> rows;
  QStringList rejected;
  QVERIFY(wellHeadRows(records, &rows, &rejected));
  QCOMPARE(rejected, QStringList());
  QCOMPARE(rows.size(), 2);
  QVERIFY(rows[0].hasBottom);
  QVERIFY(!rows[1].hasBottom); // 写不出忠实表示的值在读取侧即缺失

  const QByteArray text = wellHeadTable(rows);
  // A-1 的底坐标按 2 位落笔；A-2 的底坐标列是缺值约定 -99999，不得出现裸 "-999" 底坐标列。
  QCOMPARE(tokens(text, 0).value(5), QStringLiteral("500100.5"));
  QCOMPARE(tokens(text, 0).value(6), QStringLiteral("4123500.25"));
  QCOMPARE(tokens(text, 1).value(5), QStringLiteral("-99999"));
  QCOMPARE(tokens(text, 1).value(6), QStringLiteral("-99999"));

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = writeDat(dir, "heads-roundtrip.dat", text);
  const QVector<WellHeadRecord> heads = parseWellHeadText(readAll(path));
  QCOMPARE(heads.size(), 2);
  QCOMPARE(heads[0].name, QStringLiteral("A-1"));
  QVERIFY(heads[0].hasBottomX && heads[0].hasBottomY);
  QCOMPARE(heads[0].bottomX, 500100.5);
  QCOMPARE(heads[0].bottomY, 4123500.25);
  QCOMPARE(heads[1].name, QStringLiteral("A-2"));
  QVERIFY(!heads[1].hasBottomX && !heads[1].hasBottomY);
}

void TestVdbWellRecords::faultParserRejectsNullSentinelCoordinates() {
  // #1654：VDB_302 三维断层空值哨兵词表与全工程统一词表一致（-99999/-999.25/-9999/-999），
  // 数值与字符串两态都必须显式拒绝，不得把空值点当真实断层点放进构网。
  const auto faultJson = [](const QByteArray &x, const QByteArray &y, const QByteArray &z) {
    return QByteArray("[{\"Fault_Name\":\"F1\",\"Survey_Name\":\"S1\",\"Index\":1,"
                      "\"X\":" +
                      x + ",\"Y\":" + y + ",\"Z\":" + z + "}]");
  };
  for (const QByteArray sentinel : {QByteArray("-999"), QByteArray("-999.25"), QByteArray("-9999"),
                                    QByteArray("-99999")}) {
    const auto numeric = parseVdb3DFaultJson(faultJson(sentinel, "2361325.3", "-1200.5"));
    QVERIFY2(!numeric.hasValue(), qPrintable(numeric.message()));
    QCOMPARE(numeric.code(), QStringLiteral("vdb3dfault.null_sentinel"));
    const auto asString = parseVdb3DFaultJson(faultJson('"' + sentinel + '"', "2361325.3", "-1200.5"));
    QVERIFY2(!asString.hasValue(), qPrintable(asString.message()));
    QCOMPARE(asString.code(), QStringLiteral("vdb3dfault.null_sentinel"));
    const auto zNumeric = parseVdb3DFaultJson(faultJson("303512.5", "2361325.3", sentinel));
    QVERIFY2(!zNumeric.hasValue(), qPrintable(zNumeric.message()));
    QCOMPARE(zNumeric.code(), QStringLiteral("vdb3dfault.null_sentinel"));
    const auto zString = parseVdb3DFaultJson(faultJson("303512.5", "2361325.3", '"' + sentinel + '"'));
    QVERIFY2(!zString.hasValue(), qPrintable(zString.message()));
    QCOMPARE(zString.code(), QStringLiteral("vdb3dfault.null_sentinel"));
  }
  // 词表是精确匹配口径：极接近哨兵的合法负坐标（如 -999.5 深度）不得被误杀。
  const QByteArray legit =
      "[{\"Fault_Name\":\"F1\",\"Survey_Name\":\"S1\",\"Index\":1,\"X\":303512.5,\"Y\":2361325.3,\"Z\":-999.5},"
      "{\"Fault_Name\":\"F1\",\"Survey_Name\":\"S1\",\"Index\":1,\"X\":303513.5,\"Y\":2361326.3,\"Z\":-1000.5},"
      "{\"Fault_Name\":\"F1\",\"Survey_Name\":\"S1\",\"Index\":2,\"X\":303612.5,\"Y\":2361425.3,\"Z\":-999.6},"
      "{\"Fault_Name\":\"F1\",\"Survey_Name\":\"S1\",\"Index\":2,\"X\":303613.5,\"Y\":2361426.3,\"Z\":-1000.6}]";
  const auto parsed = parseVdb3DFaultJson(legit);
  QVERIFY2(parsed.hasValue(), qPrintable(parsed.message()));
  QCOMPARE(parsed.value().sticks.size(), 2);
  QCOMPARE(parsed.value().pointCount, 4);
}

void TestVdbWellRecords::propertyTablesRoundTripOfficialAndGeoScopeCodes() {
  using namespace paleo::io::vdbprops;
  // A01/A02 官方岩性剖面 VDB_15 校核区间与无损往返
  const QByteArray vdb15 = R"([{"Well_Name":"SYN-01","Top_MD":100.5,"Bottom_MD":120.25,"Lithology":"细砂岩","Color":"灰白"}])";
  const auto p15 = parsePropertyTableJson(QStringLiteral("VDB_15"), vdb15);
  QVERIFY2(p15.hasValue(), qPrintable(p15.message()));
  QCOMPARE(p15.value().wellName, QStringLiteral("SYN-01"));
  QCOMPARE(p15.value().schemaSource, QStringLiteral("A01/A02"));
  QVERIFY(p15.value().categoryCol >= 0);
  QVERIFY(p15.value().topDepthCol >= 0 && p15.value().bottomDepthCol >= 0);
  const auto enc15 = encodePropertyTableJson(p15.value());
  QVERIFY2(enc15.hasValue(), qPrintable(enc15.message()));
  const auto re15 = parsePropertyTableJson(QStringLiteral("VDB_15"), enc15.value());
  QVERIFY2(re15.hasValue(), qPrintable(re15.message()));
  QCOMPARE(re15.value().rows, p15.value().rows);

  // 倒置深度区间必须拒收
  const QByteArray bad15 = R"([{"Well_Name":"SYN-01","Top_MD":150,"Bottom_MD":120,"Lithology":"泥岩"}])";
  QVERIFY(!parsePropertyTableJson(QStringLiteral("VDB_15"), bad15).hasValue());

  // GeoScope V2.8 编码：VDB_2205 岩性 / VDB_2206 油水解释 / VDB_2216 原油性质
  const QByteArray vdb2205 = R"([{"Well_Name":"HZ19-1-1A","Top_MD":2100,"Bottom_MD":2150,"岩性":"中砂岩"}])";
  const QByteArray vdb2206 = R"([{"Well_Name":"HZ19-1-1A","Top_MD":2110,"Bottom_MD":2125,"解释结论":"油水同层","So":48.5}])";
  const QByteArray vdb2216 = R"([{"Well_Name":"HZ19-1-1A","MD":2115,"密度":0.85,"粘度":3.2,"API":34.9}])";
  for (const auto &pair : QVector<QPair<QString, QByteArray>>{
           {QStringLiteral("VDB_2205"), vdb2205},
           {QStringLiteral("VDB_2206"), vdb2206},
           {QStringLiteral("VDB_2216"), vdb2216}}) {
    const auto p = parsePropertyTableJson(pair.first, pair.second);
    QVERIFY2(p.hasValue(), qPrintable(p.message()));
    QVERIFY(!isOfficialSchemaPropertyCode(pair.first));
    const auto enc = encodePropertyTableJson(p.value());
    QVERIFY2(enc.hasValue(), qPrintable(enc.message()));
    const auto re = parsePropertyTableJson(pair.first, enc.value());
    QVERIFY2(re.hasValue(), qPrintable(re.message()));
    QCOMPARE(re.value().rows, p.value().rows);
  }
}

void TestVdbWellRecords::horizonsRoundTrip2D3DAndTimeDepth() {
  using namespace paleo::io::vdbgeo;
  const QByteArray h313 = R"([{"Strata_Name":"SYN-H3","Survey_Name":"SYN-3D","Inline":"10","Crossline":"20","X":501450.25,"Y":3320410.75,"Longitude":117.015,"Latitude":30.014,"Z":415.25}])";
  const auto p313 = parseVdbHorizonJson(QStringLiteral("VDB_313"), h313);
  QVERIFY2(p313.hasValue(), qPrintable(p313.message()));
  QCOMPARE(p313.value().verticalDomain, paleo::fault::VerticalDomain::TwtMs);
  QCOMPARE(p313.value().dimension, 3);
  QCOMPARE(p313.value().zUnit, QStringLiteral("ms"));
  QVERIFY(horizonToScatterText(p313.value()).contains("# VerticalDomain : ms"));
  QVERIFY(horizonToGeoJson(p313.value()).contains("\"type\":\"FeatureCollection\""));

  // VDB_314 深度域 3D：严格模式下拒绝未确认类型的非空 Inline/Crossline/Survey_Name
  const QByteArray h314Bad = R"([{"Strata_Name":"SYN-HD","Survey_Name":"SYN-3D","X":501450.25,"Y":3320410.75,"Z":600.25}])";
  QVERIFY(!parseVdbHorizonJson(QStringLiteral("VDB_314"), h314Bad, true).hasValue());
  const QByteArray h314Ok = R"([{"Strata_Name":"SYN-HD","X":501450.25,"Y":3320410.75,"Z":600.25}])";
  const auto p314 = parseVdbHorizonJson(QStringLiteral("VDB_314"), h314Ok, true);
  QVERIFY2(p314.hasValue(), qPrintable(p314.message()));
  QCOMPARE(p314.value().verticalDomain, paleo::fault::VerticalDomain::Depth);
  QCOMPARE(p314.value().zUnit, QStringLiteral("m"));

  // 2D 时间/深度层位往返
  const QByteArray h315 = R"([{"Strata_Name":"SYN-H2","Line_Name":"L-02","Trace":"7","X":501450.25,"Y":3320410.75,"Z":400.25}])";
  const auto p315 = parseVdbHorizonJson(QStringLiteral("VDB_315"), h315);
  QVERIFY2(p315.hasValue(), qPrintable(p315.message()));
  QCOMPARE(p315.value().dimension, 2);
  const auto e315 = encodeVdbHorizonJson(p315.value());
  QVERIFY2(e315.hasValue(), qPrintable(e315.message()));
  QCOMPARE(parseVdbHorizonJson(QStringLiteral("VDB_315"), e315.value()).value().points.size(), 1);
}

void TestVdbWellRecords::faultsRoundTrip2D3DAndTimeDepth() {
  using namespace paleo::io::vdbgeo;
  const QByteArray f301 = R"([
    {"Fault_Name":"F1","Survey_Name":"SYN-3D","Index":1,"X":501450,"Y":3320410,"Z":410.25,"Inline":"1","Crossline":"20"},
    {"Fault_Name":"F1","Survey_Name":"SYN-3D","Index":1,"X":501547,"Y":3320466,"Z":414.75,"Inline":"2","Crossline":"21"},
    {"Fault_Name":"F2","Survey_Name":"SYN-3D","Index":1,"X":501600,"Y":3320500,"Z":420.0,"Inline":"3","Crossline":"22"}
  ])";
  const auto parsed = parseVdbFaultJson(QStringLiteral("VDB_301"), f301);
  QVERIFY2(parsed.hasValue(), qPrintable(parsed.message()));
  QCOMPARE(parsed.value().size(), 2);
  QCOMPARE(parsed.value()[0].verticalDomain, paleo::fault::VerticalDomain::TwtMs);
  const auto encoded = encodeVdbFaultJson(parsed.value());
  QVERIFY2(encoded.hasValue(), qPrintable(encoded.message()));
  const auto re = parseVdbFaultJson(QStringLiteral("VDB_301"), encoded.value());
  QVERIFY2(re.hasValue(), qPrintable(re.message()));
  QCOMPARE(re.value().size(), 2);
  QVERIFY(faultsToGeoJson(re.value()).contains("\"LineString\""));

  const QByteArray f304 = R"([{"Fault_Name":"F2D","Line_Name":"L-01","Index":1,"Trace":"5","X":500100,"Y":3320100,"Z":1200.5}])";
  const auto p304 = parseVdbFaultJson(QStringLiteral("VDB_304"), f304);
  QVERIFY2(p304.hasValue(), qPrintable(p304.message()));
  QCOMPARE(p304.value()[0].dimension, 2);
  QCOMPARE(p304.value()[0].verticalDomain, paleo::fault::VerticalDomain::Depth);
}

void TestVdbWellRecords::faultPolygonsCloseAndRoundTripGeoJson() {
  using namespace paleo::io::vdbgeo;
  // 故意省略闭合尾点，核验 GeoJSON 自动闭合且保留 closed_input=false 留痕
  const QByteArray poly = R"([
    {"Strata_Name":"SYN-H1","Fault_Name":"FB","Fault_Property":"normal","Index":1,"X":501450.25,"Y":3320410.75,"Longitude":117.015,"Latitude":30.014,"Z":400},
    {"Strata_Name":"SYN-H1","Fault_Name":"FB","Fault_Property":"normal","Index":1,"X":501547.5,"Y":3320466.0,"Longitude":117.016,"Latitude":30.015,"Z":405},
    {"Strata_Name":"SYN-H1","Fault_Name":"FB","Fault_Property":"normal","Index":1,"X":501450.25,"Y":3320577.0,"Longitude":117.015,"Latitude":30.016,"Z":410}
  ])";
  const auto parsed = parseVdbFaultPolygonJson(QStringLiteral("VDB_308"), poly);
  QVERIFY2(parsed.hasValue(), qPrintable(parsed.message()));
  QCOMPARE(parsed.value().size(), 1);
  QVERIFY(!parsed.value()[0].closed);

  const auto gj = faultPolygonsToGeoJson(parsed.value(), true);
  QVERIFY2(gj.hasValue(), qPrintable(gj.message()));
  const auto re = faultPolygonsFromGeoJson(gj.value(), QStringLiteral("VDB_308"));
  QVERIFY2(re.hasValue(), qPrintable(re.message()));
  QCOMPARE(re.value().size(), 1);
  QVERIFY(re.value()[0].closed);
  QCOMPARE(re.value()[0].vertices.size(), 4);
  QVERIFY(encodeVdbFaultPolygonJson(re.value()).hasValue());
}

void TestVdbWellRecords::horizonGridsSupportTimeAndDepthDomains() {
  using namespace paleo::io::vdbgeo;
  const QByteArray g306 = R"([
    {"Strata_Name":"H-DEPTH","Inline":10,"Crossline":20,"Z":1500.25,"confidence":0.95},
    {"Strata_Name":"H-DEPTH","Inline":10,"Crossline":21,"Z":1502.50,"confidence":0.90}
  ])";
  const auto parsed = parseVdbHorizonGridJson(QStringLiteral("VDB_306"), g306);
  QVERIFY2(parsed.hasValue(), qPrintable(parsed.message()));
  QCOMPARE(parsed.value().verticalDomain, paleo::fault::VerticalDomain::Depth);
  QCOMPARE(parsed.value().zUnit, QStringLiteral("m"));
  const QByteArray csv = horizonGridToCsv(parsed.value());
  QVERIFY(csv.startsWith("inline,xline,depth_m,confidence\n"));

  // 验证 horizongridexchange v2 深度域 SHA-256 往返
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString rawCsv = tmp.filePath(QStringLiteral("raw.csv"));
  const QString outCsv = tmp.filePath(QStringLiteral("depth_grid.csv"));
  QFile rf(rawCsv);
  QVERIFY(rf.open(QIODevice::WriteOnly));
  rf.write(csv);
  rf.close();
  const QString payloadSha = QString::fromLatin1(QCryptographicHash::hash(csv, QCryptographicHash::Sha256).toHex());
  const QVariantMap meta{
      {QStringLiteral("project_id"), QStringLiteral("p1")},
      {QStringLiteral("asset_id"), QStringLiteral("a1")},
      {QStringLiteral("version_id"), QStringLiteral("v1")},
      {QStringLiteral("parent_asset_id"), QStringLiteral("pa1")},
      {QStringLiteral("parent_version_id"), QStringLiteral("pv1")},
      {QStringLiteral("horizon_name"), QStringLiteral("H-DEPTH")},
      {QStringLiteral("survey_ids"), QStringList{QStringLiteral("s1")}},
      {QStringLiteral("vertical_domain"), QStringLiteral("depth")},
      {QStringLiteral("z_unit"), QStringLiteral("m")},
      {QStringLiteral("payload_sha256"), payloadSha}};
  QString err;
  QVERIFY2(paleo::io::writeHorizonGridExchange(rawCsv, outCsv, meta, &err), qPrintable(err));
  QVERIFY(paleo::io::isHorizonGridExchange(outCsv));
  QVariantMap readMeta;
  int count = 0;
  QVERIFY2(paleo::io::readHorizonGridExchange(outCsv, {}, readMeta, &err, {},
                                              [&](const paleo::io::InterpretationPoint &) { ++count; }),
           qPrintable(err));
  QCOMPARE(count, 2);
  QCOMPARE(readMeta.value(QStringLiteral("vertical_domain")).toString(), QStringLiteral("depth"));
}

void TestVdbWellRecords::wellHeadRowsRejectOutOfRangeLatLonAndPreferProjectedXY() {
  // 平台把投影米值写进 Latitude/Longitude 但同时提供有效 X/Y 时：优先走 X/Y。
  const VdbWireRecord both = record({
      txt("Well_Name", "HZ19-1-1A"),
      txt("Horizontal_coordinate_system", "EPSG:32650"),
      num("X", 303512.5),
      num("Y", 2361325.3),
      num("Longitude", 303512.524029),
      num("Latitude", 2361325.301177),
  });
  QVector<WellHeadRow> rows;
  QStringList rejected;
  QVERIFY(wellHeadRows({both}, &rows, &rejected));
  QCOMPARE(rows.size(), 1);
  QVERIFY(!rows.first().geographic);
  QCOMPARE(rows.first().x, 303512.5);
  QCOMPARE(rows.first().y, 2361325.3);

  // 缺 X/Y 且 Latitude/Longitude 疑似投影米值（越界）时：明确拒收并说明原因。
  const VdbWireRecord onlyBadGeo = record({
      txt("Well_Name", "HZ19-BAD"),
      num("Longitude", 303512.524029),
      num("Latitude", 2361325.301177),
  });
  rows.clear();
  rejected.clear();
  QVERIFY(!wellHeadRows({onlyBadGeo}, &rows, &rejected));
  QCOMPARE(rows.size(), 0);
  QCOMPARE(rejected.size(), 1);
  QVERIFY2(rejected.first().contains(QStringLiteral("超出经纬度范围")), qPrintable(rejected.first()));
}

void TestVdbWellRecords::v2CompletedContractsAndWavelet() {
  using namespace paleo::io::vdbgeo;
  // 1) VDB_316 深度域 2D 层位输出 Xline（非 Crossline）、6 位经纬度、2 位 Z
  const QByteArray h316 = R"([{"Strata_Name":"T1","Line_Name":"L1","Line":"10","Trace":"25","Inline":10,"Xline":25,"Longitude":117.1234567,"Latitude":30.9876543,"Z":1234.567}])";
  const auto p316 = parseVdbHorizonJson(QStringLiteral("VDB_316"), h316);
  QVERIFY2(p316.hasValue(), qPrintable(p316.message()));
  const auto e316 = encodeVdbHorizonJson(p316.value());
  QVERIFY2(e316.hasValue(), qPrintable(e316.message()));
  const QJsonObject o316 = QJsonDocument::fromJson(e316.value()).array().first().toObject();
  QVERIFY(o316.contains(QStringLiteral("Xline")));
  QVERIFY(!o316.contains(QStringLiteral("Crossline")));
  QCOMPARE(o316.value(QStringLiteral("Longitude")).toDouble(), 117.123457);
  QCOMPARE(o316.value(QStringLiteral("Latitude")).toDouble(), 30.987654);
  QCOMPARE(o316.value(QStringLiteral("Z")).toDouble(), 1234.57);

  // 2) VDB_302 / VDB_304 Index 写出为正整数
  const QByteArray f302 = R"([{"Fault_Name":"FD","Survey_Name":"S1","Index":3,"X":500100,"Y":3320100,"Z":1500.25,"Inline":"10","Crossline":"20"}])";
  const auto pf302 = parseVdbFaultJson(QStringLiteral("VDB_302"), f302);
  QVERIFY2(pf302.hasValue(), qPrintable(pf302.message()));
  const auto ef302 = encodeVdbFaultJson(pf302.value());
  QVERIFY2(ef302.hasValue(), qPrintable(ef302.message()));
  QVERIFY(ef302.value().contains("\"Index\":3,") || ef302.value().contains("\"Index\":3}"));
  QVERIFY(!ef302.value().contains("\"Index\":3."));

  // 3) VDB_2268 地震子波往返（保留 Welborel_No、拒绝非法采样率/长度不符/超 2000 字符）
  VdbWaveletData w;
  w.waveletName = QStringLiteral("Ricker30");
  w.sampleRateMs = 2;
  w.samples = {0.0, -0.25, 1.0, -0.25, 0.0};
  w.waveletLength = w.samples.size();
  w.mainFrequency = 30.0;
  w.hasMainFrequency = true;
  w.welborelNo = QStringLiteral("WB-01");
  const auto ew = encodeVdbWaveletJson(w);
  QVERIFY2(ew.hasValue(), qPrintable(ew.message()));
  QVERIFY(ew.value().contains("\"Welborel_No\":\"WB-01\""));
  const auto pw = parseVdbWaveletJson(QStringLiteral("VDB_2268"), ew.value());
  QVERIFY2(pw.hasValue(), qPrintable(pw.message()));
  QCOMPARE(pw.value().welborelNo, QStringLiteral("WB-01"));
  QCOMPARE(pw.value().samples.size(), 5);

  VdbWaveletData badRate = w;
  badRate.sampleRateMs = 3;
  QVERIFY(!encodeVdbWaveletJson(badRate).hasValue());

  const QByteArray mismatch = R"([{"Wavelet_Name":"Bad","Sample_Rate":2,"Wavelet_Length":4,"Vec_Value":"[0.1,0.2]"}])";
  QVERIFY(!parseVdbWaveletJson(QStringLiteral("VDB_2268"), mismatch).hasValue());

  VdbWaveletData tooLong = w;
  tooLong.samples.fill(0.1234567, 400);
  tooLong.waveletLength = tooLong.samples.size();
  QVERIFY(!encodeVdbWaveletJson(tooLong).hasValue());

  // 4) VDB_1 Surface_Elevation 透传
  const VdbWireRecord wh = record({
      txt("Well_Name", "SE-01"),
      num("Longitude", 117.01),
      num("Latitude", 30.01),
      num("Surface_Elevation", 42.35),
  });
  QVector<WellHeadRow> whRows;
  QStringList whRej;
  QVERIFY(wellHeadRows({wh}, &whRows, &whRej));
  QVERIFY(whRows.first().hasSurfaceElevation);
  QCOMPARE(whRows.first().surfaceElevation, 42.35);

  // 5) ZMAP+ 识别与网格模型互转
  QVERIFY(looksLikeZmapGrid("! comment\n@Grid HEADER, GRID, 5\n", QStringLiteral("a.dat")));
  QVERIFY(!looksLikeZmapGrid("[{\"Inline\":1}]", QStringLiteral("a.json")));
  VdbHorizonGrid g;
  g.typeCode = QStringLiteral("VDB_305");
  g.horizonName = QStringLiteral("T1");
  g.cells = {{1, 1, 100.0, 1.0}, {1, 2, 102.5, 1.0}, {2, 2, 105.0, 1.0}};
  const auto zm = horizonGridToZmapGrid(g);
  QVERIFY2(zm.hasValue(), qPrintable(zm.message()));
  const auto back = zmapGridToHorizonGrid(zm.value());
  QVERIFY2(back.hasValue(), qPrintable(back.message()));
  QCOMPARE(back.value().cells.size(), 3);
}

QTEST_GUILESS_MAIN(TestVdbWellRecords)
#include "tst_vdbwellrecords.moc"
