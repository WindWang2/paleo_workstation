// 层：测试壳
#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <cmath>

#include "domain/wellnumeric.h"
#include "domain/welltopsedit.h"
#include "io/dataimportservice.h"
#include "io/lasparser.h"
#include "io/wellfileparsers.h"
#include "io/wellfileread.h"
#include "io/welltable.h"
#include "io/welltableconvert.h"
#include "io/welltabletypes.h"
#include "io/welltableimport.h"
#include "domain/timedeptool.h"
#include "io/ziparchive.h"
#include "metadata/paleoprojectstore.h"

namespace
{
QByteArray fixture(const QString &name)
{
  QFile f(QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath(
      QStringLiteral("fixtures/io_robustness/") + name));
  if (!f.open(QIODevice::ReadOnly))
    return {};
  return f.readAll();
}

bool writeCsv(const QString &path, const QByteArray &csv)
{
  QDir().mkpath(QFileInfo(path).path());
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(csv) == csv.size();
}

// 最小 OOXML 多工作表夹具（tst_projectsetup 同款写入口径，sheet 顺序即页序）。
QString writeXlsxMulti(const QString &path, const QVector<QPair<QString, QVector<QStringList>>> &sheets)
{
  QByteArray sheetTags;
  QByteArray rels;
  QVector<QByteArray> parts;
  for (int s = 0; s < sheets.size(); ++s)
  {
    const auto &[sheet, rows] = sheets.at(s);
    QByteArray xml("<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
    for (int i = 0; i < rows.size(); ++i)
    {
      xml += "<row r=\"" + QByteArray::number(i + 1) + "\">";
      for (int c = 0; c < rows[i].size(); ++c)
        xml += "<c r=\"" + QByteArray(1, char('A' + c)) + QByteArray::number(i + 1) +
               "\" t=\"inlineStr\"><is><t>" + rows[i][c].toHtmlEscaped().toUtf8() + "</t></is></c>";
      xml += "</row>";
    }
    xml += "</sheetData></worksheet>";
    parts.append(xml);
    sheetTags += QString("<sheet name=\"%1\" sheetId=\"%2\" r:id=\"rId%2\"/>")
                     .arg(sheet)
                     .arg(s + 1)
                     .toUtf8();
    rels += QString("<Relationship Id=\"rId%1\" Target=\"worksheets/sheet%1.xml\"/>")
               .arg(s + 1)
               .toUtf8();
  }
  const QByteArray workbook =
      QString("<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
              "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
              "<sheets>%1</sheets></workbook>")
          .arg(QString::fromUtf8(sheetTags))
          .toUtf8();
  const QByteArray relations =
      QString("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/"
              "relationships\">%1</Relationships>")
          .arg(QString::fromUtf8(rels))
          .toUtf8();
  QVector<paleo::io::ZipWriteEntry> entries{{"xl/workbook.xml", workbook},
                                            {"xl/_rels/workbook.xml.rels", relations}};
  for (int s = 0; s < parts.size(); ++s)
    entries.append({QStringLiteral("xl/worksheets/sheet%1.xml").arg(s + 1), parts.at(s)});
  QDir().mkpath(QFileInfo(path).absolutePath());
  QString error;
  return paleo::io::zipWriteArchive(path, entries, {}, &error) ? path : QString();
}

bool placeManaged(const QString &root, CatalogVersion &version, const QByteArray &head, qint64 bytes,
                  QString *error)
{
  version.path = QStringLiteral("artifacts/") +
                 DataCatalog::managedPath(QStringLiteral("raw"), version.assetId, version.id, version.fileName);
  const QString abs = DataCatalog::resolvedVersionPath(root, version);
  if (abs.isEmpty())
  {
    if (error) *error = QStringLiteral("unsafe path");
    return false;
  }
  if (!QDir().mkpath(QFileInfo(abs).absolutePath())) return false;
  QFile file(abs);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(head) != head.size()) return false;
  if (bytes > head.size() && !file.resize(bytes)) return false;
  file.close();
  version.sha256 = DataCatalog::sha256FileHex(abs, error);
  return !version.sha256.isEmpty();
}
}

class WellFileParserTests : public QObject
{
  Q_OBJECT
private slots:
  void sentinelVocabularyIsExact();
  void rejectsDepthlessTopsWithPhysicalLineAndColumn();
  void blankColumnsNeverShift();
  void lineEndingsKeepPhysicalRowNumbers();
  void goodRowsAreUnchanged();
  void timeDepthFilteringMatchesBothDirections();
  void missingTvdssKeepsUsableLookupDepths();
  // Petrel checkshots 导出与本表固定列序不兼容：嗅探整表拒收 + 诊断
  //（HY 验收 2026-10-31：Merge_TDR 被固定列序错位吞行成伪表）。
  void petrelCheckshotsHeaderRejectsWholeTable();
  void readTimeDepthSurfacesEmptyTableReason();
  void reportsOptionalMissingCellsWithoutRejectingGoodDepth();
  void missingZColumnWithCoordinatesStaysNanThroughShift();
  void explicitZeroElevationShiftsWithDepth();
  void depthAliases_data();
  void depthAliases();
  void acousticUnitAliases_data();
  void acousticUnitAliases();
  void densityUnitAliases_data();
  void densityUnitAliases();
  void streamingDeviceEntryMatchesWholeRead();
  void sheet1WellNameHeaderReadsOneTop();
  void baseMdHeaderIsNotStoredAsTopMd();
  void topDepthComesFromMdNotBaseMd();
  void chineseHeadersKeepAxisAndBaseDepth();
  void stratTableWithoutSourceCrsKeepsImporting();
  void csvQuotedFieldsFollowRfc4180();
  // finding-58：分层表之后的纯井口页也要并入 heads（不再静默整表丢弃）
  void stratificationThenWellHeadSheetKeepsHeads();
  void combinedTopsAndBases_data();
  void combinedTopsAndBases();
  // issue-796 / finding-61：.dat 分层底界按井名+层名哈希匹配（O(N²) → 索引）
  void layerIntervalDatBasesMatchByKey();
  void diagnosticSummaryIsBoundedWithoutDiscardingReport();
  void trailingGb18030IsNotUtf8Replacement(); // A-01
  void failedBaseReadDoesNotRewriteTops();    // A-02
  void managedRawPublishesFinishedBytesOnly(); // A-03
  void oversizedWellTextIsNotAnEmptySuccess(); // A-05
};

void WellFileParserTests::diagnosticSummaryIsBoundedWithoutDiscardingReport() {
  WellParseReport report;
  for(int i=0;i<1000;++i)report.issues.append(QStringLiteral("bad row %1: ").arg(i)+QString(10000,QLatin1Char('x')));
  const auto summary=wellParseSummary(report);
  QVERIFY(summary.size()<9000);QVERIFY(summary.contains("984"));
  QCOMPARE(report.issues.size(),1000);QVERIFY(report.issues.last().size()>10000);
}

// PW-072：引号内逗号不切列，"" 还原为字面引号。
void WellFileParserTests::csvQuotedFieldsFollowRfc4180()
{
  WellParseReport report;
  const auto rows = parseWellHeadText("\"W,1 \"\"A\"\"\",100,200,30,1500\n", &report);
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows.at(0).name, QStringLiteral("W,1 \"A\""));
  QCOMPARE(rows.at(0).x, 100.0);
  QCOMPARE(rows.at(0).y, 200.0);
}

void WellFileParserTests::sentinelVocabularyIsExact()
{
  using namespace paleo::wellnumeric;
  QCOMPARE(kNullValues.size(), size_t(4));
  for (double v : {-99999.0, -999.25, -9999.0, -999.0})
  {
    QVERIFY(isNull(v));
    double out = 123;
    QCOMPARE(parse(QString::number(v, 'g', 17), &out), NumberKind::NullSentinel);
    QCOMPARE(out, 123.0);
  }
  for (double v : {-100000.0, -99999.1, -999.251, -998.9, -123.0, 0.0, 1.0})
    QVERIFY(isUsable(v));
  QCOMPARE(parse(QString(), nullptr), NumberKind::Empty);
  QCOMPARE(parse(QStringLiteral("broken"), nullptr), NumberKind::NonNumeric);
  QCOMPARE(parse(QStringLiteral("nan"), nullptr), NumberKind::NonFinite);
  QCOMPARE(parse(QStringLiteral("inf"), nullptr), NumberKind::NonFinite);
}

