// 层：测试壳
#include <QtTest>

#include "../support/paleo_qtest_batch.h"
#include "io/encodingdetect.h"
#include "io/horizongridexchange.h"
#include "io/largeallocationaudit.h"
#include "io/sattrio.h"
#include "io/segyformat.h"
#include "io/sourceprobe.h"
#include "io/wellcompositexml.h"
#include "io/wellfactorfile.h"
#include "io/xmlstreamsafety.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QtEndian>

#include <cstring>

class TstIoParseCoverage : public QObject {
  Q_OBJECT
private slots:
  void testXmlStreamSafety() {
    using namespace paleo::io::xmlsafe;
    {
      QXmlStreamReader r(QByteArray("\xEF\xBB\xBF<?xml version=\"1.0\"?><!-- ok --><Workbook/>"));
      QString err;
      QVERIFY2(advanceToRootElement(r, QStringLiteral("good.xml"), &err), qPrintable(err));
      QCOMPARE(r.name().toString(), QStringLiteral("Workbook"));
      QVERIFY(err.isEmpty());
    }
    {
      QXmlStreamReader r(QByteArray("<?xml version=\"1.0\"?><!DOCTYPE x [<!ENTITY e \"1\">]><Workbook/>"));
      QString err;
      QVERIFY(!advanceToRootElement(r, QStringLiteral("bad.xml"), &err));
      QVERIFY(!err.isEmpty());
      QVERIFY(!rejectDtdToken(QXmlStreamReader::StartElement, QStringLiteral("x"), nullptr));
    }
    {
      QXmlStreamReader r(QByteArray("<Workbook><Unclosed></Workbook>"));
      while (!r.atEnd() && !r.hasError()) r.readNext();
      QVERIFY(r.hasError());
      const QString msg = parseErrorMessage(r, QStringLiteral("broken.xml"));
      QVERIFY(msg.contains(QStringLiteral("broken.xml")));
    }
  }

  void testLargeAllocationAudit() {
    paleo::io::clearLargeAllocations();
    QVERIFY(paleo::io::largeAllocations().isEmpty());

    paleo::io::noteLargeAllocation(QStringLiteral("small"), paleo::io::kLargeAllocationThreshold - 1);
    QVERIFY(paleo::io::largeAllocations().isEmpty());

    paleo::io::noteLargeAllocation(QStringLiteral("chunk1"), paleo::io::kLargeAllocationThreshold);
    paleo::io::noteLargeAllocation(QStringLiteral("chunk2"), paleo::io::kLargeAllocationThreshold * 2);
    const auto all = paleo::io::largeAllocations();
    QCOMPARE(all.size(), 2);
    QCOMPARE(all[0].where, QStringLiteral("chunk2"));
    QCOMPARE(all[0].bytes, paleo::io::kLargeAllocationThreshold * 2);
    QCOMPARE(all[1].where, QStringLiteral("chunk1"));

    const auto one = paleo::io::largeAllocations(1);
    QCOMPARE(one.size(), 1);
    paleo::io::clearLargeAllocations();
    QVERIFY(paleo::io::largeAllocations().isEmpty());
  }

  void testSourceProbe() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString lasPath = dir.filePath(QStringLiteral("Well-X_logs.las"));
    {
      QFile f(lasPath);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("~VERSION INFORMATION\n VERS. 2.0:\n~WELL INFORMATION\n WELL. Well-X:\n~A DEPTH GR\n");
    }
    const auto probe = paleo::io::probeSource(lasPath);
    QCOMPARE(probe.classification.type, QStringLiteral("well_log"));
    QCOMPARE(probe.classification.format, QStringLiteral("las"));
    QVERIFY(!probe.prefixSha256.isEmpty());
    const auto snap = paleo::io::sourceSnapshot(lasPath, probe);
    QVERIFY(paleo::io::matchesSourceSnapshot(lasPath, snap));

