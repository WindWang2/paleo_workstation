// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QStringEncoder>
#include <cmath>

#include "io/lasparser.h"

class TestLas : public QObject
{
    Q_OBJECT

  private slots:
    void initTestCase();
    void testMoreThan64CurvesDepthRange();
    void testMoreThan64CurvesRangeAndFull();
    void testUtf8BomSeekZero();
    void testNullValueHandling();
    void testExtremeCurveCount150();
    void testUtf8BomExactByteAlignment();
    void testEmptyLinesTrailingWhitespaceVariableColumns();
    void testDepthRangeAcrossChunkBoundaries_data();
    void testDepthRangeAcrossChunkBoundaries();
    void testWhitespaceOnlyAndCtrlZDoNotCreatePhantomRows();
    void legacyParseSharesGuardAndEncodingWithParseDoc();
    void parseRangeStreamingSurfacesTruncatedIssues();
    void gbkHeaderLinesDecodedWithFileEncoding();
    void utf16BomParsesViaTranscodeAndRangeRejects();
    // finding-51：流式深度段入口同认 DOS Ctrl-Z EOF
    void depthRangeStopsAtCtrlZLikeParseRange();
    // issue-806：坏深度 token 的 NaN 不得击穿单调性判定
    void depthRangeBadDepthTokenKeepsMonotonicGuard();
    // finding-49：NULL/NaN 深度行不得污染 lastDepth
    void depthRangeNullDepthRowDoesNotStopScan();
    void depthRangePositiveNullDoesNotStopScan();
    // issue-810：头段超长无换行行如实拒收
    void headerLineGateRejectsGiantLine();
    void headerLineGateBoundaries_data();
    void headerLineGateBoundaries();
    void timeIndexCurveSetsTimeBasis();

  private:
    QTemporaryDir m_tempDir;
    QString createSyntheticLas(const QString &fileName, int numCurves, int numRows, bool withBom = false);
};

void TestLas::initTestCase()
{
  QVERIFY(m_tempDir.isValid());
}

QString TestLas::createSyntheticLas(const QString &fileName, int numCurves, int numRows, bool withBom)
{
  const QString filePath = m_tempDir.filePath(fileName);
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return QString();

  if (withBom)
  {
    const char bom[] = "\xEF\xBB\xBF";
    file.write(bom, 3);
  }

  QTextStream out(&file);
  out << "~Version Information\n";
  out << " VERS.                  2.0:   CWLS log ASCII Standard -VERSION 2.0\n";
  out << " WRAP.                   NO:   One line per depth step\n";
  out << "~Well Information Block\n";
  out << " STRT.M        1000.0000:\n";
  out << " STOP.M        " << QString::number(1000.0 + (numRows - 1)) << ":\n";
  out << " STEP.M          1.0000:\n";
  out << " NULL.        -999.2500:\n";
  out << " WELL.         TEST_WELL:\n";
  out << "~Curve Information Block\n";
  out << " DEPT.M                  :   DEPTH INDEX\n";
  for (int c = 1; c < numCurves; ++c)
  {
    out << QString(" C%1.                 :   CURVE %1\n").arg(c);
  }
  out << "~Parameter Information Block\n";
  out << "~Other Information\n";
  out << "~A\n";

  for (int r = 0; r < numRows; ++r)
  {
    const double depth = 1000.0 + r;
    out << QString::number(depth, 'f', 2);
    for (int c = 1; c < numCurves; ++c)
    {
      const double val = c * 100.0 + r;
      out << " " << QString::number(val, 'f', 2);
    }
    out << "\n";
  }

  file.close();
  return filePath;
}

void TestLas::testMoreThan64CurvesDepthRange()
{
  // BIZ-01 / P1-01: Verify parseDepthRange correctly parses files with > 64 curves
  // (e.g. 70 curves). Previously failed due to stack array rowVals[64].
  const int nCurves = 70;
  const int nRows = 10;
  const QString path = createSyntheticLas("curves70.las", nCurves, nRows);
  QVERIFY(!path.isEmpty());

  QStringList curveNames;
  QList<LasCurve> curves;
  QString error;

  bool ok = LasParser::parseDepthRange(path, 1000.0, 1004.0, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curveNames.size(), nCurves);
  QCOMPARE(curves.size(), nCurves);

  // Check row count for depth window [1000.0, 1004.0] -> 5 rows
  for (int c = 0; c < nCurves; ++c)
  {
    QCOMPARE(curves[c].values.size(), 5);
  }

  // Verify DEPT (curve 0)
  for (int r = 0; r < 5; ++r)
  {
    QVERIFY(!std::isnan(curves[0].values[r]));
    QCOMPARE(curves[0].values[r], 1000.0 + r);
  }

  // Verify curve 63 (index 63)
  for (int r = 0; r < 5; ++r)
  {
    QVERIFY(!std::isnan(curves[63].values[r]));
    QCOMPARE(curves[63].values[r], 63 * 100.0 + r);
  }

  // Verify curves beyond 64: curve 64 (index 64) and curve 69 (index 69)
  for (int r = 0; r < 5; ++r)
  {
    QVERIFY2(!std::isnan(curves[64].values[r]), "Curve 64 value must not be NaN");
    QCOMPARE(curves[64].values[r], 64 * 100.0 + r);

    QVERIFY2(!std::isnan(curves[69].values[r]), "Curve 69 value must not be NaN");
    QCOMPARE(curves[69].values[r], 69 * 100.0 + r);
  }
}

