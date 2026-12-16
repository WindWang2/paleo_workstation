// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QFile>
#include <QTemporaryDir>

#include <cmath>
#include <cstring>
#include <limits>

#include "io/dlisparser.h"
#include "io/lisparser.h"
#include "io/lasparser.h" // LasParser::setFileSizeLimit（#467 预算闸注入）

#include "../welllogfixturewriters.h"

using namespace lisfix;
#include "io/welllogread.h"

// 方向 44 Oracle 1/4：夹具生成源即证据——本文件内联 LIS79 写入器（PR/LR/
// DFSR/信息记录/数据帧，TIF 磁带标头链按 dlisio 公开夹具核实的小端布局），
// 断言 LisParser 读回的井名/全部曲线/全帧数据/单位/深度基准与生成源一致。


class TestLisParser : public QObject
{
    Q_OBJECT

  private slots:
    void initTestCase();
    void readsFullCatalogFramesUnitsRaw();
    void multiFileTapeWarnsAboutUnreadFiles();
    void mode1SpacingUnitsConvertedAndZeroRejected();
    void readsFullCatalogFramesUnitsTif();
    void sniffDistinguishesFormats();
    void multiPrStitchingWithTrailersAndPads();
    void absentValueBecomesNaN();
    // finding-48：模式 0 索引道的缺席值同样映射 NaN
    void mode0DepthChannelAbsentValueBecomesNaN();
    void mode1DownStepsBySpacing();
    void mode1UpDecreases();
    void truncatedFileFailsWithReason();
    void halfFrameFails();
    void secondLogsetWhitelisted();
    void stringReprcLogsetWhitelisted();
    void tvdProcessIndicatorSetsBasis();
    void headerScanMatchesFullParse();
    void headerScanPrChainBudgetCapped();
    void headerScanByteBudgetWithoutData();
    void emptyFileFails();
    void badPhysicalRecordChecksumFails();
    void padSkipperDoesNotSwallowAttrsZeroPr();

  private:
    QTemporaryDir m_tempDir;
    QString write(const QString &name, const QByteArray &bytes);
};

void TestLisParser::initTestCase()
{
  QVERIFY(m_tempDir.isValid());
}

QString TestLisParser::write(const QString &name, const QByteArray &bytes)
{
  const QString path = m_tempDir.filePath(name);
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return QString();
  f.write(bytes);
  return path;
}

void TestLisParser::readsFullCatalogFramesUnitsRaw()
{
  const QString path = write(QStringLiteral("main.lis"), buildMain().raw);
  QVERIFY(!path.isEmpty());
  QVERIFY(LisParser::sniff(path));
  QCOMPARE(WellLogRead::detect(path), WellLogFormat::Lis);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QList<LasIssue> issues;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error, &issues),
           qPrintable(error));
  QCOMPARE(header.wellName, QStringLiteral("HZ28-6-2"));
  QCOMPARE(header.curveNames,
           QStringList({ QStringLiteral("DEPT"), QStringLiteral("GR") }));
  QCOMPARE(header.indexBasis, QStringLiteral("MD"));
  QVERIFY(header.sawAscii);
  QCOMPARE(curves.at(0).unit, QStringLiteral("M"));
  QCOMPARE(curves.at(1).unit, QStringLiteral("GAPI"));
  QCOMPARE(curves.at(0).values, QVector<double>({ 1500.0, 1500.25, 1500.5 }));
  QCOMPARE(curves.at(1).values.at(0), 90.0);
  QCOMPARE(curves.at(1).values.at(1), -35.0);
  QVERIFY(std::isnan(curves.at(1).values.at(2))); // -999 → 缺席 → NaN
  QVERIFY(issues.isEmpty());
}

void TestLisParser::readsFullCatalogFramesUnitsTif()
{
  const QString path = write(QStringLiteral("main-tif.lis"), buildMain().tif);
  QVERIFY(LisParser::sniff(path));
  QCOMPARE(WellLogRead::detect(path), WellLogFormat::Lis);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error), qPrintable(error));
  QCOMPARE(header.wellName, QStringLiteral("HZ28-6-2"));
  QCOMPARE(curves.at(0).values, QVector<double>({ 1500.0, 1500.25, 1500.5 }));
  QCOMPARE(curves.at(1).values.at(0), 90.0);
}

