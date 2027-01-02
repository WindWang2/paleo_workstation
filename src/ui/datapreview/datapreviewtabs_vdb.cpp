// 层：视图
#include "datapreviewtabs.h"
#include "datapreviewtabs_internal.h"
#include "../paleoviewport.h"

#include <QFileInfo>
#include <QLineEdit>
#include <QTabWidget>
#include <cmath>

using namespace paleo::datapreview_detail;

namespace {

// 预览预算：大 JSON 整读 + 全量 DOM 在 GUI 线程同步执行会冻住界面，
// 表格行数与 workbook/geojson 同口径截断并如实注明。
constexpr int kMaxPreviewRows = 1000;
constexpr qint64 kMaxPreviewBytes = 16LL * 1024 * 1024;

QLabel *oversizePreviewState(const QString &abs, QWidget *host) {
  return stateLabel(QStringLiteral("文件过大（%1 MB，上限 %2 MB），无法内嵌预览")
                        .arg(QFileInfo(abs).size() / (1024 * 1024))
                        .arg(kMaxPreviewBytes / (1024 * 1024)),
                    host, true);
}

class WaveletPlotWidget final : public QWidget {
public:
  WaveletPlotWidget(const WaveletPreview &data, QWidget *parent = nullptr)
      : QWidget(parent), m_data(data) {
    setObjectName(QStringLiteral("waveletPlotCanvas"));
    setMinimumSize(480, 260);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = PaleoTheme::tokens();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), t.surface);
    const int gap = t.spacingMd;
    const int halfW = qMax(140, (width() - gap * 3) / 2);
    const QRectF timeBox(gap, gap, halfW, qMax(120, height() - gap * 2));
    const QRectF freqBox(timeBox.right() + gap, gap, qMax(140.0, double(width()) - timeBox.right() - gap * 2),
                         timeBox.height());
    drawSeries(p, timeBox, QObject::tr("子波波形 (Time–Amplitude)"), QObject::tr("时间 (ms)"),
               QObject::tr("归一化振幅"), m_data.timesMs, m_data.samples, true, t);
    drawSeries(p, freqBox, QObject::tr("振幅谱 (Frequency–Amplitude)"), QObject::tr("频率 (Hz)"),
               QObject::tr("归一化谱幅"), m_data.freqsHz, m_data.amplitudes, false, t);
  }

