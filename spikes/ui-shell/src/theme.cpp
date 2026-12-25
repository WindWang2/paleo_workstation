#include "theme.h"

#include "ui/paleoicons.h"

#include <QApplication>
#include <QAbstractItemView>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>
#include <QWidget>

#include <oclero/qlementine/style/QlementineStyle.hpp>
#include <oclero/qlementine/style/Theme.hpp>
#include <oclero/qlementine/resources/ResourceInitialization.hpp>

namespace spike {

namespace {

// Qt>=6.9 里 QComboBox::view() 惰性创建弹出容器：容器构造期间
// updateStyleSettings→ensurePolished 会把 itemView 的 Polish 送进
// QlementineStyle::polish→polishComboBoxPopup，随即新建的
// ComboboxItemViewFilter 在 ctor 里 fixViewGeometry→view()，而此时
// d->container 尚未赋值，view() 再起一个容器 → 无限递归栈溢出
// （本机 Qt 6.11.3 实测必崩）。
class ComboBoxPopupPolishDeferFilter final : public QObject {
public:
  explicit ComboBoxPopupPolishDeferFilter(QObject *parent) : QObject(parent) {}

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (event->type() != QEvent::Polish)
      return QObject::eventFilter(watched, event);
    auto *view = qobject_cast<QAbstractItemView *>(watched);
    auto *popup = view ? view->parentWidget() : nullptr;
    if (!popup || !popup->inherits("QComboBoxPrivateContainer"))
      return QObject::eventFilter(watched, event);
    // 吞掉构造期的 Polish，排到容器构造完（d->container 已赋值）后再补
    // QlementineStyle::polish —— 过滤器照常安装，fixViewGeometry 里再调
    // view() 拿到的就是成品容器。itemView 之后被删除则队列自动丢弃。
    QMetaObject::invokeMethod(view, [view] {
      if (auto *style = view->style())
        style->polish(view);
    }, Qt::QueuedConnection);
    return true;
  }
};

// ADS repolishStyle→unpolish 在 Qt 6.11 + 该库 v1.6.0 组合下会踩到注册表里
// 已失效的 eventFilter 指针（metaObject on dangling）。spike 阶段直接跳过
// unpolish 的注册表清理：polish 自身幂等（eventFiltersInstalled 守二次安装），
// 代价只是过滤器跟随 widget/风格生命周期而非提前摘除，视觉上无差异。
class SafeQlementineStyle final : public oclero::qlementine::QlementineStyle {
public:
  using QlementineStyle::QlementineStyle;
  void unpolish(QWidget *w) override { QCommonStyle::unpolish(w); }
  void unpolish(QApplication *app) override { QCommonStyle::unpolish(app); }
};

oclero::qlementine::Theme themeFromTokens(PaleoTheme::Theme t) {
  const auto &k = PaleoTheme::tokens(t);
  auto q = (t == PaleoTheme::Theme::Dark) ? oclero::qlementine::Theme::makeDark()
                                          : oclero::qlementine::Theme::makeLight();
  q.meta.name = (t == PaleoTheme::Theme::Dark) ? QStringLiteral("paleo-dark")
                                             : QStringLiteral("paleo-light");

  q.backgroundColorMain1 = k.surface;
  q.backgroundColorMain2 = k.surface;
  q.backgroundColorMain3 = k.surfaceAlt;
  q.backgroundColorMain4 = k.surfaceAltRaised;
  q.backgroundColorWorkspace = k.surfaceAlt;
  q.backgroundColorTabBar = k.surfaceAlt;

  q.neutralColor = k.surfaceAlt;
  q.neutralColorHovered = k.surfaceAltRaised;
  q.neutralColorPressed = k.border;
  q.neutralColorDisabled = k.surfaceAlt;

  q.primaryColor = k.primary;
  q.primaryColorHovered = k.primaryHover;
  q.primaryColorPressed = k.primary;
  q.primaryColorDisabled = k.primary.lighter(160);
  q.primaryColorForeground = k.onPrimary;
  q.primaryColorForegroundHovered = k.onPrimary;
  q.primaryColorForegroundPressed = k.onPrimary;
  q.primaryAlternativeColor = k.primaryText;
  q.primaryAlternativeColorHovered = k.primaryHover;
  q.primaryAlternativeColorPressed = k.primaryText;

  q.secondaryColor = k.text;
  q.secondaryColorDisabled = k.textDisabled;
  q.secondaryColorForeground = k.text;
  q.secondaryAlternativeColor = k.textMuted;
  q.secondaryAlternativeColorDisabled = k.textDisabled;

  q.statusColorSuccess = k.success;
  q.statusColorWarning = k.warning;
  q.statusColorError = k.error;
  q.statusColorForeground = k.onPrimary;

  q.borderColor = k.border;
  q.borderColorHovered = k.border.darker(115);
  q.borderColorPressed = k.primary;
  q.focusColor = k.focusRing;

  // DESIGN.md：9pt 正文/8pt 标签（像素 = pt * 96/72），控件高 28/24，半径 4。
  q.useSystemFonts = false;
  q.fontSize = qRound(k.bodyPt * 96.0 / 72.0);      // 9pt -> 12px
  q.fontSizeS1 = qRound(k.labelPt * 96.0 / 72.0);   // 8pt -> 11px
  q.fontSizeMonospace = qRound(k.monoPt * 96.0 / 72.0);
  q.fontRegular = PaleoTheme::bodyFont(k.bodyPt);
  q.fontRegular.setPixelSize(q.fontSize);
  q.fontBold = q.fontRegular;
  q.fontBold.setWeight(QFont::DemiBold);
  q.fontCaption = PaleoTheme::bodyFont(k.labelPt);
  q.fontCaption.setPixelSize(q.fontSizeS1);
  q.fontH5 = q.fontBold;
  q.fontH5.setPixelSize(qRound(k.titlePt * 96.0 / 72.0));
  q.fontMonospace = PaleoTheme::monoFont(k.monoPt);
  q.fontMonospace.setPixelSize(q.fontSizeMonospace);

  q.animationDuration = 0;
  q.focusAnimationDuration = 0;
  q.sliderAnimationDuration = 0;
  q.borderRadius = k.radiusSm;
  q.controlHeightLarge = 28;
  q.controlHeightMedium = 24;
  q.controlHeightSmall = 20;
  q.spacing = k.spacingSm;
  q.iconSize = QSize(16, 16);
  q.iconSizeMedium = QSize(20, 20);
  q.tabBarTabMaxWidth = 220;
  return q;
}

} // namespace

