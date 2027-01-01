// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QTemporaryDir>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <cmath>
#include <limits>
#include <vector>

#include "io/sattrio.h"
#include "io/attrgridout.h"

#include <gdal.h>

using paleo::sattr::SattrSectionHeader;
using paleo::sattr::SattrVolumeInfo;
using paleo::sattr::SattrVolumeReader;
using paleo::sattr::SattrVolumeWriter;

namespace
{

float cellValue(int il, int xl, int s)
{
  return float(il) * 1000.f + float(xl) * 100.f + float(s);
}

} // namespace

class TestSattrIo : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir tempDir_;

  SattrSectionHeader makeSectionHeader()
  {
    SattrSectionHeader h;
    h.attrId = QStringLiteral("envelope");
    h.section = QStringLiteral("il");
    h.sectionIndex = 1147;
    h.width = 9;
    h.height = 64;
    h.valueMin = -1.5;
    h.valueMax = 2.25;
    h.traceCount = 9;
    h.validTraceCount = 8;
    h.readMs = 12.5;
    h.computeMs = 34.25;
    h.sourceSgyPath = QStringLiteral("/tmp/survey.sgy");
    h.createdAt = QStringLiteral("2026-10-05T00:00:00.000Z");
    h.windowHalfSamples = 12;
    h.coherenceIlHalf = 2;
    h.coherenceXlHalf = 3;
    h.coherenceTimeHalf = 4;
    h.coherenceWeighting = 1;
    return h;
  }

  QVector<float> makeSectionValues(const SattrSectionHeader &h)
  {
    QVector<float> values(std::size_t(h.width) * h.height);
    for (int row = 0; row < h.height; ++row)
      for (int col = 0; col < h.width; ++col)
        values[std::size_t(row * h.width + col)] =
            float(row) * 10.f + float(col) +
            (row == 3 && col == 4
                 ? std::numeric_limits<float>::quiet_NaN()
                 : 0.f);
    return values;
  }