private:
  void drawSeries(QPainter &p, const QRectF &box, const QString &title, const QString &xLabel,
                  const QString &yLabel, const QVector<double> &xs, const QVector<double> &ys,
                  bool zeroLine, const PaleoTheme::ThemeTokens &t) const {
    p.setPen(QPen(t.border, 1.0));
    p.setBrush(t.surfaceAlt);
    p.drawRoundedRect(box, t.radiusSm, t.radiusSm);
    p.setPen(t.text);
    QFont tf = PaleoTheme::bodyFont(t.labelPt);
    tf.setWeight(QFont::Medium);
    p.setFont(tf);
    p.drawText(QRectF(box.left() + 10, box.top() + 6, box.width() - 20, 18), Qt::AlignLeft | Qt::AlignVCenter, title);
    const QRectF plot(box.left() + 56, box.top() + 42, qMax(40.0, box.width() - 74),
                      qMax(40.0, box.height() - 76));
    p.fillRect(plot, t.surface);
    p.setPen(QPen(t.border, 1.0));
    p.drawRect(plot);
    if (xs.isEmpty() || ys.isEmpty()) return;
    double x0 = xs.first(), x1 = xs.last();
    if (x1 <= x0) x1 = x0 + 1.0;
    double y0 = ys.first(), y1 = ys.first();
    for (double y : ys) { y0 = qMin(y0, y); y1 = qMax(y1, y); }
    if (zeroLine) {
      const double a = qMax(qMax(std::abs(y0), std::abs(y1)), 1e-6) * 1.1;
      y0 = -a; y1 = a;
    } else {
      y0 = 0.0;
      y1 = qMax(y1, 1e-6) * 1.1;
    }
    auto mapPt = [&](double x, double y) {
      return QPointF(plot.left() + (x - x0) / (x1 - x0) * plot.width(),
                     plot.bottom() - (y - y0) / (y1 - y0) * plot.height());
    };
    if (zeroLine) {
      const double zy = mapPt(x0, 0.0).y();
      p.setPen(QPen(t.border, 1.0, Qt::DashLine));
      p.drawLine(QPointF(plot.left(), zy), QPointF(plot.right(), zy));
    }
    QPolygonF poly;
    poly.reserve(qMin(xs.size(), ys.size()));
    for (int i = 0; i < qMin(xs.size(), ys.size()); ++i) poly.append(mapPt(xs[i], ys[i]));
    p.setPen(QPen(zeroLine ? t.primary : t.warning, 1.8));
    p.drawPolyline(poly);
    p.setPen(t.textMuted);
    p.setFont(PaleoTheme::monoFont(t.labelPt));
    for (int i = 0; i <= 2; ++i) {
      const double f = i / 2.0;
      p.drawText(QRectF(plot.left() + plot.width() * f - 32, plot.bottom() + 4, 64, 14), Qt::AlignCenter,
                 QString::number(x0 + (x1 - x0) * f, 'f', 1));
      p.drawText(QRectF(box.left() + 4, plot.top() + plot.height() * f - 8, 48, 16),
                 Qt::AlignRight | Qt::AlignVCenter, QString::number(y1 - (y1 - y0) * f, 'f', 2));
    }
    p.setFont(PaleoTheme::bodyFont(t.labelPt));
    p.drawText(QRectF(plot.left(), plot.bottom() + 19, plot.width(), 14), Qt::AlignCenter, xLabel);
    p.drawText(QRectF(box.left() + 6, box.top() + 24, 90, 14), Qt::AlignLeft | Qt::AlignVCenter, yLabel);
  }

  WaveletPreview m_data;
};

} // namespace

