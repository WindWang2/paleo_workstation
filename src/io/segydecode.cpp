// 层：数据
// io 角色：解析
#include "segydecode.h"

#include "segyformat.h"

#include <QtEndian>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
qint32 rdI32(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<qint32>(p) : qFromBigEndian<qint32>(p);
}

qint16 rdI16(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<qint16>(p) : qFromBigEndian<qint16>(p);
}

quint32 rdU32(const uchar *p, bool le)
{
  return le ? qFromLittleEndian<quint32>(p) : qFromBigEndian<quint32>(p);
}

QByteArray decodeEbcdicRecord(const QByteArray &record)
{
  // EBCDIC → ASCII（保留字母、数字、常见分隔符，其余映射空格）
  QByteArray ascii;
  ascii.reserve(record.size());
  for (unsigned char ch : record)
  {
    if (ch >= 0xc1 && ch <= 0xc9) ascii.append(char('A' + ch - 0xc1));
    else if (ch >= 0xd1 && ch <= 0xd9) ascii.append(char('J' + ch - 0xd1));
    else if (ch >= 0xe2 && ch <= 0xe9) ascii.append(char('S' + ch - 0xe2));
    else if (ch >= 0x81 && ch <= 0x89) ascii.append(char('A' + ch - 0x81));
    else if (ch >= 0x91 && ch <= 0x99) ascii.append(char('J' + ch - 0x91));
    else if (ch >= 0xa2 && ch <= 0xa9) ascii.append(char('S' + ch - 0xa2));
    else if (ch >= 0xf0 && ch <= 0xf9) ascii.append(char('0' + ch - 0xf0));
    else if (ch == 0x4d) ascii.append('(');
    else if (ch == 0x5d) ascii.append(')');
    else if (ch == 0x7a) ascii.append(':');
    else if (ch == 0x7e) ascii.append('=');
    else if (ch == 0x60) ascii.append('-');
    else if (ch == 0x6d) ascii.append('_');
    else if (ch == 0x6b) ascii.append(',');
    else if (ch == 0x40) ascii.append(' ');
    else ascii.append(' ');
  }
  return ascii;
}
} // namespace

float paleo::segycodec::ibmToIeeeFloat(quint32 ibm)
{
  if ((ibm & 0x7fffffff) == 0)
    return 0.0f;

  const int sign = (ibm & 0x80000000) ? -1 : 1;
  const int exponent = static_cast<int>((ibm >> 24) & 0x7f);
  const quint32 mantissa = ibm & 0x00ffffff;

  const double val = std::ldexp(static_cast<double>(mantissa), 4 * (exponent - 64) - 24);
  if (val > static_cast<double>(std::numeric_limits<float>::max()))
    return (sign > 0) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();

  return static_cast<float>(sign * val);
}

QByteArray paleo::segycodec::decodeTextHeaderToAscii(const QByteArray &record)
{
  // 判断是否基本为 ASCII（含换行/空格/可打印字符）。EBCDIC 空格 0x40（ASCII '@'）
  // 与 '(' 0x4d / ')' 0x5d / ':' 0x7a 同落可打印区间：不计 0x40 作为 ASCII 证据，
  // 否则空格填充的 EBCDIC 文本头（如 3200B ENDTEXT 记录）会被误判成 ASCII。
  int printable = 0;
  for (unsigned char ch : record)
  {
    if ((ch >= 32 && ch <= 126 && ch != 0x40) || ch == '\r' || ch == '\n' || ch == '\t')
      ++printable;
  }
  if (!record.isEmpty() && printable * 10 >= record.size() * 9)
    return record;

  return decodeEbcdicRecord(record);
}

bool paleo::segycodec::isEndTextHeaderRecord(const QByteArray &record)
{
  const QByteArray marker = QByteArrayLiteral("((SEG: ENDTEXT))");
  if (record.toUpper().contains(marker))
    return true;
  if (decodeTextHeaderToAscii(record).toUpper().contains(marker))
    return true;
  // 编码嗅探仍可能误判（如 EBCDIC 记录里可打印标点占比偏高）：再按 EBCDIC 直解一次，
  // EndText 识别不依赖单一启发式。
  return decodeEbcdicRecord(record).toUpper().contains(marker);
}

paleo::segycodec::TraceNsValue paleo::segycodec::classifyTraceNsValue(quint16 rawTraceNs, int binNs)
{
  if (rawTraceNs == 0)
    return {TraceNsKind::UseBinary, binNs};
  if (rawTraceNs >= 0x8000 && binNs < 0x8000)
    return {TraceNsKind::Corrupt, binNs};
  if (static_cast<int>(rawTraceNs) == binNs)
    return {TraceNsKind::Normal, binNs};
  return {TraceNsKind::Variable, static_cast<int>(rawTraceNs)};
}

int paleo::segycodec::cornerSlotIndex(qint32 inlineNo, qint32 xlineNo,
                                      qint32 inlineMin, qint32 inlineMax,
                                      qint32 xlineMin, qint32 xlineMax)
{
  const bool iLo = qint64(inlineNo) * 2 <= qint64(inlineMin) + qint64(inlineMax);
  const bool xLo = qint64(xlineNo) * 2 <= qint64(xlineMin) + qint64(xlineMax);
  return iLo ? (xLo ? 0 : 1) : (xLo ? 3 : 2);
}

paleo::Result<paleo::segycodec::DecodedSampleBlock>
paleo::segycodec::decodeSampleBytes(const QByteArray &raw, int ns,
                                   int formatCode, bool littleEndian)
{
  const int sbRaw = segySampleBytesForFormat(formatCode);
  const int sb = sbRaw > 0 ? sbRaw : 4;
  if (ns < 0 || qint64(raw.size()) < qint64(ns) * sb)
    return paleo::Result<DecodedSampleBlock>::error(
        QStringLiteral("segy_decode_failed"),
        QStringLiteral("SEG-Y 样点字节缓冲长度不足以解码请求样点数"));

  DecodedSampleBlock blk;
  blk.samples.resize(ns);
  const uchar *p = reinterpret_cast<const uchar *>(raw.constData());
  switch (formatCode)
  {
  case 5:
    for (int i = 0; i < ns; ++i)
    {
      const quint32 bits = rdU32(p + i * 4, littleEndian);
      float v;
      std::memcpy(&v, &bits, sizeof(float));
      blk.samples[i] = v;
    }
    break;
  case 2:
    for (int i = 0; i < ns; ++i)
      blk.samples[i] = static_cast<float>(rdI32(p + i * 4, littleEndian));
    break;
  case 3:
    for (int i = 0; i < ns; ++i)
      blk.samples[i] = static_cast<float>(rdI16(p + i * 2, littleEndian));
    break;
  case 8:
    for (int i = 0; i < ns; ++i)
      blk.samples[i] = static_cast<float>(static_cast<qint8>(p[i]));
    break;
  default: // 1：IBM fp32（与 SegyReader 原 default 分支同口径）
    for (int i = 0; i < ns; ++i)
      blk.samples[i] = ibmToIeeeFloat(rdU32(p + i * 4, littleEndian));
    break;
  }

  for (int i = 0; i < ns; ++i)
  {
    if (!std::isfinite(blk.samples[i]))
    {
      blk.samples[i] = std::numeric_limits<float>::quiet_NaN();
      ++blk.nonFiniteCount;
      if (blk.nonFiniteIndices.size() < 32)
        blk.nonFiniteIndices.append(i);
    }
  }
  return paleo::Result<DecodedSampleBlock>::ok(std::move(blk));
}
