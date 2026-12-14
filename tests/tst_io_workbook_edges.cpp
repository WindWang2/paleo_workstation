// 层：测试壳
#include <QtTest>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include "io/cuttingsdoc.h"
#include "io/lasparser.h" // LasParser::fileSizeLimit（大文件闸共用口径）
#include "io/outsourceworkbook.h"
#include "io/sectiontopscsv.h"
#include "io/welllayerintervals.h"
#include "io/welltableconvert.h"
#include "io/welltabletext.h"
#include "io/welltabletypes.h"

namespace
{
QString fixture(const QString &name)
{
  return QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath(
      QStringLiteral("fixtures/io_robustness/") + name);
}

// mkproject mini 数据集件（方向 95 对拍样本；MKPROJECT_MINI_DIR 由 CMake 注入，
// 与 tst_mkprojectfixture 同源指向 tools/reference/mkproject/mini）。
QString mini(const QString &rel)
{
  return QDir(QString::fromLatin1(MKPROJECT_MINI_DIR)).filePath(rel);
}
}
class IoWorkbookEdgeTests : public QObject
{
  Q_OBJECT
private slots:
  void workbookEdgesAreHonest();
  void malformedCellReferencesAreRejected();
  void unorderedCellsRetainTheirColumns();
  void spreadsheetMlTracksMergedAndOutOfOrderCellsPerRow();
  void physicalRowNumbersArePreserved();
  void workbookAdditionalEdges();
  // 方向 69 第二解释源：岩屑录井纯表解析（合成 WorkbookSheet 直调）。
  void cuttingsSheetStandardHeaders();
  void cuttingsSheetDialectHeaders();
  void cuttingsSheetRockNameAndColor();
  void cuttingsSheetMissingColumnIsHonest();
  void cuttingsSheetBadRowsSkippedIntoIssues();
  void cuttingsSheetDescriptionColumnOptional();
  void cuttingsSourceIsPreserved();
  void cuttingsCsvQuotedDelimitersAndNewlines();
  void cuttingsCsvMismatchedColumnsRejectedWithIssue();
  // 方向 95：mkproject mini 数据集对拍——生产链消费的实文件作解析样本
  //（零 QProcess，直读仓内源；断言与 generate.py 写入字面逐一相等）。
  void miniWellHeadSpreadsheetMlMatchesGenerator();
  void miniCuttingsCsvsMatchGenerator();
  // #588（B.4）：csv/txt/tsv 分支整读大小闸（与 xlsx/xml 的 readWorkbook 闸同口径）。
  void cuttingsTextBranchHonorsSizeGate();
  // #1027 批4：井表文本/剖面分层 CSV 是 paleo_io_parse 的独立纯解析面。
  void sectionTopsCsvParsesThroughDelimitedContainer();
  void plainDelimitedWellTableStaysGenericWorkbook();
  // #1027 批5：WorkbookSheet/规范化文本 ↔ 井表记录转换核不依赖 paleo_io 编排。
  void wellTableSheetConversionCoreParsesTopsAndBases();
  void layerIntervalTextConversionRoundTripsInParseCore();
  void wellHeadNormalizedTextConversionIsParseCore();
  // #1027 批8：规范化 .dat 层底界的文件级读取是 parse 层独立完成面。
  void layerIntervalsFileRoundTripsNormalizedDat();
  void layerIntervalsFileMissingIsHonestError();
  void layerIntervalsFileWithoutIntervalsIsEmptySuccess();
};

void IoWorkbookEdgeTests::workbookEdgesAreHonest()
{
  const auto result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("coordinates_edges.xlsx")));
  QVERIFY2(result.ok, qPrintable(result.error));
  QCOMPARE(result.coordinates.size(), 1);
  QCOMPARE(result.coordinates[0].x, 123.5);
  QCOMPARE(result.coordinates[0].y, -45.25);
  QCOMPARE(result.issues.size(), 3); // inline strings 不依赖 sharedStrings.xml
  QVERIFY(result.issues[0].contains(QStringLiteral("第 3 行")));
  QVERIFY(result.issues[1].contains(QStringLiteral("第 4 行")));
  QVERIFY(result.issues[2].contains(QStringLiteral("重复")));
}
void IoWorkbookEdgeTests::malformedCellReferencesAreRejected()
{
  const auto result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("malformed_refs.xlsx")));
  QVERIFY(result.ok);
  QVERIFY(result.coordinates.isEmpty());
  QVERIFY(result.issues.join(QString()).contains(QStringLiteral("B2junk")));
  QVERIFY(result.issues.join(QString()).contains(QStringLiteral("C0")));
}
void IoWorkbookEdgeTests::unorderedCellsRetainTheirColumns()
{
  const auto result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("unordered_cells.xlsx")));
  QVERIFY2(result.ok, qPrintable(result.error));
  QCOMPARE(result.coordinates.size(), 1);
  QCOMPARE(result.coordinates[0].wellName, QStringLiteral("W1"));
  QCOMPARE(result.coordinates[0].x, 123.0);
  QCOMPARE(result.coordinates[0].y, 456.0);
  QVERIFY(result.issues.isEmpty());
}
void IoWorkbookEdgeTests::physicalRowNumbersArePreserved()
{
  const auto result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("physical_rows.xlsx")));
  QVERIFY(result.ok);
  QCOMPARE(result.issues.size(), 1);
  QVERIFY(result.issues[0].contains(QStringLiteral("第 100 行")));
}