void WellFileParserTests::rejectsDepthlessTopsWithPhysicalLineAndColumn()
{
  const QByteArray bytes = fixture(QStringLiteral("tops_nulls.tsv"));
  QVERIFY(!bytes.isEmpty());
  WellParseReport report;
  const auto rows = parseWellTopsText(bytes, &report);
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows[0].topName, QStringLiteral("GOOD"));
  QCOMPARE(rows[0].md, 100.0);
  QCOMPARE(report.acceptedRows, 1);
  QCOMPARE(report.rejectedRows, 6);
  QCOMPARE(report.sentinelHits, 3);
  QCOMPARE(report.blankCells, 2);
  QCOMPARE(report.invalidCells, 1);
  QCOMPARE(report.issues.size(), 6);
  for (int i = 0; i < report.issues.size(); ++i)
  {
    QVERIFY(report.issues[i].contains(QStringLiteral("第 %1 行").arg(i + 3)));
    QVERIFY(report.issues[i].contains(QStringLiteral("MD")));
    QVERIFY(report.issues[i].contains(QStringLiteral("拒收")));
  }
}

void WellFileParserTests::blankColumnsNeverShift()
{
  for (const QByteArray &bytes : {QByteArray("W1\tT\t\t10\t20\t30\t40\t50\n"),
                                 QByteArray("W1,T,,10,20,30,40,50\n")})
  {
    WellParseReport report;
    QVERIFY(parseWellTopsText(bytes, &report).isEmpty());
    QCOMPARE(report.rejectedRows, 1);
    QCOMPARE(report.blankCells, 1);
    QVERIFY(report.issues[0].contains(QStringLiteral("MD")));
  }
  WellParseReport report;
  const auto rows = parseWellHeadText("W1\t\t20\t30\t40\n", &report);
  QVERIFY(rows.isEmpty());
  QVERIFY(report.issues[0].contains(QStringLiteral("X")));
}

void WellFileParserTests::lineEndingsKeepPhysicalRowNumbers()
{
  for (const QByteArray &separator : {QByteArray("\n"), QByteArray("\r\n"), QByteArray("\r")})
  {
    WellParseReport report;
    const auto rows = parseWellTopsText("# header" + separator + "W1 GOOD 100" + separator +
                                      "W1 BAD -999.25" + separator, &report);
    QCOMPARE(rows.size(), 1);
    QCOMPARE(report.rejectedRows, 1);
    QVERIFY(report.issues[0].contains(QStringLiteral("第 3 行")));
  }
}

void WellFileParserTests::goodRowsAreUnchanged()
{
  const QByteArray bytes = "# comment\r\n\r\nW1 D61 100.125 -100000 20.5 -500 90.25 80.125\r\n";
  WellParseReport report;
  const auto rows = parseWellTopsText(bytes, &report);
  QCOMPARE(rows.size(), 1);
  const auto &r = rows[0];
  QCOMPARE(r.md, 100.125);
  QCOMPARE(r.x, -100000.0);
  QCOMPARE(r.y, 20.5);
  QCOMPARE(r.z, -500.0);
  QCOMPARE(r.tvd, 90.25);
  QCOMPARE(r.timeMs, 80.125);
  QVERIFY(r.hasMd && r.hasTvd && r.hasTime && r.hasX && r.hasY);
  QCOMPARE(report.rejectedRows, 0);
  QVERIFY(report.issues.isEmpty());
  const auto back = parseWellTopsText(writeWellTopsText(rows));
  QCOMPARE(back.size(), 1);
  QCOMPARE(back[0].md, r.md);
  QCOMPARE(back[0].x, r.x);
  QCOMPARE(back[0].tvd, r.tvd);
  QCOMPARE(back[0].timeMs, r.timeMs);
}

void WellFileParserTests::timeDepthFilteringMatchesBothDirections()
{
  WellParseReport report;
  const auto td = parseTimeDepthText(fixture(QStringLiteral("td_nulls.tsv")), &report);
  QCOMPARE(td.rows.size(), 2);
  QCOMPARE(report.rejectedRows, 3);
  QCOMPARE(report.sentinelHits, 2);
  QCOMPARE(report.blankCells, 1);
  QCOMPARE(TimeDepthTool::interpolateTimeMs(td, 150, true).timeMs, 150.0);
  QCOMPARE(TimeDepthTool::interpolateDepthAtTimeMs(td, 150, true).depth, 150.0);
  TimeDepthTable manual = td;
  for (double v : paleo::wellnumeric::kNullValues)
  {
    TdRow bad;
    bad.hasMd = bad.hasTvd = true;
    bad.md = bad.tvd = v;
    bad.timeMs = 150;
    manual.rows.insert(1, bad);
    bad.md = bad.tvd = 150;
    bad.timeMs = v;
    manual.rows.insert(1, bad);
  }
  const auto forward = TimeDepthTool::interpolateTimeMs(manual, 150, true);
  const auto inverse = TimeDepthTool::interpolateDepthAtTimeMs(manual, 150, true);
  QVERIFY(forward.ok());
  QVERIFY(inverse.ok());
  QCOMPARE(forward.timeMs, 150.0);
  QCOMPARE(inverse.depth, 150.0);
  QCOMPARE(forward.ignoredRows, 8);
  QCOMPARE(inverse.ignoredRows, 8);
}

void WellFileParserTests::missingTvdssKeepsUsableLookupDepths()
{
  WellParseReport report;
  const auto td = parseTimeDepthText(
      "100\t-999.25\t100\t100\n200\t\t200\t200\n300\t-99999\t-99999\t-99999\n", &report);
  QCOMPARE(td.rows.size(), 2);
  QCOMPARE(report.acceptedRows, 2);
  QCOMPARE(report.rejectedRows, 1);
  QCOMPARE(report.sentinelHits, 4);
  QCOMPARE(report.blankCells, 1);
  QVERIFY(std::isnan(td.rows[0].tvdss));
  QVERIFY(std::isnan(td.rows[1].tvdss));
  QVERIFY(td.rows[0].hasTvd && td.rows[0].hasMd);
  QCOMPARE(td.rows[0].tvd, 100.0);
  QCOMPARE(td.rows[0].md, 100.0);
  QVERIFY(report.issues.join(QString()).contains(QStringLiteral("没有可用深度")));
  for (bool useMd : {false, true})
  {
    const auto forward = TimeDepthTool::interpolateTimeMs(td, 150, useMd);
    const auto inverse = TimeDepthTool::interpolateDepthAtTimeMs(td, 150, useMd);
    QVERIFY(forward.ok() && inverse.ok());
    QCOMPARE(forward.timeMs, 150.0);
    QCOMPARE(inverse.depth, 150.0);
  }
}

// Petrel checkshots 导出（X Y Z "TWT picked" MD Well…）：固定列序解析器
// 嗅探头即整表拒收——绝不把 X 坐标当 TIME、TWT 当 MD 吞成伪表。
void WellFileParserTests::petrelCheckshotsHeaderRejectsWholeTable()
{
  const QByteArray petrel =
      "# Petrel checkshots format\n"
      "# Unit in X and Y direction: m\n"
      "# Unit in depth: m\n"
      "VERSION 1\n"
      "BEGIN HEADER\n"
      "X\nY\nZ\nTWT picked\nMD\nWell\nAverage velocity\nEND HEADER\n"
      "303512.50 2361325.30 -956.00 -942.00 978.00 \"HZ19-1-1A\" 2029.72 2400.00\n";
  WellParseReport report;
  const auto td = parseTimeDepthText(petrel, &report);
  QCOMPARE(td.rows.size(), 0);
  QCOMPARE(report.acceptedRows, 0);
  QVERIFY(report.rejectedRows >= 9); // 表头块 + 数据行一并拒收
  QCOMPARE(report.issues.size(), 1); // 单条 Petrel 诊断，不逐行噪声
  QVERIFY(report.issues.constFirst().contains(QStringLiteral("Petrel checkshots")));
  // 固定列序正常表不受影响（含井名注释行照读）。
  WellParseReport okReport;
  const auto plain = parseTimeDepthText(
      "# Well : W1\n100\t0\t100\t100\n200\t0\t200\t200\n", &okReport);
  QCOMPARE(plain.rows.size(), 2);
  QCOMPARE(plain.wellName, QStringLiteral("W1"));
  QVERIFY(okReport.issues.isEmpty());
}