    QByteArray big(paleo::io::kScanPrefixBytes + 1024, ' ');
    QBuffer buf(&big);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    const auto capped = paleo::io::probeSource(buf, QStringLiteral("huge.txt"));
    QVERIFY(capped.limited);
    QCOMPARE(capped.bytesRead, paleo::io::kScanPrefixBytes);

    buf.seek(0);
    const auto cancelled = paleo::io::probeSource(buf, QStringLiteral("huge.txt"), [] { return true; });
    QVERIFY(cancelled.cancelled);
  }

  void testHorizonGridExchange() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString rawCsv = dir.filePath(QStringLiteral("raw.csv"));
    const QByteArray payload =
        "inline,xline,twt_ms,confidence\n"
        "100,200,1234.5,0.9\n"
        "100,201,1235.0,0.8\n";
    {
      QFile f(rawCsv);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(payload);
    }
    const QString sha = QString::fromLatin1(
        QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
    const QVariantMap source{
        {QStringLiteral("project_id"), QStringLiteral("proj-1")},
        {QStringLiteral("asset_id"), QStringLiteral("ast-1")},
        {QStringLiteral("version_id"), QStringLiteral("ver-1")},
        {QStringLiteral("parent_asset_id"), QStringLiteral("past-1")},
        {QStringLiteral("parent_version_id"), QStringLiteral("pver-1")},
        {QStringLiteral("horizon_name"), QStringLiteral("T40")},
        {QStringLiteral("survey_ids"), QStringList{QStringLiteral("srv-1")}},
        {QStringLiteral("time_unit"), QStringLiteral("ms")},
        {QStringLiteral("time_type"), QStringLiteral("TWT")},
        {QStringLiteral("time_reference"), QStringLiteral("SRD")},
        {QStringLiteral("payload_sha256"), sha},
    };
    const QString outCsv = dir.filePath(QStringLiteral("T40_exchange.csv"));
    QString err;
    QVERIFY2(paleo::io::writeHorizonGridExchange(rawCsv, outCsv, source, &err), qPrintable(err));
    QVERIFY(paleo::io::isHorizonGridExchange(outCsv));

    QVariantMap readInfo;
    int count = 0;
    QVERIFY2(paleo::io::readHorizonGridExchange(
                 outCsv, QString(), readInfo, &err, {},
                 [&](const paleo::io::InterpretationPoint &) { ++count; }),
             qPrintable(err));
    QCOMPARE(count, 2);
    QCOMPARE(readInfo.value(QStringLiteral("point_count")).toInt(), 2);

    QVariantMap badInfo;
    QVERIFY(!paleo::io::readHorizonGridExchange(outCsv, QStringLiteral("0000"), badInfo, &err));
    QVERIFY(!paleo::io::readHorizonGridExchange(outCsv, QString(), badInfo, &err, [] { return true; }));
  }

  void testWellFactorFile() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString validCsv = dir.filePath(QStringLiteral("HZ_factors.csv"));
    QVERIFY(paleo::io::isWellFactorFile(validCsv));
    {
      QFile f(validCsv);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("well_name,horizon,sand_thick,sand_ratio,log_layer_thickness_md\n"
              "W1,T40,12.5,0.5,25.0\n"
              "W2,T40,,0.25,20.0\n");
    }
    QString err;
    const QVariantList rows = paleo::io::readWellFactorFile(validCsv, &err);
    QVERIFY2(!rows.isEmpty(), qPrintable(err));
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows[0].toMap().value(QStringLiteral("well_name")).toString(), QStringLiteral("W1"));
    QVERIFY(rows[1].toMap().value(QStringLiteral("sand_thick")).isNull());

    const QString badCsv = dir.filePath(QStringLiteral("bad_factors.csv"));
    {
      QFile f(badCsv);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("well_name,horizon,sand_thick,sand_ratio,log_layer_thickness_md\n"
              "W1,T40,12.5,1.5,25.0\n");
    }
    QVERIFY(paleo::io::readWellFactorFile(badCsv, &err).isEmpty());
    QVERIFY(!err.isEmpty());
  }

  void testSattrRoundtripAndFailures() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString sattrPath = dir.filePath(QStringLiteral("env.sattr"));
    paleo::sattr::SattrSectionHeader hdr;
    hdr.attrId = QStringLiteral("envelope");
    hdr.section = QStringLiteral("il");
    hdr.sectionIndex = 120;
    hdr.width = 2;
    hdr.height = 3;
    const QVector<float> vals{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
    QString err;
    QVERIFY2(paleo::sattr::writeSattrSection(sattrPath, hdr, vals, &err), qPrintable(err));

    paleo::sattr::SattrSectionHeader readHdr;
    QVector<float> readVals;
    QVERIFY2(paleo::sattr::readSattrSection(sattrPath, &readHdr, &readVals, &err), qPrintable(err));
    QCOMPARE(readHdr.attrId, QStringLiteral("envelope"));
    QCOMPARE(readHdr.sectionIndex, 120);
    QCOMPARE(readVals, vals);

    QVERIFY(!paleo::sattr::readSattrSection(sattrPath, &readHdr, &readVals, &err, [] { return true; }));

    const QString badMagic = dir.filePath(QStringLiteral("bad.sattr"));
    {
      QFile f(badMagic);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("NOPE1234567890");
    }
    QVERIFY(!paleo::sattr::readSattrSection(badMagic, &readHdr, &readVals, &err));
  }

  void testEncodingDetect() {
    using namespace EncodingDetect;
    const QByteArray utf8Bom = QByteArray("\xEF\xBB\xBF") + QByteArray("井A");
    QCOMPARE(detect(utf8Bom), TextEncoding::Utf8);
    QVERIFY(qFuzzyCompare(confidence(utf8Bom), 1.0));
    QCOMPARE(stripBom(utf8Bom), QByteArray("井A"));
    QCOMPARE(decodeText(utf8Bom), QStringLiteral("井A"));
    QVERIFY(isStrictUtf8("abc"));
    QVERIFY(!hasUtf16Bom(utf8Bom));

    // UTF-16 LE BOM + "A"
    const QByteArray utf16Le("\xFF\xFE\x41\x00", 4);
    QVERIFY(hasUtf16Bom(utf16Le));
    QCOMPARE(stripBom(utf16Le), QByteArray("A"));

    // GB18030 byte sequence for "井" (0xBE, 0xAE) — invalid UTF-8
    const QByteArray gbBytes("\xBE\xAE", 2);
    QVERIFY(!isStrictUtf8(gbBytes));
    QCOMPARE(decodeAs(gbBytes, TextEncoding::Latin1), QString::fromLatin1(gbBytes));
  }

  void testSegyFormatHelpers() {
    QCOMPARE(segySampleBytesForFormat(1), 4);
    QCOMPARE(segySampleBytesForFormat(2), 4);
    QCOMPARE(segySampleBytesForFormat(3), 2);
    QCOMPARE(segySampleBytesForFormat(5), 4);
    QCOMPARE(segySampleBytesForFormat(8), 1);
    QCOMPARE(segySampleBytesForFormat(99), 0);

    unsigned char bin[400];
    std::memset(bin, 0, sizeof(bin));
    qToBigEndian<quint32>(0x01020304u, bin + 96);
    QVERIFY(!segyDetectLittleEndian(bin));

    std::memset(bin, 0, sizeof(bin));
    qToBigEndian<quint32>(0x04030201u, bin + 96);
    QVERIFY(segyDetectLittleEndian(bin));

    std::memset(bin, 0, sizeof(bin));
    qToBigEndian<qint16>(5, bin + 24);
    QVERIFY(!segyDetectLittleEndian(bin));

    std::memset(bin, 0, sizeof(bin));
    qToLittleEndian<qint16>(5, bin + 24);
    QVERIFY(segyDetectLittleEndian(bin));
  }

  void testWellCompositeXmlRoundtripAndAuxSheets() {
    WellComposite::ComprehensiveWellData src;
    src.wellName = QStringLiteral("Well-Unit");
    src.x = 123.5;
    src.y = 456.25;
    src.formationIntervals << WellComposite::FormationInterval{100.0f, 120.0f, QStringLiteral("韩江组"), QStringLiteral("HJ")};
    WellComposite::LithologyInterval lith;
    lith.topDepth = 100.0f;
    lith.bottomDepth = 110.0f;
    lith.lithoName = QStringLiteral("细砂岩");
    src.lithologyIntervals << lith;

    const QByteArray xml = WellComposite::writeComprehensiveWellXml(src, {QStringLiteral("2026-12-18 | edit | test audit")});
    QVERIFY(!xml.isEmpty());
    QVERIFY(xml.contains("编辑审计"));

    WellComposite::ComprehensiveWellData parsed;
    QString err;
    QVERIFY2(WellComposite::parseComprehensiveWellXmlData(xml, parsed, &err), qPrintable(err));
    QCOMPARE(parsed.wellName, QStringLiteral("Well-Unit"));
    QCOMPARE(parsed.formationIntervals.size(), 1);
    QCOMPARE(parsed.formationIntervals.first().name, QStringLiteral("韩江组"));
    QCOMPARE(parsed.lithologyIntervals.size(), 1);
    QCOMPARE(parsed.lithologyIntervals.first().lithoName, QStringLiteral("细砂岩"));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString auxPath = dir.filePath(QStringLiteral("aux.xml"));
    const QByteArray auxXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\"\n"
        " xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\">\n"
        "<Worksheet ss:Name=\"井斜数据\"><Table>\n"
        "<Row><Cell><Data ss:Type=\"String\">MD</Data></Cell><Cell><Data ss:Type=\"String\">INC</Data></Cell><Cell><Data ss:Type=\"String\">AZI</Data></Cell></Row>\n"
        "<Row><Cell><Data ss:Type=\"Number\">100</Data></Cell><Cell><Data ss:Type=\"Number\">1.5</Data></Cell><Cell><Data ss:Type=\"Number\">45</Data></Cell></Row>\n"
        "</Table></Worksheet>\n"
        "<Worksheet ss:Name=\"时深数据\"><Table>\n"
        "<Row><Cell><Data ss:Type=\"String\">TVD</Data></Cell><Cell><Data ss:Type=\"String\">TWT</Data></Cell></Row>\n"
        "<Row><Cell><Data ss:Type=\"Number\">200</Data></Cell><Cell><Data ss:Type=\"Number\">180</Data></Cell></Row>\n"
        "</Table></Worksheet>\n"
        "</Workbook>\n";
    {
      QFile f(auxPath);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(auxXml);
    }
    QVector<WellComposite::XmlDeviationStation> devs;
    QVERIFY2(WellComposite::parseDeviationSurvey(auxPath, devs, &err), qPrintable(err));
    QCOMPARE(devs.size(), 1);
    QCOMPARE(devs.first().md, 100.0);

    QVector<WellComposite::XmlTimeDepthPair> tds;
    QVERIFY2(WellComposite::parseTimeDepthTable(auxPath, tds, &err), qPrintable(err));
    QCOMPARE(tds.size(), 1);
    QCOMPARE(tds.first().second, 180.0);

    const QString roundtripFile = dir.filePath(QStringLiteral("missing_aux.xml"));
    QVERIFY2(WellComposite::writeComprehensiveWellXmlFile(src, roundtripFile, {}, &err), qPrintable(err));
    QVector<WellComposite::XmlDeviationStation> emptyDevs;
    QVERIFY(!WellComposite::parseDeviationSurvey(roundtripFile, emptyDevs, &err));
  }
};

PALEO_QTEST_GUILESS_MAIN(TstIoParseCoverage)
#include "tst_io_parse_coverage.moc"
