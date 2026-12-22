// 层：测试壳
#include <cmath>
#include <cstring>
#include <limits>
#include <QtTest>

#include "io/segydecode.h"
#include "../support/paleo_qtest_batch.h"

namespace
{
QByteArray packU32(quint32 v, bool le)
{
  QByteArray out(4, 0);
  if (le)
  {
    out[0] = char(v & 0xff); out[1] = char((v >> 8) & 0xff);
    out[2] = char((v >> 16) & 0xff); out[3] = char((v >> 24) & 0xff);
  }
  else
  {
    out[3] = char(v & 0xff); out[2] = char((v >> 8) & 0xff);
    out[1] = char((v >> 16) & 0xff); out[0] = char((v >> 24) & 0xff);
  }
  return out;
}

QByteArray packU16(quint16 v, bool le)
{
  QByteArray out(2, 0);
  if (le) { out[0] = char(v & 0xff); out[1] = char((v >> 8) & 0xff); }
  else { out[1] = char(v & 0xff); out[0] = char((v >> 8) & 0xff); }
  return out;
}

QByteArray ebcdicEncodeAscii(const QByteArray &src)
{
  QByteArray out;
  for (char ch : src)
  {
    if (ch >= 'A' && ch <= 'I') out.append(char(0xc1 + (ch - 'A')));
    else if (ch >= 'J' && ch <= 'R') out.append(char(0xd1 + (ch - 'J')));
    else if (ch >= 'S' && ch <= 'Z') out.append(char(0xe2 + (ch - 'S')));
    else if (ch == '(') out.append(char(0x4d));
    else if (ch == ')') out.append(char(0x5d));
    else if (ch == ':') out.append(char(0x7a));
    else if (ch == ' ') out.append(char(0x40));
    else out.append(char(0x6c));
  }
  return out;
}
} // namespace

class TestSegyDecode : public QObject
{
  Q_OBJECT
private slots:
  void ibmFloatCodecAndFormat1Samples()
  {
    using namespace paleo::segycodec;
    QCOMPARE(ibmToIeeeFloat(0x41100000u), 1.0f);
    QCOMPARE(ibmToIeeeFloat(0x00000000u), 0.0f);
    QCOMPARE(ibmToIeeeFloat(0x80000000u), 0.0f);
    QCOMPARE(ibmToIeeeFloat(0xC1100000u), -1.0f);

    QByteArray raw = packU32(0x41100000u, false) + packU32(0u, false) + packU32(0xC1100000u, false);
    const auto res = decodeSampleBytes(raw, 3, 1, false);
    QVERIFY(res.hasValue());
    QCOMPARE(res.value().samples.size(), 3);
    QCOMPARE(res.value().samples[0], 1.0f);
    QCOMPARE(res.value().samples[1], 0.0f);
    QCOMPARE(res.value().samples[2], -1.0f);
    QCOMPARE(res.value().nonFiniteCount, qint64(0));
  }

  void ieeeAndIntegerFormatsRespectEndianness()
  {
    using namespace paleo::segycodec;
    quint32 bits15 = 0;
    const float f15 = 1.5f;
    std::memcpy(&bits15, &f15, sizeof(float));
    for (bool le : {false, true})
    {
      const auto r5 = decodeSampleBytes(packU32(bits15, le), 1, 5, le);
      QVERIFY(r5.hasValue());
      QCOMPARE(r5.value().samples[0], 1.5f);

      const quint32 v32 = 123456789u;
      const auto r2 = decodeSampleBytes(packU32(v32, le), 1, 2, le);
      QVERIFY(r2.hasValue());
      QCOMPARE(r2.value().samples[0], static_cast<float>(static_cast<qint32>(v32)));

      const auto r3 = decodeSampleBytes(packU16(0xfb2eu, le), 1, 3, le); // -1234 as quint16 two's complement
      QVERIFY(r3.hasValue());
      QCOMPARE(r3.value().samples[0], -1234.0f);
    }

    const QByteArray raw8 = QByteArray::fromRawData("\xff\x00\x7f\x80", 4);
    const auto r8 = decodeSampleBytes(raw8, 4, 8, false);
    QVERIFY(r8.hasValue());
    QCOMPARE(r8.value().samples.size(), 4);
    QCOMPARE(r8.value().samples[0], -1.0f);
    QCOMPARE(r8.value().samples[1], 0.0f);
    QCOMPARE(r8.value().samples[2], 127.0f);
    QCOMPARE(r8.value().samples[3], -128.0f);
  }