// 空表/整表拒收的契约：false 仅 IO；解析完成但零行 → true + 空表 +
// parseNote 首诊断（tdTableFor 记 lastError 如实上报，预览面板按空表处理）。
void WellFileParserTests::readTimeDepthSurfacesEmptyTableReason()
{
  QTemporaryDir dir;
  const QString petrelPath = dir.filePath(QStringLiteral("Merge_TDR"));
  QFile petrelFile(petrelPath);
  QVERIFY(petrelFile.open(QIODevice::WriteOnly));
  QVERIFY(petrelFile.write(
               "# Petrel checkshots format\nBEGIN HEADER\nX\nEND HEADER\n"
               "322680.97 2401617.76 25.50 33.55 0.00 \"HZ08-1-1\" 1520.12\n") > 0);
  petrelFile.close();
  TimeDepthTable table;
  QString error, note;
  QVERIFY(readTimeDepth(petrelPath, table, &error, &note));
  QVERIFY(table.rows.isEmpty());
  QVERIFY(error.isEmpty());
  QVERIFY(note.contains(QStringLiteral("Petrel checkshots")));

  const QString emptyishPath = dir.filePath(QStringLiteral("all_nulls.tdt"));
  QFile emptyish(emptyishPath);
  QVERIFY(emptyish.open(QIODevice::WriteOnly));
  QVERIFY(emptyish.write("# Well : W2\nbad\tbad\tbad\tbad\n") > 0);
  emptyish.close();
  note.clear();
  QVERIFY(readTimeDepth(emptyishPath, table, &error, &note));
  QVERIFY(table.rows.isEmpty());
  // note 带首个解析诊断（列级文案含物理行号），不再静默「成功但零行」。
  QVERIFY(note.contains(QStringLiteral("第 2 行")));

  const QString goodPath = dir.filePath(QStringLiteral("good.tdt"));
  QFile good(goodPath);
  QVERIFY(good.open(QIODevice::WriteOnly));
  QVERIFY(good.write("100\t0\t100\t100\n200\t0\t200\t200\n") > 0);
  good.close();
  note.clear();
  QVERIFY(readTimeDepth(goodPath, table, &error, &note));
  QCOMPARE(table.rows.size(), 2);
  QVERIFY(note.isEmpty());
}

void WellFileParserTests::reportsOptionalMissingCellsWithoutRejectingGoodDepth()
{
  WellParseReport report;
  const auto rows = parseWellTopsText("W1\tD61\t100\t-999.25\t\t-99999\t-9999\tbad\n", &report);
  QCOMPARE(rows.size(), 1);
  QVERIFY(rows[0].hasMd);
  QVERIFY(!rows[0].hasX && !rows[0].hasY && !rows[0].hasTvd && !rows[0].hasTime);
  QCOMPARE(report.sentinelHits, 3);
  QCOMPARE(report.blankCells, 1);
  QCOMPARE(report.invalidCells, 1);
  QCOMPARE(report.rejectedRows, 0);
  QCOMPARE(report.issues.size(), 5);
  QVERIFY(std::isnan(rows[0].z));
  const auto back = parseWellTopsText(writeWellTopsText(rows), &report);
  QCOMPARE(back.size(), 1);
  QVERIFY(std::isnan(back[0].z));
  QVERIFY(WellTopsEdit::sameValues(rows[0], back[0]));
  auto changed = back[0];
  changed.z = 0.0;
  QVERIFY(WellTopsEdit::sameValues(rows[0], changed)); // 无坐标组，Z 不参与。
  const auto shortRow = parseWellTopsText("W1 D62 100\n", &report);
  const auto shortBack = parseWellTopsText(writeWellTopsText(shortRow), &report);
  QVERIFY(WellTopsEdit::sameValues(shortRow[0], shortBack[0]));
  const auto coordinates = parseWellTopsText("W1 D63 100 10 20 -999.25\n", &report);
  const auto coordinatesBack = parseWellTopsText(writeWellTopsText(coordinates), &report);
  QVERIFY(WellTopsEdit::sameValues(coordinates[0], coordinatesBack[0]));
  changed = coordinatesBack[0];
  changed.z = 0.0;
  QVERIFY(!WellTopsEdit::sameValues(coordinates[0], changed)); // 真实 0 与缺失 Z 有别。
}

// 表头没有 Z、数据行有 X/Y：缺测海拔是 NaN，写出再读仍是 NaN，深度平移也不改 z。
// 「Name」不是层名别名，那条走位置约定（缺第 6 列已是 NaN）。列名驱动
//（topName，cmap.z < 0）此前把默认 0 留成海拔，这里一并钉住。
void WellFileParserTests::missingZColumnWithCoordinatesStaysNanThroughShift()
{
  const char *texts[] = {
      "#WellName Name MD X Y\n"
      "W1 D61 100 10 20\n",
      "# WellName topName MD X Y\n"
      "W1 D61 100 10 20\n",
  };
  for (const char *text : texts)
  {
    const auto rows = parseWellTopsText(text);
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows[0].wellName, QStringLiteral("W1"));
    QCOMPARE(rows[0].topName, QStringLiteral("D61"));
    QVERIFY(rows[0].hasMd && rows[0].hasX && rows[0].hasY);
    QCOMPARE(rows[0].md, 100.0);
    QCOMPARE(rows[0].x, 10.0);
    QCOMPARE(rows[0].y, 20.0);
    QVERIFY(std::isnan(rows[0].z));
    const auto back = parseWellTopsText(writeWellTopsText(rows));
    QCOMPARE(back.size(), 1);
    QVERIFY(back[0].hasMd && back[0].hasX && back[0].hasY);
    QVERIFY(std::isnan(back[0].z));
    QVector<WellTopRecord> shifted = back;
    QCOMPARE(WellTopsEdit::applyShift(&shifted, 10.0), 1);
    QVERIFY(std::isnan(shifted[0].z));
    QCOMPARE(shifted[0].md, 110.0);
  }
}

// 表头含 Z 且值为 0：这是真实海拔，不是缺测。深度 +10 后海拔为 -10。
void WellFileParserTests::explicitZeroElevationShiftsWithDepth()
{
  const char *texts[] = {
      "#WellName Name MD X Y Z\n"
      "W1 D61 100 10 20 0\n",
      "# WellName topName MD X Y Z\n"
      "W1 D61 100 10 20 0\n",
  };
  for (const char *text : texts)
  {
    const auto rows = parseWellTopsText(text);
    QCOMPARE(rows.size(), 1);
    QVERIFY(rows[0].hasMd && rows[0].hasX && rows[0].hasY);
    QCOMPARE(rows[0].z, 0.0);
    QVector<WellTopRecord> shifted = rows;
    QCOMPARE(WellTopsEdit::applyShift(&shifted, 10.0), 1);
    QCOMPARE(shifted[0].z, -10.0);
    QCOMPARE(shifted[0].md, 110.0);
  }
}

