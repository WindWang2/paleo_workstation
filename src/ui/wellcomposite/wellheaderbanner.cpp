// 层：视图
#include "wellheaderbanner.h"

#include "ui/paleotheme.h"

#include <QPainter>
#include <QResizeEvent>
#include <QToolButton>
#include <cmath>

namespace WellComposite
{
namespace
{
constexpr int kExpandedHeight = 52;
constexpr int kCompactHeight = 24;
constexpr int kAutoCompactWidth = 560;
constexpr double kMetersToFeet = 3.280839895;
} // namespace

WellHeaderBanner::WellHeaderBanner(QWidget *parent)
  : QWidget(parent)
{
  setObjectName(QStringLiteral("wellHeaderBanner"));
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  setMinimumWidth(0);

  m_btnToggle = new QToolButton(this);
  m_btnToggle->setObjectName(QStringLiteral("btnCollapseWellHeader"));
  m_btnToggle->setAutoRaise(true);
  m_btnToggle->setCursor(Qt::PointingHandCursor);
  m_btnToggle->setToolTip(tr("折叠或展开工程井头框"));
  PaleoTheme::styleToolButton(m_btnToggle);
  connect(m_btnToggle, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });

  updateHeightAndButton();
}

void WellHeaderBanner::setInfo(const WellHeaderInfo &info)
{
  m_info = info;
  update();
}

void WellHeaderBanner::setCollapsed(bool collapsed)
{
  if (m_collapsed == collapsed)
    return;
  m_collapsed = collapsed;
  updateHeightAndButton();
  emit collapsedChanged(m_collapsed);
  update();
}

void WellHeaderBanner::resizeEvent(QResizeEvent *event)
{
  QWidget::resizeEvent(event);
  updateHeightAndButton();
}

void WellHeaderBanner::updateHeightAndButton()
{
  const bool compact = m_collapsed || (width() > 0 && width() < kAutoCompactWidth);
  setFixedHeight(compact ? kCompactHeight : kExpandedHeight);
  if (!m_btnToggle)
    return;
  m_btnToggle->setText(m_collapsed ? tr("展开图头 ▼") : tr("收起图头 ▲"));
  const int btnW = qMax(72, m_btnToggle->sizeHint().width());
  const int btnH = compact ? 20 : 22;
  m_btnToggle->setGeometry(qMax(0, width() - btnW - 6), (height() - btnH) / 2, btnW, btnH);
}