void TestLas::testMoreThan64CurvesRangeAndFull()
{
  const int nCurves = 72;
  const int nRows = 8;
  const QString path = createSyntheticLas("curves72.las", nCurves, nRows);
  QVERIFY(!path.isEmpty());

  // Test parseRange
  QStringList curveNames;
  QList<LasCurve> curves;
  QString error;
  bool ok = LasParser::parseRange(path, 0, 8, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curveNames.size(), nCurves);
  QCOMPARE(curves.size(), nCurves);

  // Check curve 70
  QCOMPARE(curves[70].values.size(), 8);
  for (int r = 0; r < 8; ++r)
  {
    QVERIFY(!std::isnan(curves[70].values[r]));
    QCOMPARE(curves[70].values[r], 70 * 100.0 + r);
  }

  // Test parseDoc
  LasDoc doc = LasParser::parseDoc(path);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curveNames.size(), nCurves);
  QCOMPARE(doc.curves.size(), nCurves);
  QCOMPARE(doc.curves[71].values.size(), 8);
  QCOMPARE(doc.curves[71].values[0], 71 * 100.0);
}

void TestLas::testUtf8BomSeekZero()
{
  // BIZ-02 / P1-02: Verify 3-byte UTF-8 BOM is properly handled with seek(0)
  // in parseRange and parseDepthRange.
  const int nCurves = 10;
  const int nRows = 6;
  const QString path = createSyntheticLas("bom_test.las", nCurves, nRows, true /* withBom */);
  QVERIFY(!path.isEmpty());

  // Verify file has BOM
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray head = f.read(3);
    QCOMPARE(head, QByteArray("\xEF\xBB\xBF"));
  }

  // 1. parseRange with BOM
  QStringList curveNames;
  QList<LasCurve> curves;
  QString error;
  bool ok = LasParser::parseRange(path, 0, 4, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curveNames.size(), nCurves);
  QCOMPARE(curves.size(), nCurves);
  QCOMPARE(curves[0].values.size(), 4);
  QCOMPARE(curves[0].values[0], 1000.0);
  QCOMPARE(curves[0].values[3], 1003.0);
  QCOMPARE(curves[1].values[0], 100.0);

  // 2. parseDepthRange with BOM
  curveNames.clear();
  curves.clear();
  ok = LasParser::parseDepthRange(path, 1001.0, 1003.0, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curveNames.size(), nCurves);
  QCOMPARE(curves.size(), nCurves);
  QCOMPARE(curves[0].values.size(), 3);
  QCOMPARE(curves[0].values[0], 1001.0);
  QCOMPARE(curves[0].values[2], 1003.0);
  QCOMPARE(curves[5].values[0], 500.0 + 1);

  // 3. Sequential repeated calls to verify seek(0) properly resets file pointer every time
  for (int iter = 0; iter < 3; ++iter)
  {
    curveNames.clear();
    curves.clear();
    ok = LasParser::parseDepthRange(path, 1000.0, 1002.0, curveNames, curves, &error);
    QVERIFY2(ok, qPrintable(error));
    QCOMPARE(curves[0].values.size(), 3);
    QCOMPARE(curves[0].values[0], 1000.0);

    curveNames.clear();
    curves.clear();
    ok = LasParser::parseRange(path, 1, 3, curveNames, curves, &error);
    QVERIFY2(ok, qPrintable(error));
    QCOMPARE(curves[0].values.size(), 2);
    QCOMPARE(curves[0].values[0], 1001.0);
  }
}

void TestLas::testNullValueHandling()
{
  const QString filePath = m_tempDir.filePath("null_test.las");
  QFile file(filePath);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QTextStream out(&file);
  out << "~Version Information\n";
  out << " VERS.                  2.0:\n";
  out << " WRAP.                   NO:\n";
  out << "~Well Information Block\n";
  out << " NULL.        -999.2500:\n";
  out << " WELL.         NULL_WELL:\n";
  out << "~Curve Information Block\n";
  out << " DEPT.M                  :   DEPTH\n";
  out << " GR.GAPI                 :   GAMMA\n";
  out << "~A\n";
  out << " 100.00 45.0\n";
  out << " 101.00 -999.25\n";
  out << " 102.00 55.0\n";
  file.close();

  QStringList curveNames;
  QList<LasCurve> curves;
  QString error;
  bool ok = LasParser::parseDepthRange(filePath, 100.0, 102.0, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curves.size(), 2);
  QCOMPARE(curves[1].values.size(), 3);
  QCOMPARE(curves[1].values[0], 45.0);
  QVERIFY(std::isnan(curves[1].values[1]));
  QCOMPARE(curves[1].values[2], 55.0);
}