void WellFileParserTests::depthAliases_data()
{
  QTest::addColumn<QString>("unit");
  QTest::addColumn<double>("scale");
  for (const char *u : {"M", "METER", "METERS", "METRE", "METRES"})
  {
    QTest::newRow(u) << QString::fromLatin1(u) << 1.0;
    const QByteArray lower = QByteArray(u).toLower();
    QTest::newRow(lower.constData()) << QString::fromLatin1(lower) << 1.0;
  }
  for (const char *u : {"FT", "F", "FOOT", "FEET"})
  {
    QTest::newRow(u) << QString::fromLatin1(u) << 0.3048;
    const QByteArray lower = QByteArray(u).toLower();
    QTest::newRow(lower.constData()) << QString::fromLatin1(lower) << 0.3048;
  }
  // PW-029：LAS 头常见尾点写法与其它两个转换器口径统一。
  QTest::newRow("M.") << QStringLiteral("M.") << 1.0;
  QTest::newRow("FT.") << QStringLiteral("FT.") << 0.3048;
  QTest::newRow("dot-only") << QStringLiteral(".") << -1.0;
  for (const char *u : {"", "UNKNOWN", "MM", "METER/SEC", "FATHOM", "FOOTS"})
    QTest::newRow(*u ? u : "empty") << QString::fromLatin1(u) << -1.0;
}

void WellFileParserTests::depthAliases()
{
  QFETCH(QString, unit);
  QFETCH(double, scale);
  const auto parsed = paleo::wellnumeric::depthScaleToMetres(unit);
  QCOMPARE(parsed.has_value(), scale > 0);
  if (parsed)
  {
    QCOMPARE(*parsed, scale);
    QCOMPARE(*paleo::wellnumeric::depthScaleToMetres(QStringLiteral(" ") + unit + QStringLiteral(" ")), scale);
  }
}

void WellFileParserTests::acousticUnitAliases_data()
{
  QTest::addColumn<QString>("unit");
  QTest::addColumn<double>("scale");
  for (const char *u : {"US/M", "USEC/M", "MICROSEC/M", "US/METER"})
    QTest::newRow(u) << QString::fromLatin1(u) << 1.0;
  for (const char *u : {"US/FT", "USEC/FT", "MICROSEC/FT", "US/FOOT"})
    QTest::newRow(u) << QString::fromLatin1(u) << 1.0 / 0.3048;
  // 空单位 = 遗留数据无元数据，按 µs/m 假设（乘 1）；未知非空单位拒绝。
  QTest::newRow("empty") << QString() << 1.0;
  for (const char *u : {"MS/M", "S/M", "FT", "US"})
    QTest::newRow(u) << QString::fromLatin1(u) << -1.0;
}

void WellFileParserTests::acousticUnitAliases()
{
  QFETCH(QString, unit);
  QFETCH(double, scale);
  const auto parsed = paleo::wellnumeric::acousticScaleToUsPerM(unit);
  QCOMPARE(parsed.has_value(), scale > 0);
  if (parsed)
    QCOMPARE(*parsed, scale);
  // 大小写与前后空白不敏感（LAS 头字段常态）。
  if (!unit.isEmpty() && parsed)
    QCOMPARE(*paleo::wellnumeric::acousticScaleToUsPerM(
                 QStringLiteral(" ") + unit.toLower() + QStringLiteral(" ")),
             scale);
}

void WellFileParserTests::densityUnitAliases_data()
{
  QTest::addColumn<QString>("unit");
  QTest::addColumn<double>("scale");
  for (const char *u : {"G/CC", "G/CM3", "G/C3", "GCM3", "GM/CC"})
    QTest::newRow(u) << QString::fromLatin1(u) << 1.0;
  for (const char *u : {"KG/M3", "KG/M^3", "KGM3"})
    QTest::newRow(u) << QString::fromLatin1(u) << 0.001;
  QTest::newRow("empty") << QString() << 1.0;
  for (const char *u : {"KG", "CC", "G", "N/M3"})
    QTest::newRow(u) << QString::fromLatin1(u) << -1.0;
}

void WellFileParserTests::densityUnitAliases()
{
  QFETCH(QString, unit);
  QFETCH(double, scale);
  const auto parsed = paleo::wellnumeric::densityScaleToGPerCc(unit);
  QCOMPARE(parsed.has_value(), scale > 0);
  if (parsed)
    QCOMPARE(*parsed, scale);
}

