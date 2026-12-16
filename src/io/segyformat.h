// 层：数据
// io 角色：解析
#pragma once
#include <QtEndian>

// SEG-Y 样点格式的纯字节口径：1 IBM fp32、2 int32、3 int16、5 IEEE fp32、
// 8 int8；其它格式码返回 0。供 reader、索引审计/持久化与投影编排共用，
// 不承担道头扫描或缓存编排。
constexpr int segySampleBytesForFormat(int formatCode)
{
  switch (formatCode)
  {
  case 1: case 2: case 5: return 4;
  case 3: return 2;
  case 8: return 1;
  default: return 0;
  }
}

// 二进制头（400 字节）字节序判定：rev2 字节 3297-3300 常量 0x01020304 优先，
// 否则按格式码在大/小端下哪个合法判定。默认大端。
inline bool segyDetectLittleEndian(const unsigned char *bin)
{
  const quint32 marker = qFromBigEndian<quint32>(bin + 96);
  if (marker == 0x01020304u)
    return false;
  if (marker == 0x04030201u)
    return true;
  const int fmtBe = qFromBigEndian<qint16>(bin + 24);
  if (segySampleBytesForFormat(fmtBe) > 0)
    return false;
  const int fmtLe = qFromLittleEndian<qint16>(bin + 24);
  return segySampleBytesForFormat(fmtLe) > 0;
}