void TestLas::testExtremeCurveCount150()
{
  // Adversarial stress test: extreme curve count (150 curves > 64/100).
  const int nCurves = 150;
  const int nRows = 25;
  const QString path = createSyntheticLas("curves150.las", nCurves, nRows);
  QVERIFY(!path.isEmpty());

  // 1. parseDepthRange window [1000.0, 1010.0] -> 11 rows
  QStringList curveNames;
  QList<LasCurve> curves;
  QString error;
  bool ok = LasParser::parseDepthRange(path, 1000.0, 1010.0, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curveNames.size(), nCurves);
  QCOMPARE(curves.size(), nCurves);
  for (int c = 0; c < nCurves; ++c)
  {
    QCOMPARE(curves[c].values.size(), 11);
  }
  // Check curve 0 (DEPT)
  for (int r = 0; r < 11; ++r)
  {
    QCOMPARE(curves[0].values[r], 1000.0 + r);
  }
  // Check boundary and high curves (63, 64, 100, 149)
  for (int r = 0; r < 11; ++r)
  {
    QCOMPARE(curves[63].values[r], 63 * 100.0 + r);
    QCOMPARE(curves[64].values[r], 64 * 100.0 + r);
    QCOMPARE(curves[100].values[r], 100 * 100.0 + r);
    QCOMPARE(curves[149].values[r], 149 * 100.0 + r);
  }

  // 2. parseRange (full 25 rows)
  curveNames.clear();
  curves.clear();
  ok = LasParser::parseRange(path, 0, 25, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curveNames.size(), nCurves);
  QCOMPARE(curves.size(), nCurves);
  QCOMPARE(curves[149].values.size(), 25);
  QCOMPARE(curves[149].values[24], 149 * 100.0 + 24);

  // 3. parseDoc
  LasDoc doc = LasParser::parseDoc(path);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curveNames.size(), nCurves);
  QCOMPARE(doc.curves.size(), nCurves);
  QCOMPARE(doc.curves[149].values.size(), 25);
  QCOMPARE(doc.curves[149].values[0], 149 * 100.0);

  // 4. legacy parse()
  curveNames.clear();
  curves.clear();
  ok = LasParser::parse(path, curveNames, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curves.size(), nCurves);
  QCOMPARE(curves[149].values.size(), 25);
  QCOMPARE(curves[149].values[24], 149 * 100.0 + 24);
}

void TestLas::testUtf8BomExactByteAlignment()
{
  // Adversarial stress test: Ensure that with a 3-byte UTF-8 BOM,
  // data in ~A is read from the exact starting byte without 3-byte drift.
  const QString path = m_tempDir.filePath("bom_drift_check.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  const char bom[] = "\xEF\xBB\xBF";
  file.write(bom, 3);
  QTextStream out(&file);
  out << "~Version Information\n";
  out << " VERS.                  2.0:\n";
  out << " WRAP.                   NO:\n";
  out << "~Well Information Block\n";
  out << " NULL.        -999.2500:\n";
  out << " WELL.         BOM_TEST:\n";
  out << "~Curve Information Block\n";
  out << " DEPT.M                  :   DEPTH\n";
  out << " GR.GAPI                 :   GAMMA\n";
  out << "~A\n";
  // The first row starts immediately after ~A\n.
  // We use distinct multi-digit values:
  // If there were a 3-byte drift forward, "1234.50" would become "4.50" or fail.
  out << "1234.50 88.25\n";
  out << "1235.50 89.25\n";
  file.close();

  // Test parseDepthRange
  QStringList names;
  QList<LasCurve> curves;
  QString error;
  bool ok = LasParser::parseDepthRange(path, 1234.50, 1235.50, names, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curves.size(), 2);
  QCOMPARE(curves[0].values.size(), 2);
  QCOMPARE(curves[0].values[0], 1234.50);
  QCOMPARE(curves[1].values[0], 88.25);
  QCOMPARE(curves[0].values[1], 1235.50);
  QCOMPARE(curves[1].values[1], 89.25);

  // Test parseRange
  names.clear();
  curves.clear();
  ok = LasParser::parseRange(path, 0, 2, names, curves, &error);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(curves.size(), 2);
  QCOMPARE(curves[0].values.size(), 2);
  QCOMPARE(curves[0].values[0], 1234.50);
  QCOMPARE(curves[1].values[0], 88.25);

  // Test parseDoc
  LasDoc doc = LasParser::parseDoc(path);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curves.size(), 2);
  QCOMPARE(doc.curves[0].values.size(), 2);
  QCOMPARE(doc.curves[0].values[0], 1234.50);
  QCOMPARE(doc.curves[1].values[0], 88.25);
}