// #561：流式逐行入口与整读版同核同口径——四型 ×（LF/CRLF/孤 CR、UTF-8
// BOM、GB18030、列名头）对拍，外加 runningHash 与「readAll 后整段哈希」等价。
void WellFileParserTests::streamingDeviceEntryMatchesWholeRead()
{
  QStringEncoder gbEnc(QStringLiteral("GB18030"));
  const QList<QByteArray> topsCases = {
      QByteArray("W1 T1 100\nW1 T2 -999.25\n"),                     // LF
      QByteArray("# h\r\nW1 T1 100\r\nW1 T2 x\r\n"),            // CRLF + 拒收行
      QByteArray("W1 T1 100\rW1 T2 -999.25\r"),                     // 孤 CR（旧 Mac）
      QByteArray("\xEF\xBB\xBF# bom\nW1 T1 100\nW1 T2 -999.25\n"),  // UTF-8 BOM
      gbEnc.encode(QStringLiteral("井1 顶1 100\n井2 顶2 -999.25\n")), // GB18030 井名
      QByteArray("#wellName topName DepthMD\r\nW1 T1 100\r\nW1 T2 bad\r\n"), // 列名头
  };
  for (const QByteArray &bytes : topsCases)
  {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("tops.dat"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QCOMPARE(f.write(bytes), qint64(bytes.size()));
    }
    QFile dev(path);
    QVERIFY(dev.open(QIODevice::ReadOnly));
    QCryptographicHash running(QCryptographicHash::Sha256);
    QString ioErr;
    WellParseReport devReport;
    const auto streamed = parseWellTopsDevice(&dev, &running, &devReport, &ioErr);
    QVERIFY2(streamed.has_value(), qPrintable(ioErr));
    QCOMPARE(QString::fromLatin1(running.result().toHex()),
             QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
    WellParseReport textReport;
    const auto whole = parseWellTopsText(bytes, &textReport);
    QCOMPARE(streamed->size(), whole.size());
    for (int i = 0; i < whole.size(); ++i)
    {
      QCOMPARE((*streamed)[i].wellName, whole[i].wellName);
      QCOMPARE((*streamed)[i].topName, whole[i].topName);
      QCOMPARE((*streamed)[i].md, whole[i].md);
    }
    QCOMPARE(devReport.acceptedRows, textReport.acceptedRows);
    QCOMPARE(devReport.rejectedRows, textReport.rejectedRows);
    QCOMPARE(devReport.sentinelHits, textReport.sentinelHits);
    QCOMPARE(devReport.blankCells, textReport.blankCells);
    QCOMPARE(devReport.invalidCells, textReport.invalidCells);
    QCOMPARE(devReport.issues.join(QLatin1Char(';')),
             textReport.issues.join(QLatin1Char(';')));
  }

  // 井口 / 时深 / 井斜：同一流式骨架（行界机共用），各取一组混合行界对拍。
  {
    const QByteArray bytes = "\xEF\xBB\xBFW1 10 20 1 100\r\nW2 bad 30 2 200\n";
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("heads.dat"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QCOMPARE(f.write(bytes), qint64(bytes.size()));
    }
    QFile dev(path);
    QVERIFY(dev.open(QIODevice::ReadOnly));
    QString ioErr;
    WellParseReport devReport, textReport;
    const auto streamed = parseWellHeadDevice(&dev, nullptr, &devReport, &ioErr);
    QVERIFY2(streamed.has_value(), qPrintable(ioErr));
    const auto whole = parseWellHeadText(bytes, &textReport);
    QCOMPARE(streamed->size(), whole.size());
    for (int i = 0; i < whole.size(); ++i)
    {
      QCOMPARE((*streamed)[i].name, whole[i].name);
      QCOMPARE((*streamed)[i].x, whole[i].x);
      QCOMPARE((*streamed)[i].td, whole[i].td);
    }
    QCOMPARE(devReport.rejectedRows, textReport.rejectedRows);
    QCOMPARE(devReport.issues.join(QLatin1Char(';')),
             textReport.issues.join(QLatin1Char(';')));
  }
  {
    const QByteArray bytes = "# Well : W9\r100 -999.25 100 100\n200\t\t200 200\r";
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("td.dat"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QCOMPARE(f.write(bytes), qint64(bytes.size()));
    }
    QFile dev(path);
    QVERIFY(dev.open(QIODevice::ReadOnly));
    QString ioErr;
    WellParseReport devReport, textReport;
    const auto streamed = parseTimeDepthDevice(&dev, nullptr, &devReport, &ioErr);
    QVERIFY2(streamed.has_value(), qPrintable(ioErr));
    const auto whole = parseTimeDepthText(bytes, &textReport);
    QCOMPARE(streamed->wellName, whole.wellName);
    QCOMPARE(streamed->rows.size(), whole.rows.size());
    QCOMPARE(devReport.acceptedRows, textReport.acceptedRows);
    QCOMPARE(devReport.issues.join(QLatin1Char(';')),
             textReport.issues.join(QLatin1Char(';')));
  }
  {
    const QByteArray bytes = "# Well : W9\n100 10 45\r\nbad 20 90\n";
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("dev.dat"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QCOMPARE(f.write(bytes), qint64(bytes.size()));
    }
    QFile dev(path);
    QVERIFY(dev.open(QIODevice::ReadOnly));
    QString ioErr;
    WellParseReport devReport, textReport;
    const auto streamed = parseDeviationDevice(&dev, nullptr, &devReport, &ioErr);
    QVERIFY2(streamed.has_value(), qPrintable(ioErr));
    const auto whole = parseDeviationText(bytes, &textReport);
    QCOMPARE(streamed->wellName, whole.wellName);
    QCOMPARE(streamed->stations.size(), whole.stations.size());
    QCOMPARE(devReport.rejectedRows, textReport.rejectedRows);
    QCOMPARE(devReport.issues.join(QLatin1Char(';')),
             textReport.issues.join(QLatin1Char(';')));
  }
}

// #671：Sheet1 上 WELL_NAME / TOP_NAME / HORIZON_NAME 仍对上井名或层位。
void WellFileParserTests::sheet1WellNameHeaderReadsOneTop()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("Sheet1.csv"));
  QVERIFY(writeCsv(path, "WELL_NAME,TOP,MD\nA1,D61,100\n"));
  const auto table = paleo::io::readWellTable(path);
  QVERIFY2(table.error.isEmpty(), qPrintable(table.error));
  QCOMPARE(table.tops.size(), 1);
  QCOMPARE(table.tops[0].wellName, QStringLiteral("A1"));
  QCOMPARE(table.tops[0].topName, QStringLiteral("D61"));
  QVERIFY(table.tops[0].hasMd);
  QCOMPARE(table.tops[0].md, 100.0);

  const QString topName = dir.filePath(QStringLiteral("top/Sheet1.csv"));
  QVERIFY(writeCsv(topName, "WELL_NAME,TOP_NAME,MD\nA1,D62,110\n"));
  const auto namedTop = paleo::io::readWellTable(topName);
  QCOMPARE(namedTop.tops.size(), 1);
  QCOMPARE(namedTop.tops[0].wellName, QStringLiteral("A1"));
  QCOMPARE(namedTop.tops[0].topName, QStringLiteral("D62"));
  QCOMPARE(namedTop.tops[0].md, 110.0);

  const QString horizon = dir.filePath(QStringLiteral("horizon/Sheet1.csv"));
  QVERIFY(writeCsv(horizon, "WELL_NAME,HORIZON_NAME,MD\nA1,D63,120\n"));
  const auto namedHorizon = paleo::io::readWellTable(horizon);
  QCOMPARE(namedHorizon.tops.size(), 1);
  QCOMPARE(namedHorizon.tops[0].wellName, QStringLiteral("A1"));
  QCOMPARE(namedHorizon.tops[0].topName, QStringLiteral("D63"));
  QCOMPARE(namedHorizon.tops[0].md, 120.0);

  // TOP_NAME 在前时不得被井名别名 NAME 抢走。
  const QString ordered = dir.filePath(QStringLiteral("order/Sheet1.csv"));
  QVERIFY(writeCsv(ordered, "TOP_NAME,WELL_NAME,MD\nD61,A1,100\n"));
  const auto swapped = paleo::io::readWellTable(ordered);
  QCOMPARE(swapped.tops.size(), 1);
  QCOMPARE(swapped.tops[0].wellName, QStringLiteral("A1"));
  QCOMPARE(swapped.tops[0].topName, QStringLiteral("D61"));
  QCOMPARE(swapped.tops[0].md, 100.0);
}

// #671：注释头里的底深列不得写成顶深 MD。
void WellFileParserTests::baseMdHeaderIsNotStoredAsTopMd()
{
  for (const char *header : {"# wellName topName BASE_MD\n", "# wellName topName BOTTOM_MD\n"})
  {
    const auto tops = parseWellTopsText(QByteArray(header) + "A1 D61 1500\n");
    for (const auto &top : tops)
      QVERIFY(!top.hasMd);
    QVERIFY(tops.isEmpty());
  }
}

// #671：同时有 MD 与 BASE_MD 时，顶深只取 MD 列。仅有 BASE_MD 时不占顶深。
void WellFileParserTests::topDepthComesFromMdNotBaseMd()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("layers.csv"));
  QVERIFY(writeCsv(path, "WELL,TOP,MD,BASE_MD\nA1,D61,100,80\n"));
  const auto table = paleo::io::readWellTable(path);
  QVERIFY2(table.error.isEmpty(), qPrintable(table.error));
  QCOMPARE(table.tops.size(), 1);
  QCOMPARE(table.tops[0].wellName, QStringLiteral("A1"));
  QCOMPARE(table.tops[0].topName, QStringLiteral("D61"));
  QVERIFY(table.tops[0].hasMd);
  QCOMPARE(table.tops[0].md, 100.0);

  const QString baseOnly = dir.filePath(QStringLiteral("base.csv"));
  QVERIFY(writeCsv(baseOnly, "WELL,TOP,BASE_MD\nA1,D61,80\n"));
  QVERIFY(paleo::io::readWellTable(baseOnly).tops.isEmpty());

  const auto named = parseWellTopsText(QByteArrayLiteral("# WELL TOP MD BASE_MD\nA1 D61 100 80\n"));
  QCOMPARE(named.size(), 1);
  QVERIFY(named[0].hasMd);
  QCOMPARE(named[0].md, 100.0);
  QCOMPARE(named[0].wellName, QStringLiteral("A1"));
  QCOMPARE(named[0].topName, QStringLiteral("D61"));

  const auto reversed = parseWellTopsText(QByteArrayLiteral("# WELL TOP BASE_MD MD\nA1 D61 80 100\n"));
  QCOMPARE(reversed.size(), 1);
  QVERIFY(reversed[0].hasMd);
  QCOMPARE(reversed[0].md, 100.0);
}

void WellFileParserTests::combinedTopsAndBases_data()
{
  QTest::addColumn<bool>("workbook");
  QTest::newRow("csv") << false;
  QTest::newRow("xlsx") << true;
}

void WellFileParserTests::combinedTopsAndBases()
{
  QFETCH(bool, workbook);
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto path = dir.filePath(workbook ? QStringLiteral("layers.xlsx") : QStringLiteral("layers.csv"));
  const QVector<QStringList> rows{{"WELL", "TOP", "MD", "TVD", "BASE_MD", "BASE_TVD"},
                                {QStringLiteral("井甲"), "D61", "100", "90", "120", "108"},
                                {QStringLiteral("井甲"), "D62", "-99999", "108", "-99999", "126"}};
  if (workbook)
    QVERIFY(!writeXlsxMulti(path, {{QStringLiteral("分层"), rows}}).isEmpty());
  else {
    QByteArray text;
    for (const auto &row : rows) text += row.join(',').toUtf8() + '\n';
    QVERIFY(writeCsv(path, text));
  }
  QVector<WellTopRecord> bases(1);
  const auto combined = paleo::io::readWellTable(path, {}, &bases);
  QVERIFY2(combined.error.isEmpty(), qPrintable(combined.error));
  QCOMPARE(combined.tops.size(), 2);
  QCOMPARE(bases.size(), 2);
  QCOMPARE(bases[0].wellName, QStringLiteral("井甲"));
  QCOMPARE(bases[0].topName, QStringLiteral("D61"));
  QCOMPARE(bases[0].md, 120.0);
  QCOMPARE(bases[0].tvd, 108.0);
  QVERIFY(!bases[1].hasMd);
  QVERIFY(bases[1].hasTvd);
  QCOMPARE(bases[1].tvd, 126.0);
  const auto oldTable = paleo::io::readWellTable(path);
  const auto oldBases = paleo::io::readWellTableBases(path);
  QCOMPARE(combined.normalized, oldTable.normalized);
  QCOMPARE(paleo::io::writeWellLayerTable(combined.tops, bases),
           paleo::io::writeWellLayerTable(oldTable.tops, oldBases));
  const auto missing = paleo::io::readWellTable(dir.filePath("missing.csv"), {}, &bases);
  QVERIFY(!missing.error.isEmpty());
  QVERIFY(bases.isEmpty());
}