private slots:
  void initTestCase() { QVERIFY(tempDir_.isValid()); }

  // B-04（full-audit-20261020）：取消谓词统一「已取消？」语义——
  // 谓词返回假（未取消）必须照常读回；返回真（已取消）必须如实报取消。
  void sectionCancelPredicateSemantics()
  {
    const SattrSectionHeader out = makeSectionHeader();
    const QVector<float> values = makeSectionValues(out);
    const QString path = tempDir_.filePath(QStringLiteral("cancel_pred.sattr"));
    QString err;
    QVERIFY2(paleo::sattr::writeSattrSection(path, out, values, &err),
             qPrintable(err));

    SattrSectionHeader in;
    QVector<float> readBack;
    QVERIFY2(paleo::sattr::readSattrSection(path, &in, &readBack, &err,
                                            [] { return false; }),
             qPrintable(err));
    QCOMPARE(readBack.size(), values.size());

    err.clear();
    QVector<float> ignored;
    QVERIFY(!paleo::sattr::readSattrSection(path, &in, &ignored, &err,
                                            [] { return true; }));
    QVERIFY2(err.contains(QStringLiteral("已取消")), qPrintable(err));
  }

  void sectionRoundTrip()
  {
    const SattrSectionHeader out = makeSectionHeader();
    const QVector<float> values = makeSectionValues(out);
    const QString path = tempDir_.filePath(QStringLiteral("env_il_1147.sattr"));
    QString err;
    QVERIFY2(paleo::sattr::writeSattrSection(path, out, values, &err),
             qPrintable(err));

    SattrSectionHeader in;
    QVector<float> readBack;
    QVERIFY2(paleo::sattr::readSattrSection(path, &in, &readBack, &err),
             qPrintable(err));
    // Oracle#1：写端产物读回参数/几何/数据逐字段一致。
    QCOMPARE(in.attrId, out.attrId);
    QCOMPARE(in.section, out.section);
    QCOMPARE(in.sectionIndex, out.sectionIndex);
    QCOMPARE(in.width, out.width);
    QCOMPARE(in.height, out.height);
    QCOMPARE(in.valueMin, out.valueMin);
    QCOMPARE(in.valueMax, out.valueMax);
    QCOMPARE(in.traceCount, out.traceCount);
    QCOMPARE(in.validTraceCount, out.validTraceCount);
    QCOMPARE(in.readMs, out.readMs);
    QCOMPARE(in.computeMs, out.computeMs);
    QCOMPARE(in.sourceSgyPath, out.sourceSgyPath);
    QCOMPARE(in.createdAt, out.createdAt);
    QCOMPARE(in.windowHalfSamples, out.windowHalfSamples);
    QCOMPARE(in.coherenceIlHalf, out.coherenceIlHalf);
    QCOMPARE(in.coherenceXlHalf, out.coherenceXlHalf);
    QCOMPARE(in.coherenceTimeHalf, out.coherenceTimeHalf);
    QCOMPARE(in.coherenceWeighting, out.coherenceWeighting);
    QCOMPARE(readBack.size(), values.size());
    for (qsizetype i = 0; i < values.size(); ++i)
    {
      const float a = values[int(i)], b = readBack[i];
      QVERIFY2(std::isnan(a) == std::isnan(b),
               qPrintable(QStringLiteral("NaN 位不一致 @%1").arg(i)));
      if (!std::isnan(a))
        QCOMPARE(b, a); // 小端 f32 逐位 round-trip
    }
  }

  // #588-C11：取消回调口径与全仓一致（true = 已取消）。历史上 readSattrSection
  // 按「继续」谓词消费，唯一调用方只能双重取反补偿；任何按常规口径传参的
  // 调用方都会在首次调用即被误判为已取消。
  void sectionReadCancelContract()
  {
    const SattrSectionHeader h = makeSectionHeader();
    const QVector<float> values = makeSectionValues(h);
    const QString path = tempDir_.filePath(QStringLiteral("cancel.sattr"));
    QString err;
    QVERIFY2(paleo::sattr::writeSattrSection(path, h, values, &err),
             qPrintable(err));

    SattrSectionHeader in;
    QVector<float> v;
    // 谓词返回 false（未取消）→ 正常读回。
    QVERIFY2(paleo::sattr::readSattrSection(path, &in, &v, &err,
                                            [] { return false; }),
             qPrintable(err));
    QCOMPARE(v.size(), values.size());

    // 谓词返回 true（已取消）→ 如实报已取消，不静默读完。
    err.clear();
    QVERIFY(!paleo::sattr::readSattrSection(path, &in, &v, &err,
                                            [] { return true; }));
    QVERIFY2(err.contains(QStringLiteral("已取消")), qPrintable(err));
  }

  void sectionRejectsCorruption()
  {
    const SattrSectionHeader h = makeSectionHeader();
    const QVector<float> values = makeSectionValues(h);
    const QString path = tempDir_.filePath(QStringLiteral("bad.sattr"));
    QVERIFY(paleo::sattr::writeSattrSection(path, h, values));

    SattrSectionHeader in;
    QVector<float> v;
    QString err;
    // 魔数损坏
    {
      QByteArray blob;
      {
        QFile src(path);
        QVERIFY(src.open(QIODevice::ReadOnly));
        blob = src.readAll();
      }
      blob[0] = 'X';
      QFile f(tempDir_.filePath(QStringLiteral("bad_magic.sattr")));
      f.open(QIODevice::WriteOnly);
      f.write(blob);
      f.close();
      QVERIFY(!paleo::sattr::readSattrSection(f.fileName(), &in, &v, &err));
      QVERIFY(err.contains(QStringLiteral("魔数")));
      err.clear();
    }
    // 值块截断
    {
      QByteArray blob;
      {
        QFile src(path);
        QVERIFY(src.open(QIODevice::ReadOnly));
        blob = src.readAll();
      }
      blob.chop(64);
      QFile f(tempDir_.filePath(QStringLiteral("bad_trunc.sattr")));
      f.open(QIODevice::WriteOnly);
      f.write(blob);
      f.close();
      QVERIFY(!paleo::sattr::readSattrSection(f.fileName(), &in, &v, &err));
      QVERIFY(err.contains(QStringLiteral("大小")) ||
              err.contains(QStringLiteral("截断")));
      err.clear();
    }
    // 写端尺寸守卫：值块与头不符
    {
      QVector<float> shortValues;
      QVERIFY(!paleo::sattr::writeSattrSection(
          tempDir_.filePath(QStringLiteral("bad_len.sattr")), h, shortValues,
          &err));
      QVERIFY(err.contains(QStringLiteral("尺寸")));
    }
  }

  void sectionLegacyMinimalHeader()
  {
    // crossplot 既有夹具形态：极简 JSON 头（无 params/valueMin 等）——读端
    // 缺键按缺省（等权相干、半窗 8/1/1/2）兼容，不拒读。
    const QString path = tempDir_.filePath(QStringLiteral("legacy.sattr"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
    const auto json = QJsonDocument(QJsonObject{{"section", "xl"},
                                                {"sectionIndex", 2000},
                                                {"attrId", "RMS"},
                                                {"sourceSgyPath", "/tmp/x.sgy"}})
                          .toJson(QJsonDocument::Compact);
    stream.writeRawData("SATR", 4);
    stream << quint32(1) << qint32(3) << qint32(2) << quint32(json.size());
    stream.writeRawData(json.constData(), json.size());
    for (int i = 0; i < 6; ++i)
      stream << float(i);
    file.close();

    SattrSectionHeader h;
    QVector<float> v;
    QString err;
    QVERIFY2(paleo::sattr::readSattrSection(path, &h, &v, &err),
             qPrintable(err));
    QCOMPARE(h.section, QStringLiteral("xl"));
    QCOMPARE(h.sectionIndex, 2000);
    QCOMPARE(h.attrId, QStringLiteral("RMS"));
    QCOMPARE(h.width, 3);
    QCOMPARE(h.height, 2);
    QCOMPARE(h.coherenceWeighting, 0);
    QCOMPARE(h.windowHalfSamples, 8);
    QCOMPARE(v.size(), qsizetype(6));
    QCOMPARE(v[4], 4.f);
  }

  void volumeRoundTripAndExtraction()
  {
    SattrVolumeInfo info;
    info.attrId = QStringLiteral("instfreq");
    info.nIl = 7;
    info.nXl = 5;
    info.nS = 13;
    for (int i = 0; i < info.nIl; ++i)
      info.ilValues.append(100 + i * 2); // 稀疏轴如实记录
    for (int j = 0; j < info.nXl; ++j)
      info.xlValues.append(200 + j * 3);
    info.sampleIntervalMs = 2.0;
    info.startTimeMs = 100.0;
    info.blockIl = 3; // 块 3/3/1——末块短路径
    info.valueMin = 0.0;
    info.valueMax = 7612.0;
    info.validCells = 7 * 5 * 13 - 4;
    info.readMs = 100.0;
    info.computeMs = 200.0;
    info.sourceSgyPath = QStringLiteral("/tmp/survey.sgy");
    info.createdAt = QStringLiteral("2026-10-05T00:00:00.000Z");
    info.paramHash = QStringLiteral("deadbeefcafe0123");
    info.windowHalfSamples = 9;
    info.coherenceIlHalf = 2;
    info.coherenceXlHalf = 1;
    info.coherenceTimeHalf = 3;
    info.coherenceWeighting = 1;
    info.ilTraceSpacing = 110.0;
    info.xlTraceSpacing = 55.0;

    const QString path = tempDir_.filePath(QStringLiteral("instfreq.sattr"));
    SattrVolumeWriter writer;
    QString err;
    QVERIFY2(writer.begin(path, info, &err), qPrintable(err));
    std::vector<float> trace(std::size_t(info.nXl) * info.nS);
    for (int il = 0; il < info.nIl; ++il)
    {
      for (int xl = 0; xl < info.nXl; ++xl)
        for (int s = 0; s < info.nS; ++s)
          trace[std::size_t(xl) * info.nS + std::size_t(s)] =
              (il == 2 && xl == 3 && s == 5)
                  ? std::numeric_limits<float>::quiet_NaN()
                  : cellValue(il, xl, s);
      QVERIFY2(writer.writeInline(trace.data(), &err), qPrintable(err));
    }
    QVERIFY2(writer.finish(info.valueMin, info.valueMax, info.validCells, &err),
             qPrintable(err));
    QCOMPARE(writer.inlinesWritten(), qint64(7));
    // F1-6：finish 成功后所有权已释放——abort 不得删除完整产物。
    writer.abort();
    QVERIFY(QFileInfo::exists(path));

    // 文件层：SATV 魔数（容器身份由魔数区分剖面 SATR）
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QVERIFY(f.read(4) == QByteArray("SATV", 4));
    f.close();

    SattrVolumeReader reader;
    QVERIFY2(reader.open(path, &err), qPrintable(err));
    const SattrVolumeInfo &back = reader.info();
    QCOMPARE(back.attrId, info.attrId);
    QCOMPARE(back.nIl, info.nIl);
    QCOMPARE(back.nXl, info.nXl);
    QCOMPARE(back.nS, info.nS);
    QCOMPARE(back.blockIl, info.blockIl);
    QCOMPARE(back.blockCount, 3);
    QCOMPARE(back.ilValues, info.ilValues);
    QCOMPARE(back.xlValues, info.xlValues);
    QCOMPARE(back.sampleIntervalMs, info.sampleIntervalMs);
    QCOMPARE(back.startTimeMs, info.startTimeMs);
    QCOMPARE(back.valueMin, info.valueMin);
    QCOMPARE(back.valueMax, info.valueMax);
    QCOMPARE(back.validCells, info.validCells);
    QCOMPARE(back.paramHash, info.paramHash);
    QCOMPARE(back.windowHalfSamples, info.windowHalfSamples);
    QCOMPARE(back.coherenceIlHalf, info.coherenceIlHalf);
    QCOMPARE(back.coherenceXlHalf, info.coherenceXlHalf);
    QCOMPARE(back.coherenceTimeHalf, info.coherenceTimeHalf);
    QCOMPARE(back.coherenceWeighting, info.coherenceWeighting);
    QCOMPARE(back.ilTraceSpacing, info.ilTraceSpacing);
    QCOMPARE(back.xlTraceSpacing, info.xlTraceSpacing);
    QCOMPARE(back.sourceSgyPath, info.sourceSgyPath);

    // Oracle#3：任意 IL/XL/切片面抽取与直算一致（块表寻址正确性）。
    std::vector<float> plane;
    for (int il : {0, 2, 3, 6})
    {
      QVERIFY2(reader.extractInline(il, &plane, &err), qPrintable(err));
      QCOMPARE(plane.size(), std::size_t(info.nXl) * info.nS);
      for (int xl = 0; xl < info.nXl; ++xl)
        for (int s = 0; s < info.nS; ++s)
        {
          const float got = plane[std::size_t(xl) * info.nS + std::size_t(s)];
          if (il == 2 && xl == 3 && s == 5)
            QVERIFY(std::isnan(got));
          else
            QCOMPARE(got, cellValue(il, xl, s));
        }
    }
    for (int xl : {0, 3, 4})
    {
      QVERIFY2(reader.extractXline(xl, &plane, &err), qPrintable(err));
      QCOMPARE(plane.size(), std::size_t(info.nIl) * info.nS);
      for (int il = 0; il < info.nIl; ++il)
        for (int s = 0; s < info.nS; ++s)
        {
          const float got = plane[std::size_t(il) * info.nS + std::size_t(s)];
          if (il == 2 && xl == 3 && s == 5)
            QVERIFY(std::isnan(got));
          else
            QCOMPARE(got, cellValue(il, xl, s));
        }
    }
    for (int s : {0, 5, 12})
    {
      QVERIFY2(reader.extractTime(s, &plane, &err), qPrintable(err));
      QCOMPARE(plane.size(), std::size_t(info.nIl) * info.nXl);
      for (int il = 0; il < info.nIl; ++il)
        for (int xl = 0; xl < info.nXl; ++xl)
        {
          const float got = plane[std::size_t(il) * info.nXl + std::size_t(xl)];
          if (il == 2 && xl == 3 && s == 5)
            QVERIFY(std::isnan(got));
          else
            QCOMPARE(got, cellValue(il, xl, s));
        }
    }
    float cell = 0.f;
    QVERIFY(reader.readCell(6, 4, 12, &cell, &err));
    QCOMPARE(cell, cellValue(6, 4, 12));
    QVERIFY(reader.readCell(2, 3, 5, &cell, &err));
    QVERIFY(std::isnan(cell));
    // 越界如实拒绝
    QVERIFY(!reader.extractInline(7, &plane));
    QVERIFY(!reader.extractXline(5, &plane));
    QVERIFY(!reader.extractTime(13, &plane));
    QVERIFY(!reader.readCell(-1, 0, 0, &cell));
  }

  void volumeRejectsCorruption()
  {
    SattrVolumeInfo info;
    info.attrId = QStringLiteral("rms");
    info.nIl = 2;
    info.nXl = 3;
    info.nS = 4;
    info.ilValues = {10, 11};
    info.xlValues = {20, 21, 22};
    info.blockIl = 8; // 单块（> nIl，末块短路径）
    const QString path = tempDir_.filePath(QStringLiteral("vol_bad.sattr"));
    SattrVolumeWriter writer;
    QString err;
    QVERIFY(writer.begin(path, info, &err));
    std::vector<float> trace(std::size_t(info.nXl) * info.nS, 1.f);
    QVERIFY(writer.writeInline(trace.data(), &err));
    QVERIFY(writer.writeInline(trace.data(), &err));
    QVERIFY(writer.finish(1.0, 1.0, info.nIl * info.nXl * info.nS, &err));

    SattrVolumeReader reader;
    std::vector<float> plane;
    // 魔数损坏
    {
      QByteArray blob;
      {
        QFile src(path);
        QVERIFY(src.open(QIODevice::ReadOnly));
        blob = src.readAll();
      }
      blob[2] = 'X';
      const QString p2 = tempDir_.filePath(QStringLiteral("vol_magic.sattr"));
      QFile f(p2);
      f.open(QIODevice::WriteOnly);
      f.write(blob);
      f.close();
      QVERIFY(!reader.open(p2, &err));
      QVERIFY(err.contains(QStringLiteral("魔数")));
    }
    // payload 截断
    {
      QByteArray blob;
      {
        QFile src(path);
        QVERIFY(src.open(QIODevice::ReadOnly));
        blob = src.readAll();
      }
      blob.chop(10);
      const QString p3 = tempDir_.filePath(QStringLiteral("vol_trunc.sattr"));
      QFile f(p3);
      f.open(QIODevice::WriteOnly);
      f.write(blob);
      f.close();
      QVERIFY(!reader.open(p3, &err));
      QVERIFY(err.contains(QStringLiteral("块表")) ||
              err.contains(QStringLiteral("不符")));
    }
    // 块表寻址被篡改（偏移 +1 → 与解析期望不符）
    {
      QByteArray blob;
      {
        QFile src(path);
        QVERIFY(src.open(QIODevice::ReadOnly));
        blob = src.readAll();
      }
      const quint32 jsonSize =
          qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(blob.constData()) + 8);
      const qint64 tableAt = 12 + qint64(jsonSize) + 4;
      uchar *slot = reinterpret_cast<uchar *>(blob.data()) + tableAt + 8;
      const quint64 bumped =
          qFromLittleEndian<quint64>(slot) + quint64(1);
      qToLittleEndian<quint64>(bumped, slot);
      const QString p4 = tempDir_.filePath(QStringLiteral("vol_table.sattr"));
      QFile f(p4);
      f.open(QIODevice::WriteOnly);
      f.write(blob);
      f.close();
      QVERIFY(!reader.open(p4, &err));
      QVERIFY(err.contains(QStringLiteral("块表")));
    }
    // 写端守卫：未写满 finish 拒绝；越界 writeInline 拒绝；未 begin 拒绝
    {
      SattrVolumeWriter w2;
      QVERIFY(!w2.finish(0.0, 1.0, 1, &err));
      QVERIFY(err.contains(QStringLiteral("未 begin")));
      QVERIFY(w2.begin(tempDir_.filePath(QStringLiteral("vol_short.sattr")),
                       info, &err));
      QVERIFY(w2.writeInline(trace.data(), &err));
      QVERIFY(!w2.finish(0.0, 1.0, 1, &err)); // 少一条
      QVERIFY(err.contains(QStringLiteral("未写满")));
      // F1-6：finish 失败已关闭文件，abort 仍须按契约删除残件。
      w2.abort();
      QVERIFY(!QFileInfo::exists(tempDir_.filePath(QStringLiteral("vol_short.sattr"))));
    }
    {
      SattrVolumeWriter w3;
      QVERIFY(w3.begin(tempDir_.filePath(QStringLiteral("vol_over.sattr")),
                       info, &err));
      QVERIFY(w3.writeInline(trace.data(), &err));
      QVERIFY(w3.writeInline(trace.data(), &err));
      QVERIFY(!w3.writeInline(trace.data(), &err)); // 多一条
      QVERIFY(err.contains(QStringLiteral("越界")));
    }
  }

  // #477：readBlock 当前块缓存——readCell 同块连续取样零重读、换块/与
  // extract* 交错后取值仍与直算一致（缓存不得返回旧块数据）。
  void readCellBlockCacheStaysCorrect()
  {
    SattrVolumeInfo info;
    info.attrId = QStringLiteral("instfreq");
    info.nIl = 5;
    info.nXl = 3;
    info.nS = 4;
    info.ilValues = {10, 11, 12, 13, 14};
    info.xlValues = {20, 21, 22};
    info.blockIl = 2; // 块 0: il0-1，块 1: il2-3，块 2: il4
    info.valueMin = 0.0;
    info.valueMax = 5000.0;
    info.validCells = info.nIl * info.nXl * info.nS;
    const QString path = tempDir_.filePath(QStringLiteral("cellcache.sattr"));
    SattrVolumeWriter writer;
    QString err;
    QVERIFY2(writer.begin(path, info, &err), qPrintable(err));
    std::vector<float> trace(std::size_t(info.nXl) * info.nS);
    for (int il = 0; il < info.nIl; ++il)
    {
      for (int xl = 0; xl < info.nXl; ++xl)
        for (int s = 0; s < info.nS; ++s)
          trace[std::size_t(xl) * info.nS + std::size_t(s)] = cellValue(il, xl, s);
      QVERIFY2(writer.writeInline(trace.data(), &err), qPrintable(err));
    }
    QVERIFY2(writer.finish(info.valueMin, info.valueMax, info.validCells, &err),
             qPrintable(err));

    SattrVolumeReader reader;
    QVERIFY2(reader.open(path, &err), qPrintable(err));

    float cell = 0.f;
    // 同块连续点取样（块 0：il 0/1 交替——同块内 il 维连跳）。
    for (int rep = 0; rep < 3; ++rep)
      for (int il : {0, 1})
        for (int xl = 0; xl < info.nXl; ++xl)
          for (int s = 0; s < info.nS; ++s)
          {
            QVERIFY2(reader.readCell(il, xl, s, &cell, &err), qPrintable(err));
            QCOMPARE(cell, cellValue(il, xl, s));
          }
    // 换块（块 1、块 2——末块短路径）后不得回吐旧块。
    for (int il : {2, 3, 4})
      for (int xl = 0; xl < info.nXl; ++xl)
        for (int s = 0; s < info.nS; ++s)
        {
          QVERIFY2(reader.readCell(il, xl, s, &cell, &err), qPrintable(err));
          QCOMPARE(cell, cellValue(il, xl, s));
        }
    // 回到已访问过的块（块 0）——缓存失效重读路径。
    QVERIFY2(reader.readCell(0, 0, 0, &cell, &err), qPrintable(err));
    QCOMPARE(cell, cellValue(0, 0, 0));
    // 与 extract* 交错：extract 换块后再 readCell（另一块）仍正确。
    std::vector<float> plane;
    QVERIFY2(reader.extractTime(info.nS - 1, &plane, &err), qPrintable(err));
    QVERIFY2(reader.readCell(3, 1, 2, &cell, &err), qPrintable(err));
    QCOMPARE(cell, cellValue(3, 1, 2));
  }

  // finding-42：缓存 GeoTIFF 摘要读回必须对 PALEO_TIME_MS / PALEO_DT_MS /
  // PALEO_T0_MS 三个键与身份键同口径——缺键即如实失败（视同未命中重算），
  // 不得静默回填 0.0 后返回成功（缓存摘要的时间域会是错值）。
  void timeSliceSummaryRejectsMissingTimeKeys()
  {
    using paleo::sattr::AttrTimeSliceGrid;
    using paleo::sattr::readTimeSliceGeoTiffSummary;
    using paleo::sattr::writeTimeSliceGeoTiff;

    AttrTimeSliceGrid grid;
    grid.attrId = QStringLiteral("envelope");
    grid.nIl = 3;
    grid.nXl = 4;
    grid.ilValues = {100, 101, 102};
    grid.xlValues = {200, 201, 202, 203};
    grid.values.assign(std::size_t(grid.nIl) * grid.nXl, 1.5f);
    grid.values[5] = std::numeric_limits<float>::quiet_NaN();
    grid.valueMin = 1.5;
    grid.valueMax = 1.5;
    grid.validCells = grid.values.size() - 1;
    grid.sampleIndex = 7;
    grid.timeMs = 1732.5;
    grid.sampleIntervalMs = 4.0;
    grid.startTimeMs = 1604.5;
    grid.sourceSgyPath = QStringLiteral("/tmp/survey.sgy");
    grid.paramHash = QStringLiteral("abc123");
    const double affine[6] = {25.0, 0.5, 600000.0, 0.0, 25.0, 4400000.0};

    const QString path = tempDir_.filePath(QStringLiteral("slice.tif"));
    QString err;
    QVERIFY2(writeTimeSliceGeoTiff(path, grid, affine, &err), qPrintable(err));

    AttrTimeSliceGrid back;
    QVERIFY2(readTimeSliceGeoTiffSummary(path, &back, &err), qPrintable(err));
    QCOMPARE(back.attrId, grid.attrId);
    QCOMPARE(back.paramHash, grid.paramHash);
    QCOMPARE(back.nIl, grid.nIl);
    QCOMPARE(back.nXl, grid.nXl);
    QCOMPARE(back.validCells, grid.validCells);
    QCOMPARE(back.sampleIndex, grid.sampleIndex);
    QCOMPARE(back.timeMs, grid.timeMs);
    QCOMPARE(back.sampleIntervalMs, grid.sampleIntervalMs);
    QCOMPARE(back.startTimeMs, grid.startTimeMs);

    // 逐个抠掉三个时间键：都必须判失败（而不是回填 0.0 当成功）。
    for (const char *key : {"PALEO_TIME_MS", "PALEO_DT_MS", "PALEO_T0_MS"})
    {
      const QString stripped = tempDir_.filePath(
          QStringLiteral("slice_%1.tif").arg(QLatin1String(key)));
      QVERIFY(QFile::copy(path, stripped));
      QVERIFY(stripDatasetMetadataItem(stripped, key));
      AttrTimeSliceGrid broken;
      QString brokenErr;
      QVERIFY2(!readTimeSliceGeoTiffSummary(stripped, &broken, &brokenErr),
               qPrintable(QStringLiteral("缺 %1 必须拒收").arg(QLatin1String(key))));
      QVERIFY2(!brokenErr.isEmpty(), qPrintable(brokenErr));
    }
  }

  void volumeRejectsWrappedBlockCount()
  {
    // nIl=2、blockIl=INT_MAX：int 加法回绕后块数变成 -1。JSON 块数写成 -1、
    // 二进制块数写成 uint32 最大值时，必须在 resize 之前拒收。
    const QByteArray json = QByteArrayLiteral(
        "{\"kind\":\"volume\",\"nIl\":2,\"nXl\":1,\"nS\":1,"
        "\"blockIl\":2147483647,\"blockCount\":-1,"
        "\"ilValues\":[1,2],\"xlValues\":[1]}");
    const QString path = tempDir_.filePath(QStringLiteral("vol_wrap.sattr"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      QDataStream stream(&f);
      stream.setByteOrder(QDataStream::LittleEndian);
      QVERIFY(stream.writeRawData("SATV", 4) == 4);
      stream << quint32(1) << quint32(json.size());
      QVERIFY(stream.writeRawData(json.constData(), int(json.size())) == int(json.size()));
      stream << quint32(0xffffffffu);
    }
    SattrVolumeReader reader;
    QString err;
    QVERIFY2(!reader.open(path, &err), "wrapped block count must be rejected");
    QVERIFY2(!err.isEmpty(), qPrintable(err));
    QVERIFY2(!reader.isOpen(), "failed open must close file handle");
    QCOMPARE(reader.info().nIl, 0);
    QVERIFY(QFile::remove(path));
  }

  void volumeReaderRejectsOversizedBlockAndCleansState()
  {
    const QByteArray json(
        "{\"kind\":\"volume\",\"attrId\":\"rms\",\"nIl\":1,\"nXl\":1000,"
        "\"nS\":70000,\"blockIl\":1,\"blockCount\":1,"
        "\"ilValues\":[1],\"xlValues\":[" + QByteArray("1,").repeated(999) + "1]}");
    const QString path = tempDir_.filePath(QStringLiteral("vol_oversized_block.sattr"));
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      QDataStream stream(&f);
      stream.setByteOrder(QDataStream::LittleEndian);
      QVERIFY(stream.writeRawData("SATV", 4) == 4);
      stream << quint32(1) << quint32(json.size());
      QVERIFY(stream.writeRawData(json.constData(), int(json.size())) == int(json.size()));
      stream << quint32(1);
    }
    SattrVolumeReader reader;
    QString err;
    QVERIFY2(!reader.open(path, &err), "block > 256 MiB must be rejected");
    QVERIFY2(err.contains(QStringLiteral("256MiB")), qPrintable(err));
    QVERIFY(!reader.isOpen());
    QVERIFY(QFile::remove(path));
  }

  // 用 GDAL 抠掉数据集级元数据键（测试辅助：模拟「旧版写盘缺键」的缓存产物）。
  static bool stripDatasetMetadataItem(const QString &path, const QString &key)
  {
    GDALAllRegister();
    GDALDatasetH ds = GDALOpen(path.toUtf8().constData(), GA_Update);
    if (!ds)
      return false;
    const bool ok = GDALSetMetadataItem(ds, key.toUtf8().constData(), nullptr,
                                        nullptr) == CE_None;
    GDALClose(ds);
    return ok;
  }
};

PALEO_QTEST_MAIN(TestSattrIo)
#include "tst_sattrio.moc"
