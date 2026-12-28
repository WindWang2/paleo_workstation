// 层：视图
// token 例外：DESIGN 地质文档纸面例外：输出井柱状图/图例的固定纸面与数据标记。（tools/ui-token-exceptions.json 精确计数）。
#include "ui/paleotheme_tokens.h"
#include "exportengine.h"

#include <QDate>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPdfWriter>
#include <QClipboard>
#include <QApplication>
#include <QPrinterInfo>
#include <QCoreApplication>
#include <QSvgGenerator>

#include "wellcompositecanvas.h"

namespace WellComposite
{

namespace {

QString trExport(const char *text)
{
  return QCoreApplication::translate("WellCompositeExport", text);
}

// 参与导出的道（可见 + 打印开关开）
QList<std::shared_ptr<WellTrack>> exportableTracks(const WellCompositeCanvas &canvas)
{
  QList<std::shared_ptr<WellTrack>> out;
  for (const auto &t : canvas.tracks())
    if (t && t->isVisible() && t->isPrintIncluded())
      out << t;
  return out;
}

qreal exportTracksWidth(const QList<std::shared_ptr<WellTrack>> &tracks)
{
  qreal w = 0.0;
  for (const auto &t : tracks)
    w += t->width();
  return w;
}

// D4.12 导出档曲线线宽（屏幕 1px → 导出 +1 加粗）
class CurvePenGuard
{
public:
  explicit CurvePenGuard(const QList<std::shared_ptr<WellTrack>> &tracks) : m_tracks(tracks)
  {
    // 按 track 保存快照——扁平数组恢复时第二个 track 会错读到第一个 track 的线宽
    for (const auto &t : tracks)
    {
      if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
      {
        QVector<CurveData> cs = ct->curves();
        QVector<float> snapshot;
        snapshot.reserve(cs.size());
        for (auto &c : cs)
        {
          snapshot.append(c.penWidth);
          c.penWidth = c.penWidth + 1.0f;
        }
        m_saved.insert(ct.get(), snapshot);
        ct->setCurves(cs);
      }
    }
  }
  ~CurvePenGuard()
  {
    for (const auto &t : m_tracks)
    {
      if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
      {
        auto it = m_saved.constFind(ct.get());
        if (it == m_saved.constEnd())
          continue;
        QVector<CurveData> cs = ct->curves();
        for (int i = 0; i < cs.size() && i < it.value().size(); ++i)
          cs[i].penWidth = it.value().at(i);
        ct->setCurves(cs);
      }
    }
  }

private:
  QList<std::shared_ptr<WellTrack>> m_tracks;
  QHash<CurveTrack *, QVector<float>> m_saved;
};

} // namespace

void ExportEngine::applyExportRenderHints(QPainter &painter)
{
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setRenderHint(QPainter::TextAntialiasing, true);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
}

QStringList ExportEngine::headerLines(const Options &opt)
{
  // 固定 context「WellCompositeExport」：导出成品是纸面文档而非界面控件，
  // 与 exportCanvas 的 translate 调用同一 context，同一出口只有一套翻译口径。
  return {
      QCoreApplication::translate("WellCompositeExport", "井名: %1")
          .arg(opt.wellName.isEmpty() ? QStringLiteral("—") : opt.wellName),
      QCoreApplication::translate("WellCompositeExport", "工程: %1")
          .arg(opt.projectName.isEmpty() ? QStringLiteral("—") : opt.projectName),
      QCoreApplication::translate("WellCompositeExport", "日期: %1")
          .arg(QDate::currentDate().toString(Qt::ISODate)),
      QCoreApplication::translate("WellCompositeExport", "比例尺: %1").arg(opt.scaleRatio),
  };
}

QString ExportEngine::resolvedScaleRatio(const Options &opt, double depthSpan,
                                         double reservedHeightPx, bool *clampedOut)
{
  bool okDenom = false;
  const int denom = opt.scaleRatio.startsWith(QLatin1String("1:"))
                        ? opt.scaleRatio.mid(2).toInt(&okDenom)
                        : 500;
  const int usedDenom = okDenom && denom > 0 ? denom : 500;
  const double pxPerMeter = 39.3701 * opt.dpi / usedDenom;
  const double span = qMax(1.0, depthSpan);
  const double room = 16384.0 - reservedHeightPx;
  const double cap = room > 0.0 ? room / span : pxPerMeter;
  const bool clamped = cap + 1e-9 < pxPerMeter;
  if (clampedOut)
    *clampedOut = clamped;
  if (!clamped)
    return opt.scaleRatio;
  const int effDenom = qMax(1, qRound(39.3701 * opt.dpi / cap));
  return QCoreApplication::translate("WellCompositeExport", "1:%1（已按高度上限折减）")
      .arg(effDenom);
}

// ----------------------------------------------------------------------------
// D4.4 LegendGenerator
// ----------------------------------------------------------------------------
QList<LegendGenerator::LegendEntry> LegendGenerator::collect(
    const ComprehensiveWellData &data, const QList<std::shared_ptr<WellTrack>> &tracks)
{
  QList<LegendEntry> entries;

  // 岩性（花纹名去重按首现序）
  QStringList seenLitho;
  for (const auto &li : data.lithologyIntervals)
  {
    if (li.lithoName.isEmpty() || seenLitho.contains(li.lithoName))
      continue;
    seenLitho << li.lithoName;
    const QBrush b = LithologyPatternFactory::getBrush(li.lithoName);
    QPixmap swatch = b.texture().isNull() ? QPixmap(14, 14) : b.texture().scaled(14, 14);
    if (swatch.isNull())
    {
      swatch = QPixmap(14, 14);
      swatch.fill(li.baseColor);
    }
    LegendEntry e;
    e.symbol = li.lithoName;
    e.detail = QCoreApplication::translate("WellCompositeExport", "岩性");
    e.swatch = li.baseColor;
    entries << e;
  }

  // 微相纹理（去重）
  QStringList seenFacies;
  for (const auto &fi : data.faciesIntervals)
  {
    const QString name = fi.microFacies.isEmpty() ? fi.subFacies : fi.microFacies;
    if (name.isEmpty() || seenFacies.contains(name))
      continue;
    seenFacies << name;
    LegendEntry e;
    e.symbol = name;
    e.detail = QCoreApplication::translate("WellCompositeExport", "微相");
    e.swatch = fi.microColor;
    entries << e;
  }

  // 曲线（量程 + 单位；以画布上实际在场的道为准）
  for (const auto &t : tracks)
  {
    auto ct = std::dynamic_pointer_cast<CurveTrack>(t);
    if (!ct)
      continue;
    for (const auto &c : ct->curves())
    {
      LegendEntry e;
      e.symbol = c.name;
      e.detail = QStringLiteral("%1~%2 %3")
                     .arg(QString::number(c.minScale, 'f', 0), QString::number(c.maxScale, 'f', 0),
                          c.unit.isEmpty() ? QStringLiteral("—") : c.unit);
      e.swatch = c.color;
      e.isLine = true;
      entries << e;
    }
  }

  // 标志层
  for (const auto &m : data.standardHorizons)
  {
    LegendEntry e;
    e.symbol = m.second;
    e.detail = QCoreApplication::translate("WellCompositeExport", "%1 m 标志层")
                   .arg(QString::number(m.first, 'f', 1));
    e.swatch = QColor(QStringLiteral("#B45309"));
    entries << e;
  }

  return entries;
}

qreal LegendGenerator::paint(QPainter &painter, const QRectF &rect,
                             const QList<LegendEntry> &entries)
{
  if (entries.isEmpty())
    return 0.0;

  painter.save();
  ExportEngine::applyExportRenderHints(painter);

  QFont f = painter.font();
  f.setPointSize(PaleoTheme::tokens().labelPt);
  painter.setFont(f);
  const QFontMetrics fm(f);

  const qreal rowH = 20.0;
  const int rowsPerCol = qMax(1, static_cast<int>(rect.height() / rowH));
  // D.10 图例不再静默丢行：列数按条目数自适应（下限 2 列保持既有版面），
  // 超过 2×每列行数的条目分更多列绘制——岩性名/曲线/标志层稍多的井，导出
  // 的 PDF/PNG/SVG 图例与 textLines 逐条一致，不再缺行且无提示。
  const int cols = qMax(2, static_cast<int>((entries.size() + rowsPerCol - 1) / rowsPerCol));
  const qreal colW = rect.width() / static_cast<qreal>(cols);

  painter.setPen(PaleoTheme::tokens(PaleoTheme::Theme::Light).text);
  for (int i = 0; i < entries.size(); ++i)
  {
    const int col = i / rowsPerCol;
    const int row = i % rowsPerCol;
    const qreal x = rect.left() + col * colW;
    const qreal y = rect.top() + row * rowH;
    const QRectF symbolRect(x + 2, y + 3, 14, 14);

    if (entries.at(i).isLine)
    {
      painter.setPen(QPen(entries.at(i).swatch, 2.0));
      painter.drawLine(QPointF(symbolRect.left(), symbolRect.center().y()),
                       QPointF(symbolRect.right(), symbolRect.center().y()));
    }
    else
    {
      painter.fillRect(symbolRect, entries.at(i).swatch);
      painter.setPen(QColor(QStringLiteral("#9AA7B4")));
      painter.drawRect(symbolRect);
    }

    painter.setPen(PaleoTheme::tokens(PaleoTheme::Theme::Light).text);
    const QString text = QStringLiteral("%1 %2").arg(entries.at(i).symbol, entries.at(i).detail);
    painter.drawText(QRectF(symbolRect.right() + 5, y, colW - 25, rowH),
                     Qt::AlignVCenter | Qt::ElideRight, text);
  }
  painter.restore();
  return rowsPerCol * rowH;
}

QStringList LegendGenerator::textLines(const QList<LegendEntry> &entries)
{
  QStringList lines;
  for (const auto &e : entries)
    lines << QStringLiteral("%1\t%2").arg(e.symbol, e.detail);
  return lines;
}

// ----------------------------------------------------------------------------
// 道区域绘制（PDF/PNG/SVG 共用）
// ----------------------------------------------------------------------------
namespace {

void paintTracksRegion(QPainter &p, const QList<std::shared_ptr<WellTrack>> &tracks,
                       double topDepth, double bottomDepth, double pxPerMeter,
                       const QPointF &origin, qreal headerRowH)
{
  qreal x = origin.x();
  for (const auto &t : tracks)
  {
    const QRectF headerRect(x, origin.y(), t->width(), headerRowH);
    QString savedTitle;
    const bool feetTitle = prepareFeetDepthTitle(t, &savedTitle);
    t->paintHeader(p, headerRect, -1.0);
    if (feetTitle)
      t->setTitle(savedTitle);

    const QRectF bodyRect(x, origin.y() + headerRowH, t->width(),
                          (bottomDepth - topDepth) * pxPerMeter);
    paintBodyRespectingDepthUnit(p, t, bodyRect, topDepth, bottomDepth, pxPerMeter);
    x += t->width();
  }
}

void paintPageHeader(QPainter &p, const QRectF &rect, const ExportEngine::Options &opt,
                     int pageNo, int totalPages)
{
  p.save();
  const QStringList lines = ExportEngine::headerLines(opt);
  QFont f = p.font();
  f.setPointSize(PaleoTheme::tokens().bodyPt);
  f.setBold(true);
  p.setFont(f);
  p.setPen(PaleoTheme::tokens(PaleoTheme::Theme::Light).text);
  p.drawText(rect.adjusted(0, 0, -60, -rect.height() + 18), Qt::AlignLeft | Qt::AlignVCenter,
             lines.join(QStringLiteral("   |   ")));

  f.setPointSize(PaleoTheme::tokens().labelPt);
  f.setBold(false);
  p.setFont(f);
  p.setPen(PaleoTheme::tokens(PaleoTheme::Theme::Light).textMuted);
  p.drawText(QRectF(rect.right() - 120, rect.top(), 120, 18), Qt::AlignRight | Qt::AlignVCenter,
             QCoreApplication::translate("WellCompositeExport", "页 %1/%2")
                 .arg(pageNo).arg(totalPages));
  p.setPen(PaleoTheme::tokens(PaleoTheme::Theme::Light).border);
  p.drawLine(rect.bottomLeft(), rect.bottomRight());
  p.restore();
}

} // namespace

// ----------------------------------------------------------------------------
// D4.6 PNG 渲染
// ----------------------------------------------------------------------------
namespace {

// 图例区预留高度（与 exportToPagedDevice 的 legendBlockH 同口径）
constexpr qreal kLegendBlockH = 150.0;
constexpr qreal kHeaderRowH = 72.0;

} // namespace

QImage ExportEngine::renderToImage(const WellCompositeCanvas &canvas,
                                   const ComprehensiveWellData &data, const Options &opt,
                                   QString *errorOut)
{
  const QList<std::shared_ptr<WellTrack>> tracks = exportableTracks(canvas);
  if (tracks.isEmpty())
  {
    if (errorOut)
      *errorOut = trExport("无可导出的道（全部隐藏或关闭打印）");
    return QImage();
  }

  bool okDenom = false;
  const int denom = opt.scaleRatio.startsWith(QLatin1String("1:"))
                        ? opt.scaleRatio.mid(2).toInt(&okDenom)
                        : 500;
  const double pxPerMeter = 39.3701 * opt.dpi / (okDenom && denom > 0 ? denom : 500);

  const double span = qMax(1.0, opt.bottomDepth - opt.topDepth);
  const qreal headerRowH = kHeaderRowH;
  const qreal width = exportTracksWidth(tracks) + 2.0;
  // 页眉块与图例块按同一口径预留（D4.6 修复：旧实现只按 headerRowH + 数据区
  // 定高，随后把图例画在 img.height()-150 上——白底图例直接覆盖井柱体区，
  // 井底一段深度不出现在成品里）。
  const qreal headBlockH = opt.includeHeader ? 24.0 : 2.0;
  const qreal legendBlockH = opt.includeLegend ? kLegendBlockH : 0.0;

  // QImage 高度上限保护（>16384px 时按上限折减等效分辨率）
  const double maxH = 16384.0;
  const double fixedH = headBlockH + headerRowH + legendBlockH;
  const double effPpm = std::min(pxPerMeter, (maxH - fixedH) / span);
  const qreal height = headBlockH + headerRowH + span * effPpm + legendBlockH;

  QImage img(qMax(64, qRound(width)), qMax(64, qRound(height)), QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);

  QPainter p(&img);
  if (!p.isActive())
  {
    if (errorOut)
      *errorOut = trExport("无法创建位图画布（%1×%2）").arg(img.width()).arg(img.height());
    return QImage();
  }
  applyExportRenderHints(p);
  CurvePenGuard penGuard(tracks);

  if (opt.includeHeader)
  {
    Options headerOpt = opt;
    bool clamped = false;
    headerOpt.scaleRatio = resolvedScaleRatio(opt, span, fixedH, &clamped);
    paintPageHeader(p, QRectF(1, 1, width - 2, 20), headerOpt, 1, 1);
  }

  const QPointF origin(1.0, headBlockH);
  paintTracksRegion(p, tracks, opt.topDepth, opt.bottomDepth, effPpm, origin, headerRowH);

  if (opt.includeLegend)
  {
    const QList<LegendGenerator::LegendEntry> entries = LegendGenerator::collect(data, tracks);
    const QRectF legendRect(1.0, img.height() - legendBlockH, width - 2.0, legendBlockH);
    p.fillRect(legendRect, Qt::white);
    LegendGenerator::paint(p, legendRect, entries);
  }

  p.end();
  return img;
}

// ----------------------------------------------------------------------------
// D4.9 预览
// ----------------------------------------------------------------------------
QImage ExportEngine::renderPreview(const WellCompositeCanvas &canvas,
                                   const ComprehensiveWellData &data, int heightPx)
{
  Options opt;
  opt.topDepth = canvas.minDepth();
  opt.bottomDepth = canvas.maxDepth();
  opt.includeHeader = false;
  opt.includeLegend = false;
  opt.dpi = 96;
  opt.scaleRatio = QStringLiteral("1:5000"); // 预览快览低清档

  // 按给定高度反推等效 ppm
  const QList<std::shared_ptr<WellTrack>> tracks = exportableTracks(canvas);
  if (tracks.isEmpty())
    return QImage();

  QImage img = renderToImage(canvas, data, opt);
  if (img.isNull())
    return img;
  if (heightPx > 0 && img.height() != heightPx)
    img = img.scaledToHeight(heightPx, Qt::SmoothTransformation);
  return img;
}

// ----------------------------------------------------------------------------
// D4.5 PDF 矢量多页导出
// ----------------------------------------------------------------------------
QString ExportEngine::exportCanvas(const WellCompositeCanvas &canvas,
                                   const ComprehensiveWellData &data, Format format,
                                   const QString &path, const Options &opt)
{
  const QList<std::shared_ptr<WellTrack>> tracks = exportableTracks(canvas);
  if (tracks.isEmpty())
    return trExport("无可导出的道（全部隐藏或关闭打印）");

  const qreal headerRowH = kHeaderRowH;

  if (format == Format::Png)
  {
    QString err;
    const QImage img = renderToImage(canvas, data, opt, &err);
    if (img.isNull())
      return err.isEmpty() ? trExport("渲染失败") : err;
    if (!img.save(path))
      return trExport("无法写入文件: %1").arg(path);
    return QString();
  }

  if (format == Format::Svg)
  {
    // 与 renderToImage 同口径按 DPI/比例尺换算像素密度，并应用 16384px 高度折减与图头同步。
    bool okDenom = false;
    const int denom = opt.scaleRatio.startsWith(QLatin1String("1:"))
                          ? opt.scaleRatio.mid(2).toInt(&okDenom)
                          : 500;
    const double pxPerMeter = 39.3701 * opt.dpi / (okDenom && denom > 0 ? denom : 500);
    const double span = qMax(1.0, opt.bottomDepth - opt.topDepth);
    const qreal headBlockH = opt.includeHeader ? 24.0 : 2.0;
    const qreal legendBlockH = opt.includeLegend ? kLegendBlockH : 0.0;
    const double fixedH = headBlockH + headerRowH + legendBlockH;
    const double effPpm = std::min(pxPerMeter, (16384.0 - fixedH) / span);
    const double dataH = span * effPpm;
    QSvgGenerator gen;
    gen.setFileName(path);
    gen.setResolution(opt.dpi);
    gen.setSize(QSize(qMax(64, qRound(exportTracksWidth(tracks) + 2)),
                      qMax(64, qRound(fixedH + dataH))));
    gen.setViewBox(QRect(0, 0, gen.size().width(), gen.size().height()));
    gen.setTitle(QCoreApplication::translate("WellCompositeExport", "综合柱状图 %1").arg(opt.wellName));
    QPainter p(&gen);
    if (!p.isActive())
      return trExport("无法写入文件: %1").arg(path);
    applyExportRenderHints(p);
    CurvePenGuard penGuard(tracks);
    if (opt.includeHeader)
    {
      Options headerOpt = opt;
      bool clamped = false;
      headerOpt.scaleRatio = resolvedScaleRatio(opt, span, fixedH, &clamped);
      paintPageHeader(p, QRectF(1, 1, gen.size().width() - 2, 20), headerOpt, 1, 1);
    }
    paintTracksRegion(p, tracks, opt.topDepth, opt.bottomDepth, effPpm,
                      QPointF(1.0, headBlockH), headerRowH);
    if (opt.includeLegend)
    {
      const auto entries = LegendGenerator::collect(data, tracks);
      LegendGenerator::paint(p, QRectF(1, gen.size().height() - legendBlockH,
                                       gen.size().width() - 2, legendBlockH), entries);
    }
    if (!p.end())
      return trExport("SVG 写入失败: %1").arg(path);
    return QString();
  }

  // ---- PDF（QPdfWriter 矢量，多页；D3 后与原生打印共用分页管线）----
  QPdfWriter writer(path);
  writer.setResolution(opt.dpi);
  writer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Portrait,
                                   QMarginsF(12, 14, 12, 14), QPageLayout::Millimeter));
  writer.setTitle(QCoreApplication::translate("WellCompositeExport", "综合柱状图 %1").arg(opt.wellName));
  writer.setCreator(QStringLiteral("Paleo Workstation"));
  return exportToPagedDevice(canvas, data, writer, opt);
}

