// 层：QGIS 封装
#pragma once

class QgsTextFormat;

namespace PaleoStandardElements
{

//! DESIGN.md 字阶的图件文本格式（vendored "IBM Plex Sans SC" 优先链，pt 单位）。
QgsTextFormat figureTextFormat( double sizePt );

} // namespace PaleoStandardElements
