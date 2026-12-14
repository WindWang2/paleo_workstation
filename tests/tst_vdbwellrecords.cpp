// tst_vdbwellrecords — VDB 线格式记录 → Paleo 表格文本（PR-C Task 2，下载方向）。
// 尺子是导入链对 .dat 实际使用的解析器：文本写进临时文件再读回，逐项相等才算承载。
#include "../src/io/vdbwellrecords.h"
#include "../src/io/wellfileparsers.h"
#include "../src/io/welltable.h"

#include <QFile>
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
};

void TestVdbWellRecords::wellHeadTableParsesBack() {
  const QVector<VdbWireRecord> records = {
      record({txt("Well_Name", "A-1"), num("X", 500000.1234), num("Y", 4123456.789), num("KB", 30.5),
              num("Drilled_MD", 2450.25), num("Bottom_X", 500100.5), num("Bottom_Y", 4123500.25),
              txt("Well_type", "DEV")}),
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
  QVERIFY2(wellHeadTable(rows, "EPSG:32650", "EPSG:32650", &converted, &error), qPrintable(error));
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
  QVERIFY2(wellHeadTable(rows, {}, {}, &unchanged, &error), qPrintable(error));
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
  QVERIFY2(wellHeadTable(rows, {}, "EPSG:4326", &converted, &error), qPrintable(error));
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
  QVERIFY(!wellHeadTable({projected}, {}, "EPSG:32650", &converted, &error));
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
  QVERIFY(!wellHeadTable({row}, "EPSG:4326", "EPSG:32650", &output, &error));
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
      record({txt("Well_Name", "A-1"), txt("Well_type", "DEV"), num("X", 500000.1), num("Y", 4000000.5),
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
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2), txt("Well_type", "DEV\tEVIL")}),
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2),
              txt("Well_type", "DEV\nEVIL\t1\t2\t3\t4\t5\t6\t8")}),
      record({txt("Well_Name", "A-1"), num("X", 1), num("Y", 2), txt("Well_type", "\"DEV")}),
      record({txt("Well_Name", "A 1"), num("X", 1), num("Y", 2)})};
  QVERIFY(wellHeadRows(headRecords, &heads, &rejected));
  QCOMPARE(heads.size(), 2);
  QCOMPARE(rejected, QStringList({QStringLiteral("第 2 条：Well_Name 含制表符"),
                                  QStringLiteral("第 3 条：Well_Name 含换行"),
                                  QStringLiteral("第 4 条：Well_Name 以 # 开头"),
                                  QStringLiteral("第 5 条：Well_Name 以引号开头"),
                                  QStringLiteral("第 6 条：Well_Name 以引号开头"),
                                  QStringLiteral("第 7 条：Well_type 含制表符"),
                                  QStringLiteral("第 8 条：Well_type 含换行"),
                                  QStringLiteral("第 9 条：Well_type 以引号开头")}));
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
                               nil("Drilled_MD"), nil("Bottom_X"), nil("Bottom_Y"), nil("Well_type")})},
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
  QVERIFY(!stratigraphyRows({record({txt("Well_Name", "A-1"), txt("Strata_Name", "S3S"), txt("MD", "10"),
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

QTEST_GUILESS_MAIN(TestVdbWellRecords)
#include "tst_vdbwellrecords.moc"
