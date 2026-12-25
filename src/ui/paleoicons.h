// 层：视图
#pragma once
#include <QIcon>
class QString;
class QColor;
class QWidget;

// src/ui/paleoicons — ribbon 与页面命令图标的单一出口。
//
//   能用 QGIS 的用 QGIS：vendor QGIS default 主题 svg 编进 qgis_gui 的
//   qrc（":/images/themes/default/"），与安装路径无关——qgisTheme() 取，
//   取不到返回空 QIcon（按钮退化为文本，行为不变）。
//   QGIS 没有对应语义的才自绘：QPainter 线稿，笔画用 DESIGN.md text
//   token，与 vendor 图标同色系不突兀。
//
//   QIconEngine 在绘制时读取当前 token；已存在的按钮实时跟随主题。
//   SVG 的形状、透明边缘与上游留白保持，HiDPI 按目标 DPR 渲染。
namespace PaleoIcons
{
  // name 形如 "mActionSelectRectangle.svg"（不带前导斜杠）。
  QIcon qgisTheme( const QString &name );
  // qlementine-icons 外壳单色 SVG 图标（name 如 "misc/library"、"navigation/search"）。
  // 绘制时读取 PaleoTheme::tokens() 自动随深浅主题与 DPR 重着色。
  QIcon shellIcon( const QString &name, int size = 16, bool invertOnChecked = true );
  // QGIS 元数据提供的原生动作图标也经同一主题出口。
  QIcon themed( const QIcon &icon );

  // 深色 glyph → 浅色的提亮变换（独立暴露供测试/复用）。
  QIcon tintForDarkTheme( const QIcon &icon );

  // QGIS 9pt 工具条的既定 glyph 档位，统一命令按钮入口。
  QSize toolbarSize();
  QIcon commandIcon(const QString &command);
  // 按稳定 objectName 补空图标；已有图标、尺寸与业务状态不变。
  int applyCommandIcons(QWidget *root);
  QIcon inactive(); // 未激活层指示点
  QIcon dataLine(const QColor &color); // 曲线数据色样；不改变原色
  QIcon maximize(); // 预览最大化：单一方框
  QIcon restore();  // 还原预览：叠放双方框
} // namespace PaleoIcons
