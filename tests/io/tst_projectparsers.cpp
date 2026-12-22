#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include <cmath>
#include <QFile>
#include <QTemporaryDir>

#include "../../src/domain/projectclassifier.h"
#include "../../src/io/wellfileparsers.h"
#include "../../src/io/lasparser.h"
#include "../../src/io/segytextheader.h"

// plan §3 分类表 + §3 解析列契约：
// 井位/井分层/时深/层位 路径段、扩展名表、XML 内容判定；
// ExportWellHead 列、DC.dat 列（井名 层名 MD X Y Z TVD Time）、-99999→空、
// TD 表列（TIME TVDSS TVD MD）、LAS ~W WELL。
class TestProjectParsers : public QObject
{
  Q_OBJECT

private slots:
  void classifiesEachCategory();
  void classifiesXmlByContent();
  void parsesWellHead();
  void parsesWellHeadOptionalColumns();
  void rejectsInvalidWellHeadRequiredColumns();
  void parsesWellTops();
  void parsesWellTopsHeaderDriven();
  void parsesWellTopsHeaderDrivenOptionalColumns();
  void parsesWellTopsUnrecognizedHeaderFallsBack();
  void parsesTimeDepth();
  void bomOnFirstDataLineIsStripped();
  void readsLasWellInfo();
  void segyTextHeaderCodecRoundTrip();

private:
  QString fixture(const QString &name) const
  {
    return QStringLiteral(PROJECT_FIXTURE_DIR) + QLatin1Char('/') + name;
  }
};

