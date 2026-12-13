// 层：数据
// io 角色：解析
#include "segytextheader.h"

#include <array>

namespace {
// IBM EBCDIC cp037 ⇄ Latin-1（SEG-Y 文本头可打印子集）。
constexpr std::array<unsigned char, 256> kEbcdicToAscii{{
  0,1,2,3,156,9,134,127,151,141,142,11,12,13,14,15,16,17,18,19,157,133,8,135,24,25,146,143,28,29,30,31,
  128,129,130,131,132,10,23,27,136,137,138,139,140,5,6,7,144,145,22,147,148,149,150,4,152,153,154,155,20,21,158,26,
  32,160,226,228,224,225,227,229,231,241,162,46,60,40,43,124,38,233,234,235,232,237,238,239,236,223,33,36,42,41,59,172,
  45,47,194,196,192,193,195,197,199,209,166,44,37,95,62,63,248,201,202,203,200,205,206,207,204,96,58,35,64,39,61,34,
  216,97,98,99,100,101,102,103,104,105,171,187,240,253,254,177,176,106,107,108,109,110,111,112,113,114,170,186,230,184,198,164,
  181,126,115,116,117,118,119,120,121,122,161,191,208,221,222,174,94,163,165,183,169,167,182,188,189,190,91,93,175,168,180,215,
  123,65,66,67,68,69,70,71,72,73,173,244,246,242,243,245,125,74,75,76,77,78,79,80,81,82,185,251,252,249,250,255,
  92,247,83,84,85,86,87,88,89,90,178,212,214,210,211,213,48,49,50,51,52,53,54,55,56,57,179,219,220,217,218,159
}};

const std::array<unsigned char, 256> &asciiToEbcdicTable()
{
  // C++11 magic static：投影任务并发时反向表初始化不引入数据竞争；未映射项
  // 保持原实现的 0 值语义。
  static const auto reverse = [] {
    std::array<unsigned char, 256> out{};
    for (std::size_t i = 0; i < out.size(); ++i)
      out[kEbcdicToAscii[i]] = static_cast<unsigned char>(i);
    return out;
  }();
  return reverse;
}
}

namespace paleo::io {
QString segyTextHeaderToString(const QByteArray &text) {
  if (!segyTextHeaderIsEbcdic(text)) return QString::fromLatin1(text);
  QByteArray out(text.size(), '\0');
  for (int i = 0; i < text.size(); ++i)
    out[i] = char(kEbcdicToAscii[static_cast<unsigned char>(text[i])]);
  return QString::fromLatin1(out);
}

bool segyTextHeaderIsEbcdic(const QByteArray &text) {
  int ascii = 0, ebcdic = 0;
  for (unsigned char c : text) {
    if (c == 0x20 || (c >= 0x30 && c <= 0x39)) ++ascii;          // ASCII 空格/数字
    else if (c == 0x40 || c >= 0xC1) ++ebcdic;                   // EBCDIC 空格/字母/数字
  }
  return ebcdic > ascii;
}

QByteArray segyTextHeaderEncodeEbcdic(const QByteArray &latin1) {
  const auto &reverse = asciiToEbcdicTable();
  QByteArray out(latin1.size(), '\0');
  for (int i = 0; i < latin1.size(); ++i)
    out[i] = char(reverse[static_cast<unsigned char>(latin1[i])]);
  return out;
}
}