void IoWorkbookEdgeTests::spreadsheetMlTracksMergedAndOutOfOrderCellsPerRow()
{
  const QByteArray xml = R"(<Workbook xmlns="urn:schemas-microsoft-com:office:spreadsheet"
      xmlns:ss="urn:schemas-microsoft-com:office:spreadsheet"><Worksheet ss:Name="log"><Table>
      <Row><Cell><Data>header</Data></Cell></Row>
      <Row><Cell ss:Index="3"><Data>C</Data></Cell>
           <Cell ss:Index="1" ss:MergeAcross="2"><Data>overlaps C</Data></Cell>
           <Cell ss:Index="1" ss:MergeAcross="1"><Data>A</Data></Cell>
           <Cell ss:Index="2"><Data>inside merge</Data></Cell><Cell><Data>D</Data></Cell></Row>
      <Row><Cell><Data>next</Data></Cell></Row></Table></Worksheet></Workbook>)";
  const auto workbook = paleo::io::readSpreadsheetMlWorkbook(QStringLiteral("log.xml"), xml);
  QVERIFY2(workbook.ok, qPrintable(workbook.error));
  QCOMPARE(workbook.issues.size(), 2);
  QCOMPARE(workbook.sheets.size(), 1);
  const auto &rows = workbook.sheets.first().rows;
  QCOMPARE(rows.size(), 2);
  QCOMPARE(rows.at(0), (QStringList{"A", "", "C", "D"}));
  QCOMPARE(rows.at(1), QStringList{"next"});
}

void IoWorkbookEdgeTests::workbookAdditionalEdges()
{
  auto result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("duplicate_cells.xlsx")));
  QCOMPARE(result.coordinates.size(), 1);
  QCOMPARE(result.coordinates[0].x, 123.0);
  QCOMPARE(result.issues.size(), 1);
  QVERIFY(result.issues[0].contains(QStringLiteral("重复")));
  auto workbook = paleo::io::readWorkbook(fixture(QStringLiteral("formula_error.xlsx")));
  QVERIFY(workbook.ok);
  QVERIFY(workbook.sheets[0].rows[0][1].isEmpty());
  QVERIFY(workbook.issues.join(QString()).contains(QStringLiteral("#DIV/0!")));
  result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("shared_strings_missing.xlsx")));
  QVERIFY(result.coordinates.isEmpty());
  QVERIFY(result.issues.join(QString()).contains(QStringLiteral("sharedStrings.xml")));
  result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("implicit_row.xlsx")));
  QCOMPARE(result.coordinates.size(), 1);
  QCOMPARE(result.coordinates[0].x, 123.0);
  QVERIFY(result.issues.isEmpty());
  result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("duplicate_cells.xml")));
  QVERIFY(result.ok);
  QCOMPARE(result.coordinates.size(), 1);
  QCOMPARE(result.coordinates[0].x, 123.0);
  QCOMPARE(result.coordinates[0].y, 456.0);
  QCOMPARE(result.issues.size(), 1);
  QVERIFY(result.issues[0].contains(QStringLiteral("重复")));
  result = paleo::io::readWellCoordinateTable(fixture(QStringLiteral("oversize_merge.xml")));
  QVERIFY(result.ok);
  QCOMPARE(result.coordinates.size(), 1);
  QCOMPARE(result.coordinates[0].x, 123.0);
  QCOMPARE(result.coordinates[0].y, 456.0);
  QCOMPARE(result.issues.size(), 1);
  QVERIFY(result.issues[0].contains(QStringLiteral("2147483647")));
  const auto interval = paleo::io::readIntervalRow(fixture(QStringLiteral("physical_intervals.xml")),
      QStringLiteral("层段"), QStringLiteral("T1"));
  QVERIFY2(interval.ok, qPrintable(interval.error));
  QCOMPARE(interval.rowNumber, 100);
  double thickness = 0;
  QVERIFY(paleo::io::intervalRowNumber(interval, QStringLiteral("厚度"), &thickness, nullptr));
  QCOMPARE(thickness, 123.0);
}