void installStyle(UiStyle style, PaleoTheme::Theme theme) {
  // 同 paleo app：先让 paleo 自己的面板拿到正确的 currentTheme/palette/fonts。
  PaleoTheme::applyTheme(theme);
  if (style == UiStyle::Fusion)
    return; // 对照组：就是今天的样子（Fusion + 应用 QSS）。

  // Qlementine 有意不支持 QSS：撤掉 applyTheme 装的全局表，风格换 Qlementine。
  qApp->setStyleSheet(QString());
  oclero::qlementine::resources::initializeResources();
  auto *qstyle = new SafeQlementineStyle(qApp);
  QApplication::setStyle(qstyle);
  qstyle->setTheme(themeFromTokens(theme));
  qApp->installEventFilter(new ComboBoxPopupPolishDeferFilter(qApp));
}

PaleoTheme::Theme currentTheme() { return PaleoTheme::currentTheme(); }
const PaleoTheme::ThemeTokens &tokens() { return PaleoTheme::tokens(); }

QString hex(const QColor &c) { return c.name(QColor::HexArgb); }

QPixmap tintedPixmap(const QIcon &icon, const QSize &logicalSize, const QColor &color, qreal dpr) {
  const QSize phys = logicalSize * dpr;
  QPixmap pm = icon.pixmap(phys);
  pm.setDevicePixelRatio(dpr);
  if (pm.isNull())
    return pm;
  QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
  QPainter p(&img);
  p.setCompositionMode(QPainter::CompositionMode_SourceIn);
  p.fillRect(img.rect(), color);
  p.end();
  return QPixmap::fromImage(img);
}

void tintInto(QPainter &p, const QIcon &icn, const QRect &rect, const QColor &color) {
  p.drawPixmap(rect, tintedPixmap(icn, rect.size(), color, p.device()->devicePixelRatioF()));
}