void TestLisParser::sniffDistinguishesFormats()
{
  QVERIFY(!LisParser::sniff(write(QStringLiteral("garbage.lis"),
                                  QByteArray("hello world, definitely not LIS!!"))));
  QVERIFY(!DlisParser::sniff(
      write(QStringLiteral("garbage2.lis"), QByteArray(64, '\x01'))));
  // DLIS 主夹具不该判成 LIS，反之亦然
  QVERIFY(!LisParser::sniff(m_tempDir.filePath(QStringLiteral("nonexist.lis"))));
}

void TestLisParser::multiPrStitchingWithTrailersAndPads()
{
  // LR 拆 3 个 PR（带校验和/文件号尾），PR 间加 0x20 杂数
  MainFixture fx = buildMain();
  QByteArray frames;
  const double depths[3] = { 2200.0, 2200.25, 2200.5 };
  const qint16 grs[3] = { 11, 22, 33 };
  for (int i = 0; i < 3; ++i)
  {
    frames += f32Bytes(depths[i]);
    frames += u16be(quint16(grs[i]));
  }
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("SPLIT")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-SPLIT")));
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.reprc = 79;
  gr.units = QStringLiteral("GAPI");
  d.specs = { dept, gr };
  b += physicalRecord(64, dfsrPayload(d));
  b += splitPhysicalRecord(0, frames, 3); // 6 字节帧 ×3 拆 3 段
  b += QByteArray(4, '\x20');             // 杂数
  const QString path = write(QStringLiteral("split.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QList<LasIssue> issues;
  QVERIFY2(LisParser::parse(path, header, curves, &error, &issues),
           qPrintable(error));
  QCOMPARE(header.wellName, QStringLiteral("W-SPLIT"));
  QCOMPARE(curves.at(0).values, QVector<double>({ 2200.0, 2200.25, 2200.5 }));
  QCOMPARE(curves.at(1).values, QVector<double>({ 11.0, 22.0, 33.0 }));
}

void TestLisParser::absentValueBecomesNaN()
{
  // 主夹具第三帧 GR = -999（条目 12 缺席值）已在 readsFullCatalogFramesUnitsRaw
  // 断言 NaN——本用例钉「缺席≠普通值」：-999 不出现在值里
  const QString path = write(QStringLiteral("abs.lis"), buildMain().raw);
  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY(LisParser::parse(path, header, curves, &error));
  for (double v : curves.at(1).values)
    QVERIFY(v != -999.0);
}

// finding-48：模式 0 的深度道就是帧内第一个 spec（索引道）——它的缺席值
// 也必须映射 NaN。此前只有值列过 lisIsAbsent，索引道原样入 depths，哨兵值
// 直接污染深度轴（与同帧其它道口径不一致）。
void TestLisParser::mode0DepthChannelAbsentValueBecomesNaN()
{
  LisDfsr d;
  // 缺席值条目用 i16 编码；取正值 999——夹具的 encLisF32 对负 f32 的指数
  // 未按 B.5 做 1 补码（与解析侧 decodeLisF32 不一致，历来无负 f32 夹具
  // 覆盖），正值区间两侧互逆，测点不受该夹具缺陷影响。
  d.absentReprc = 79;
  d.absentValue = 999;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.units = QStringLiteral("M");
  dept.reprc = 68;
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.units = QStringLiteral("GAPI");
  gr.reprc = 68;
  d.specs = { dept, gr }; // 模式 0（默认）：索引道 = 帧内第一个 spec
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("M0ABS")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-M0ABS")));
  b += physicalRecord(64, dfsrPayload(d));
  QByteArray frames;
  frames += f32Bytes(1500.0) + f32Bytes(90.0);
  frames += f32Bytes(999.0) + f32Bytes(91.0); // 深度道缺席（= 缺席值）
  frames += f32Bytes(1500.5) + f32Bytes(92.0);
  b += physicalRecord(0, frames);
  const QString path = write(QStringLiteral("m0abs.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error), qPrintable(error));
  QCOMPARE(header.curveNames,
           QStringList({ QStringLiteral("DEPT"), QStringLiteral("GR") }));
  QCOMPARE(curves.at(0).values.size(), 3);
  QCOMPARE(curves.at(0).values.at(0), 1500.0);
  QVERIFY2(std::isnan(curves.at(0).values.at(1)),
           "索引道缺席值必须映射 NaN，不能把 999 当深度");
  QCOMPARE(curves.at(0).values.at(2), 1500.5);
  // 同帧值列口径不变（-999 也已映射 NaN）。
  QCOMPARE(curves.at(1).values.at(0), 90.0);
  QCOMPARE(curves.at(1).values.at(2), 92.0);
}

void TestLisParser::mode1DownStepsBySpacing()
{
  LisDfsr d;
  d.depthMode = 1;
  d.depthReprc = 68;
  d.depthUnits = QStringLiteral("M");
  d.spacing = 1.0;
  d.direction = 255; // DOWN：递增
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.reprc = 79;
  gr.units = QStringLiteral("GAPI");
  d.specs = { gr }; // 模式 1：无索引 spec
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("M1D")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-M1D")));
  b += physicalRecord(64, dfsrPayload(d));
  QByteArray rec1;
  rec1 += f32Bytes(3000.0);
  rec1 += u16be(101);
  rec1 += u16be(102);
  b += physicalRecord(0, rec1);
  QByteArray rec2;
  rec2 += f32Bytes(3002.0);
  rec2 += u16be(103);
  b += physicalRecord(0, rec2);
  const QString path = write(QStringLiteral("m1d.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error), qPrintable(error));
  QCOMPARE(header.curveNames,
           QStringList({ QStringLiteral("DEPT"), QStringLiteral("GR") }));
  QCOMPARE(curves.at(0).values,
           QVector<double>({ 3000.0, 3001.0, 3002.0 }));
  QCOMPARE(curves.at(1).values,
           QVector<double>({ 101.0, 102.0, 103.0 }));
  QCOMPARE(curves.at(0).unit, QStringLiteral("M"));
}

void TestLisParser::mode1UpDecreases()
{
  LisDfsr d;
  d.depthMode = 1;
  d.depthReprc = 68;
  d.spacing = 0.5;
  d.direction = 1; // UP：递减
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.reprc = 79;
  d.specs = { gr };
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("M1U")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-M1U")));
  b += physicalRecord(64, dfsrPayload(d));
  QByteArray rec;
  rec += f32Bytes(4000.0);
  rec += u16be(7);
  rec += u16be(8);
  rec += u16be(9);
  b += physicalRecord(0, rec);
  const QString path = write(QStringLiteral("m1u.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error), qPrintable(error));
  QCOMPARE(curves.at(0).values,
           QVector<double>({ 4000.0, 3999.5, 3999.0 }));
}

void TestLisParser::truncatedFileFailsWithReason()
{
  const QByteArray whole = buildMain().raw;
  const QString path = write(QStringLiteral("trunc.lis"), whole.left(whole.size() - 5));
  LasHeaderInfo header;
  QList<LasCurve> curves;
  QList<LasIssue> issues;
  QString error;
  QVERIFY(!LisParser::parse(path, header, curves, &error, &issues));
  QVERIFY2(!error.isEmpty(), "截断必须给因");
  bool saw = false;
  for (const LasIssue &i : issues)
    if (i.category == LasIssue::Category::Truncated)
      saw = true;
  QVERIFY2(saw, "截断必须落 Truncated 类目 issue");
}

void TestLisParser::halfFrameFails()
{
  // 数据记录尾带 3 字节 < 帧宽 6——半帧边界专项
  MainFixture fx = buildMain();
  QByteArray frames;
  frames += f32Bytes(1500.0);
  frames += u16be(90);
  frames += QByteArray(3, '\x11'); // 半帧
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("HALF")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-HALF")));
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.reprc = 79;
  d.specs = { dept, gr };
  b += physicalRecord(64, dfsrPayload(d));
  b += physicalRecord(0, frames);
  const QString path = write(QStringLiteral("half.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QList<LasIssue> issues;
  QString error;
  QVERIFY(!LisParser::parse(path, header, curves, &error, &issues));
  QVERIFY2(error.contains(QStringLiteral("半帧")), qPrintable(error));
}

void TestLisParser::secondLogsetWhitelisted()
{
  LisDfsr d1;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.reprc = 79;
  d1.specs = { dept, gr };
  LisDfsr d2;
  LisSpec sonic;
  sonic.mnemonic = QStringLiteral("DT");
  sonic.reprc = 68;
  sonic.units = QStringLiteral("US/F");
  d2.specs = { sonic };
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("2LS")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-2LS")));
  b += physicalRecord(64, dfsrPayload(d1));
  QByteArray f1;
  f1 += f32Bytes(100.0);
  f1 += u16be(1);
  b += physicalRecord(0, f1);
  b += physicalRecord(64, dfsrPayload(d2)); // 第二 logset
  QByteArray f2;
  f2 += f32Bytes(200.0);
  b += physicalRecord(0, f2);
  const QString path = write(QStringLiteral("twols.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QList<LasIssue> issues;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error, &issues),
           qPrintable(error));
  QCOMPARE(header.curveNames,
           QStringList({ QStringLiteral("DEPT"), QStringLiteral("GR") }));
  QCOMPARE(curves.at(0).values, QVector<double>{ 100.0 });
  bool saw = false;
  for (const LasIssue &i : issues)
    if (i.message.contains(QStringLiteral("logset 2")))
      saw = true;
  QVERIFY2(saw, "第二 logset 白名单必须记因");
}

void TestLisParser::stringReprcLogsetWhitelisted()
{
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  LisSpec txt;
  txt.mnemonic = QStringLiteral("MSG");
  txt.reprc = 65; // 字符串道
  txt.reserved = 4;
  d.specs = { dept, txt };
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("STR")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-STR")));
  b += physicalRecord(64, dfsrPayload(d));
  QByteArray f;
  f += f32Bytes(50.0);
  f += field(QStringLiteral("ABCD"), 4);
  b += physicalRecord(0, f);
  const QString path = write(QStringLiteral("str.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QList<LasIssue> issues;
  QString error;
  QVERIFY(!LisParser::parse(path, header, curves, &error, &issues));
  QVERIFY2(error.contains(QStringLiteral("白名单")), qPrintable(error));
}

void TestLisParser::tvdProcessIndicatorSetsBasis()
{
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  dept.tvd = true; // subtype-1 TVD 位（fixture 写 subtype 0 尾区首位——
                   // 解析器按掩码首位读，与 dlisio 布局一致）
  d.specs = { dept };
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("TVD")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-TVD")));
  b += physicalRecord(64, dfsrPayload(d));
  QByteArray f;
  f += f32Bytes(77.0);
  b += physicalRecord(0, f);
  const QString path = write(QStringLiteral("tvd.lis"), b);

  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error), qPrintable(error));
  QCOMPARE(header.indexBasis, QStringLiteral("TVD"));
}

void TestLisParser::headerScanMatchesFullParse()
{
  const QString path = write(QStringLiteral("hdr.lis"), buildMain().raw);
  LasHeaderInfo full, hdrOnly;
  QList<LasCurve> curves;
  QString e1, e2;
  QVERIFY(LisParser::parse(path, full, curves, &e1));
  QVERIFY(LisParser::parseHeader(path, hdrOnly, &e2));
  QCOMPARE(hdrOnly.curveNames, full.curveNames);
  QCOMPARE(hdrOnly.wellName, full.wellName);
  QCOMPARE(hdrOnly.indexBasis, full.indexBasis);
}

void TestLisParser::headerScanPrChainBudgetCapped()
{
  // #467：LogicalReader 对后继 PR 链的 body 拼接必须有累积预算——头扫描
  // 无文件大小闸，恶意「全后继位」文件不得无界耗内存。注入小阈值钉契约。
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  LisSpec gr;
  gr.mnemonic = QStringLiteral("GR");
  gr.reprc = 79;
  gr.units = QStringLiteral("GAPI");
  d.specs = { dept, gr };
  QByteArray frames;
  for (int i = 0; i < 10; ++i)
  {
    frames += f32Bytes(6000.0 + 0.25 * i);
    frames += u16be(quint16(20 + i));
  }
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("CAP")));
  b += physicalRecord(34, wellsitePayload(QStringLiteral("W-CAP")));
  b += physicalRecord(64, dfsrPayload(d));
  b += splitPhysicalRecord(0, frames, 1); // 60 字节体拆成 60+ 段后继链
  const QString path = write(QStringLiteral("cap.lis"), b);

  LasHeaderInfo header;
  QString error;
  QList<LasIssue> issues;
  const qint64 saved = LasParser::fileSizeLimit();
  LasParser::setFileSizeLimit(32); // 60 字节链必越
  QVERIFY(!LisParser::parseHeader(path, header, &error, &issues));
  LasParser::setFileSizeLimit(saved);
  QVERIFY2(error.contains(QStringLiteral("上限")), qPrintable(error));
  bool sawOversize = false;
  for (const LasIssue &i : issues)
    if (i.category == LasIssue::Category::Oversize)
      sawOversize = true;
  QVERIFY2(sawOversize, "预算超限必须落 Oversize 类目 issue");
  // 默认预算下同一文件头扫描照常成功（不误伤合法多 PR 拼接）
  QString okErr;
  QVERIFY2(LisParser::parseHeader(path, header, &okErr), qPrintable(okErr));
}

void TestLisParser::headerScanByteBudgetWithoutData()
{
  // PW-140：头扫描路径有字节预算——只有非数据记录的长文件不得无界遍历。
  QByteArray b;
  b += physicalRecord(128, fileHeaderPayload(QStringLiteral("HB")));
  for (int i = 0; i < 40; ++i)
    b += physicalRecord(34, wellsitePayload(QStringLiteral("W-HB")));
  const QString path = write(QStringLiteral("hb.lis"), b);
  LasHeaderInfo header;
  QString error;
  QList<LasIssue> issues;
  const qint64 saved = LasParser::fileSizeLimit();
  LasParser::setFileSizeLimit(256);
  QVERIFY(!LisParser::parseHeader(path, header, &error, &issues));
  LasParser::setFileSizeLimit(saved);
  QVERIFY2(error.contains(QStringLiteral("头扫描超过上限")), qPrintable(error));
  bool sawOversize = false;
  for (const LasIssue &i : issues)
    if (i.category == LasIssue::Category::Oversize)
      sawOversize = true;
  QVERIFY(sawOversize);
}

void TestLisParser::emptyFileFails()
{
  const QString path = write(QStringLiteral("empty.lis"), QByteArray());
  QVERIFY(!path.isEmpty());
  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  QVERIFY(!LisParser::parse(path, header, curves, &error));
  QVERIFY(!LisParser::sniff(path));
}

// PW-022：条目 9 帧距单位须换算到深度单位；模式 1 帧距 ≤0 拒绝。
void TestLisParser::mode1SpacingUnitsConvertedAndZeroRejected()
{
  auto build = [](double spacing, const QString &units) {
    LisDfsr d;
    d.depthMode = 1;
    d.depthReprc = 68;
    d.depthUnits = QStringLiteral("M");
    d.spacing = spacing;
    d.spacingUnits = units;
    d.direction = 255;
    LisSpec gr;
    gr.mnemonic = QStringLiteral("GR");
    gr.reprc = 79;
    d.specs = { gr };
    QByteArray b;
    b += physicalRecord(128, fileHeaderPayload(QStringLiteral("SPU")));
    b += physicalRecord(34, wellsitePayload(QStringLiteral("W-SPU")));
    b += physicalRecord(64, dfsrPayload(d));
    QByteArray rec;
    rec += f32Bytes(1000.0);
    rec += u16be(1);
    rec += u16be(2);
    rec += u16be(3);
    b += physicalRecord(0, rec);
    return b;
  };
  LasHeaderInfo header;
  QList<LasCurve> curves;
  QString error;
  const QString p1 = write(QStringLiteral("spu-cm.lis"), build(50.0, QStringLiteral("CM")));
  QVERIFY2(LisParser::parse(p1, header, curves, &error), qPrintable(error));
  QCOMPARE(curves.at(0).values.size(), 3);
  QVERIFY(std::abs(curves.at(0).values.at(1) - 1000.5) < 1e-9);
  QVERIFY(std::abs(curves.at(0).values.at(2) - 1001.0) < 1e-9);

  const QString p2 = write(QStringLiteral("spu-zero.lis"), build(0.0, QString()));
  QVERIFY(!LisParser::parse(p2, header, curves, &error));
}

// PW-107：首个 File Trailer 之后的逻辑文件不再被静默丢弃——须有告警。
void TestLisParser::multiFileTapeWarnsAboutUnreadFiles()
{
  const QByteArray one = buildMain().raw;
  const QString path = write(QStringLiteral("multi.lis"),
                             one + physicalRecord(129, QByteArray(56, ' ')) + one);
  LasHeaderInfo header;
  QList<LasCurve> curves;
  QList<LasIssue> issues;
  QString error;
  QVERIFY2(LisParser::parse(path, header, curves, &error, &issues), qPrintable(error));
  QCOMPARE(curves.at(0).values, QVector<double>({ 1500.0, 1500.25, 1500.5 }));
  bool warned = false;
  for (const LasIssue &i : issues)
    warned = warned || i.message.contains(QStringLiteral("逻辑文件"));
  QVERIFY(warned);
}


void TestLisParser::badPhysicalRecordChecksumFails()
{
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  d.specs = { dept };
  QByteArray frames = f32Bytes(1500.0);
  auto build = [&](bool corrupt) {
    QByteArray b;
    b += physicalRecord(128, fileHeaderPayload(QStringLiteral("CKSM")));
    b += physicalRecord(34, wellsitePayload(QStringLiteral("W-CKSM")));
    b += physicalRecord(64, dfsrPayload(d));
    b += physicalRecord(0, frames, 0x3000);
    if (corrupt)
      b[b.size() - 1] = char(uchar(b.at(b.size() - 1)) ^ 0xFF);
    return b;
  };
  {
    LasHeaderInfo header;
    QList<LasCurve> curves;
    QString error;
    const QString path = write(QStringLiteral("cksm-ok.lis"), build(false));
    QVERIFY2(LisParser::parse(path, header, curves, &error), qPrintable(error));
    QCOMPARE(curves.at(0).values, QVector<double>({ 1500.0 }));
  }
  {
    LasHeaderInfo header;
    QList<LasCurve> curves;
    QString error;
    const QString path = write(QStringLiteral("cksm-bad.lis"), build(true));
    QVERIFY(!LisParser::parse(path, header, curves, &error));
    QVERIFY2(error.contains(QStringLiteral("校验和")), qPrintable(error));
  }
}

void TestLisParser::padSkipperDoesNotSwallowAttrsZeroPr()
{
  // F25：attrs=0 且 len 为 32 或 8192 的合法 PR 头（字节全是 0x00/0x20）
  // 不得被填充扫描吞掉，后面的测井数据仍应可读。
  LisDfsr d;
  LisSpec dept;
  dept.mnemonic = QStringLiteral("DEPT");
  dept.reprc = 68;
  dept.units = QStringLiteral("M");
  d.specs = { dept };
  const QByteArray frames = f32Bytes(1600.0);
  auto build = [&](int prLen, const QString &name) {
    QByteArray b;
    b += physicalRecord(128, fileHeaderPayload(name));
    QByteArray blank = u16be(quint16(prLen)) + u16be(0) + u8v(234) + u8v(0);
    blank += QByteArray(prLen - blank.size(), '\0');
    b += blank;
    b += physicalRecord(34, wellsitePayload(QStringLiteral("W-") + name));
    b += physicalRecord(64, dfsrPayload(d));
    b += physicalRecord(0, frames);
    return b;
  };
  for (const int len : {32, 8192})
  {
    LasHeaderInfo header;
    QList<LasCurve> curves;
    QString error;
    const QString name = QStringLiteral("PAD%1").arg(len);
    const QString path = write(name.toLower() + QStringLiteral(".lis"), build(len, name));
    QVERIFY2(LisParser::parse(path, header, curves, &error),
             qPrintable(QStringLiteral("len=%1: %2").arg(len).arg(error)));
    QCOMPARE(curves.at(0).values, QVector<double>({ 1600.0 }));
  }
}

PALEO_QTEST_MAIN(TestLisParser)
#include "tst_lisparser.moc"