namespace
{
// 合成 WorkbookSheet（cuttings 纯表解析直调用）：物理行号从表头行顺延。
paleo::io::WorkbookSheet cuttingsSheet(const QStringList &headers,
                                       const QVector<QStringList> &rows,
                                       int headerRowNumber = 1)
{
  paleo::io::WorkbookSheet sheet;
  sheet.name = QStringLiteral("录井");
  sheet.headers = headers;
  sheet.headerRowNumber = headerRowNumber;
  for (int i = 0; i < rows.size(); ++i) {
    sheet.rowNumbers.append(headerRowNumber + 1 + i);
    sheet.rows.append(rows[i]);
  }
  return sheet;
}
} // namespace

void IoWorkbookEdgeTests::cuttingsSheetStandardHeaders()
{
  const auto table = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深"), QStringLiteral("底深"), QStringLiteral("岩性"),
       QStringLiteral("描述")},
      {{QStringLiteral("150"), QStringLiteral("200"), QStringLiteral("泥岩"),
        QStringLiteral("深灰色")},
       {QStringLiteral("100"), QStringLiteral("150"), QStringLiteral("细砂岩"),
        QStringLiteral("褐灰色")}}));
  QVERIFY2(table.ok, qPrintable(table.error));
  QCOMPARE(table.sheetName, QStringLiteral("录井"));
  QCOMPARE(table.intervals.size(), 2);
  // 按 topMd 升序（与输入顺序无关）。
  QCOMPARE(table.intervals[0].topMd, 100.0);
  QCOMPARE(table.intervals[0].baseMd, 150.0);
  QCOMPARE(table.intervals[0].litho, QStringLiteral("细砂岩"));
  QCOMPARE(table.intervals[0].description, QStringLiteral("褐灰色"));
  QCOMPARE(table.intervals[0].rowNumber, 3); // 表头行 1 → 第 2 条数据行物理行号 3
  QCOMPARE(table.intervals[1].topMd, 150.0);
  QCOMPARE(table.intervals[1].litho, QStringLiteral("泥岩"));
  QVERIFY(table.issues.isEmpty());
}

void IoWorkbookEdgeTests::cuttingsSourceIsPreserved()
{
  const auto table = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深"), QStringLiteral("底深"), QStringLiteral("岩性"),
       QStringLiteral("数据来源"), QStringLiteral("描述")},
      {{"100", "150", QStringLiteral("细砂岩"), QStringLiteral("GR推导（合成）"), "note"},
       {"150", "200", QStringLiteral("泥岩"), "", ""}}));
  QVERIFY2(table.ok, qPrintable(table.error));
  QCOMPARE(table.intervals[0].source, QStringLiteral("GR推导（合成）"));
  QCOMPARE(table.intervals[0].description, QStringLiteral("note"));
  QVERIFY(table.intervals[1].source.isEmpty());
}

void IoWorkbookEdgeTests::cuttingsSheetDialectHeaders()
{
  // 方言表头 A：括号单位（半角/全角）+ 空白 + 定名词面。
  const auto a = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral(" 顶深(m) "), QStringLiteral("底深（米）"),
       QStringLiteral("岩性定名")},
      {{QStringLiteral("100"), QStringLiteral("150"),
        QStringLiteral("细砂岩")}}));
  QVERIFY2(a.ok, qPrintable(a.error));
  QCOMPARE(a.intervals.size(), 1);
  QCOMPARE(a.intervals[0].topMd, 100.0);
  QCOMPARE(a.intervals[0].baseMd, 150.0);
  QCOMPARE(a.intervals[0].litho, QStringLiteral("细砂岩"));
  QVERIFY(a.intervals[0].description.isEmpty()); // 无描述列 → 空
  // 方言表头 B：英文词面大小写不敏感（TOP/BOT/Lithology），bot 入底深方言。
  const auto b = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("TOP"), QStringLiteral("BOT"), QStringLiteral("Lithology")},
      {{QStringLiteral("100"), QStringLiteral("150"),
        QStringLiteral("细砂岩")}}));
  QVERIFY2(b.ok, qPrintable(b.error));
  QCOMPARE(b.intervals.size(), 1);
  QCOMPARE(b.intervals[0].topMd, 100.0);
  QCOMPARE(b.intervals[0].baseMd, 150.0);
  QCOMPARE(b.intervals[0].litho, QStringLiteral("细砂岩"));
}

