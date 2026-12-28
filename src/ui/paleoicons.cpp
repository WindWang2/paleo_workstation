// 层：视图
#include "paleoicons.h"
#include "paleotheme_tokens.h"

#include <QAbstractButton>
#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSvgRenderer>
#include <oclero/qlementine/icons/QlementineIcons.hpp>
#include <qgsapplication.h>

namespace
{
enum class Glyph { Source, Maximize, Restore, Inactive, DataLine, Assistant };

// A four-point sparkle stays recognizable on a toolbar and in the larger welcome view.
void drawSparkle(QPainter &painter, QPointF center, qreal radius)
{
  QPainterPath path;
  path.moveTo(center.x(), center.y() - radius);
  path.quadTo(center, center + QPointF(radius, 0));
  path.quadTo(center, center + QPointF(0, radius));
  path.quadTo(center, center - QPointF(radius, 0));
  path.quadTo(center, center - QPointF(0, radius));
  painter.drawPath(path);
}

// QGIS 的 SVG 画布档位，不是 UI 间距：保留上游 16/20/24/32 尺寸契约。
const QList<QSize> glyphSizes{QSize(16, 16), QSize(20, 20), QSize(24, 24), QSize(32, 32)};

class ThemeIconEngine final : public QIconEngine
{
public:
  ThemeIconEngine(QIcon source, Glyph glyph = Glyph::Source, bool forceDark = false, QColor dataColor = {})
      : m_source(std::move(source)), m_glyph(glyph), m_forceDark(forceDark), m_dataColor(dataColor) {}

  QString iconName() override { return QStringLiteral("PaleoThemeIcon"); }
  QIconEngine *clone() const override { return new ThemeIconEngine(*this); }
  QList<QSize> availableSizes(QIcon::Mode mode, QIcon::State state) override
  {
    const auto sizes = m_source.availableSizes(mode, state);
    return sizes.isEmpty() ? glyphSizes : sizes;
  }
  QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
  {
    return scaledPixmap(size, mode, state, 1.0);
  }
  QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state,
                       qreal scale) override
  {
    const auto theme = m_forceDark ? PaleoTheme::Theme::Dark : PaleoTheme::currentTheme();
    const auto &t = PaleoTheme::tokens(theme);
    QPixmap pm;
    if (m_glyph == Glyph::Source)
    {
      pm = m_source.pixmap(size, scale, QIcon::Normal, state);
      if (pm.isNull()) return pm;
      if (theme == PaleoTheme::Theme::Dark || mode == QIcon::Disabled)
      {
        // #481 P3-2：逐像素 CPU 重着色按（尺寸/DPR/模式/状态/主题）缓存
        //——ribbon hover 反复取图不再每像素重算；键空间受限于标准档位
        //（尺寸×模式×状态×主题），有界。
        const QString key = QStringLiteral("%1x%2@%3|%4|%5|%6")
                                .arg(size.width()).arg(size.height())
                                .arg(double(scale))
                                .arg(int(mode)).arg(int(state)).arg(int(theme));
        const auto hit = m_recolorCache.constFind(key);
        if (hit != m_recolorCache.constEnd())
          return hit.value();
        QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y)
          for (int x = 0; x < img.width(); ++x)
          {
            const QRgb c = img.pixel(x, y);
            if (!qAlpha(c)) continue;
            const QColor ink = mode == QIcon::Disabled ? t.textDisabled : t.textMuted;
            img.setPixel(x, y, mode == QIcon::Disabled
                ? qRgba(ink.red(), ink.green(), ink.blue(), qAlpha(c))
                // 保留原生图标的亮部、色彩与内部轮廓；只提亮近黑的中性描线。
                : (qMax(qRed(c), qMax(qGreen(c), qBlue(c))) -
                       qMin(qRed(c), qMin(qGreen(c), qBlue(c))) < 48 &&
                   qGray(c) < qGray(ink.rgb()) / 2
                    ? qRgba(ink.red(), ink.green(), ink.blue(), qAlpha(c)) : c));
          }
        pm = QPixmap::fromImage(img);
        pm.setDevicePixelRatio(scale);
        m_recolorCache.insert(key, pm);
      }
      return pm;
    }