void TestLas::testEmptyLinesTrailingWhitespaceVariableColumns()
{
  // Adversarial stress test: empty lines, whitespace-only lines, trailing whitespace,
  // tabs, variable columns (truncated columns, extra columns).
  const QString path = m_tempDir.filePath("malformed_rows.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QTextStream out(&file);
  out << "~Version Information\r\n";
  out << " VERS.                  2.0:\r\n";
  out << " WRAP.                   NO:\r\n";
  out << "~Well Information Block\r\n";
  out << " NULL.        -999.2500:\r\n";
  out << " WELL.         DIRTY_DATA:\r\n";
  out << "~Curve Information Block\r\n";
  out << " DEPT.M                  :   DEPTH\r\n";
  out << " GR.GAPI                 :   GAMMA\r\n";
  out << " NPHI.V/V                :   POROSITY\r\n";
  out << " RHOB.G/C3               :   DENSITY\r\n";
  out << "~A\r\n";
  // Row 0: Trailing spaces and tabs
  out << "1000.00\t45.00  0.1500  2.4500   \t  \r\n";
  // Row 1: Completely empty line
  out << "\r\n";
  // Row 2: Whitespace only line
  out << "   \t   \r\n";
  // Row 3: Truncated columns (only 2 columns given, curves 2 and 3 missing)
  out << "1001.00  50.00 \r\n";
  // Row 4: Extra columns (6 columns given, curves have only 4)
  out << "1002.00  55.00  0.2500  2.5500  999.00  888.00\r\n";
  // Row 5: Row with NULL value in column 1
  out << "1003.00  -999.2500  0.3000  2.6000\r\n";
  // Row 6: Empty line at end of file
  out << "\r\n";
  file.close();

  // Test parseDepthRange across the entire depth interval [1000.0, 1003.0]
  QStringList names;
  QList<LasCurve> curves;
  QString error;
  QList<LasIssue> issues;
  bool ok = LasParser::parseDepthRange(path, 1000.0, 1003.0, names, curves, &error, &issues);
  QVERIFY2(ok, qPrintable(error));
  QCOMPARE(names.size(), 4);
  QCOMPARE(curves.size(), 4);

  // We expect 4 valid depth rows (1000, 1001, 1002, 1003).
  // Empty lines and whitespace-only lines without depth should not produce rows in parseDepthRange.
  QCOMPARE(curves[0].values.size(), 4);
  QCOMPARE(curves[0].values[0], 1000.0);
  QCOMPARE(curves[0].values[1], 1001.0);
  QCOMPARE(curves[0].values[2], 1002.0);
  QCOMPARE(curves[0].values[3], 1003.0);

  // Row 0 (depth 1000.0): all 4 columns present
  QCOMPARE(curves[1].values[0], 45.0);
  QCOMPARE(curves[2].values[0], 0.15);
  QCOMPARE(curves[3].values[0], 2.45);

  // Row 1 (depth 1001.0): truncated (columns 2 and 3 must be NaN)
  QCOMPARE(curves[1].values[1], 50.0);
  QVERIFY(std::isnan(curves[2].values[1]));
  QVERIFY(std::isnan(curves[3].values[1]));

  // Row 2 (depth 1002.0): extra columns ignored, 4 columns intact
  QCOMPARE(curves[1].values[2], 55.0);
  QCOMPARE(curves[2].values[2], 0.25);
  QCOMPARE(curves[3].values[2], 2.55);

  // Row 3 (depth 1003.0): column 1 was NULL (-999.25), mapped to NaN
  QVERIFY(std::isnan(curves[1].values[3]));
  QCOMPARE(curves[2].values[3], 0.30);
  QCOMPARE(curves[3].values[3], 2.60);

  // Test parseDoc
  issues.clear();
  LasDoc doc = LasParser::parseDoc(path, &issues);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curves.size(), 4);
  // Verify Truncated issue was reported
  bool sawTruncatedIssue = false;
  for (const LasIssue &issue : issues)
  {
    if (issue.category == LasIssue::Category::Truncated)
      sawTruncatedIssue = true;
  }
  QVERIFY2(sawTruncatedIssue, "Should report LasIssue::Category::Truncated for malformed rows");
  // #167：纯空白行不得变成深度为 NaN 的幽灵行。
  QCOMPARE(doc.curves[0].values.size(), 4);
  for (double d : doc.curves[0].values)
    QVERIFY(std::isfinite(d));
}

// #167：纯空白行 + DOS 尾部 Ctrl-Z（0x1A）——parseDoc 与 parse 都只出 3 行，
// 深度无 NaN（旧代码 parseDoc 出 5 行 "100 100.5 nan 101 nan"）。
void TestLas::testWhitespaceOnlyAndCtrlZDoNotCreatePhantomRows()
{
  const QString path = m_tempDir.filePath("ws_ctrlz.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write("~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nNULL. -999.25 :\nWELL. W1 :\n"
             "~C\nDEPT.M :\nGR.API :\n~A\n100 10\n100.5 20\n   \t \n101 30\n\x1a");
  file.close();

  QList<LasIssue> issues;
  const LasDoc doc = LasParser::parseDoc(path, &issues);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curves.size(), 2);
  QCOMPARE(doc.curves[0].values, (QVector<double>{100.0, 100.5, 101.0}));
  QCOMPARE(doc.curves[1].values, (QVector<double>{10.0, 20.0, 30.0}));
  for (const LasIssue &issue : issues)
    QVERIFY2(issue.category != LasIssue::Category::Truncated, qPrintable(issue.message));

  QStringList names;
  QList<LasCurve> curves;
  QString error;
  QVERIFY2(LasParser::parse(path, names, curves, &error), qPrintable(error));
  QCOMPARE(curves.size(), 2);
  QCOMPARE(curves[0].values, (QVector<double>{100.0, 100.5, 101.0}));
}

void TestLas::testDepthRangeAcrossChunkBoundaries_data()
{
  // #78：> 8MB（跨 2 个以上 4MB 块）。不同行宽让块边界落在不同 token 上：
  // pad=1 时旧实现子区间读出 0 行；pad=5 时全区间静默截断到 292365 行。
  QTest::addColumn<int>("pad");
  QTest::newRow("pad1") << 1;
  QTest::newRow("pad5") << 5;
}

void TestLas::testDepthRangeAcrossChunkBoundaries()
{
  QFETCH(int, pad);
  const int rows = 450000;
  const QString path = m_tempDir.filePath(QStringLiteral("chunk_boundary_%1.las").arg(pad));
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("~Version\nVERS. 2.0 :\nWRAP. NO :\n~Well\nNULL. -999.25 :\nWELL. W1 :\n"
            "~Curve\nDEPT.M :\nGR.API :\nRT.OHMM :\n~A\n");
    const QByteArray spaces(pad, ' ');
    QByteArray buf;
    for (int i = 0; i < rows; ++i)
    {
      buf += QByteArray::number(1000.0 + i * 0.1, 'f', 1) + ' ' +
             QByteArray::number(50.0 + (i % 7), 'f', 4) + spaces + ' ' +
             QByteArray::number(10.0 + (i % 3), 'f', 4) + '\n';
      if (buf.size() > (1 << 20))
      {
        f.write(buf);
        buf.clear();
      }
    }
    f.write(buf);
    QVERIFY(f.size() > 8 * 1024 * 1024);
  }

  QString error;
  QStringList fullNames;
  QList<LasCurve> full;
  QVERIFY2(LasParser::parse(path, fullNames, full, &error), qPrintable(error));
  QCOMPARE(full.size(), 3);
  QCOMPARE(full[0].values.size(), qsizetype(rows));

  QStringList names;
  QList<LasCurve> ranged;
  QVERIFY2(LasParser::parseDepthRange(path, 0.0, 1e9, names, ranged, &error), qPrintable(error));
  QCOMPARE(ranged.size(), 3);
  QCOMPARE(ranged[0].values.size(), full[0].values.size());
  for (int c = 0; c < 3; ++c)
    for (qsizetype r = 0; r < full[c].values.size(); ++r)
      if (ranged[c].values[r] != full[c].values[r])
        QFAIL(qPrintable(QStringLiteral("row %1 curve %2: %3 != %4")
                             .arg(r).arg(c)
                             .arg(ranged[c].values[r]).arg(full[c].values[r])));

  // 子区间（单调深度 → 越界即停路径）：行数与按深度筛 parse() 一致。
  const double lo = 1000.0 + rows * 0.05, hi = 1000.0 + rows * 0.08;
  qsizetype expected = 0;
  for (double d : full[0].values)
    if (d >= lo && d <= hi)
      ++expected;
  QList<LasCurve> sub;
  QVERIFY2(LasParser::parseDepthRange(path, lo, hi, names, sub, &error), qPrintable(error));
  QCOMPARE(sub[0].values.size(), expected);
}