void IoWorkbookEdgeTests::cuttingsSheetRockNameAndColor()
{
  // A1岩屑录井数据.xlsx 的表头：顶深(m)、底深(m)、岩石定名、颜色、岩性描述。
  const auto table = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深(m)"), QStringLiteral("底深(m)"), QStringLiteral("岩石定名"),
       QStringLiteral("颜色"), QStringLiteral("含油级别"), QStringLiteral("岩性描述")},
      {{QStringLiteral("1847"), QStringLiteral("1847.12"), QStringLiteral("细砂岩"),
        QStringLiteral("浅灰色"), QString(), QStringLiteral("泥质胶结")},
       {QStringLiteral("1847.12"), QStringLiteral("1847.24"), QStringLiteral("浅灰色细砂岩"),
        QStringLiteral("浅灰色"), QString(), QString()}}));
  QVERIFY2(table.ok, qPrintable(table.error));
  QCOMPARE(table.intervals.size(), 2);
  QCOMPARE(table.intervals[0].litho, QStringLiteral("浅灰色细砂岩"));
  QCOMPARE(table.intervals[0].description, QStringLiteral("泥质胶结"));
  QCOMPARE(table.intervals[1].litho, QStringLiteral("浅灰色细砂岩"));
}

void IoWorkbookEdgeTests::cuttingsSheetMissingColumnIsHonest()
{
  const auto table = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深"), QStringLiteral("岩性")},
      {{QStringLiteral("100"), QStringLiteral("细砂岩")}}));
  QVERIFY(!table.ok);
  QVERIFY2(table.error.contains(QStringLiteral("缺少必需列表头")),
           qPrintable(table.error));
  QVERIFY2(table.error.contains(QStringLiteral("底深")), qPrintable(table.error));
  QCOMPARE(table.error.count(QStringLiteral("、")), 0); // 只缺底深一列
  QVERIFY(table.intervals.isEmpty());
}

void IoWorkbookEdgeTests::cuttingsSheetBadRowsSkippedIntoIssues()
{
  const auto table = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深"), QStringLiteral("底深"), QStringLiteral("岩性")},
      // 逆序、非数值、空词面各一；表头行号 1 → 数据行物理行号 2..5。
      {{QStringLiteral("300"), QStringLiteral("280"), QStringLiteral("逆序段")},
       {QStringLiteral("abc"), QStringLiteral("150"), QStringLiteral("坏数值")},
       {QStringLiteral("100"), QStringLiteral("150"), QStringLiteral("  ")},
       {QStringLiteral("100"), QStringLiteral("150"), QStringLiteral("细砂岩")}}));
  QVERIFY2(table.ok, qPrintable(table.error));
  QCOMPARE(table.intervals.size(), 1);
  QCOMPARE(table.intervals[0].litho, QStringLiteral("细砂岩"));
  QCOMPARE(table.issues.size(), 3);
  QVERIFY2(table.issues[0].contains(QStringLiteral("第 2 行")),
           qPrintable(table.issues.join(QStringLiteral("\n"))));
  QVERIFY2(table.issues[0].contains(QStringLiteral("底深 280 不大于顶深 300")),
           qPrintable(table.issues[0]));
  QVERIFY2(table.issues[1].contains(QStringLiteral("顶深不是数值")),
           qPrintable(table.issues[1]));
  QVERIFY2(table.issues[1].contains(QStringLiteral("第 3 行")),
           qPrintable(table.issues[1]));
  QVERIFY2(table.issues[2].contains(QStringLiteral("岩性词面为空")),
           qPrintable(table.issues[2]));
}

void IoWorkbookEdgeTests::cuttingsSheetDescriptionColumnOptional()
{
  // 无描述列：照常解析，description 为空。
  const auto noDesc = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深"), QStringLiteral("底深"), QStringLiteral("岩性")},
      {{QStringLiteral("100"), QStringLiteral("150"), QStringLiteral("细砂岩")}}));
  QVERIFY2(noDesc.ok, qPrintable(noDesc.error));
  QCOMPARE(noDesc.intervals.size(), 1);
  QVERIFY(noDesc.intervals[0].description.isEmpty());
  // 描述列以「备注」方言出现：照常进 description。
  const auto withRemark = paleo::io::parseCuttingsSheet(cuttingsSheet(
      {QStringLiteral("顶深"), QStringLiteral("底深"), QStringLiteral("岩性"),
       QStringLiteral("备注")},
      {{QStringLiteral("100"), QStringLiteral("150"), QStringLiteral("细砂岩"),
        QStringLiteral("见油斑")}}));
  QVERIFY2(withRemark.ok, qPrintable(withRemark.error));
  QCOMPARE(withRemark.intervals[0].description, QStringLiteral("见油斑"));
}

