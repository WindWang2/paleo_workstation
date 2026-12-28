// 层：数据
// io 角色：解析
#pragma once
#include <QFile>
#include <QRegularExpression>
#include <QtEndian>
#include "segyreader.h"
#include "segydecode.h"

namespace segydetail
{
// PW-070：字节序感知读字（le=true 为小端 SEG-Y）。
inline qint32 rdI32(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<qint32>(p) : qFromBigEndian<qint32>(p);
}

inline qint16 rdI16(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<qint16>(p) : qFromBigEndian<qint16>(p);
}

inline quint16 rdU16(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<quint16>(p) : qFromBigEndian<quint16>(p);
}

inline quint32 rdU32(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<quint32>(p) : qFromBigEndian<quint32>(p);
}

// 共用 ns 判定的薄封装：读道头 114 字 → 分类。
inline SegyReader::TraceNsInfo traceNsOf(const uchar *h, bool le, int binNs)
{
  return SegyReader::classifyTraceNs(rdU16(h + 114, le), binNs);
}

// 四角 slot：(inlMin,xlMin)=0 (inlMin,xlMax)=1 (inlMax,xlMax)=2 (inlMax,xlMin)=3。
// 中点二分近似——对整齐测网（inline/xline 单调）即精确四角。
// #83：inline/xline 是不可信道头里的任意 qint32——`n * 2` 与 `min + max`
// 在 32 位下会有符号溢出（UB），一律提升到 64 位比较。
inline int cornerSlot(qint32 inlineNo, qint32 xlineNo, const SegyGeometry &g)
{
  return paleo::segycodec::cornerSlotIndex(inlineNo, xlineNo,
                                           g.inlineMin, g.inlineMax, g.xlineMin, g.xlineMax);
}

// ── 道头方言探针：open() 顺序扫描与 openCached() 并行扫描共用同一判据 ──
// （demo 工区 docx 道头契约「道号位置 21 / X=181 / Y=185」）。抽查首段
// ≤4096 道；负 ns 在固定步长前缀下按坏道跳过（与主扫描同语义）。
// 两条路径判据若漂移，该方言体只在其中一条扫得全——号域退化即由此而来。
inline bool probeFieldVaries(QFile &file, bool le, int sampleBytes, qint64 firstTraceOffset, qint64 fileSize,
                      int binNs, int fieldOff)
{
  qint32 first = 0;
  bool haveFirst = false, varies = false;
  uchar h[240];
  qint64 probeOffset = firstTraceOffset;
  for (int i = 0; i < 4096 && !varies && probeOffset + 240 <= fileSize; ++i)
  {
    if (!file.seek(probeOffset) ||
        file.read(reinterpret_cast<char *>(h), 240) != 240)
      return false;
    const qint32 v = rdI32(h + fieldOff, le);
    if (!haveFirst)
    {
      first = v;
      haveFirst = true;
    }
    else if (v != first)
      varies = true;
    // Corrupt 时 info.ns = binNs（固定步长跳过）——与主扫描同语义。
    const SegyReader::TraceNsInfo info = traceNsOf(h, le, binNs);
    probeOffset += 240 + static_cast<qint64>(info.ns) * sampleBytes;
  }
  return varies;
}

inline bool probeFieldAllZero(QFile &file, bool le, int sampleBytes, qint64 firstTraceOffset, qint64 fileSize,
                       int binNs, int fieldOff)
{
  uchar h[240];
  qint64 probeOffset = firstTraceOffset;
  for (int i = 0; i < 4096 && probeOffset + 240 <= fileSize; ++i)
  {
    if (!file.seek(probeOffset) ||
        file.read(reinterpret_cast<char *>(h), 240) != 240)
      return false;
    if (rdI32(h + fieldOff, le) != 0)
      return false;
    // Corrupt 时 info.ns = binNs（固定步长跳过）——与主扫描同语义。
    const SegyReader::TraceNsInfo info = traceNsOf(h, le, binNs);
    probeOffset += 240 + static_cast<qint64>(info.ns) * sampleBytes;
  }
  return true;
}

inline bool probePairHasNonZero(QFile &file, bool le, int sampleBytes, qint64 firstTraceOffset, qint64 fileSize,
                         int binNs, int offA, int offB)
{
  uchar h[240];
  qint64 probeOffset = firstTraceOffset;
  for (int i = 0; i < 4096 && probeOffset + 240 <= fileSize; ++i)
  {
    if (!file.seek(probeOffset) ||
        file.read(reinterpret_cast<char *>(h), 240) != 240)
      return false;
    if (rdI32(h + offA, le) != 0 || rdI32(h + offB, le) != 0)
      return true;
    // Corrupt 时 info.ns = binNs（固定步长跳过）——与主扫描同语义。
    const SegyReader::TraceNsInfo info = traceNsOf(h, le, binNs);
    probeOffset += 240 + static_cast<qint64>(info.ns) * sampleBytes;
  }
  return false;
}

// 文本头显式声明字节位（如 ELIIS/PaleoScan："INLINE: 21 X-LINE: 25"）：
// 仅在默认偏移（188/192）且两字前段全 0 时启用，不覆盖 project_area.json 显式配置。
inline bool resolveTextHeaderLineOffsets(QFile &file, bool le, int sampleBytes,
                                         qint64 firstTraceOffset, qint64 fileSize,
                                         int binNs, AreaRules::SegyIndexing *rules)
{
  if (!rules || rules->inlineWordOffset != 188 || rules->crosslineWordOffset != 192)
    return false;
  if (!probeFieldAllZero(file, le, sampleBytes, firstTraceOffset, fileSize, binNs, 188) ||
      !probeFieldAllZero(file, le, sampleBytes, firstTraceOffset, fileSize, binNs, 192))
    return false;
  const qint64 savedPos = file.pos();
  if (!file.seek(0))
    return false;
  const QByteArray rawText = file.read(3200);
  file.seek(savedPos);
  if (rawText.size() != 3200)
    return false;
  const QString text = QString::fromLatin1(paleo::segycodec::decodeTextHeaderToAscii(rawText));
  static const QRegularExpression re(
      QStringLiteral("INLINE\\s*[:=]\\s*(\\d+)\\s+X-?LINE\\s*[:=]\\s*(\\d+)"),
      QRegularExpression::CaseInsensitiveOption);
  const QRegularExpressionMatch m = re.match(text);
  if (!m.hasMatch())
    return false;
  const int ilByte = m.captured(1).toInt();
  const int xlByte = m.captured(2).toInt();
  if (ilByte < 1 || ilByte > 237 || xlByte < 1 || xlByte > 237 || ilByte == xlByte)
    return false;
  if (probeFieldAllZero(file, le, sampleBytes, firstTraceOffset, fileSize, binNs, ilByte - 1) ||
      probeFieldAllZero(file, le, sampleBytes, firstTraceOffset, fileSize, binNs, xlByte - 1))
    return false;
  rules->inlineWordOffset = ilByte - 1;
  rules->crosslineWordOffset = xlByte - 1;
  return true;
}
} // namespace segydetail