    pm = QPixmap(size * scale);
    pm.setDevicePixelRatio(scale);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    // 线稿用 SVG 同级比例（原有形状与留白），随 DPR 光栅化而非放大位图。
    const qreal s = qMin(size.width(), size.height());
    p.translate((size.width() - s) / 2.0, (size.height() - s) / 2.0);
    QPen pen(mode == QIcon::Disabled ? t.textDisabled : t.text);
    pen.setWidthF(qMax(1.1, s * 0.085));
    pen.setJoinStyle(Qt::MiterJoin);
    p.setPen(pen);
    if (m_glyph == Glyph::Assistant)
    {
      p.setPen(Qt::NoPen);
      p.setBrush(pen.color());
      drawSparkle(p, QPointF(s * 0.42, s * 0.57), s * 0.40);
      drawSparkle(p, QPointF(s * 0.79, s * 0.24), s * 0.21);
    }
    else if (m_glyph == Glyph::Inactive)
    {
      p.setPen(Qt::NoPen);
      p.setBrush(t.textDisabled);
      p.drawEllipse(QRectF(s / 6.0, s / 6.0, s * 2.0 / 3.0, s * 2.0 / 3.0));
    }
    else if (m_glyph == Glyph::DataLine)
    {
      const QColor color = mode == QIcon::Disabled ? t.textDisabled : m_dataColor;
      const QColor halo = PaleoTheme::dataHaloColor(color, theme);
      if (halo.isValid())
      {
        p.setPen(QPen(halo, 4.0));
        p.drawLine(QPointF(s * 0.16, s * 0.5), QPointF(s * 0.84, s * 0.5));
      }
      p.setPen(QPen(color, 2.0));
      p.drawLine(QPointF(s * 0.16, s * 0.5), QPointF(s * 0.84, s * 0.5));
    }
    else if (m_glyph == Glyph::Maximize)
    {
      const qreal m = s * 0.16;
      p.setBrush(Qt::NoBrush);
      p.drawRect(QRectF(m, m, s - 2 * m, s - 2 * m));
    }
    else
    {
      p.drawRect(QRectF(s * 0.30, s * 0.10, s * 0.56, s * 0.56));
      p.setBrush(t.surface);
      p.drawRect(QRectF(s * 0.12, s * 0.32, s * 0.56, s * 0.56));
    }
    return pm;
  }
  void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
  {
    p->drawPixmap(rect, scaledPixmap(rect.size(), mode, state,
                                    p->device()->devicePixelRatioF()));
  }
private:
  QIcon m_source;
  Glyph m_glyph;
  bool m_forceDark;
  QColor m_dataColor;
  mutable QHash<QString, QPixmap> m_recolorCache; // #481 P3-2：重着色缓存
};

QString resolveShellSvgPath(const QString &name, int size)
{
  const int wantDir = size <= 12 ? 12 : size <= 16 ? 16 : size <= 24 ? 24 : 32;
  for (int dir : {wantDir, 16, 24, 12, 32})
  {
    const QString candidate =
        QStringLiteral(":/qlementine/icons/%1/%2.svg").arg(dir).arg(name);
    if (QFile::exists(candidate))
      return candidate;
  }
  return QString();
}

class ShellSvgIconEngine final : public QIconEngine
{
public:
  ShellSvgIconEngine(QString svgPath, int defaultSize, bool invertOnChecked)
      : m_svgPath(std::move(svgPath)),
        m_defaultSize(defaultSize),
        m_invertOnChecked(invertOnChecked) {}

  QString iconName() override { return QStringLiteral("PaleoShellSvgIcon"); }
  QIconEngine *clone() const override { return new ShellSvgIconEngine(*this); }

  QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override
  {
    return {QSize(m_defaultSize, m_defaultSize), QSize(16, 16), QSize(24, 24), QSize(32, 32)};
  }

  QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
  {
    return scaledPixmap(size, mode, state, 1.0);
  }

  QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state,
                       qreal scale) override
  {
    if (m_svgPath.isEmpty() || size.isEmpty())
      return QPixmap();
    const auto theme = PaleoTheme::currentTheme();
    const QString key = QStringLiteral("%1x%2@%3|%4|%5|%6")
                            .arg(size.width()).arg(size.height())
                            .arg(double(scale))
                            .arg(int(mode)).arg(int(state)).arg(int(theme));
    const auto hit = m_cache.constFind(key);
    if (hit != m_cache.constEnd())
      return hit.value();

    const auto &t = PaleoTheme::tokens(theme);
    QColor color = t.textMuted;
    if (mode == QIcon::Disabled)
      color = t.textDisabled;
    else if (state == QIcon::On)
      color = m_invertOnChecked ? t.onPrimary : t.primaryText;

    QSvgRenderer renderer(m_svgPath);
    if (!renderer.isValid())
      return QPixmap();
    const QSize phys(qMax(1, qRound(size.width() * scale)),
                     qMax(1, qRound(size.height() * scale)));
    QImage img(phys, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(phys)));
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(img.rect(), color);
    p.end();
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(scale);
    m_cache.insert(key, pm);
    return pm;
  }

  void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
  {
    p->drawPixmap(rect, scaledPixmap(rect.size(), mode, state,
                                    p->device()->devicePixelRatioF()));
  }

private:
  QString m_svgPath;
  int m_defaultSize = 16;
  bool m_invertOnChecked = true;
  mutable QHash<QString, QPixmap> m_cache;
};
} // namespace

QIcon PaleoIcons::themed(const QIcon &icon)
{
  return icon.isNull() || icon.name() == QStringLiteral("PaleoThemeIcon")
             ? icon : QIcon(new ThemeIconEngine(icon));
}

QIcon PaleoIcons::qgisTheme(const QString &name)
{
  return themed(QgsApplication::getThemeIcon(QStringLiteral("/") + name));
}

QIcon PaleoIcons::shellIcon(const QString &name, int size, bool invertOnChecked)
{
  static const bool iconThemeReady = [] {
    oclero::qlementine::icons::initializeIconTheme();
    return true;
  }();
  Q_UNUSED(iconThemeReady);

  const QString path = resolveShellSvgPath(name, size);
  if (path.isEmpty())
    return QIcon();
  return QIcon(new ShellSvgIconEngine(path, size, invertOnChecked));
}

QIcon PaleoIcons::tintForDarkTheme(const QIcon &icon)
{
  return icon.isNull() ? icon : QIcon(new ThemeIconEngine(icon, Glyph::Source, true));
}

QIcon PaleoIcons::maximize() { return QIcon(new ThemeIconEngine({}, Glyph::Maximize)); }
QIcon PaleoIcons::restore() { return QIcon(new ThemeIconEngine({}, Glyph::Restore)); }

QSize PaleoIcons::toolbarSize() { return QSize(18, 18); }