void IoWorkbookEdgeTests::cuttingsCsvQuotedDelimitersAndNewlines()
{
  const QString csv = QStringLiteral(
      "顶深,底深,岩性,描述\n"
      "100,120,\"含油,砂岩\",\"灰褐色, \"\"块状\"\", 见油斑\"\n"
      "120,150,细砂岩,\"浅灰色,\n"
      "细粒,\n"
      "致密\"\n"
      "150,180,泥岩,深灰色\n");

  QStringList issues;
  const auto sheet = paleo::io::parseTextCuttings(csv, QStringLiteral("cuttings.csv"), &issues);
  QVERIFY2(issues.isEmpty(), qPrintable(issues.join(QLatin1Char('\n'))));
  QCOMPARE(sheet.headers.size(), 4);
  QCOMPARE(sheet.rows.size(), 3);

  const auto table = paleo::io::parseCuttingsSheet(sheet);
  QVERIFY2(table.ok, qPrintable(table.error));
  QCOMPARE(table.intervals.size(), 3);

  // 第一行：引号内逗号与引号转义保留，列未右移
  QCOMPARE(table.intervals[0].topMd, 100.0);
  QCOMPARE(table.intervals[0].baseMd, 120.0);
  QCOMPARE(table.intervals[0].litho, QStringLiteral("含油,砂岩"));
  QCOMPARE(table.intervals[0].description, QStringLiteral("灰褐色, \"块状\", 见油斑"));
  QCOMPARE(table.intervals[0].rowNumber, 2);

  // 第二行：引号内跨多行，换行保留，物理行号正确
  QCOMPARE(table.intervals[1].topMd, 120.0);
  QCOMPARE(table.intervals[1].baseMd, 150.0);
  QCOMPARE(table.intervals[1].litho, QStringLiteral("细砂岩"));
  QCOMPARE(table.intervals[1].description, QStringLiteral("浅灰色,\n细粒,\n致密"));
  QCOMPARE(table.intervals[1].rowNumber, 3);

  // 第三行：紧随多行字段之后，物理行号跳到 6
  QCOMPARE(table.intervals[2].topMd, 150.0);
  QCOMPARE(table.intervals[2].baseMd, 180.0);
  QCOMPARE(table.intervals[2].litho, QStringLiteral("泥岩"));
  QCOMPARE(table.intervals[2].rowNumber, 6);
}

void IoWorkbookEdgeTests::cuttingsCsvMismatchedColumnsRejectedWithIssue()
{
  const QString csv = QStringLiteral(
      "顶深,底深,岩性,描述\n"
      "100,120,细砂岩,褐灰色,多余列\n"
      "120,150,泥岩\n"
      "150,180,砂岩,中粒\n");

  QStringList issues;
  const auto sheet = paleo::io::parseTextCuttings(csv, QStringLiteral("mismatched.csv"), &issues);
  QCOMPARE(sheet.headers.size(), 4);
  // 第 2 行 5 列（超），第 3 行 3 列（缺），均应被拒；仅第 4 行 4 列入库
  QCOMPARE(sheet.rows.size(), 1);
  QCOMPARE(issues.size(), 2);
  QVERIFY2(issues[0].contains(QStringLiteral("第 2 行列数不符（期望 4 列，实际 5 列）")),
           qPrintable(issues[0]));
  QVERIFY2(issues[1].contains(QStringLiteral("第 3 行列数不符（期望 4 列，实际 3 列）")),
           qPrintable(issues[1]));

  const auto table = paleo::io::parseCuttingsSheet(sheet);
  QVERIFY2(table.ok, qPrintable(table.error));
  QCOMPARE(table.intervals.size(), 1);
  QCOMPARE(table.intervals[0].topMd, 150.0);
  QCOMPARE(table.intervals[0].baseMd, 180.0);
  QCOMPARE(table.intervals[0].litho, QStringLiteral("砂岩"));
}

