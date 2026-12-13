// 层：数据
#pragma once

#include <QString>

namespace paleo::petrophys::detail
{

// 产物文件名/资产 id 的稳定字符面：非 ASCII 字母数字、点、下划线、连字符
// 一律折叠成下划线。两个实现 TU 共用，避免登记身份与产物文件名分岔。
inline QString sanitizeToken(QString s)
{
  QString out;
  out.reserve(s.size());
  for (const QChar c : s)
  {
    const char16_t u = c.unicode();
    const bool ok = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z')
                    || (u >= '0' && u <= '9') || u == '.' || u == '_' || u == '-';
    out.append(ok ? c : QLatin1Char('_'));
  }
  return out;
}

} // namespace paleo::petrophys::detail
