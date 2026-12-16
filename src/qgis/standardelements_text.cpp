// 层：QGIS 封装
#include "standardelements_text.h"

#include <QFont>
#include <QFontDatabase>
#include <qgstextformat.h>

namespace
{
// 图件字体族（DESIGN.md：IBM Plex Sans SC——vendored 注册，跨平台一致；Linux
// 无 vendored 注册的裸壳退化系统 Noto Sans CJK SC）。进程内解析一次并缓存。
QString figureFontFamily()
{
  static const QString resolved = [] {
    const QFontDatabase db;
    if (db.families().contains(QLatin1String("IBM Plex Sans SC")))
      return QStringLiteral("IBM Plex Sans SC");
    if (db.families().contains(QLatin1String("Noto Sans SC")))
      return QStringLiteral("Noto Sans SC");
    if (db.families().contains(QLatin1String("Noto Sans CJK SC")))
      return QStringLiteral("Noto Sans CJK SC");
    return QStringLiteral("Noto Sans SC"); // 交给渲染端字体替换兜底
  }();
  return resolved;
}
}

namespace PaleoStandardElements
{

QgsTextFormat figureTextFormat( double sizePt )
{
  QgsTextFormat fmt;
  QFont font( figureFontFamily() );
  font.setPointSizeF( sizePt );
  fmt.setFont( font );
  fmt.setSizeUnit( Qgis::RenderUnit::Points );
  fmt.setSize( sizePt );
  return fmt;
}

} // namespace PaleoStandardElements