namespace {

QPixmap renderTintedSvg(const QString &path, int size, const QColor &color, qreal dpr) {
  QSvgRenderer renderer(path);
  if (!renderer.isValid())
    return QPixmap();
  const QSize phys(qRound(size * dpr), qRound(size * dpr));
  QImage img(phys, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::transparent);
  QPainter p(&img);
  renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(phys)));
  p.setCompositionMode(QPainter::CompositionMode_SourceIn);
  p.fillRect(img.rect(), color);
  p.end();
  QPixmap pm = QPixmap::fromImage(img);
  pm.setDevicePixelRatio(dpr);
  return pm;
}

QIcon themedIcon(const QString &name, const QColor &color, int size,
                 const QColor &checkedColor = QColor()) {
  // qlementine-icons 各图标并非四个档位都齐全（如 misc/library 仅有 16/）；
  // 先按目标尺寸选首选档位，缺失时回退其它档位并直接用 SVG 矢量光栅化。
  const int wantDir = size <= 12 ? 12 : size <= 16 ? 16 : size <= 24 ? 24 : 32;
  QString path;
  for (int dir : {wantDir, 16, 24, 12, 32}) {
    const QString candidate = QStringLiteral(":/qlementine/icons/%1/%2.svg").arg(dir).arg(name);
    if (QFile::exists(candidate)) {
      path = candidate;
      break;
    }
  }
  if (path.isEmpty())
    return QIcon();
  QIcon out;
  for (qreal dpr : {1.0, 1.5, 2.0}) {
    const QPixmap off = renderTintedSvg(path, size, color, dpr);
    out.addPixmap(off, QIcon::Normal, QIcon::Off);
    out.addPixmap(off, QIcon::Active, QIcon::Off);
    if (checkedColor.isValid()) {
      const QPixmap on = renderTintedSvg(path, size, checkedColor, dpr);
      out.addPixmap(on, QIcon::Normal, QIcon::On);
      out.addPixmap(on, QIcon::Active, QIcon::On);
    }
  }
  return out;
}

} // namespace

QIcon icon(const QString &name, const QColor &color, int size) { return themedIcon(name, color, size); }
QIcon icon(const QString &name, int size) {
  return themedIcon(name, tokens().textMuted, size, tokens().onPrimary);
}

QIcon qgisIcon(const QString &name) { return PaleoIcons::qgisTheme(name); }

void paintRect(QWidget *w, const QColor &c) {
  QPainter p(w);
  p.fillRect(w->rect(), c);
}

namespace {

class HLine final : public QWidget {
public:
  explicit HLine(QWidget *parent = nullptr) : QWidget(parent) {
    setFixedHeight(1);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }
  void paintEvent(QPaintEvent *) override { paintRect(this, tokens().border); }
};

class VLine final : public QWidget {
public:
  explicit VLine(QWidget *parent = nullptr) : QWidget(parent) {
    setFixedWidth(1);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }
  void paintEvent(QPaintEvent *) override { paintRect(this, tokens().border); }
};

} // namespace

QWidget *hline(QWidget *parent) { return new HLine(parent); }
QWidget *vline(QWidget *parent) { return new VLine(parent); }

QString adsStyleSheet() {
  const auto &t = tokens();
  return QStringLiteral(
      "ads--CDockContainerWidget { background: %1; }"
      "ads--CDockSplitter::handle { background: %2; }"
      "ads--CDockAreaWidget { background: %3; border: none; }"
      "ads--CDockAreaTitleBar { background: %3; border: none; min-height: 32px; }"
      "ads--CDockAreaTabBar { background: %3; }"
      "ads--CDockWidgetTab { background: %3; border: none; border-right: 1px solid %2; "
      "  padding: 0 8px; min-height: 31px; max-height: 31px; }"
      "ads--CDockWidgetTab[activeTab=\"true\"] { background: %1; "
      "  border-top: 2px solid %4; }"
      "ads--CDockWidgetTab QLabel { color: %5; }"
      "ads--CDockWidgetTab[activeTab=\"true\"] QLabel { color: %6; }"
      "ads--CDockWidgetTab[focused=\"true\"] { border-top-color: %4; }"
      "ads--CDockWidget { background: %1; border: none; }"
      "QScrollArea#dockWidgetScrollArea { padding: 0px; border: none; background: %1; }"
      "ads--CFloatingDockContainer { background: %1; }")
      .arg(t.surface.name(), t.border.name(), t.surfaceAlt.name(), t.primary.name(),
           t.textMuted.name(), t.text.name());
}

} // namespace spike