void WellHeaderBanner::paintEvent(QPaintEvent *)
{
  const auto &tok = PaleoTheme::tokens();
  QPainter p(this);
  p.setRenderHint(QPainter::TextAntialiasing, true);

  const QRectF r(rect());
  p.fillRect(r, tok.surfaceAlt);
  p.setPen(QPen(tok.border, 1.0));
  p.drawLine(r.bottomLeft(), r.bottomRight());

  const bool compact = m_collapsed || width() < kAutoCompactWidth;
  const int rightReserve = m_btnToggle ? (m_btnToggle->width() + 14) : 80;
  const qreal availW = qMax<qreal>(40.0, r.width() - rightReserve);

  const QString well = m_info.wellName.trimmed().isEmpty() ? tr("未加载井") : m_info.wellName;
  const QString unit = m_info.depthFeet ? QStringLiteral("ft") : QStringLiteral("m");
  const double scale = m_info.depthFeet ? kMetersToFeet : 1.0;
  const QString span = QStringLiteral("%1–%2 %3")
                           .arg(QString::number(m_info.minDepth * scale, 'f', 1),
                                QString::number(m_info.maxDepth * scale, 'f', 1), unit);
  const QString ratio = m_info.scaleRatio.isEmpty() ? QStringLiteral("1:500") : m_info.scaleRatio;
  const QString tpl = m_info.templateTitle.isEmpty() ? tr("标准默认视图") : m_info.templateTitle;

  QFont fMono = PaleoTheme::monoFont(tok.labelPt);
  QFont fLabel = p.font();
  fLabel.setPointSize(tok.labelPt);

  if (compact)
  {
    QFont fTitle = p.font();
    fTitle.setPointSize(tok.bodyPt);
    fTitle.setBold(true);
    p.setFont(fTitle);
    p.setPen(tok.text);
    const QString summary = m_info.referenceWell
                                ? tr("参考井 %1  ·  %2  ·  %3  ·  %4/%5 道")
                                      .arg(well, span, ratio)
                                      .arg(m_info.visibleTrackCount)
                                      .arg(m_info.trackCount)
                                : tr("%1  ·  %2  ·  %3  ·  %4/%5 道  ·  %6")
                                      .arg(well, span, ratio)
                                      .arg(m_info.visibleTrackCount)
                                      .arg(m_info.trackCount)
                                      .arg(tpl);
    const QString elided = p.fontMetrics().elidedText(summary, Qt::ElideRight,
                                                      static_cast<int>(availW - 10.0));
    p.drawText(QRectF(8.0, 0.0, availW - 10.0, r.height()), Qt::AlignLeft | Qt::AlignVCenter, elided);
    return;
  }

  // Expanded ResForm Vista ruled engineering drafting header
  const qreal wellBlockW = qMin<qreal>(210.0, availW * 0.28);
  const QRectF wellBox(0.0, 0.0, wellBlockW, r.height());
  p.fillRect(wellBox, tok.surface);
  p.setPen(QPen(tok.border, 1.0));
  p.drawLine(wellBox.topRight(), wellBox.bottomRight());

  p.setFont(fLabel);
  p.setPen(tok.textMuted);
  p.drawText(QRectF(10.0, 5.0, wellBlockW - 16.0, 14.0), Qt::AlignLeft | Qt::AlignVCenter,
             m_info.referenceWell ? tr("参考井 · WELL COMPOSITE LOG")
                                  : tr("综合柱状图 · WELL COMPOSITE LOG"));

  QFont fWell = PaleoTheme::monoFont(tok.titlePt);
  fWell.setBold(true);
  p.setFont(fWell);
  p.setPen(tok.text);
  p.drawText(QRectF(10.0, 20.0, wellBlockW - 16.0, 26.0), Qt::AlignLeft | Qt::AlignVCenter,
             p.fontMetrics().elidedText(well, Qt::ElideRight,
                                        static_cast<int>(wellBlockW - 16.0)));

  const QString coord = (std::isfinite(m_info.x) && std::isfinite(m_info.y))
                            ? QStringLiteral("%1, %2")
                                  .arg(QString::number(m_info.x, 'f', 1),
                                       QString::number(m_info.y, 'f', 1))
                            : tr("未登记");
  const QString counts = tr("曲线 %1 · 分层 %2 · 图道 %3/%4")
                             .arg(m_info.curveCount)
                             .arg(m_info.formationCount)
                             .arg(m_info.visibleTrackCount)
                             .arg(m_info.trackCount);

  struct Cell { QString k; QString v; };
  const Cell cells[4] = {
      {tr("井口坐标 (X / Y)"), coord},
      {tr("统计井段"), span},
      {tr("比例尺 / 模板"), QStringLiteral("%1 · %2").arg(ratio, tpl)},
      {tr("资料概况"), counts},
  };

  const qreal cellsLeft = wellBlockW;
  const qreal cellW = qMax<qreal>(60.0, (availW - cellsLeft) / 4.0);
  for (int i = 0; i < 4; ++i)
  {
    const QRectF cRect(cellsLeft + i * cellW, 0.0, cellW, r.height());
    if (i > 0)
    {
      p.setPen(QPen(tok.border, 1.0));
      p.drawLine(cRect.topLeft(), cRect.bottomLeft());
    }
    p.setFont(fLabel);
    p.setPen(tok.textMuted);
    p.drawText(QRectF(cRect.left() + 8.0, 7.0, cRect.width() - 12.0, 14.0),
               Qt::AlignLeft | Qt::AlignVCenter, cells[i].k);
    p.setFont(fMono);
    p.setPen(tok.text);
    const QString val = p.fontMetrics().elidedText(cells[i].v, Qt::ElideRight,
                                                   static_cast<int>(cRect.width() - 12.0));
    p.drawText(QRectF(cRect.left() + 8.0, 24.0, cRect.width() - 12.0, 20.0),
               Qt::AlignLeft | Qt::AlignVCenter, val);
  }
}

} // namespace WellComposite
