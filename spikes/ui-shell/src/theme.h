// P0 spike：主题/风格/图标出口。颜色一律取自 PaleoTheme::tokens()。
#pragma once

#include "ui/paleotheme.h"

#include <QColor>
#include <QIcon>
#include <QSize>
#include <QString>

class QWidget;
class QPixmap;
class QPainter;

namespace spike {

enum class UiStyle { Qlementine, Fusion };

// 安装控件风格与主题。
// Qlementine：先 PaleoTheme::applyTheme(t)——它同时落下 currentTheme() /
//   palette / 字体，paleo 自己的面板（测井、地震、层树）只认这个通道——然后
//   撤掉它装的 Fusion 与全局 QSS，换上 QlementineStyle + token 喂出的 Theme。
//   这是让 currentTheme() 与外壳主题一致而不引入 app-wide QSS 的唯一通路
//   （PaleTheme 没有单独的 setCurrentTheme）。
// Fusion：今天的 PaleoTheme::applyTheme（对照样式）。
void installStyle(UiStyle style, PaleoTheme::Theme theme);

PaleoTheme::Theme currentTheme();
const PaleoTheme::ThemeTokens &tokens();
QString hex(const QColor &c);

// :/qlementine/icons/<size>/<rel>.svg 按指定颜色着色（SVG 是单色线稿，
// SourceIn 换色）。name 形如 "action/undo"（不带尺寸与扩展名）。
QIcon icon(const QString &name, const QColor &color, int size = 16);
QIcon icon(const QString &name, int size = 16); // = icon(name, tokens().text, size)
QPixmap tintedPixmap(const QIcon &icon, const QSize &logicalSize, const QColor &color, qreal dpr);
void tintInto(QPainter &p, const QIcon &icon, const QRect &rect, const QColor &color);

// QGIS 主题图标（地图工具），跟随主题的提亮/变暗由 PaleoIcons 处理。
QIcon qgisIcon(const QString &name);

// 外壳区域底色填充：paintBg 直接画，roleBg 走 widget 自身 paintEvent。
void paintRect(QWidget *w, const QColor &c);
// 1px 分隔线（border 色），w<=0 表示水平线 h==1、w>=1 表示竖线。
QWidget *hline(QWidget *parent = nullptr);
QWidget *vline(QWidget *parent = nullptr);

// ADS 标签 QSS——本原型里唯一允许的 QSS，全部色值由 tokens 生成
//（ADS 有自己的 stylesheet 机制，不用 QSS 无法把标签调到 §3 规格）。
QString adsStyleSheet();

} // namespace spike