// #466：旧入口 LasParser::parse() 必须与安全入口 parseDoc 单源同防护、同
// 编码口径——超大文件两条入口一起拒（含拒因文案），流式入口不受闸；GB18030
// 头段（曲线名/descr）两条入口解出同一结果（旧 QTextStream 路径会解成
// U+FFFD 替换符），且 parse() 的返回语义保留 ~C descr。
void TestLas::legacyParseSharesGuardAndEncodingWithParseDoc()
{
  const qint64 kRestoreLimit = LasParser::fileSizeLimit();

  // ---- 大文件闸：两入口同拒，流式入口放行 ----
  {
    const QString path = m_tempDir.filePath(QStringLiteral("guard_over_limit.las"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QByteArray body = QByteArrayLiteral(
          "~Version\nVERS. 2.0 :\nWRAP. NO :\n~Well\nNULL. -999.25 :\nWELL. W1 :\n"
          "~Curve\nDEPT.M :\nGR.API :\n~A\n");
      while (body.size() < 8192)
        body += "1000 10\n";
      f.write(body);
    }
    LasParser::setFileSizeLimit(4096);

    QStringList names;
    QList<LasCurve> curves;
    QString legacyError;
    const bool legacyOk = LasParser::parse(path, names, curves, &legacyError);

    QList<LasIssue> docIssues;
    const LasDoc doc = LasParser::parseDoc(path, &docIssues);

    // 先恢复全局闸再做断言——QVERIFY 提前返回也不污染后续用例。
    LasParser::setFileSizeLimit(kRestoreLimit);

    QVERIFY2(!legacyOk, "旧入口必须受大文件整读闸保护（#466）");
    QVERIFY2(legacyError.contains(QStringLiteral("full-parse guard")),
             qPrintable(legacyError));
    QVERIFY(!doc.ok);
    QVERIFY(!doc.error.isEmpty());
    bool docOversize = false;
    for (const LasIssue &i : docIssues)
      if (i.category == LasIssue::Category::Oversize)
        docOversize = true;
    QVERIFY2(docOversize, "parseDoc 拒收必须落 Oversize 类目 issue");

    // 流式入口不受闸（拒收文案指引的正是它们）。
    QStringList streamNames;
    QList<LasCurve> streamCurves;
    QString streamError;
    QVERIFY2(LasParser::parseDepthRange(path, 0.0, 1e9, streamNames, streamCurves,
                                        &streamError),
             qPrintable(streamError));
    QVERIFY(streamCurves[0].values.size() > 0);
  }

  // ---- GB18030 头段：两入口同口径 + descr 语义保留 ----
  {
    QStringEncoder gb(QStringLiteral("GB18030"), QStringConverter::Flag::Stateless);
    QVERIFY(gb.isValid());
    const QByteArray curveGb = gb.encode(QStringLiteral("GR伽马"));
    const QByteArray descrGb = gb.encode(QStringLiteral("伽马曲线描述"));
    const QByteArray wellGb = gb.encode(QStringLiteral("井一"));

    const QString path = m_tempDir.filePath(QStringLiteral("gb18030_head.las"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QByteArray body = QByteArrayLiteral("~Version\nVERS. 2.0 :\nWRAP. NO :\n~Well\nNULL. -999.25 :\nWELL. ");
      body += wellGb + QByteArrayLiteral(" :\n~Curve\nDEPT.M :\n");
      body += curveGb + QByteArrayLiteral(".GAPI : ") + descrGb + QByteArrayLiteral("\n~A\n1000 10\n1001 20\n");
      f.write(body);
    }

    QStringList names;
    QList<LasCurve> curves;
    QString error;
    QVERIFY2(LasParser::parse(path, names, curves, &error), qPrintable(error));
    QCOMPARE(names, QStringList({QStringLiteral("DEPT"), QStringLiteral("GR伽马")}));

    QList<LasIssue> issues;
    const LasDoc doc = LasParser::parseDoc(path, &issues);
    QVERIFY(doc.ok);
    QCOMPARE(doc.curveNames, names);
    QCOMPARE(doc.curves.size(), curves.size());
    for (int i = 0; i < curves.size(); ++i)
    {
      QCOMPARE(doc.curves[i].name, curves[i].name);
      QCOMPARE(doc.curves[i].unit, curves[i].unit);
      QCOMPARE(doc.curves[i].descr, curves[i].descr);
      QCOMPARE(doc.curves[i].values, curves[i].values);
    }
    // descr 语义保留（旧 parse() 返回 ~C 描述文本）+ 非 UTF-8 文件按
    // GB18030 解码（旧 QTextStream 路径会得 U+FFFD）。
    QCOMPARE(curves.at(1).descr, QStringLiteral("伽马曲线描述"));
    bool sawEncodingNotice = false;
    for (const LasIssue &i : issues)
      if (i.category == LasIssue::Category::Encoding)
        sawEncodingNotice = true;
    QVERIFY2(sawEncodingNotice, "GB18030 头段嗅探必须发 Encoding 告警");

    // #588（B.1）：readWellInfo / parseHeader 两条快照入口此前用 QTextStream
    // 默认编解码逐行读，绕开 parseDoc 的 EncodingDetect 嗅探——同一文件的
    // 井名在这里解成乱码，wellsMatchingName 零匹配、井曲线行全落「未决」。
    QString snapshotWell;
    QString snapshotErr;
    QVERIFY2(LasParser::readWellInfo(path, snapshotWell, &snapshotErr),
             qPrintable(snapshotErr));
    QCOMPARE(snapshotWell, QStringLiteral("井一"));

    LasHeaderInfo header;
    QString headerErr;
    QVERIFY2(LasParser::parseHeader(path, header, &headerErr), qPrintable(headerErr));
    QCOMPARE(header.wellName, QStringLiteral("井一"));
    QCOMPARE(header.curveNames, QStringList({QStringLiteral("DEPT"), QStringLiteral("GR伽马")}));
    QVERIFY(header.sawAscii);
  }

  // 复位兜底（上文断言失败路径已各自恢复，这里幂等再保险）。
  LasParser::setFileSizeLimit(kRestoreLimit);
}

// #477 P2：>8MB 文件走 parseRange 流式路径时，块内「token 少于曲线数」的
// Truncated 告警不得静默丢失（旧实现给块级 parseAsciiRows 传 nullptr）。
void TestLas::parseRangeStreamingSurfacesTruncatedIssues()
{
  const QString path = m_tempDir.filePath(QStringLiteral("stream_truncated.las"));
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("~Version\nVERS. 2.0 :\nWRAP. NO :\n~Well\nNULL. -999.25 :\nWELL. W1 :\n"
            "~Curve\nDEPT.M :\nGR.API :\n~A\n");
    QByteArray buf;
    // 行宽垫到 ~26B（f,4 值 + 10 空格垫）：400k 行 ≈ 10MB，稳越 8MB 流式
    // 门槛（窄行 300k 只有 ~3MB，会掉进小文件整读路径、测不到本修复）。
    const int rows = 400000;
    for (int i = 0; i < rows; ++i)
    {
      if (i % 1000 == 0)
        buf += QByteArray::number(1000.0 + i) + '\n'; // 缺 GR token 的截断行
      else
        buf += QByteArray::number(1000.0 + i) + ' ' +
               QByteArray::number(10.0 + (i % 7), 'f', 4) +
               QByteArray(10, ' ') + '\n';
      if (buf.size() > (1 << 20))
      {
        f.write(buf);
        buf.clear();
      }
    }
    f.write(buf);
    QVERIFY(f.size() > 8 * 1024 * 1024);
  }

  QStringList names;
  QList<LasCurve> curves;
  QString error;
  QList<LasIssue> issues;
  QVERIFY2(LasParser::parseRange(path, 0, -1, names, curves, &error, &issues),
           qPrintable(error));
  QCOMPARE(names, QStringList({QStringLiteral("DEPT"), QStringLiteral("GR")}));
  QCOMPARE(curves.at(0).values.size(), qsizetype(400000));
  QVERIFY2(qIsNaN(curves.at(1).values.at(0)), "截断行的缺失列必须记 NaN");

  int truncatedWarnings = 0;
  for (const LasIssue &i : issues)
    if (i.category == LasIssue::Category::Truncated)
      ++truncatedWarnings;
  QVERIFY2(truncatedWarnings > 0,
           "流式路径的 Truncated 告警必须透传到 issues（#477，不再静默）");

  // 流式结果与整读口径一致（截断行同样 NaN）：防透传改动扰动取值。
  // NaN == NaN 为假——缺失列（双方皆 NaN）按「同 NaN」判等。
  const LasDoc doc = LasParser::parseDoc(path);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curves.at(0).values.size(), curves.at(0).values.size());
  for (qsizetype r = 0; r < curves.at(0).values.size(); ++r)
  {
    const double s0 = curves.at(0).values.at(r), d0 = doc.curves.at(0).values.at(r);
    const double s1 = curves.at(1).values.at(r), d1 = doc.curves.at(1).values.at(r);
    QVERIFY2(s0 == d0 || (qIsNaN(s0) && qIsNaN(d0)),
             QStringLiteral("row %1 DEPT: %2 != %3").arg(r).arg(s0).arg(d0).toUtf8().constData());
    QVERIFY2(s1 == d1 || (qIsNaN(s1) && qIsNaN(d1)),
             QStringLiteral("row %1 GR: %2 != %3").arg(r).arg(s1).arg(d1).toUtf8().constData());
  }
}