// finding-58：分层表（无坐标列）之后的纯井口页，井口坐标此前被静默整表
// 丢弃——井口表与分层表同库时井位全失且无任何提示。
void WellFileParserTests::stratificationThenWellHeadSheetKeepsHeads()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("mixed.xlsx"));
  QVERIFY(!writeXlsxMulti(path,
                          {{QStringLiteral("分层"),
                            {{QStringLiteral("井号"), QStringLiteral("层位"), QStringLiteral("顶深")},
                             {QStringLiteral("A1"), QStringLiteral("D61"), QStringLiteral("100")},
                             {QStringLiteral("A1"), QStringLiteral("D62"), QStringLiteral("120")}}},
                           {QStringLiteral("井口"),
                            {{QStringLiteral("井号"), QStringLiteral("X"), QStringLiteral("Y")},
                             {QStringLiteral("A1"), QStringLiteral("500000"), QStringLiteral("4400000")}}}})
              .isEmpty());

  const auto table = paleo::io::readWellTable(path);
  QVERIFY2(table.error.isEmpty(), qPrintable(table.error));
  // 层位+深度优先：整表仍判为分层（不被后页翻回井口）。
  QCOMPARE(table.type, QStringLiteral("well_stratification"));
  QCOMPARE(table.tops.size(), 2);
  QCOMPARE(table.tops.at(0).topName, QStringLiteral("D61"));
  // 井口页的坐标必须保留——旧实现在 parseSheet 里被整页丢弃。
  QCOMPARE(table.heads.size(), 1);
  QCOMPARE(table.heads.first().name, QStringLiteral("A1"));
  QCOMPARE(table.heads.first().x, 500000.0);
  QCOMPARE(table.heads.first().y, 4400000.0);

  // 底界仍只取底界列（分层页无底界列 → 空）。
  const auto bases = paleo::io::readWellTableBases(path);
  QVERIFY(bases.isEmpty());
}

// issue-796 / finding-61：.dat 的底界注释按「井名+层名」哈希索引匹配
// （此前逐条 find_if 是 O(底界×顶界)）；同时钉 64 MB 有界读入口仍能正常
// 解析常规 .dat（闸只挡大小，不改口径）。
void WellFileParserTests::layerIntervalDatBasesMatchByKey()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("layers.dat"));
  const QByteArray dat =
      "# WELL TOP MD\n"
      "A1 D61 100\n"
      "A1 D62 120\n"
      "B2 D61 80\n"
      "# PaleoLayerInterval: {\"well\":\"A1\",\"layer\":\"D62\",\"topMd\":120,\"baseMd\":140}\n"
      "# PaleoLayerInterval: {\"well\":\"B2\",\"layer\":\"D61\",\"topMd\":80,\"baseMd\":95}\n"
      "# PaleoLayerInterval: {\"well\":\"B2\",\"layer\":\"D62\",\"topMd\":999,\"baseMd\":1000}\n"
      "# PaleoLayerInterval: {\"well\":\"A1\",\"layer\":\"D61\",\"topMd\":100,\"baseMd\":115}\n";
  QVERIFY(writeCsv(path, dat));

  const auto bases = paleo::io::readWellTableBases(path);
  QCOMPARE(bases.size(), 3); // 第 3 条（B2/D62）无对应顶界 → 不匹配
  QCOMPARE(bases.at(0).wellName, QStringLiteral("A1"));
  QCOMPARE(bases.at(0).topName, QStringLiteral("D62"));
  QVERIFY(bases.at(0).hasMd);
  QCOMPARE(bases.at(0).md, 140.0);
  QCOMPARE(bases.at(1).wellName, QStringLiteral("B2"));
  QCOMPARE(bases.at(1).topName, QStringLiteral("D61"));
  QCOMPARE(bases.at(1).md, 95.0);
  QCOMPARE(bases.at(2).wellName, QStringLiteral("A1"));
  QCOMPARE(bases.at(2).topName, QStringLiteral("D61"));
  QCOMPARE(bases.at(2).md, 115.0);

  // 同文件写入侧（writeWellLayerTable 的哈希索引）round-trip：底界随顶界
  // 一起序列化，读回仍按井名+层名对得上。
  const auto tops = parseWellTopsText(dat);
  QCOMPARE(tops.size(), 3);
  const auto written = paleo::io::writeWellLayerTable(tops, bases);
  const QString out = dir.filePath(QStringLiteral("roundtrip.dat"));
  QVERIFY(writeCsv(out, written));
  const auto reparsed = paleo::io::readWellTableBases(out);
  QCOMPARE(reparsed.size(), bases.size());
  for (int i = 0; i < bases.size(); ++i)
  {
    QCOMPARE(reparsed.at(i).wellName, bases.at(i).wellName);
    QCOMPARE(reparsed.at(i).topName, bases.at(i).topName);
    QCOMPARE(reparsed.at(i).md, bases.at(i).md);
  }
}