QString ExportEngine::exportToPagedDevice(const WellCompositeCanvas &canvas,
                                          const ComprehensiveWellData &data,
                                          QPagedPaintDevice &device, const Options &opt)
{
  const QList<std::shared_ptr<WellTrack>> tracks = exportableTracks(canvas);
  if (tracks.isEmpty())
    return trExport("无可导出的道（全部隐藏或关闭打印）");

  const qreal headerRowH = kHeaderRowH;

  QPainter p(&device);
  // 设备不可写（路径无权限/磁盘满/打印端口失效）时 QPainter 构造成功但不
  // active——旧实现继续绘制，全部绘制调用静默丢弃后返回空串（=成功）。
  if (!p.isActive())
    return trExport("无法打开输出设备（绘图未启动）");
  applyExportRenderHints(p);
  CurvePenGuard penGuard(tracks);

  // 设备实际分辨率优先（QPrinter 300/QPrinterInfo 高分辨率档与 opt.dpi 可能
  // 不同——比例尺语义按设备 dpi 换算，不按导出参数硬套）。
  const int dpi = device.logicalDpiY() > 0 ? device.logicalDpiY() : opt.dpi;
  bool okDenom = false;
  const int denom = opt.scaleRatio.startsWith(QLatin1String("1:"))
                        ? opt.scaleRatio.mid(2).toInt(&okDenom)
                        : 500;
  const double pxPerMeter = 39.3701 * dpi / (okDenom && denom > 0 ? denom : 500);

  const QRectF pageRect = QRectF(0, 0, device.width(), device.height());
  const qreal headBlockH = opt.includeHeader ? 26.0 : 2.0;
  const qreal legendBlockH = opt.includeLegend ? kLegendBlockH : 2.0;
  const qreal contentH = pageRect.height() - headBlockH - legendBlockH - 4.0;

  // D4.8 分页策略：metersPerPage 自适应（0 = 按页面容量）
  const double pageMeters = opt.metersPerPage > 0.0
                                ? opt.metersPerPage
                                : std::max(10.0, contentH / pxPerMeter);
  const double totalSpan = std::max(1.0, opt.bottomDepth - opt.topDepth);
  const int totalPages = qMax(1, static_cast<int>(std::ceil(totalSpan / pageMeters)));

  for (int page = 0; page < totalPages; ++page)
  {
    if (page > 0)
      device.newPage();

    const double pTop = opt.topDepth + page * pageMeters;
    const double pBottom = std::min(opt.bottomDepth, pTop + pageMeters);
    const QRectF thisPageRect = QRectF(0, 0, device.width(), device.height());

    if (opt.includeHeader)
      paintPageHeader(p, QRectF(thisPageRect.left() + 1, thisPageRect.top() + 2,
                                thisPageRect.width() - 2, 20),
                      opt, page + 1, totalPages);

    paintTracksRegion(p, tracks, pTop, pBottom, pxPerMeter,
                      QPointF(1.0, headBlockH), headerRowH);

    if (opt.includeLegend && page == totalPages - 1)
    {
      const auto entries = LegendGenerator::collect(data, tracks);
      const QRectF legendRect(thisPageRect.left() + 1,
                              thisPageRect.bottom() - legendBlockH - 2,
                              thisPageRect.width() - 2, legendBlockH);
      p.fillRect(legendRect, Qt::white);
      LegendGenerator::paint(p, legendRect, entries);
    }
  }
  // end() 的返回值一并纳入判断：矢量设备（PDF/打印）写入失败时它返回 false
  if (!p.end())
    return trExport("写入输出设备失败");
  return QString();
}

bool ExportEngine::nativePrintAvailable()
{
  return !QPrinterInfo::availablePrinters().isEmpty();
}

} // namespace WellComposite