// PW-016：GBK 文件中恰好是合法 UTF-8 的行（如「茂」）不得被逐行嗅探误解码。
void TestLas::gbkHeaderLinesDecodedWithFileEncoding()
{
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("gbk.las"));
  const QString text = QStringLiteral(
      "~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nWELL.   茂1 : 井名\nNULL. -999.25 :\n"
      "~C\nDEPT.M : 深度\nGR.API : 伽马\n~A\n100.0 50.0\n101.0 60.0\n");
  QStringEncoder gbk("GB18030");
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(gbk.encode(text));
  f.close();
  LasHeaderInfo h;
  QString err;
  QVERIFY2(LasParser::parseHeader(path, h, &err), qPrintable(err));
  QCOMPARE(h.wellName, QStringLiteral("茂1"));
  QString wn;
  QVERIFY(LasParser::readWellInfo(path, wn, &err));
  QCOMPARE(wn, QStringLiteral("茂1"));
  const LasDoc doc = LasParser::parseDoc(path);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curves.size(), 2);
}

// PW-017：UTF-16 BOM 文件整读须整体转码（数据偏移同一坐标系）；区间读明确拒绝。
void TestLas::utf16BomParsesViaTranscodeAndRangeRejects()
{
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("u16.las"));
  const QString text = QStringLiteral(
      "~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nWELL. W1 :\nNULL. -999.25 :\n"
      "~C\nDEPT.M :\nGR.API :\n~A\n100.0 50.0\n101.0 60.0\n");
  QByteArray bytes("\xFF\xFE", 2);
  bytes += QByteArray(reinterpret_cast<const char *>(text.utf16()), text.size() * 2);
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(bytes);
  f.close();
  const LasDoc doc = LasParser::parseDoc(path);
  QVERIFY2(doc.ok, qPrintable(doc.error));
  QCOMPARE(doc.curves.size(), 2);
  QCOMPARE(doc.curves.at(0).values.size(), 2);
  QCOMPARE(doc.curves.at(1).values.at(1), 60.0);
  LasHeaderInfo h;
  QString err;
  QVERIFY2(LasParser::parseHeader(path, h, &err), qPrintable(err));
  QCOMPARE(h.wellName, QStringLiteral("W1"));
  QList<LasCurve> curves;
  QStringList names;
  QVERIFY(!LasParser::parseRange(path, 0, 1, names, curves, &err));
  QVERIFY(err.contains(QStringLiteral("UTF-16")));
}