// 方向 95 对拍面 1：mini 井位坐标 SpreadsheetML——paleo_mkproject 井口转换
// 链（convertWellHeadXlsx → readWorkbook）消费的同一入口读回同一文件，
// 单元格字面与 generate.py 写入值逐一相等（manifest 控制点同源：A1 1010/
// 5020、A2 1050/5060、A3 1080/5040）。生成器改数 → 本测试与 mkproject 自检
// 期望同步红，解析回归第一时间在此红而非深埋导入链。
void IoWorkbookEdgeTests::miniWellHeadSpreadsheetMlMatchesGenerator()
{
  const auto wb = paleo::io::readWorkbook(
      mini(QStringLiteral("well/井位坐标.xml")));
  QVERIFY2(wb.ok, qPrintable(wb.error));
  QCOMPARE(wb.format, QStringLiteral("spreadsheetml"));
  QVERIFY(wb.issues.isEmpty());
  QCOMPARE(int(wb.sheets.size()), 1);
  const paleo::io::WorkbookSheet &sh = wb.sheets.first();
  QCOMPARE(sh.name, QStringLiteral("井位坐标"));
  QCOMPARE(sh.headerRowNumber, 1);
  QCOMPARE(sh.headers,
           QStringList({QStringLiteral("井号"), QStringLiteral("井口横坐标X"),
                        QStringLiteral("井口纵坐标Y"), QStringLiteral("补心海拔"),
                        QStringLiteral("完钻井深")}));
  QCOMPARE(int(sh.rows.size()), 3);
  QCOMPARE(sh.rowNumbers, QVector<int>({2, 3, 4}));
  // 生成器字面（tools/reference/mkproject/mini/generate.py write_wellhead_xml）。
  QCOMPARE(sh.rows.at(0),
           QStringList({QStringLiteral("A1"), QStringLiteral("1010.0"),
                        QStringLiteral("5020.0"), QStringLiteral("1048.5"),
                        QStringLiteral("1820.0")}));
  QCOMPARE(sh.rows.at(1),
           QStringList({QStringLiteral("A2"), QStringLiteral("1050.0"),
                        QStringLiteral("5060.0"), QStringLiteral("1052.3"),
                        QStringLiteral("1845.0")}));
  QCOMPARE(sh.rows.at(2),
           QStringList({QStringLiteral("A3"), QStringLiteral("1080.0"),
                        QStringLiteral("5040.0"), QStringLiteral("1046.9"),
                        QStringLiteral("1802.5")}));
}

// 方向 95 对拍面 2：mini 岩屑 CSV×3——井剖面工作流第二解释源（readCuttingsFile）
// 消费口径。逐井顶深 +12.5m 偏移（A1 1500 / A2 1512.5 / A3 1525）、四段区间
// litho 序列与描述列字面相等；物理行号 2..5（表头行 1）。
void IoWorkbookEdgeTests::miniCuttingsCsvsMatchGenerator()
{
  const struct
  {
    const char *file;
    double firstTop;
  } wells[] = {
      {"2.4岩屑录井数据/A1_岩屑录井.csv", 1500.0},
      {"2.4岩屑录井数据/A2_岩屑录井.csv", 1512.5},
      {"2.4岩屑录井数据/A3_岩屑录井.csv", 1525.0},
  };
  const QStringList lithoSeq = {
      QStringLiteral("灰绿色泥岩"), QStringLiteral("浅灰色细砂岩"),
      QStringLiteral("深灰色粉砂质泥岩"), QStringLiteral("灰白色中砂岩")};
  const QStringList descSeq = {
      QStringLiteral("水平层理发育"), QStringLiteral("分选中等"),
      QStringLiteral("见黄铁矿"), QStringLiteral("钙质胶结")};
  for (const auto &w : wells)
  {
    const auto table = paleo::io::readCuttingsFile(
        mini(QString::fromUtf8(w.file)));
    QVERIFY2(table.ok, qPrintable(table.error));
    QVERIFY2(table.issues.isEmpty(),
             qPrintable(table.issues.join(QLatin1Char('\n'))));
    QCOMPARE(int(table.intervals.size()), 4);
    // 文本表 sheetName = 文件名（parseTextCuttings 分派口径）。
    QCOMPARE(table.sheetName, QFileInfo(QString::fromUtf8(w.file)).fileName());
    for (int i = 0; i < 4; ++i)
    {
      const paleo::io::CuttingsInterval &iv = table.intervals.at(i);
      QCOMPARE(iv.topMd, w.firstTop + 62.5 * i);
      QCOMPARE(iv.baseMd, w.firstTop + 62.5 * (i + 1));
      QCOMPARE(iv.litho, lithoSeq.at(i));
      QCOMPARE(iv.description, descSeq.at(i));
      QCOMPARE(iv.rowNumber, 2 + i);
    }
  }
}

// #588（B.4）：readCuttingsFile 的 csv/txt/tsv 分支整读无大小闸（同函数的
// xlsx/xml 分支经 readWorkbook 有闸，调用方 wellsectionworkflow 也不设闸）——
// 大文本岩屑表会在渲染路径上 OOM。收紧 LasParser::fileSizeLimit 后必须拒收，
// 且拒收要带因（table.error 非空）而不是交回空表。
void IoWorkbookEdgeTests::cuttingsTextBranchHonorsSizeGate()
{
  const QString path = mini(QStringLiteral("2.4岩屑录井数据/A1_岩屑录井.csv"));
  QVERIFY(QFile::exists(path));

  const qint64 kRestore = LasParser::fileSizeLimit();
  LasParser::setFileSizeLimit(64); // 远小于样例文件

  const auto gated = paleo::io::readCuttingsFile(path);
  LasParser::setFileSizeLimit(kRestore);

  QVERIFY2(!gated.ok, "超限的岩屑文本表必须拒收");
  QVERIFY2(gated.error.contains(QStringLiteral("过大")), qPrintable(gated.error));

  // 恢复闸后同一文件照常解析（闸只挡大小，不改解析口径）。
  const auto normal = paleo::io::readCuttingsFile(path);
  QVERIFY2(normal.ok, qPrintable(normal.error));
  QCOMPARE(int(normal.intervals.size()), 4);
}