void TestProjectParsers::classifiesEachCategory()
{
  const QString base = QStringLiteral("/data/project_area");
  // 路径段规则（井位/井分层/时深|td/层位）
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/井位/ExportWellHead.dat")).type,
           QStringLiteral("well_head"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/井分层/DC.dat")).type,
           QStringLiteral("well_stratification"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/时深/TD/A1.dat")).type,
           QStringLiteral("time_depth"));
  QCOMPARE(classifyProjectPath(QStringLiteral("/x/td/A1.dat")).type,
           QStringLiteral("time_depth"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/层位/D61.dat")).type,
           QStringLiteral("horizon"));
  QCOMPARE(classifyProjectPath(QStringLiteral("/any/WellHead_2020.dat")).type,
           QStringLiteral("well_head"));
  // 扩展名规则
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/井曲线/A1.Las")).type,
           QStringLiteral("well_log"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/地震体/200P_seismic.sgy")).type,
           QStringLiteral("seismic"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/参考相图/facies.geojson")).type,
           QStringLiteral("geojson"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/参考资料/规范.pdf")).type,
           QStringLiteral("document"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/参考资料/图.pptx")).type,
           QStringLiteral("document"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/参考资料/相图.png")).type,
           QStringLiteral("image_reference"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/扫描图.jpg")).type,
           QStringLiteral("image_reference"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/无地理变换.tif")).type,
           QStringLiteral("image_reference"));
  // 角色列：input vs reference
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/井曲线/A1.Las")).role,
           QStringLiteral("input"));
  QCOMPARE(classifyProjectPath(base + QStringLiteral("/参考资料/规范.pdf")).role,
           QStringLiteral("reference"));
}

void TestProjectParsers::classifiesXmlByContent()
{
  const QByteArray wellLogXml =
      "<logs><log><logcurveinfo/><logdata>1 2 3</logdata></log></logs>";
  QCOMPARE(classifyProjectImport(QStringLiteral("/参考资料/a.xml"), wellLogXml).type,
           QStringLiteral("well_log"));

  const QByteArray witsmlXml =
      "<witsml:logs xmlns:witsml='urn:x'><logcurveinfo/><logdata>1</logdata></witsml:logs>";
  QCOMPARE(classifyProjectImport(QStringLiteral("/x/a.xml"), witsmlXml).type,
           QStringLiteral("well_log"));

  const QByteArray spreadsheetXml =
      "<Workbook xmlns='urn:schemas-microsoft-com:office:spreadsheet' "
      "xmlns:ss='urn:schemas-microsoft-com:office:spreadsheet'>"
      "<Worksheet ss:Name='测井曲线'><Table><Row/></Table></Worksheet></Workbook>";
  QCOMPARE(classifyProjectImport(QStringLiteral("/参考资料/柱状图.xml"), spreadsheetXml).type,
           QStringLiteral("well_log"));

  // 判不出 → 参考
  const QByteArray junk = QStringLiteral("<html><body>noise</body></html>").toUtf8();
  QCOMPARE(classifyProjectImport(QStringLiteral("/参考资料/x.xml"), junk).type,
           QStringLiteral("unknown"));
  QCOMPARE(classifyProjectImport(QStringLiteral("/参考资料/x.xml"), junk).role,
           QStringLiteral("reference"));
}

void TestProjectParsers::parsesWellHead()
{
  QFile f(fixture(QStringLiteral("ExportWellHead.dat")));
  QVERIFY(f.open(QIODevice::ReadOnly));
  const QVector<WellHeadRecord> rows = parseWellHeadText(f.readAll());
  QCOMPARE(rows.size(), 20);
  // A1 在 (5288.67, 8219.94)（plan §1）
  const WellHeadRecord *a1 = nullptr;
  for (const auto &r : rows)
    if (r.name == QStringLiteral("A1"))
      a1 = &r;
  QVERIFY(a1);
  QCOMPARE(a1->x, 5288.670);
  QCOMPARE(a1->y, 8219.940);
  QCOMPARE(a1->td, 2160.0);
  // §4 补列：BottomX BottomY WellType（SMI 列序 Name X Y KB TotalDepth BottomX BottomY WellType）
  QVERIFY(a1->hasBottomX);
  QVERIFY(a1->hasBottomY);
  QCOMPARE(a1->bottomX, 5288.670);
  QCOMPARE(a1->bottomY, 8219.940);
  QCOMPARE(a1->wellType, QStringLiteral("0"));
}

void TestProjectParsers::parsesWellHeadOptionalColumns()
{
  // 缺 BottomX/BottomY/WellType 列的行仍解析；has* 为 false、wellType 为空。
  const QVector<WellHeadRecord> rows = parseWellHeadText(
      QByteArrayLiteral("B2 1000.5 2000.5 4.0 1600.0\n"));
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows.first().name, QStringLiteral("B2"));
  QVERIFY(!rows.first().hasBottomX);
  QVERIFY(!rows.first().hasBottomY);
  QVERIFY(rows.first().wellType.isEmpty());

  // -99999 井底坐标 → 视为空（不进显示）。
  const QVector<WellHeadRecord> nul = parseWellHeadText(
      QByteArrayLiteral("B3 1.0 2.0 0.0 900.0 -99999 -99999 3\n"));
  QCOMPARE(nul.size(), 1);
  QVERIFY(!nul.first().hasBottomX);
  QVERIFY(!nul.first().hasBottomY);
  QCOMPARE(nul.first().wellType, QStringLiteral("3"));
}

void TestProjectParsers::rejectsInvalidWellHeadRequiredColumns()
{
  const QVector<WellHeadRecord> rows = parseWellHeadText(
      QByteArrayLiteral("good 1 2 3 4\n"
                        "bad_kb 1 2 missing 4\n"
                        "missing_x -99999 2 3 4\n"
                        "missing_y 1 -99999 3 4\n"
                        "missing_td 1 2 3 -99999\n"
                        "infinite_x inf 2 3 4\n"));
  // KB/TD 缺失置空仍接收；X/Y 哨兵与非有限值仍拒。
  QCOMPARE(rows.size(), 3);
  QCOMPARE(rows.at(0).name, QStringLiteral("good"));
  QCOMPARE(rows.at(1).name, QStringLiteral("bad_kb"));
  QVERIFY(std::isnan(rows.at(1).kb));
  QCOMPARE(rows.at(2).name, QStringLiteral("missing_td"));
  QVERIFY(std::isnan(rows.at(2).td));
}

void TestProjectParsers::parsesWellTops()
{
  QFile f(fixture(QStringLiteral("DC.dat")));
  QVERIFY(f.open(QIODevice::ReadOnly));
  const QVector<WellTopRecord> tops = parseWellTopsText(f.readAll());
  QVERIFY(tops.size() > 100);
  // 多井文件：每个井名都出现
  QStringList wells;
  for (const auto &t : tops)
    if (!wells.contains(t.wellName))
      wells.append(t.wellName);
  QCOMPARE(wells.front(), QStringLiteral("A1"));
  QVERIFY(wells.contains(QStringLiteral("A20")));
  // A1 的 D61 分层存在；Time 列全为 -99999 → 空
  const WellTopRecord *a1d61 = nullptr;
  for (const auto &t : tops)
    if (t.wellName == QStringLiteral("A1") && t.topName == QStringLiteral("D61"))
      a1d61 = &t;
  QVERIFY(a1d61);
  QVERIFY(a1d61->md > 0);
  QVERIFY(!a1d61->hasTime);
  QVERIFY(a1d61->hasTvd);
  // 列序：井名 层名 MD X Y Z TVD Time(ms)；X/Y 现在带 has* 标记（§4 分层表列）
  QVERIFY(a1d61->hasX);
  QVERIFY(a1d61->hasY);
  QCOMPARE(a1d61->x, 5288.670);
  QCOMPARE(a1d61->y, 8219.940);
}

// 头驱动列映射：'#' 头行含齐全列名（wellName DepthMD topName + 多余列）时
// 按名取列——工区方言（20kou_tops.dat：井名 MD 层名 版本列）。
void TestProjectParsers::parsesWellTopsHeaderDriven()
{
  const QVector<WellTopRecord> tops = parseWellTopsText(QByteArrayLiteral(
      "#       wellName         DepthMD         topName      topVerName \n"
      "                  A1        1971.0000             C7_2       Top(Depth) \n"
      "                  A1        1933.6597             C7_1       Top(Depth) \n"
      "                 A10        2036.0000             C7_2       Top(Depth) \n"));
  QCOMPARE(tops.size(), 3);
  QCOMPARE(tops.at(0).wellName, QStringLiteral("A1"));
  QCOMPARE(tops.at(0).topName, QStringLiteral("C7_2"));
  QCOMPARE(tops.at(0).md, 1971.0);
  QVERIFY(tops.at(0).hasMd);
  QVERIFY(!tops.at(0).hasX);
  QCOMPARE(tops.at(1).topName, QStringLiteral("C7_1"));
  QCOMPARE(tops.at(1).md, 1933.6597);
  QCOMPARE(tops.at(2).wellName, QStringLiteral("A10"));
  QCOMPARE(tops.at(2).md, 2036.0);
}

// 头驱动也可带可选列（X Y Z TVD Time 按名映射，列序任意）。
void TestProjectParsers::parsesWellTopsHeaderDrivenOptionalColumns()
{
  const QVector<WellTopRecord> tops = parseWellTopsText(QByteArrayLiteral(
      "# topName time wellName y md tvd x\n"
      "T1 1234.5 W1 200.5 1000.0 998.0 300.25\n"));
  QCOMPARE(tops.size(), 1);
  const WellTopRecord &r = tops.first();
  QCOMPARE(r.wellName, QStringLiteral("W1"));
  QCOMPARE(r.topName, QStringLiteral("T1"));
  QCOMPARE(r.md, 1000.0);
  QCOMPARE(r.x, 300.25);
  QCOMPARE(r.y, 200.5);
  QCOMPARE(r.tvd, 998.0);
  QCOMPARE(r.timeMs, 1234.5);
  QVERIFY(r.hasX && r.hasY && r.hasTvd && r.hasTime);
}

// 列名不全的头（普通注释）→ 维持位置约定（井名 层名 MD）。
void TestProjectParsers::parsesWellTopsUnrecognizedHeaderFallsBack()
{
  const QVector<WellTopRecord> tops = parseWellTopsText(QByteArrayLiteral(
      "# Well : A1 分层表\n"
      "A1 D61 1894.0 5288.67 8219.94 -1600 1894.0\n"));
  QCOMPARE(tops.size(), 1);
  QCOMPARE(tops.first().topName, QStringLiteral("D61"));
  QCOMPARE(tops.first().md, 1894.0);
  QCOMPARE(tops.first().x, 5288.67);
}

void TestProjectParsers::parsesTimeDepth()
{
  QFile f(fixture(QStringLiteral("A1_TD.dat")));
  QVERIFY(f.open(QIODevice::ReadOnly));
  const TimeDepthTable td = parseTimeDepthText(f.readAll());
  QCOMPARE(td.wellName, QStringLiteral("A1"));
  QVERIFY(td.rows.size() > 100);
  QCOMPARE(td.rows.front().timeMs, 380.0);
  QVERIFY(td.rows.front().tvd > 0);
  QVERIFY(td.rows.front().md > 0);
}

void TestProjectParsers::bomOnFirstDataLineIsStripped()
{
  // plan §3：BOM 若粘在首行数据/表头的第一个 token 上，井名会失配——
  // 三个解析入口都必须先剥 U+FEFF（trimmed() 不去它）。
  QByteArray bombed = QByteArray::fromHex("efbbbf") +
                      QByteArrayLiteral("A9 1000.0 2000.0 5.0 1500.0\n");
  const QVector<WellHeadRecord> rows = parseWellHeadText(bombed);
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows.first().name, QStringLiteral("A9"));

  const QVector<WellTopRecord> tops = parseWellTopsText(
      QByteArray::fromHex("efbbbf") +
      QByteArrayLiteral("A9 D61 1800.5\n"));
  QCOMPARE(tops.size(), 1);
  QCOMPARE(tops.first().wellName, QStringLiteral("A9"));

  const TimeDepthTable td = parseTimeDepthText(
      QByteArray::fromHex("efbbbf") +
      QByteArrayLiteral("400.0 500.0 510.0 600.0\n"));
  QCOMPARE(td.rows.size(), 1);
  QCOMPARE(td.rows.first().timeMs, 400.0);
}

void TestProjectParsers::readsLasWellInfo()
{
  QString well;
  QString err;
  QVERIFY(LasParser::readWellInfo(fixture(QStringLiteral("A1.Las")), well, &err));
  QCOMPARE(well, QStringLiteral("A1"));
}

void TestProjectParsers::segyTextHeaderCodecRoundTrip()
{
  const QByteArray text = QByteArrayLiteral("C01 CRS EPSG:32649");
  const QByteArray ascii = text.leftJustified(3200, ' ');
  QVERIFY(!paleo::io::segyTextHeaderIsEbcdic(ascii));
  QCOMPARE(paleo::io::segyTextHeaderToString(ascii).left(text.size()),
           QString::fromLatin1(text));

  const QByteArray latin = text.leftJustified(3200, ' ');
  const QByteArray ebcdic = paleo::io::segyTextHeaderEncodeEbcdic(latin);
  QCOMPARE(ebcdic.size(), latin.size());
  // cp037 钉点：C/0/1 = c3/f0/f1，EPSG: = c5 d7 e2 c7 7a。
  QCOMPARE(ebcdic.left(3), QByteArray::fromHex("c3f0f1"));
  QCOMPARE(ebcdic.mid(8, 5), QByteArray::fromHex("c5d7e2c77a"));
  QVERIFY(paleo::io::segyTextHeaderIsEbcdic(ebcdic));
  QCOMPARE(paleo::io::segyTextHeaderToString(ebcdic).left(text.size()),
           QString::fromLatin1(text));
}

PALEO_QTEST_MAIN( TestProjectParsers )
#include "tst_projectparsers.moc"