QWidget *DataPreviewTabs::buildVdbTableContent(const CatalogAsset &asset, const CatalogVersion &v,
                                               const QString &abs, QWidget *host, QVBoxLayout *lay) {
  if (QFileInfo(abs).size() > kMaxPreviewBytes) {
    lay->addWidget(oversizePreviewState(abs, host), 1);
    return host;
  }
  const QString code = v.extra.value(QStringLiteral("vdb")).toMap().value(QStringLiteral("typeCode")).toString();
  const VdbPropertyTablePreview data = PreviewDocService::vdbPropertyTableAt(abs, code);
  if (!data.ok) {
    lay->addWidget(failureState(asset.id, data.error, host), 1);
    return host;
  }
  auto *info = new QWidget(host);
  auto *grid = new QHBoxLayout(info);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(PaleoTheme::tokens().spacingSm * 2);
  auto addField = [&](const QString &k, const QString &val, bool mono = false) {
    grid->addWidget(caption8(k, info));
    grid->addWidget(valueLabel(val, info, mono));
  };
  addField(tr("数据集"), data.title.isEmpty() ? data.typeCode : QStringLiteral("%1 (%2)").arg(data.title, data.typeCode));
  if (!data.wellName.isEmpty()) addField(tr("井名"), data.wellName);
  addField(tr("记录数"), QString::number(data.rows.size()), true);
  addField(tr("规范"), data.schemaSource);
  grid->addStretch(1);
  lay->addWidget(new PaleoToolRow(info, host));

  auto *filterBar = new QWidget(host);
  auto *filterLay = new QHBoxLayout(filterBar);
  filterLay->setContentsMargins(0, 0, 0, 0);
  filterLay->setSpacing(PaleoTheme::tokens().spacingSm);
  filterLay->addWidget(caption8(tr("筛选"), filterBar));
  auto *filter = new QLineEdit(filterBar);
  filter->setObjectName(QStringLiteral("vdbTableFilter"));
  filter->setPlaceholderText(tr("按类别 / 深度 / 属性筛选…"));
  filter->setClearButtonEnabled(true);
  filter->setMaximumWidth(300);
  filterLay->addWidget(filter);
  filterLay->addStretch(1);
  lay->addWidget(filterBar);

  const int rowCount = qMin(data.rows.size(), kMaxPreviewRows);
  auto *tbl = new QTableWidget(rowCount, data.columns.size(), host);
  tbl->setObjectName(QStringLiteral("vdbPropertyTable"));
  tbl->setHorizontalHeaderLabels(data.columns);
  tbl->verticalHeader()->setVisible(false);
  tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
  tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
  tbl->setAlternatingRowColors(true);
  tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  tbl->horizontalHeader()->setStretchLastSection(true);
  const QFont mono = PaleoTheme::monoFont(PaleoTheme::tokens().bodyPt);
  for (int r = 0; r < rowCount; ++r) {
    const auto &row = data.rows.at(r);
    for (int c = 0; c < data.columns.size(); ++c) {
      auto *item = new QTableWidgetItem(c < row.size() ? row.at(c) : QString());
      if (c == data.topDepthCol || c == data.bottomDepthCol) {
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        item->setFont(mono);
      }
      tbl->setItem(r, c, item);
    }
  }
  tbl->resizeColumnsToContents();
  connect(filter, &QLineEdit::textChanged, host, [tbl](const QString &needle) {
    const QString key = needle.trimmed();
    for (int r = 0; r < tbl->rowCount(); ++r) {
      bool match = key.isEmpty();
      for (int c = 0; !match && c < tbl->columnCount(); ++c) {
        if (auto *it = tbl->item(r, c))
          match = it->text().contains(key, Qt::CaseInsensitive);
      }
      tbl->setRowHidden(r, !match);
    }
  });
  lay->addWidget(tbl, 1);
  if (data.rows.size() > kMaxPreviewRows)
    lay->addWidget(caption8(tr("已截断，仅显示前 %1 条（共 %2 条）")
                                .arg(kMaxPreviewRows)
                                .arg(data.rows.size()),
                            host));
  return host;
}

QWidget *DataPreviewTabs::buildWaveletContent(const CatalogAsset &asset, const QString &abs,
                                             QWidget *host, QVBoxLayout *lay) {
  if (QFileInfo(abs).size() > kMaxPreviewBytes) {
    lay->addWidget(oversizePreviewState(abs, host), 1);
    return host;
  }
  const WaveletPreview data = PreviewDocService::waveletPreviewAt(abs);
  if (!data.ok) {
    lay->addWidget(failureState(asset.id, data.error, host), 1);
    return host;
  }
  auto *info = new QWidget(host);
  auto *grid = new QHBoxLayout(info);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(PaleoTheme::tokens().spacingSm * 2);
  auto addField = [&](const QString &k, const QString &val, bool mono = false) {
    grid->addWidget(caption8(k, info));
    grid->addWidget(valueLabel(val, info, mono));
  };
  addField(tr("子波"), data.name);
  addField(tr("采样间隔"), QString::number(data.sampleIntervalMs, 'f', 2) + QStringLiteral(" ms"), true);
  addField(tr("起始时间"), QString::number(data.t0Ms, 'f', 2) + QStringLiteral(" ms"), true);
  addField(tr("主频"), QString::number(data.dominantFreqHz, 'f', 1) + QStringLiteral(" Hz"), true);
  addField(tr("峰值振幅"), QString::number(data.peakAmplitude, 'g', 4), true);
  addField(tr("样点数"), QString::number(data.samples.size()), true);
  grid->addStretch(1);
  lay->addWidget(new PaleoToolRow(info, host));

  auto *tabs = new QTabWidget(host);
  tabs->setObjectName(QStringLiteral("waveletTabs"));
  tabs->addTab(new WaveletPlotWidget(data, tabs), tr("波形 / 振幅谱"));
  const int sampleRows = qMin(data.samples.size(), kMaxPreviewRows);
  auto *tbl = new QTableWidget(sampleRows, 2, tabs);
  tbl->setObjectName(QStringLiteral("waveletTable"));
  tbl->setHorizontalHeaderLabels({tr("时间 (ms)"), tr("振幅")});
  tbl->verticalHeader()->setVisible(false);
  tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
  tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  const QFont mono = PaleoTheme::monoFont(PaleoTheme::tokens().bodyPt);
  for (int i = 0; i < sampleRows; ++i) {
    auto *tItem = new QTableWidgetItem(QString::number(data.timesMs.at(i), 'f', 3));
    auto *aItem = new QTableWidgetItem(QString::number(data.samples.at(i), 'g', 8));
    tItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    aItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    tItem->setFont(mono);
    aItem->setFont(mono);
    tbl->setItem(i, 0, tItem);
    tbl->setItem(i, 1, aItem);
  }
  tabs->addTab(tbl, tr("子波采样表"));
  lay->addWidget(tabs, 1);
  if (data.samples.size() > kMaxPreviewRows)
    lay->addWidget(caption8(tr("已截断，仅显示前 %1 条（共 %2 条）")
                                .arg(kMaxPreviewRows)
                                .arg(data.samples.size()),
                            host));
  return host;
}