void IoWorkbookEdgeTests::sectionTopsCsvParsesThroughDelimitedContainer()
{
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString path = temp.filePath(QStringLiteral("section.csv"));
  const QString text = QStringLiteral("井名,顶名,MD(m),基准面,显示\nW1,Alpha,123.5\n");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(text.toUtf8()), qint64(text.toUtf8().size()));
  file.close();

  const auto workbook = paleo::io::readWellDelimitedTable(path);
  QVERIFY2(workbook.ok, qPrintable(workbook.error));
  QCOMPARE(workbook.format, QString::fromLatin1(paleo::io::sectionTopsProfile));

  const auto table = paleo::io::sectionTopsTable(workbook);
  QVERIFY2(table.error.isEmpty(), qPrintable(table.error));
  QCOMPARE(table.type, QStringLiteral("well_stratification"));
  QCOMPARE(table.mapping.value(QStringLiteral("profile")).toString(),
           QString::fromLatin1(paleo::io::sectionTopsProfile));
  QCOMPARE(table.tops.size(), 1);
  QCOMPARE(table.tops.first().wellName, QStringLiteral("W1"));
  QCOMPARE(table.tops.first().topName, QStringLiteral("Alpha"));
  QVERIFY(table.tops.first().hasMd);
  QCOMPARE(table.tops.first().md, 123.5);
  QVERIFY(!table.tops.first().hasTvd);
  QCOMPARE(table.report.acceptedRows, 1);
}

void IoWorkbookEdgeTests::plainDelimitedWellTableStaysGenericWorkbook()
{
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString path = temp.filePath(QStringLiteral("heads.csv"));
  const QString text = QStringLiteral("井名,X,Y,KB,TD\nW1,100.5,200.25,10,3000\n");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(text.toUtf8()), qint64(text.toUtf8().size()));
  file.close();

  const auto workbook = paleo::io::readWellDelimitedTable(path);
  QVERIFY2(workbook.ok, qPrintable(workbook.error));
  QVERIFY(workbook.format.isEmpty());
  QCOMPARE(workbook.sheets.size(), 1);
  QCOMPARE(workbook.sheets.first().headers,
           QStringList({QStringLiteral("井名"), QStringLiteral("X"), QStringLiteral("Y"),
                        QStringLiteral("KB"), QStringLiteral("TD")}));
  QCOMPARE(workbook.sheets.first().rows.size(), 1);
  QCOMPARE(workbook.sheets.first().rows.first().value(0), QStringLiteral("W1"));
  QCOMPARE(workbook.sheets.first().rowNumbers.first(), 2);

  bool limited = true;
  const auto preview = paleo::io::previewWellDelimitedTable(path, &limited);
  QVERIFY2(preview.ok, qPrintable(preview.error));
  QVERIFY(!limited);
  QCOMPARE(preview.sheets.first().rows.size(), 1);
}

void IoWorkbookEdgeTests::wellTableSheetConversionCoreParsesTopsAndBases()
{
  paleo::io::WorkbookSheet sheet;
  sheet.name = QStringLiteral("分层");
  sheet.headers = {QStringLiteral("井号"), QStringLiteral("层位"),
                   QStringLiteral("顶界深度"), QStringLiteral("底界深度"),
                   QStringLiteral("底界垂深")};
  sheet.headerRowNumber = 1;
  sheet.rows = {{QStringLiteral("A1"), QStringLiteral("D61"),
                 QStringLiteral("100"), QStringLiteral("120"), QStringLiteral("108")}};
  sheet.rowNumbers = {2};

  paleo::io::WellTable table;
  QVector<WellTopRecord> bases;
  paleo::io::parseWellTableSheet(table, sheet, {}, &bases);

  QVERIFY2(table.error.isEmpty(), qPrintable(table.error));
  QCOMPARE(table.type, QStringLiteral("well_stratification"));
  QCOMPARE(table.tops.size(), 1);
  QCOMPARE(table.tops.first().wellName, QStringLiteral("A1"));
  QCOMPARE(table.tops.first().topName, QStringLiteral("D61"));
  QVERIFY(table.tops.first().hasMd);
  QCOMPARE(table.tops.first().md, 100.0);
  QCOMPARE(bases.size(), 1);
  QVERIFY(bases.first().hasMd);
  QCOMPARE(bases.first().md, 120.0);
  QVERIFY(bases.first().hasTvd);
  QCOMPARE(bases.first().tvd, 108.0);
  QCOMPARE(table.report.acceptedRows, 1);
  QCOMPARE(table.report.rejectedRows, 0);

  // CRS 推断核也是纯字符串转换：UTM49N → EPSG:32649，不触发坐标投影。
  QCOMPARE(paleo::io::wellSourceCrsHint(QStringLiteral("井口横坐标X_UTM49N(m)")),
           QStringLiteral("EPSG:32649"));
}