void WellFileParserTests::chineseHeadersKeepAxisAndBaseDepth()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  const QString swapped = dir.filePath(QStringLiteral("swap.csv"));
  QVERIFY(writeCsv(swapped, QStringLiteral("井号,X（纵坐标）,Y（横坐标）\nA1,2361000,303500\n").toUtf8()));
  const auto swapTable = paleo::io::readWellTable(swapped);
  QVERIFY2(swapTable.error.isEmpty(), qPrintable(swapTable.error));
  QCOMPARE(swapTable.mapping.value(QStringLiteral("x")).toString(), QStringLiteral("Y（横坐标）"));
  QCOMPARE(swapTable.mapping.value(QStringLiteral("y")).toString(), QStringLiteral("X（纵坐标）"));
  QCOMPARE(swapTable.heads.size(), 1);
  QCOMPARE(swapTable.heads[0].x, 303500.0);
  QCOMPARE(swapTable.heads[0].y, 2361000.0);

  const QString utm = dir.filePath(QStringLiteral("utm.csv"));
  QVERIFY(writeCsv(utm, QStringLiteral("井号,井口横坐标X_UTM49N(m),井口纵坐标Y_UTM49N(m)\nA1,233240.46,3997621.12\n").toUtf8()));
  const auto utmTable = paleo::io::readWellTable(utm);
  QVERIFY2(utmTable.error.isEmpty(), qPrintable(utmTable.error));
  QCOMPARE(utmTable.mapping.value(QStringLiteral("x")).toString(), QStringLiteral("井口横坐标X_UTM49N(m)"));
  QCOMPARE(utmTable.heads.size(), 1);
  QCOMPARE(utmTable.heads[0].x, 233240.46);

  const QString bottom = dir.filePath(QStringLiteral("bottom.csv"));
  QVERIFY(writeCsv(bottom, QStringLiteral("井号,横坐标,纵坐标,井底横坐标,邻井井号\nA1,100,200,999,B2\n").toUtf8()));
  const auto bottomTable = paleo::io::readWellTable(bottom);
  QVERIFY2(bottomTable.error.isEmpty(), qPrintable(bottomTable.error));
  QCOMPARE(bottomTable.mapping.value(QStringLiteral("well")).toString(), QStringLiteral("井号"));
  QCOMPARE(bottomTable.mapping.value(QStringLiteral("x")).toString(), QStringLiteral("横坐标"));
  QCOMPARE(bottomTable.heads.size(), 1);
  QCOMPARE(bottomTable.heads[0].name, QStringLiteral("A1"));
  QCOMPARE(bottomTable.heads[0].x, 100.0);
  QCOMPARE(bottomTable.heads[0].y, 200.0);

  const QString dup = dir.filePath(QStringLiteral("dup.csv"));
  QVERIFY(writeCsv(dup, QStringLiteral("井号,横坐标,纵坐标,横坐标\nA1,100,200,300\n").toUtf8()));
  const auto dupTable = paleo::io::readWellTable(dup);
  QVERIFY2(!dupTable.error.isEmpty(), qPrintable(dupTable.error));
  QVERIFY(dupTable.heads.isEmpty());

  const QString layers = dir.filePath(QStringLiteral("interval.csv"));
  QVERIFY(writeCsv(layers, QStringLiteral("井号,层位,顶界深度,底界深度\nA1,D61,100,180\n").toUtf8()));
  QVector<WellTopRecord> bases;
  const auto layerTable = paleo::io::readWellTable(layers, {}, &bases);
  QVERIFY2(layerTable.error.isEmpty(), qPrintable(layerTable.error));
  QCOMPARE(layerTable.tops.size(), 1);
  QVERIFY(layerTable.tops[0].hasMd);
  QCOMPARE(layerTable.tops[0].md, 100.0);
  QCOMPARE(bases.size(), 1);
  QVERIFY(bases[0].hasMd);
  QCOMPARE(bases[0].md, 180.0);

  WellParseReport report;
  const auto baseOnly = parseWellTopsText(QStringLiteral("# 井号 层位 底界深度\nA1 D61 1500\n").toUtf8(), &report);
  QVERIFY(baseOnly.isEmpty());
  QVERIFY(!report.issues.isEmpty());

  const auto both = parseWellTopsText(QStringLiteral("# 井号 层位 顶界深度 底界深度\nA1 D61 100 180\n").toUtf8());
  QCOMPARE(both.size(), 1);
  QVERIFY(both[0].hasMd);
  QCOMPARE(both[0].md, 100.0);
  QCOMPARE(both[0].wellName, QStringLiteral("A1"));
  QCOMPARE(both[0].topName, QStringLiteral("D61"));
}

QTEST_GUILESS_MAIN(WellFileParserTests)
#include "tst_wellfileparsers.moc"

// 分层表带井口坐标列但源 CRS 未知时不得整表拒绝（paleo_comp_data 分层总表
// 被「井点坐标系未知，不能转换到工程坐标系」拦死的回归）：井位以井口表为
// 主，分层表头坐标是附带信息；井口表自身的空 CRS 硬闸（#664）不变。
void WellFileParserTests::stratTableWithoutSourceCrsKeepsImporting()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("分层数据.csv"));
  QVERIFY(writeCsv(path, "WELL_NAME,X,Y,TOP,MD\nA1,500000,4400000,D61,100\n"));
  QVariantMap mapping;
  mapping.insert(QStringLiteral("projectCrs"), QStringLiteral("EPSG:32649"));
  const auto table = paleo::io::readWellTable(path, mapping);
  QVERIFY2(table.error.isEmpty(), qPrintable(table.error));
  QCOMPARE(table.type, QStringLiteral("well_stratification"));
  QCOMPARE(table.tops.size(), 1);
  QCOMPARE(table.tops[0].wellName, QStringLiteral("A1"));
  QCOMPARE(table.tops[0].md, 100.0);

  // 井口表没有源 CRS 时仍按 #664 拒绝（坐标是主数据）。
  const QString headPath = dir.filePath(QStringLiteral("井口.csv"));
  QVERIFY(writeCsv(headPath, "WELL_NAME,X,Y\nA1,500000,4400000\n"));
  const auto head = paleo::io::readWellTable(headPath, mapping);
  QVERIFY(!head.error.isEmpty());
  QVERIFY(head.error.contains(QStringLiteral("井点坐标系未知")));
}

void WellFileParserTests::trailingGb18030IsNotUtf8Replacement()
{
  // A-01：文件停在半截 UTF-8 / 完整 GBK「唰」(E0 A7) 上，不得存成 U+FFFD。
  // 完整 UTF-8 码点收尾仍是 UTF-8。
  const auto streamedTops = [](const QByteArray &bytes, QVector<WellTopRecord> *rows, QString *ioErr) {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("tops.txt"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) return false;
    f.close();
    QFile dev(path);
    if (!dev.open(QIODevice::ReadOnly)) return false;
    WellParseReport report;
    const auto streamed = parseWellTopsDevice(&dev, nullptr, &report, ioErr);
    if (!streamed) return false;
    *rows = *streamed;
    return true;
  };
  QByteArray gbk("# wellName MD topName\nW1 100 ");
  gbk.append('\xE0');
  gbk.append('\xA7');
  QVector<WellTopRecord> streamed;
  QString ioErr;
  QVERIFY2(streamedTops(gbk, &streamed, &ioErr), qPrintable(ioErr));
  const auto whole = parseWellTopsText(gbk);
  QCOMPARE(streamed.size(), 1);
  QCOMPARE(whole.size(), 1);
  QCOMPARE(streamed[0].wellName, QStringLiteral("W1"));
  QCOMPARE(streamed[0].md, 100.0);
  QCOMPARE(streamed[0].topName, whole[0].topName);
  QVERIFY(!streamed[0].topName.contains(QChar(0xFFFD)));
  QStringDecoder gb(QStringLiteral("GB18030"), QStringConverter::Flag::Stateless);
  QCOMPARE(streamed[0].topName, gb.decode(QByteArray::fromHex("E0A7")));

  QByteArray utf8("# wellName MD topName\nW1 100 ");
  utf8 += QStringLiteral("井").toUtf8();
  QVERIFY2(streamedTops(utf8, &streamed, &ioErr), qPrintable(ioErr));
  const auto wholeUtf = parseWellTopsText(utf8);
  QCOMPARE(streamed.size(), 1);
  QCOMPARE(streamed[0].topName, wholeUtf[0].topName);
  QCOMPARE(streamed[0].topName, QStringLiteral("井"));
  QVERIFY(!streamed[0].topName.contains(QChar(0xFFFD)));
}