QWidget *DataPreviewTabs::buildFaultSummaryContent(const CatalogAsset &asset, const CatalogVersion &v,
                                                   const QString &abs, QWidget *host, QVBoxLayout *lay) {
  if (QFileInfo(abs).size() > kMaxPreviewBytes) {
    lay->addWidget(oversizePreviewState(abs, host), 1);
    return host;
  }
  const QString code = v.extra.value(QStringLiteral("vdb")).toMap().value(QStringLiteral("typeCode")).toString();
  const FaultSummaryPreview data = PreviewDocService::faultSummaryAt(abs, code);
  if (!data.ok) {
    lay->addWidget(failureState(asset.id, data.error, host), 1);
    return host;
  }
  auto *info = new QWidget(host);
  auto *grid = new QHBoxLayout(info);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(PaleoTheme::tokens().spacingSm * 2);
  auto addField = [&](const QString &k, const QString &val, bool mono = false) {
    grid->addWidget(caption8(k, info));
    grid->addWidget(valueLabel(val, info, mono));
  };
  addField(tr("编码"), data.typeCode, true);
  addField(tr("纵向域"), QStringLiteral("%1 (%2)").arg(data.verticalDomainLabel, data.zUnit));
  addField(tr("断层数"), QString::number(data.faultCount), true);
  addField(tr("断层棒"), QString::number(data.stickCount), true);
  addField(tr("总点数"), QString::number(data.pointCount), true);
  grid->addStretch(1);
  lay->addWidget(new PaleoToolRow(info, host));

  const int rowCount = qMin(data.rows.size(), kMaxPreviewRows);
  auto *tbl = new QTableWidget(rowCount, 6, host);
  tbl->setObjectName(QStringLiteral("faultSummaryTable"));
  tbl->setHorizontalHeaderLabels({tr("断层名称"), tr("测网 / 测线"), tr("棒号"), tr("纵向域"), tr("点数"), tr("Z 范围")});
  tbl->verticalHeader()->setVisible(false);
  tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
  tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
  tbl->setAlternatingRowColors(true);
  tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  for (int r = 0; r < rowCount; ++r) {
    const auto &row = data.rows.at(r);
    for (int c = 0; c < 6 && c < row.size(); ++c) {
      tbl->setItem(r, c, new QTableWidgetItem(row.at(c)));
    }
  }
  lay->addWidget(tbl, 1);
  if (data.rows.size() > kMaxPreviewRows)
    lay->addWidget(caption8(tr("已截断，仅显示前 %1 条（共 %2 条）")
                                .arg(kMaxPreviewRows)
                                .arg(data.rows.size()),
                            host));
  return host;
}