QIcon PaleoIcons::commandIcon(const QString &command)
{
  if (command == QLatin1String("aiAssistant"))
    return QIcon(new ThemeIconEngine({}, Glyph::Assistant));
  static const struct Entry { const char *command; const char *icon; } entries[] = {
      {"baseMapShow", "mActionShowAllLayers.svg"},
      {"baseMapStart", "mActionStart.svg"},
      {"cancelRunButton", "mActionCancelEdits.svg"},
      {"dataRedoButton", "mActionRedo.svg"},
      {"dataUndoButton", "mActionUndo.svg"},
      {"extractWellFactorsButton", "mIconPointLayer.svg"},
      {"factorCancelButton", "mActionCancelEdits.svg"},
      {"factorNextStepButton", "mActionZoomToSelected.svg"},
      {"factorOneClickButton", "processingModel.svg"},
      {"factorTaskCenterButton", "mActionHistory.svg"},
      {"generateFactorButton", "mActionStart.svg"},
      {"healthCheckButton", "mActionIdentify.svg"},
      {"importAddData", "mActionAdd.svg"},
      {"importBoundary", "mActionCapturePolygon.svg"},
      {"importFiles", "mActionFileOpen.svg"},
      {"importFolder", "mIconFolderOpen.svg"},
      {"importLedgerButton", "mActionHistory.svg"},
      {"importOfflineBasemap", "mIconRasterLayer.svg"},
      {"importPaleomap", "mActionAddLayer.svg"},
      {"importPaleomapFolder", "mIconFolderOpen.svg"},
      {"importSeismic", "mIconRasterLayer.svg"},
      {"importWellLogs", "mLayoutItemElevationProfile.svg"},
      {"importWells", "mActionCapturePoint.svg"},
      {"listViewButton", "mActionOpenTable.svg"},
      {"maintainWellFactorsButton", "mActionOpenTable.svg"},
      {"mamclButton", "processingAlgorithm.svg"},
      {"openSeismicSectionButton", "mIconRasterLayer.svg"},
      {"openWellFaciesButton", "mLayoutItemElevationProfile.svg"},
      {"recomputeWellFactorsButton", "mActionRefresh.svg"},
      {"runButton", "mActionStart.svg"},
      {"subIntervalSchemeCombo", "mIconPolygonLayer.svg"},
      {"subIntervalRevisionCombo", "mActionHistory.svg"},
      {"subIntervalSchemePrev", "mActionArrowLeft.svg"},
      {"subIntervalSchemeNext", "mActionArrowRight.svg"},
      {"subIntervalRevisionPrev", "mActionArrowLeft.svg"},
      {"subIntervalRevisionNext", "mActionArrowRight.svg"},

      {"storageGovernanceButton", "mActionOptions.svg"},
      {"treeViewButton", "mActionShowAllLayers.svg"},
      {"workbench.cancel", "mActionCancelEdits.svg"},
      {"workbench.checkTopology", "mActionIdentify.svg"},
      {"workbench.compose", "processingAlgorithm.svg"},
      {"workbench.consistency", "mActionOpenTable.svg"},
      {"workbench.contours", "mActionAddLayer.svg"},
      {"workbench.copy", "mActionEditCopy.svg"},
      {"workbench.delete", "mActionDeleteSelected.svg"},
      {"workbench.draw", "mActionCapturePolygon.svg"},
      {"workbench.exportMap", "mActionSaveAsPDF.svg"},
      {"workbench.exportVector", "mActionSharingExport.svg"},
      {"workbench.factor", "processingModel.svg"},
      {"workbench.import", "mActionAddLayer.svg"},
      {"workbench.polygonize", "mActionCapturePolygon.svg"},
      {"workbench.predict", "mActionStart.svg"},
      {"workbench.referencePanel", "mActionShowAllLayers.svg"},
      {"workbench.show", "mActionZoomToSelected.svg"},
      {"workbench.welltracks", "mLayoutItemElevationProfile.svg"},
  };
  for (const auto &entry : entries)
    if (command == QLatin1String(entry.command))
      return qgisTheme(QLatin1String(entry.icon));
  return {};
}

int PaleoIcons::applyCommandIcons(QWidget *root)
{
  if (!root)
    return 0;
  int applied = 0;
  for (auto *button : root->findChildren<QAbstractButton *>())
  {
    if (!button->icon().isNull())
      continue;
    const QIcon icon = commandIcon(button->objectName());
    if (icon.isNull())
      continue;
    button->setIcon(icon);
    button->setIconSize(toolbarSize());
    ++applied;
  }
  return applied;
}

QIcon PaleoIcons::inactive() { return QIcon(new ThemeIconEngine({}, Glyph::Inactive)); }
QIcon PaleoIcons::dataLine(const QColor &color)
{ return QIcon(new ThemeIconEngine({}, Glyph::DataLine, false, color)); }