  void shortBufferReturnsStableErrorCode()
  {
    using namespace paleo::segycodec;
    const auto res = decodeSampleBytes(QByteArray(7, '\0'), 2, 5, false);
    QVERIFY(!res.hasValue());
    QCOMPARE(res.code(), QStringLiteral("segy_decode_failed"));
    QVERIFY(!res.message().isEmpty());
  }

  void nonFiniteSamplesNormalizedWith32IndexCap()
  {
    using namespace paleo::segycodec;
    QByteArray raw;
    for (int i = 0; i < 40; ++i)
    {
      if (i == 3)
      {
        quint32 bits = 0;
        const float one = 1.0f;
        std::memcpy(&bits, &one, sizeof(float));
        raw += packU32(bits, true);
      }
      else
      {
        raw += packU32(0x7f800000u, true); // +inf little-endian bytes
      }
    }
    const auto res = decodeSampleBytes(raw, 40, 5, true);
    QVERIFY(res.hasValue());
    const auto &blk = res.value();
    QCOMPARE(blk.nonFiniteCount, qint64(39));
    QVector<int> expectedIdx;
    for (int i = 0; i < 40 && expectedIdx.size() < 32; ++i)
      if (i != 3) expectedIdx.append(i);
    QCOMPARE(blk.nonFiniteIndices, expectedIdx);
    QCOMPARE(blk.samples.at(3), 1.0f);
    for (int i = 0; i < 40; ++i)
      if (i != 3) QVERIFY(std::isnan(blk.samples.at(i)));
  }

  void traceNsClassificationMatchesRules()
  {
    using namespace paleo::segycodec;
    struct Row { quint16 raw; int bin; TraceNsKind kind; int ns; };
    const QList<Row> rows = {
      {0, 100, TraceNsKind::UseBinary, 100},
      {100, 100, TraceNsKind::Normal, 100},
      {90, 100, TraceNsKind::Variable, 90},
      {110, 100, TraceNsKind::Variable, 110},
      {0xffff, 100, TraceNsKind::Corrupt, 100},
      {40000, 40000, TraceNsKind::Normal, 40000},
      {40001, 40000, TraceNsKind::Variable, 40001},
    };
    for (const Row &r : rows)
    {
      const TraceNsValue v = classifyTraceNsValue(r.raw, r.bin);
      QCOMPARE(v.kind, r.kind);
      QCOMPARE(v.ns, r.ns);
    }
  }

  void endTextMarkerAsciiAndEbcdic()
  {
    using namespace paleo::segycodec;
    QVERIFY(isEndTextHeaderRecord(QByteArray("C99 ((SEG: ENDTEXT)) trailing")));
    QVERIFY(isEndTextHeaderRecord(QByteArray("((seg: endtext))")));
    const QByteArray ebcdic = ebcdicEncodeAscii("C01 text \x0e ((SEG: ENDTEXT)) end");
    QVERIFY(isEndTextHeaderRecord(ebcdic));
    QVERIFY(!isEndTextHeaderRecord(QByteArray("((SEG: ENDOTHER))")));
  }

  void cornerSlotUses64BitBoundsWithoutOverflow()
  {
    using namespace paleo::segycodec;
    QCOMPARE(cornerSlotIndex(0, 0, 0, 100, 0, 100), 0);
    QCOMPARE(cornerSlotIndex(0, 100, 0, 100, 0, 100), 1);
    QCOMPARE(cornerSlotIndex(100, 0, 0, 100, 0, 100), 3);
    QCOMPARE(cornerSlotIndex(100, 100, 0, 100, 0, 100), 2);
    // 极值 qint32 不触发 32 位有符号溢出（UB 下崩溃/优化错乱）。
    QCOMPARE(cornerSlotIndex(std::numeric_limits<qint32>::min(),
                             std::numeric_limits<qint32>::min(),
                             std::numeric_limits<qint32>::min(),
                             std::numeric_limits<qint32>::max(),
                             std::numeric_limits<qint32>::min(),
                             std::numeric_limits<qint32>::max()), 0);
    QCOMPARE(cornerSlotIndex(std::numeric_limits<qint32>::max(),
                             std::numeric_limits<qint32>::max(),
                             std::numeric_limits<qint32>::min(),
                             std::numeric_limits<qint32>::max(),
                             std::numeric_limits<qint32>::min(),
                             std::numeric_limits<qint32>::max()), 2);
  }
};

PALEO_QTEST_GUILESS_MAIN(TestSegyDecode)
#include "tst_segydecode.moc"