// finding-51：#167 修了 parseDoc/parseRange 两个入口的 DOS Ctrl-Z EOF，流式
// 深度段入口（parseDepthRange）漏了——同一文件三个入口行集不一致。Ctrl-Z
// 之后的行不是数据，深度段也不能收。
void TestLas::depthRangeStopsAtCtrlZLikeParseRange()
{
  const QString path = m_tempDir.filePath("depthrange_ctrlz.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write("~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nNULL. -999.25 :\nWELL. W1 :\n"
             "~C\nDEPT.M :\nGR.API :\n~A\n100 10\n101 20\n\x1a\n102 30\n103 40\n");
  file.close();

  QStringList names;
  QList<LasCurve> ranged;
  QString error;
  QVERIFY2(LasParser::parseDepthRange(path, 0.0, 1e9, names, ranged, &error), qPrintable(error));
  QCOMPARE(ranged.size(), 2);
  QCOMPARE(ranged[0].values, (QVector<double>{100.0, 101.0}));
  QCOMPARE(ranged[1].values, (QVector<double>{10.0, 20.0}));
}

// issue-806：深度列坏 token 被置 NaN 后，旧判据 depth < lastDepth 恒假 →
// 单调性判定失效 → 非单调文件在「越过 toDepth 即停」处被静默截断，
// 其后仍在请求区间内的有效段整段丢失。
void TestLas::depthRangeBadDepthTokenKeepsMonotonicGuard()
{
  const QString path = m_tempDir.filePath("depthrange_baddepth.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  // 坏深度 token（BAD）之后出现越界深度 200——旧实现此时 monotonicDepth 仍为
  // true（NaN 击穿判定），「越界即停」提前收尾，103/104 两行静默丢失。
  file.write("~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nNULL. -999.25 :\nWELL. W1 :\n"
             "~C\nDEPT.M :\nGR.API :\n~A\n"
             "100 10\n101 20\nBAD 30\n200 40\n102 50\n103 60\n");
  file.close();

  QStringList names;
  QList<LasCurve> ranged;
  QString error;
  QVERIFY2(LasParser::parseDepthRange(path, 100.0, 103.0, names, ranged, &error), qPrintable(error));
  QCOMPARE(ranged.size(), 2);
  QCOMPARE(ranged[0].values, (QVector<double>{100.0, 101.0, 102.0, 103.0}));
  QCOMPARE(ranged[1].values, (QVector<double>{10.0, 20.0, 50.0, 60.0}));
}

// finding-49：NULL/NaN 深度行不得更新 lastDepth——否则单调性检测被污染，
// 「越过 toDepth 即停」提前触发，静默丢掉后续有效行。
void TestLas::depthRangeNullDepthRowDoesNotStopScan()
{
  const QString path = m_tempDir.filePath("depthrange_nulldepth.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  // NULL 深度行之后是越界深度 200，再往后才是区间内的 101——旧实现把 NaN
  // 写进 lastDepth 后，200 行即触发「越界即停」，101 行静默丢失。
  file.write("~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nNULL. -999.25 :\nWELL. W1 :\n"
             "~C\nDEPT.M :\nGR.API :\n~A\n"
             "100 10\n-999.25 20\n200 30\n101 40\n");
  file.close();

  QStringList names;
  QList<LasCurve> ranged;
  QString error;
  QVERIFY2(LasParser::parseDepthRange(path, 100.0, 101.0, names, ranged, &error), qPrintable(error));
  QCOMPARE(ranged.size(), 2);
  QCOMPARE(ranged[0].values, (QVector<double>{100.0, 101.0}));
  QCOMPARE(ranged[1].values, (QVector<double>{10.0, 40.0}));
}

// 正数 NULL（不是常见的 -999.25）落在窗口外时，不能把它当成真实深度提前收尾。
void TestLas::depthRangePositiveNullDoesNotStopScan()
{
  const QString path = m_tempDir.filePath("depthrange_posnull.las");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write("~V\nVERS. 2.0 :\nWRAP. NO :\n~W\nNULL. 5000 :\nWELL. W1 :\n"
             "~C\nDEPT.M :\nGR.API :\n~A\n"
             "100 10\n5000 20\n101 40\n");
  file.close();

  QStringList names;
  QList<LasCurve> ranged;
  QString error;
  QVERIFY2(LasParser::parseDepthRange(path, 100.0, 101.0, names, ranged, &error), qPrintable(error));
  QCOMPARE(ranged.size(), 2);
  QCOMPARE(ranged[0].values, (QVector<double>{100.0, 101.0}));
  QCOMPARE(ranged[1].values, (QVector<double>{10.0, 40.0}));
}

// issue-810：parseHeader 的 readLine 对无换行的病态输入会把整文件读进内存
// （缺 ~A 的文件更会一路读到尾）。超长行如实拒收。
void TestLas::headerLineGateRejectsGiantLine()
{
  const QString path = m_tempDir.filePath("giant_line.las");
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("~V\nVERS. 2.0 :\n");
    f.write(QByteArray(5 * 1024 * 1024, 'x')); // 头段里无换行的 5MB 行
    f.write("\n~W\nNULL. -999.25 :\nWELL. W1 :\n~C\nDEPT.M :\nGR.API :\n~A\n100 10\n");
  }
  LasHeaderInfo h;
  QString err;
  QVERIFY2(!LasParser::parseHeader(path, h, &err), "超长无换行行必须拒收");
  QVERIFY2(err.contains(QStringLiteral("无换行")), qPrintable(err));
  // readWellInfo 同一入口同口径。
  QString well;
  QVERIFY2(!LasParser::readWellInfo(path, well, &err), "readWellInfo 同受行长闸");
}

void TestLas::headerLineGateBoundaries_data()
{
  QTest::addColumn<QByteArray>("ending");
  QTest::addColumn<int>("payloadBytes");
  QTest::addColumn<bool>("accepted");
  constexpr int limit = 4 * 1024 * 1024;
  QTest::newRow("lf-limit") << QByteArray("\n") << limit << true;
  QTest::newRow("lf-over") << QByteArray("\n") << limit + 1 << false;
  // The guard counts every byte before LF, including CR.
  QTest::newRow("crlf-limit") << QByteArray("\r\n") << limit - 1 << true;
  QTest::newRow("crlf-over") << QByteArray("\r\n") << limit << false;
  QTest::newRow("eof-limit") << QByteArray() << limit << true;
  QTest::newRow("eof-over") << QByteArray() << limit + 1 << false;
}

void TestLas::headerLineGateBoundaries()
{
  QFETCH(QByteArray, ending);
  QFETCH(int, payloadBytes);
  QFETCH(bool, accepted);
  const auto path = m_tempDir.filePath("header-boundary.las");
  QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write("~V\nVERS. 2.0 :\n");
  const QByteArray definitions("~W\nWELL. BOUNDARY :\n~C\nDEPT.M :\nGR.API :\n");
  if (ending.isEmpty()) file.write(definitions);
  QByteArray comment(payloadBytes, 'x'); comment[0] = '#';
  QCOMPARE(file.write(comment), qint64(payloadBytes)); file.write(ending);
  if (!ending.isEmpty()) {
    file.write(definitions); file.write("~A\n");
    // A header query must not parse this deliberately invalid, large body.
    file.write(QByteArray(1024 * 1024, 'x'));
  }
  file.close();
  LasHeaderInfo header; QString error;
  QCOMPARE(LasParser::parseHeader(path, header, &error), accepted);
  if (accepted) {
    QCOMPARE(header.wellName, QString("BOUNDARY"));
    QCOMPARE(header.curveNames, QStringList({"DEPT", "GR"}));
    QCOMPARE(header.sawAscii, !ending.isEmpty());
  } else {
    QVERIFY2(error.contains(QStringLiteral("无换行")), qPrintable(error));
  }
  if (!ending.isEmpty()) {
    QString well;
    QCOMPARE(LasParser::readWellInfo(path, well, &error), accepted);
    if (accepted) QCOMPARE(well, QString("BOUNDARY"));
  }
}


void TestLas::timeIndexCurveSetsTimeBasis()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString timePath = dir.filePath(QStringLiteral("time.las"));
  {
    QFile f(timePath);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nTIME.ms :\nGR.API :\n~A\n0 10\n100 20\n200 30\n");
  }
  LasHeaderInfo header;
  QString error;
  QVERIFY2(LasParser::parseHeader(timePath, header, &error), qPrintable(error));
  QCOMPARE(header.indexBasis, QStringLiteral("TIME"));

  QStringList names;
  QList<LasCurve> curves;
  QVERIFY2(LasParser::parse(timePath, names, curves, &error), qPrintable(error));
  QCOMPARE(names.first(), QStringLiteral("TIME"));
  QCOMPARE(curves.first().unit, QStringLiteral("ms"));

  const QString depthPath = dir.filePath(QStringLiteral("depth.las"));
  {
    QFile f(depthPath);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nDEPT.M :\nGR.API :\n~A\n0 10\n1 20\n");
  }
  LasHeaderInfo hd;
  QVERIFY2(LasParser::parseHeader(depthPath, hd, &error), qPrintable(error));
  QCOMPARE(hd.indexBasis, QStringLiteral("MD"));
}

PALEO_QTEST_MAIN(TestLas)
#include "tst_las.moc"
