// 层：视图
#include "ui/seismicsection/seismicsectionpresentationexport.h"

#include "ui/paleotheme_tokens.h"
#include "services/exportjobpipeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPolygonF>
#include <QSvgGenerator>

#include <algorithm>
#include <cmath>
#include <limits>

namespace seismic {
namespace {

using paleo::seismicobj::SeismicSectionCollection;
using paleo::seismicobj::SeismicSectionObject;

constexpr double kPageW = 1600.0;
constexpr double kPageH = 1080.0;

void drawInsetLocatorMap(QPainter &p,
                         const QRectF &box,
                         const SeismicSectionObject &target,
                         const SeismicSectionCollection &allSections) {
  const auto &tok = PaleoTheme::tokens();
  p.save();
  p.fillRect(box, tok.surface);
  p.setPen(QPen(tok.border, 1.2));
  p.drawRect(box);

  QFont labelFont = PaleoTheme::bodyFont();
  labelFont.setPointSize(tok.labelPt);
  p.setFont(labelFont);
  p.setPen(tok.text);
  p.drawText(box.adjusted(10.0, 6.0, -10.0, -6.0), Qt::AlignTop | Qt::AlignLeft,
             QCoreApplication::translate("SeismicSectionS4", "测线位置示意图"));

  double minX = std::numeric_limits<double>::infinity();
  double maxX = -std::numeric_limits<double>::infinity();
  double minY = std::numeric_limits<double>::infinity();
  double maxY = -std::numeric_limits<double>::infinity();
  auto expand = [&](double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    minX = std::min(minX, x);
    maxX = std::max(maxX, x);
    minY = std::min(minY, y);
    maxY = std::max(maxY, y);
  };
  for (const auto &s : allSections.sections) {
    for (const auto &pt : s.planar.polyline) expand(pt.first, pt.second);
  }
  for (const auto &pt : target.planar.polyline) expand(pt.first, pt.second);

  const QRectF plot = box.adjusted(18.0, 34.0, -18.0, -34.0);
  if (!std::isfinite(minX) || plot.width() <= 10.0 || plot.height() <= 10.0) {
    p.setPen(tok.textMuted);
    p.drawText(plot, Qt::AlignCenter,
               QCoreApplication::translate("SeismicSectionS4", "无平面坐标"));
    p.restore();
    return;
  }
  const double dx = std::max(1.0, maxX - minX);
  const double dy = std::max(1.0, maxY - minY);
  const double scale = std::min(plot.width() / dx, plot.height() / dy) * 0.86;
  const double cx = (minX + maxX) * 0.5;
  const double cy = (minY + maxY) * 0.5;
  auto toPx = [&](double x, double y) -> QPointF {
    return {plot.center().x() + (x - cx) * scale, plot.center().y() - (y - cy) * scale};
  };

  p.setClipRect(plot);
  p.setPen(QPen(tok.textMuted, 1.4));
  for (const auto &s : allSections.sections) {
    if (s.id == target.id || !s.planar.isValid()) continue;
    QPolygonF poly;
    for (const auto &pt : s.planar.polyline) poly.append(toPx(pt.first, pt.second));
    p.drawPolyline(poly);
  }
  if (target.planar.isValid()) {
    QPolygonF poly;
    for (const auto &pt : target.planar.polyline) poly.append(toPx(pt.first, pt.second));
    p.setPen(QPen(tok.primary, 3.0));
    p.drawPolyline(poly);
    p.setPen(tok.primaryText);
    const QPointF pA = poly.first();
    const QPointF pB = poly.last();
    p.drawText(QRectF(pA.x() - 14.0, pA.y() - 20.0, 28.0, 18.0), Qt::AlignCenter,
               target.planar.startLabel);
    p.drawText(QRectF(pB.x() - 14.0, pB.y() + 2.0, 28.0, 18.0), Qt::AlignCenter,
               target.planar.endLabel);
  }
  p.setBrush(tok.error);
  p.setPen(QPen(tok.surface, 1.0));
  for (const auto &mk : target.markers) {
    if (!mk.visible) continue;
    double mx = mk.mapX, my = mk.mapY;
    if ((!std::isfinite(mx) || !std::isfinite(my)) && target.planar.isValid()) {
      target.planar.pointAtFraction(mk.traceFrac, &mx, &my);
    }
    if (std::isfinite(mx) && std::isfinite(my)) p.drawEllipse(toPx(mx, my), 4.0, 4.0);
  }
  p.setClipping(false);

  // North arrow & scale bar
  const QPointF na(plot.left() + 16.0, plot.top() + 36.0);
  p.setPen(QPen(tok.text, 1.6));
  p.drawLine(na + QPointF(0, 14), na + QPointF(0, -10));
  p.drawLine(na + QPointF(0, -10), na + QPointF(-5, -2));
  p.drawLine(na + QPointF(0, -10), na + QPointF(5, -2));
  p.drawText(QRectF(na.x() - 10, na.y() - 28, 20, 16), Qt::AlignCenter, QStringLiteral("N"));

  // 钳制后按 barPx/scale 反推并重算像素，确保线段长度与标注同源。
  double barWorldM = std::max(10.0, std::round((dx * 0.25) / 10.0) * 10.0);
  double barPx = barWorldM * scale;
  if (barPx < 36.0 || barPx > plot.width() * 0.5) {
    const double clampedPx = std::clamp(barPx, 36.0, plot.width() * 0.5);
    barWorldM = std::max(1.0, std::round(clampedPx / scale));
    barPx = barWorldM * scale;
  }
  const QPointF sb(plot.left(), box.bottom() - 18.0);
  p.drawLine(sb, sb + QPointF(barPx, 0));
  p.drawLine(sb + QPointF(0, -4), sb + QPointF(0, 4));
  p.drawLine(sb + QPointF(barPx, -4), sb + QPointF(barPx, 4));
  const QString barTxt = barWorldM >= 1000.0
                             ? QStringLiteral("%1 km").arg(QString::number(barWorldM / 1000.0, 'f', 1))
                             : QStringLiteral("%1 m").arg(QString::number(barWorldM, 'f', 0));
  p.drawText(QRectF(sb.x(), sb.y() - 18.0, std::max(barPx, 70.0), 16.0), Qt::AlignLeft, barTxt);
  p.restore();
}

void drawAnnotationTable(QPainter &p,
                         const QRectF &box,
                         const SeismicSectionObject &sec) {
  const auto &tok = PaleoTheme::tokens();
  p.save();
  p.fillRect(box, tok.surface);
  p.setPen(QPen(tok.border, 1.2));
  p.drawRect(box);

  QFont font = PaleoTheme::bodyFont();
  font.setPointSize(tok.labelPt);
  p.setFont(font);
  const QList<double> colFrac = {0.0, 0.08, 0.26, 0.39, 0.50, 0.64, 0.78, 1.0};
  const QStringList headers = {
      QCoreApplication::translate("SeismicSectionS4", "类型"),
      QCoreApplication::translate("SeismicSectionS4", "名称"),
      QCoreApplication::translate("SeismicSectionS4", "分类"),
      QStringLiteral("TWT (ms)"),
      QCoreApplication::translate("SeismicSectionS4", "平面 X"),
      QCoreApplication::translate("SeismicSectionS4", "平面 Y"),
      QCoreApplication::translate("SeismicSectionS4", "证据 / 备注")};
  const double rowH = 22.0;
  p.fillRect(QRectF(box.left(), box.top(), box.width(), rowH), tok.surfaceAlt);
  p.setPen(tok.text);
  for (int c = 0; c < headers.size(); ++c) {
    const QRectF cell(box.left() + colFrac[c] * box.width() + 6.0, box.top(),
                      (colFrac[c + 1] - colFrac[c]) * box.width() - 12.0, rowH);
    p.drawText(cell, Qt::AlignVCenter | Qt::AlignLeft, headers[c]);
  }

  int row = 0;
  const int maxRows = std::max(1, static_cast<int>((box.height() - rowH) / rowH));
  const int totalRows = static_cast<int>(sec.markers.size() + sec.zones.size());
  const bool truncated = totalRows > maxRows;
  const int dataRows = truncated ? std::max(0, maxRows - 1) : maxRows;
  auto drawRow = [&](const QStringList &vals) {
    if (row >= dataRows) return;
    const double y = box.top() + rowH * (row + 1);
    p.setPen(QPen(tok.border, 0.6));
    p.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
    p.setPen(tok.text);
    for (int c = 0; c < vals.size(); ++c) {
      const QRectF cell(box.left() + colFrac[c] * box.width() + 6.0, y,
                        (colFrac[c + 1] - colFrac[c]) * box.width() - 12.0, rowH);
      p.drawText(cell, Qt::AlignVCenter | Qt::AlignLeft, vals[c]);
    }
    ++row;
  };
  for (const auto &mk : sec.markers) {
    drawRow({QCoreApplication::translate("SeismicSectionS4", "点位"), mk.name, mk.category,
             QString::number(mk.twtMs, 'f', 1),
             std::isfinite(mk.mapX) ? QString::number(mk.mapX, 'f', 1) : QStringLiteral("—"),
             std::isfinite(mk.mapY) ? QString::number(mk.mapY, 'f', 1) : QStringLiteral("—"),
             mk.evidenceId.isEmpty() ? mk.note : mk.evidenceId});
  }
  for (const auto &z : sec.zones) {
    drawRow({QCoreApplication::translate("SeismicSectionS4", "区间"), z.name, z.category,
             std::isfinite(z.topTwtMs) && std::isfinite(z.bottomTwtMs)
                 ? QStringLiteral("%1–%2").arg(QString::number(z.topTwtMs, 'f', 0),
                                               QString::number(z.bottomTwtMs, 'f', 0))
                 : QStringLiteral("—"),
             QStringLiteral("—"), QStringLiteral("—"), z.note});
  }
  if (!truncated && row == 0) {
    p.setPen(tok.textMuted);
    p.drawText(box.adjusted(0, rowH, 0, 0), Qt::AlignCenter,
               QCoreApplication::translate("SeismicSectionS4", "当前剖面暂无点位或区间标注"));
  }
  if (truncated) {
    const double y = box.top() + rowH * (row + 1);
    p.setPen(QPen(tok.border, 0.6));
    p.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
    p.setPen(tok.textMuted);
    p.drawText(QRectF(box.left() + 6.0, y, box.width() - 12.0, rowH),
               Qt::AlignVCenter | Qt::AlignLeft,
               QCoreApplication::translate("SeismicSectionS4", "……另有 %1 个未列出")
                   .arg(totalRows - dataRows));
  }
  p.restore();
}

void renderPresentationPage(QPainter &p,
                            const QRectF &page,
                            const SeismicSectionObject &section,
                            const SeismicSectionCollection &allSections,
                            const QImage &sectionImage,
                            const SectionPresentationOptions &options) {
  const auto &tok = PaleoTheme::tokens();
  p.fillRect(page, tok.surfaceAlt);

  const double pad = 28.0;
  const QRectF header(page.left() + pad, page.top() + pad, page.width() - 2 * pad, 64.0);
  p.fillRect(header, tok.surface);
  p.setPen(QPen(tok.border, 1.2));
  p.drawRect(header);

  QFont titleFont = PaleoTheme::bodyFont();
  titleFont.setPointSize(tok.bodyPt + 6);
  titleFont.setBold(true);
  p.setFont(titleFont);
  p.setPen(tok.text);
  const QString title = section.lineCode.isEmpty()
                            ? section.name
                            : QStringLiteral("%1  (%2 · %3—%4)")
                                  .arg(section.name, section.lineCode,
                                       section.planar.startLabel, section.planar.endLabel);
  p.drawText(header.adjusted(18.0, 6.0, -18.0, -24.0), Qt::AlignVCenter | Qt::AlignLeft, title);

  QFont subFont = PaleoTheme::bodyFont();
  subFont.setPointSize(tok.labelPt);
  p.setFont(subFont);
  p.setPen(tok.textMuted);
  const QString lenTxt = section.planar.isValid()
                             ? QStringLiteral("%1 m").arg(QString::number(section.planar.totalLengthM, 'f', 0))
                             : QStringLiteral("—");
  const QString meta = QCoreApplication::translate("SeismicSectionS4", "长度：%1  ·  CRS：%2  ·  点位：%3  ·  区间：%4")
                           .arg(lenTxt, section.planar.crs.isEmpty() ? QStringLiteral("—") : section.planar.crs)
                           .arg(section.markers.size())
                           .arg(section.zones.size());
  p.drawText(header.adjusted(18.0, 34.0, -18.0, -6.0), Qt::AlignVCenter | Qt::AlignLeft, meta);

  const double tableH = options.includeAnnotationTable ? 210.0 : 0.0;
  const double bodyTop = header.bottom() + 18.0;
  const double bodyH = page.bottom() - pad - bodyTop - (tableH > 0 ? tableH + 18.0 : 0.0);
  const double insetW = options.includeInsetMap ? 320.0 : 0.0;
  const QRectF sectionBox(page.left() + pad, bodyTop,
                          page.width() - 2 * pad - (insetW > 0 ? insetW + 18.0 : 0.0), bodyH);
  p.fillRect(sectionBox, tok.surface);
  p.setPen(QPen(tok.border, 1.2));
  p.drawRect(sectionBox);
  if (!sectionImage.isNull()) {
    const QSizeF scaled = QSizeF(sectionImage.size()).scaled(sectionBox.size() - QSizeF(8, 8),
                                                              Qt::KeepAspectRatio);
    const QRectF dst(sectionBox.center().x() - scaled.width() * 0.5,
                     sectionBox.center().y() - scaled.height() * 0.5,
                     scaled.width(), scaled.height());
    p.drawImage(dst, sectionImage);
  } else {
    p.setPen(tok.textMuted);
    p.drawText(sectionBox, Qt::AlignCenter,
               QCoreApplication::translate("SeismicSectionS4", "暂无剖面图像"));
  }

  if (options.includeInsetMap) {
    const QRectF insetBox(sectionBox.right() + 18.0, bodyTop, insetW, bodyH);
    drawInsetLocatorMap(p, insetBox, section, allSections);
  }
  if (options.includeAnnotationTable) {
    const QRectF tableBox(page.left() + pad, sectionBox.bottom() + 18.0,
                          page.width() - 2 * pad, tableH);
    drawAnnotationTable(p, tableBox, section);
  }
}

} // namespace

paleo::VoidResult exportSectionPresentation(const SeismicSectionObject &section,
                                            const SeismicSectionCollection &allSections,
                                            const QImage &sectionImage,
                                            const QString &outputPath,
                                            const SectionPresentationOptions &options) {
  if (outputPath.trimmed().isEmpty()) {
    return paleo::VoidResult::error(
        QStringLiteral("presentation.empty_path"),
        QCoreApplication::translate("SeismicSectionS4", "汇报导出路径为空。"));
  }
  QDir().mkpath(QFileInfo(outputPath).absolutePath());
  const QString ext = QFileInfo(outputPath).suffix().toLower();
  const QRectF page(0.0, 0.0, kPageW, kPageH);
  // PR-2.4：旁写 + 原子替换统一经 ExportJobPipeline。旧实现先删旧件再改名，
  // 改名失败时旧汇报图已被删掉；现在任一步失败目标保持原样。
  const auto commitFile = [&](const QString &tmpPath, const QString &code) -> paleo::VoidResult {
    const auto committed = paleo::exporting::ExportJobPipeline::writeStaged(
        outputPath, [&](const QString &stagingPath) -> paleo::VoidResult {
          const QFileInfo ti(tmpPath);
          if (!ti.exists() || ti.size() <= 0)
            return paleo::VoidResult::error(QStringLiteral("export.write_failed"), QString());
          QFile::remove(stagingPath);
          if (!QFile::rename(tmpPath, stagingPath))
            return paleo::VoidResult::error(QStringLiteral("export.write_failed"), QString());
          return paleo::VoidResult::ok({});
        });
    QFile::remove(tmpPath);
    if (!committed.ok) {
      return paleo::VoidResult::error(
          code, QCoreApplication::translate("SeismicSectionS4", "无法完成汇报图保存：%1（%2）")
                    .arg(outputPath, committed.message));
    }
    return paleo::VoidResult::ok({});
  };

  if (ext == QLatin1String("svg")) {
    const QString tmpPath = outputPath + QStringLiteral(".tmp");
    QFile::remove(tmpPath);
    {
      QSvgGenerator gen;
      gen.setFileName(tmpPath);
      gen.setSize(QSize(static_cast<int>(kPageW), static_cast<int>(kPageH)));
      gen.setViewBox(page);
      gen.setTitle(section.name);
      QPainter painter(&gen);
      renderPresentationPage(painter, page, section, allSections, sectionImage, options);
      painter.end();
    } // 生成器析构关闭文件句柄后再 rename（Windows 占用时 rename 失败）
    return commitFile(tmpPath, QStringLiteral("presentation.svg_failed"));
  }
  if (ext == QLatin1String("pdf")) {
    const QString tmpPath = outputPath + QStringLiteral(".tmp");
    QFile::remove(tmpPath);
    {
      QPdfWriter writer(tmpPath);
      writer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Landscape,
                                       QMarginsF(0, 0, 0, 0)));
      writer.setResolution(std::max(72, options.dpi));
      QPainter painter(&writer);
      const QRectF pdfRect(0.0, 0.0, writer.width(), writer.height());
      painter.scale(pdfRect.width() / kPageW, pdfRect.height() / kPageH);
      renderPresentationPage(painter, page, section, allSections, sectionImage, options);
      painter.end();
    } // 写入器析构关闭文件句柄后再 rename
    return commitFile(tmpPath, QStringLiteral("presentation.pdf_failed"));
  }

  QImage img(static_cast<int>(kPageW), static_cast<int>(kPageH),
             QImage::Format_ARGB32_Premultiplied);
  QPainter painter(&img);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setRenderHint(QPainter::TextAntialiasing, true);
  renderPresentationPage(painter, page, section, allSections, sectionImage, options);
  painter.end();
  const auto png = paleo::exporting::ExportJobPipeline::writeStaged(
      outputPath, [&](const QString &stagingPath) -> paleo::VoidResult {
        if (!img.save(stagingPath, "PNG"))
          return paleo::VoidResult::error(QStringLiteral("export.write_failed"), QString());
        return paleo::VoidResult::ok({});
      });
  if (!png.ok) {
    return paleo::VoidResult::error(
        QStringLiteral("presentation.png_failed"),
        QCoreApplication::translate("SeismicSectionS4", "无法保存 PNG 汇报图：%1").arg(outputPath));
  }
  return paleo::VoidResult::ok({});
}

} // namespace seismic
