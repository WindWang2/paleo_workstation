// 层：数据
// io 角色：解析
#pragma once

#include <QtGlobal>

// RP66 V1 Appendix E 与 LIS79 Appendix C 使用同一套 16 位循环校验算法：
// 按偶数字节、小端 16 位字累加（进位回加），再循环左移 1 位。
// 校验覆盖范围由调用方决定（DLIS：校验和与尾长之前的整段；LIS：整条
// 物理记录减去校验和字段本身）。
namespace paleo::io_detail {

inline quint16 cyclicChecksum16(const uchar *data, int n)
{
  quint16 c = 0;
  const int even = n & ~1;
  for (int i = 0; i < even; i += 2)
  {
    const quint16 t = quint16(data[i + 1]) * 256u + quint16(data[i]);
    const quint32 sum = quint32(c) + quint32(t);
    c = quint16(sum);
    if (sum > 0xFFFFu)
      ++c;
    const quint32 shifted = quint32(c) << 1;
    c = quint16(shifted);
    if (shifted > 0xFFFFu)
      ++c;
  }
  return c;
}

} // namespace paleo::io_detail