void IoWorkbookEdgeTests::layerIntervalTextConversionRoundTripsInParseCore()
{
  WellTopRecord top;
  top.wellName = QStringLiteral("A1");
  top.topName = QStringLiteral("D61");
  top.hasMd = true;
  top.md = 100.0;
  top.hasTvd = true;
  top.tvd = 90.0;
  WellTopRecord base;
  base.wellName = top.wellName;
  base.topName = top.topName;
  base.hasMd = true;
  base.md = 120.0;
  base.hasTvd = true;
  base.tvd = 108.0;

  const QByteArray bytes = paleo::io::writeWellLayerTable({top}, {base});
  QVERIFY(bytes.contains("# PaleoLayerInterval:"));
  const auto reparsed = paleo::io::parseWellLayerIntervalsText(bytes);
  QCOMPARE(reparsed.size(), 1);
  QCOMPARE(reparsed.first().wellName, QStringLiteral("A1"));
  QCOMPARE(reparsed.first().topName, QStringLiteral("D61"));
  QVERIFY(reparsed.first().hasMd);
  QCOMPARE(reparsed.first().md, 120.0);
  QVERIFY(reparsed.first().hasTvd);
  QCOMPARE(reparsed.first().tvd, 108.0);
}

void IoWorkbookEdgeTests::wellHeadNormalizedTextConversionIsParseCore()
{
  WellHeadRecord head;
  head.name = QStringLiteral("W1");
  head.x = 100.5;
  head.y = 200.25;
  head.kb = qQNaN();
  head.td = 3000.0;

  QCOMPARE(paleo::io::writeWellHeadTable({head}),
           QByteArrayLiteral("W1\t100.5\t200.25\t-99999\t3000\n"));
}

void IoWorkbookEdgeTests::layerIntervalsFileRoundTripsNormalizedDat()
{
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  WellTopRecord top;
  top.wellName = QStringLiteral("A1");
  top.topName = QStringLiteral("D61");
  top.hasMd = true;
  top.md = 100.0;
  WellTopRecord base;
  base.wellName = top.wellName;
  base.topName = top.topName;
  base.hasMd = true;
  base.md = 120.0;

  const QString path = temp.filePath(QStringLiteral("well_data.dat"));
  const QByteArray bytes = paleo::io::writeWellLayerTable({top}, {base});
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(bytes), qint64(bytes.size()));
  file.close();

  const auto read = paleo::io::readWellLayerIntervalsFile(path);
  QVERIFY2(read.ok, qPrintable(read.error));
  QVERIFY(read.error.isEmpty());
  QCOMPARE(read.bases.size(), 1);
  QCOMPARE(read.bases.first().wellName, QStringLiteral("A1"));
  QCOMPARE(read.bases.first().topName, QStringLiteral("D61"));
  QVERIFY(read.bases.first().hasMd);
  QCOMPARE(read.bases.first().md, 120.0);
}

void IoWorkbookEdgeTests::layerIntervalsFileMissingIsHonestError()
{
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const auto read = paleo::io::readWellLayerIntervalsFile(temp.filePath(QStringLiteral("missing.dat")));
  QVERIFY(!read.ok);
  QVERIFY(!read.error.isEmpty());
  QVERIFY(read.bases.isEmpty());
}

void IoWorkbookEdgeTests::layerIntervalsFileWithoutIntervalsIsEmptySuccess()
{
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString path = temp.filePath(QStringLiteral("tops_only.dat"));
  const QByteArray text("# WELL TOP MD\nA1 D61 100\n");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(text), qint64(text.size()));
  file.close();

  // 读成功但确无底界行：ok=true、error 空、bases 空——与读失败语义区分不倒错。
  const auto read = paleo::io::readWellLayerIntervalsFile(path);
  QVERIFY2(read.ok, qPrintable(read.error));
  QVERIFY(read.error.isEmpty());
  QVERIFY(read.bases.isEmpty());
}
QTEST_GUILESS_MAIN(IoWorkbookEdgeTests)
#include "tst_io_workbook_edges.moc"