void WellFileParserTests::failedBaseReadDoesNotRewriteTops()
{
  // A-02：底界读失败或超过 64MB 限额时不得把空底界写回。没有底界行的成功读仍是空 error。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString headerless = dir.filePath(QStringLiteral("nobase.csv"));
  QVERIFY(writeCsv(headerless, "WELL,TOP,MD\nA1,D61,100\n"));
  QString err;
  QVERIFY(paleo::io::readWellTableBases(headerless, &err).isEmpty());
  QVERIFY(err.isEmpty());
  const QString missing = dir.filePath(QStringLiteral("missing.csv"));
  QVERIFY(paleo::io::readWellTableBases(missing, &err).isEmpty());
  QVERIFY(!err.isEmpty());

  const QString project = dir.filePath(QStringLiteral("project"));
  const QString overlay = dir.filePath(QStringLiteral("project/overlay"));
  QVERIFY(QDir().mkpath(project));
  QVERIFY(QDir().mkpath(overlay));
  DataCatalog live;
  QVERIFY2(live.open(project, &err), qPrintable(err));
  auto staging = live.createStagingCopy(overlay);
  QVERIFY(staging);

  CatalogEntity well;
  well.id = staging->nextEntityId(QStringLiteral("well"));
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("A1");
  QVERIFY2(staging->addEntity(well, &err), qPrintable(err));

  CatalogAsset tdAsset;
  tdAsset.id = staging->nextAssetId();
  tdAsset.type = QStringLiteral("time_depth");
  tdAsset.format = QStringLiteral("dat");
  tdAsset.displayName = QStringLiteral("td.dat");
  QVERIFY2(staging->addAsset(tdAsset, &err), qPrintable(err));
  CatalogVersion td;
  td.id = staging->nextVersionId();
  td.assetId = tdAsset.id;
  td.stage = QStringLiteral("RAW");
  td.versionNumber = 1;
  td.managed = true;
  td.fileName = QStringLiteral("td.dat");
  const QByteArray tdText("# Well : A1\n0 0 0 0\n200 0 200 200\n");
  QVERIFY2(placeManaged(overlay, td, tdText, 0, &err), qPrintable(err));
  QVERIFY2(staging->addVersion(td, &err), qPrintable(err));
  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = well.id;
  link.assetId = tdAsset.id;
  link.role = QStringLiteral("time_depth");
  link.isPrimary = true;
  QVERIFY2(staging->addLink(link, &err), qPrintable(err));

  CatalogAsset strat;
  strat.id = staging->nextAssetId();
  strat.type = QStringLiteral("well_stratification");
  strat.format = QStringLiteral("dat");
  strat.displayName = QStringLiteral("layers.dat");
  QVERIFY2(staging->addAsset(strat, &err), qPrintable(err));
  CatalogVersion raw;
  raw.id = staging->nextVersionId();
  raw.assetId = strat.id;
  raw.stage = QStringLiteral("RAW");
  raw.versionNumber = 1;
  raw.managed = true;
  raw.fileName = QStringLiteral("layers.dat");
  raw.extra.insert(QStringLiteral("wellTableParsed"), true);
  const QByteArray head =
      "# PaleoDepthBasis: explicit\n"
      "A1 D61 -999.25 -999.25 -999.25 -999.25 100\n"
      "# PaleoLayerInterval: {\"well\":\"A1\",\"layer\":\"D61\",\"topTvd\":100,\"baseTvd\":150}\n";
  const qint64 over = 64ll * 1024 * 1024 + 64;
  QVERIFY2(placeManaged(overlay, raw, head, over, &err), qPrintable(err));
  QVERIFY2(staging->addVersion(raw, &err), qPrintable(err));
  const QString rawPath = staging->versionFilePath(raw);
  QVERIFY(QFileInfo(rawPath).size() > 64ll * 1024 * 1024);
  err.clear();
  QVERIFY(paleo::io::readWellTableBases(rawPath, &err).isEmpty());
  QVERIFY(err.contains(QStringLiteral("too large")));

  ImportSession session;
  session.projectDir = project;
  session.stagingRoot = overlay;
  session.cat = std::move(staging);
  err.clear();
  QVERIFY(!paleo::io::resolveImportedWellDepths(session, &err));
  QVERIFY2(err.contains(QStringLiteral("too large")), qPrintable(err));
  QCOMPARE(session.cat->versionsForAsset(strat.id).size(), 1);
  QFile kept(rawPath);
  QVERIFY(kept.open(QIODevice::ReadOnly));
  QVERIFY(kept.read(4096).contains("PaleoLayerInterval"));
}

void WellFileParserTests::managedRawPublishesFinishedBytesOnly()
{
  // A-03：flush/close 失败不得发布半截文件。成功时目标字节等于源，且不留 .partial。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString source = dir.filePath(QStringLiteral("managed.las"));
  const QByteArray payload(
      "~VERSION INFORMATION\n"
      " VERS. 2.0 : CWLS LOG ASCII STANDARD - VERSION 2.0\n"
      " WRAP. NO : ONE LINE PER DEPTH STEP\n"
      "~WELL INFORMATION\n"
      " WELL. A1 : Well\n"
      "~CURVE INFORMATION\n"
      " DEPT.M : Depth\n"
      " GR.GAPI : Gamma\n"
      "~ASCII LOG DATA\n"
      " 100.0 50.0\n");
  QVERIFY(writeCsv(source, payload));
  const QString project = dir.filePath(QStringLiteral("project"));
  PaleoProjectStore store;
  DataImportService importer(&store);
  importer.setProjectDir(project);
  QVERIFY2(importer.catalogWritable(), qPrintable(importer.catalogOpenError()));
  DataImportService::ImportOptions options;
  options.linkExternal = false;
  QString error;
  const DataImportService::ImportResult res = importer.importProjectFileEx(source, options, &error);
  QVERIFY2(res.outcome == DataImportService::ImportOutcome::Imported, qPrintable(error));
  const auto versions = importer.catalog()->versionsForAsset(res.assetId);
  QCOMPARE(versions.size(), 1);
  QVERIFY(versions.first().managed);
  const QString abs = importer.absolutePathForVersion(versions.first());
  QVERIFY(!abs.isEmpty());
  QFile out(abs);
  QVERIFY(out.open(QIODevice::ReadOnly));
  QCOMPARE(out.readAll(), payload);
  QCOMPARE(versions.first().sha256,
           QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex()));
  QVERIFY(!QFile::exists(abs + QStringLiteral(".partial")));

  // 失败分支：用同名普通文件阻塞 artifacts/raw 发布目录，提交阶段必须失败回滚，
  // 不登记资产版本、不覆盖阻塞文件，且 staging 内不得残留 .partial 或半截文件。
  const QString blockedProject = dir.filePath(QStringLiteral("project_blocked"));
  PaleoProjectStore blockedStore;
  DataImportService blockedImporter(&blockedStore);
  blockedImporter.setProjectDir(blockedProject);
  QVERIFY2(blockedImporter.catalogWritable(), qPrintable(blockedImporter.catalogOpenError()));
  QVERIFY(QDir(blockedProject).mkpath(QStringLiteral("artifacts")));
  const QString rawBlocker = QDir(blockedProject).filePath(QStringLiteral("artifacts/raw"));
  QVERIFY(writeCsv(rawBlocker, "blocker"));
  error.clear();
  const DataImportService::ImportResult failed =
      blockedImporter.importProjectFileEx(source, options, &error);
  QVERIFY(failed.outcome != DataImportService::ImportOutcome::Imported);
  QCOMPARE(failed.outcome, DataImportService::ImportOutcome::Failed);
  QVERIFY(!error.isEmpty());
  QVERIFY(blockedImporter.catalog()->assets().isEmpty());
  QFile blockerCheck(rawBlocker);
  QVERIFY(blockerCheck.open(QIODevice::ReadOnly));
  QCOMPARE(blockerCheck.readAll(), QByteArray("blocker"));
  const QString stagingDir = QDir(blockedProject).filePath(QStringLiteral("artifacts/staging"));
  if (QDir(stagingDir).exists())
  {
    QDirIterator it(stagingDir, QDir::Files | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    QVERIFY2(!it.hasNext(), "failed managed import must not leave staged or .partial files");
  }
}

void WellFileParserTests::oversizedWellTextIsNotAnEmptySuccess()
{
  // A-05：预览/框架读井表与导入共用 LasParser::fileSizeLimit。超限是失败，不是空表成功。
  struct RestoreLimit
  {
    qint64 saved = LasParser::fileSizeLimit();
    ~RestoreLimit() { LasParser::setFileSizeLimit(saved); }
  } restore;
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("heads.txt"));
  QVERIFY(writeCsv(path, "W1 10 20 1 100\n"));
  LasParser::setFileSizeLimit(8);
  QVector<WellHeadRecord> heads;
  QString error;
  QVERIFY(!readWellHeads(path, heads, &error));
  QVERIFY(heads.isEmpty());
  QVERIFY(error.contains(QStringLiteral("too large")));
  QVector<WellTopRecord> tops;
  QVERIFY(!readWellTops(path, tops, &error));
  QVERIFY(tops.isEmpty());
  TimeDepthTable table;
  QVERIFY(!readTimeDepth(path, table, &error));
  QVERIFY(table.rows.isEmpty());
  const QString missing = dir.filePath(QStringLiteral("missing.txt"));
  QVERIFY(!readWellHeads(missing, heads, &error));
  QVERIFY(!error.contains(QStringLiteral("too large")));
  LasParser::setFileSizeLimit(restore.saved);
  QVERIFY2(readWellHeads(path, heads, &error), qPrintable(error));
  QCOMPARE(heads.size(), 1);
  QCOMPARE(heads[0].name, QStringLiteral("W1"));
}
