// 层：视图
// token 例外：DESIGN 数据符号例外：参考井地层关联线的琥珀色数据叠加。（tools/ui-token-exceptions.json 精确计数）。
#include "../paleotheme.h"
#include "../windowsizing_internal.h"
#include "multiwellview.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QSplitter>
#include <QVBoxLayout>

namespace WellComposite
{

namespace {
// overlay：透明覆盖层画 correlation 线（D5.3）
class CorrelationOverlay : public QWidget
{
public:
  explicit CorrelationOverlay(MultiWellView *owner)
    : QWidget(owner), m_owner(owner)
  {
    setObjectName(QStringLiteral("correlationOverlay"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    raise();
  }

  void paintEvent(QPaintEvent *) override
  {
    if (!m_owner || !m_owner->showCorrelationLines())
      return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QStringLiteral("#B45309")), 1.4, Qt::DashDotLine));

    // 相邻可见面板之间：同名标志层 (x1,y1)-(x2,y2) 直线
    QList<QPair<WellCompositePanel *, QRect>> geom;
    for (int i = 0; i < m_owner->slotCount(); ++i)
    {
      WellCompositePanel *panel = m_owner->panelAt(i);
      if (!panel || !panel->isVisible())
        continue;
      // 面板画布 body 区域映射到容器坐标
      QWidget *canvas = panel->canvas()->depthViewport();
      if (!canvas)
        continue;
      const QPoint tl = canvas->mapTo(m_owner, QPoint(0, 0));
      geom << qMakePair(panel, QRect(tl, canvas->size()));
    }

    for (int g = 1; g < geom.size(); ++g)
    {
      const auto &left = geom.at(g - 1);
      const auto &right = geom.at(g);
      WellCompositeCanvas *lc = left.first->canvas();
      WellCompositeCanvas *rc = right.first->canvas();

      // stratigraphy-web/crosswell-links/v1 consumption: a well pair carrying
      // persistent links draws exactly those (the durable model is
      // authoritative); pairs without any fall back to same-name matching.
      const qlonglong leftId = left.first->property("wellId").toLongLong();
      const qlonglong rightId = right.first->property("wellId").toLongLong();
      const CorrelationLinkSet *set =
          (leftId && rightId) ? m_owner->correlationLinkSet(leftId, rightId) : nullptr;
      if (set && !set->links.isEmpty())
      {
        const double gapWidth = double(right.second.left() - left.second.right());
        for (const auto &link : set->links)
        {
          if (link.leftMd < lc->visibleTopDepth() || link.leftMd > lc->visibleBottomDepth())
            continue;
          if (link.rightMd < rc->visibleTopDepth() || link.rightMd > rc->visibleBottomDepth())
            continue;
          const qreal y1 = left.second.top() + lc->depthToY(link.leftMd);
          const qreal y2 = right.second.top() + rc->depthToY(link.rightMd);
          const QPointF start(left.second.right(), y1);
          const QPointF end(right.second.left(), y2);

          // DESIGN.md tokens: warning #F29900 = 待复核；error #E53935 = 阻断
          // 不一致（悬挂端点——对象已删但连接保留，绝不静默丢）；确认连接
          // 沿用既有对比线 #B45309。manual 加粗表达人工优先级。
          QColor color(QStringLiteral("#B45309"));
          Qt::PenStyle style = Qt::SolidLine;
          double width = 1.4;
          if (link.status == QLatin1String("review"))
          {
            color = QColor(QStringLiteral("#F29900"));
            style = Qt::DashDotLine;
          }
          if (link.dangling)
          {
            color = QColor(QStringLiteral("#E53935"));
            style = Qt::DashLine;
          }
          if (link.source == QLatin1String("manual"))
          {
            style = Qt::SolidLine; // manual intent is never dashed by status alone
            width += 0.6;
            if (link.dangling)
              style = Qt::DashLine;
          }
          p.setPen(QPen(color, width, style));

          if (std::abs(link.controlOffset) > 1e-9)
          {
            // controlOffset: manual routing bend as a fraction of the gap
            // width, applied to the quadratic control point at mid-height.
            QPainterPath path(start);
            const QPointF control((start.x() + end.x()) * 0.5 + link.controlOffset * gapWidth,
                                  (start.y() + end.y()) * 0.5);
            path.quadTo(control, end);
            p.drawPath(path);
          }
          else
            p.drawLine(start, end);
        }
        continue;
      }

      p.setPen(QPen(QColor(QStringLiteral("#B45309")), 1.4, Qt::DashDotLine));
      for (const auto &lm : lc->markerLines())
      {
        for (const auto &rm : rc->markerLines())
        {
          if (lm.second != rm.second || lm.second.isEmpty())
            continue;
          if (lm.first < lc->visibleTopDepth() || lm.first > lc->visibleBottomDepth())
            continue;
          if (rm.first < rc->visibleTopDepth() || rm.first > rc->visibleBottomDepth())
            continue;
          const qreal y1 = left.second.top() + lc->depthToY(lm.first);
          const qreal y2 = right.second.top() + rc->depthToY(rm.first);
          p.drawLine(QPointF(left.second.right(), y1), QPointF(right.second.left(), y2));
        }
      }
    }
  }

private:
  MultiWellView *m_owner = nullptr;
};
} // namespace

// ----------------------------------------------------------------------------
// MultiWellView
// ----------------------------------------------------------------------------
MultiWellView::MultiWellView(QWidget *parent)
  : QWidget(parent), m_panels(4, nullptr)
{
  setObjectName(QStringLiteral("wellCompositeMultiWellView"));
  auto *lay = new QGridLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  m_overlay = new CorrelationOverlay(this);
  m_overlay->hide();
  relayout();
}

int MultiWellView::capacity() const
{
  switch (m_mode)
  {
  case LayoutMode::Single: return 1;
  case LayoutMode::Dual: return 2;
  case LayoutMode::Quad: return 4;
  case LayoutMode::Row: return qMax(1, int(m_panels.size()));
  }
  return 1;
}

void MultiWellView::setLayoutMode(LayoutMode mode)
{
  if (m_mode == mode)
    return;
  m_mode = mode;
  relayout();
  emit layoutModeChanged(m_mode);
}

void MultiWellView::resizeEvent(QResizeEvent *event)
{
  QWidget::resizeEvent(event);
  // overlay 不进 QGridLayout（避免吃掉面板的布局份额）：容器 resize 后
  // 须跟随新 rect，否则 correlation 线按旧几何绘制被裁剪/错位。
  m_overlay->setGeometry(rect());
}

void MultiWellView::relayout()
{
  // 清出既有布局里的面板（reparent 保持存活）
  for (auto *panel : m_panels)
    if (panel)
      panel->setParent(this);

  auto *lay = qobject_cast<QGridLayout *>(layout());
  // 清空布局项
  while (lay->count())
  {
    QLayoutItem *item = lay->takeAt(0);
    delete item;
  }

  // D.8 上一轮占位标签只摘了布局项、widget 仍以旧几何叠在新面板之上——
  // 每轮重建前先删净（占位仅服务当前布局形状，此时已全部出布局）。
  for (auto *placeholder : m_placeholders)
    delete placeholder;
  m_placeholders.clear();

  const int cap = capacity();
  for (int i = 0; i < cap; ++i)
  {
    auto *panel = m_panels.at(i);
    if (!panel)
      continue;
    const int row = (m_mode == LayoutMode::Quad) ? (i / 2) : 0;
    const int col = (m_mode == LayoutMode::Quad) ? (i % 2) : i;
    lay->addWidget(panel, row, col);
    panel->show();
  }
  // D.8 超出新容量的面板保持存活但隐藏——否则以旧几何继续叠在新面板之上
  // （Quad→Single 后原槽 2/3 面板仍是 this 的可见子件）。
  for (int i = cap; i < m_panels.size(); ++i)
    if (m_panels.at(i))
      m_panels.at(i)->setVisible(false);
  // 占位（空槽位也拉住网格形状）
  for (int i = 0; i < cap; ++i)
  {
    if (m_panels.at(i))
      continue;
    const int row = (m_mode == LayoutMode::Quad) ? (i / 2) : 0;
    const int col = (m_mode == LayoutMode::Quad) ? (i % 2) : i;
    auto *placeholder = new QLabel(tr("槽位 %1：从井选择器加入井").arg(i + 1), this);
    placeholder->setObjectName(QStringLiteral("wellSlotPlaceholder"));
    placeholder->setAlignment(Qt::AlignCenter);
    PaleoTheme::applyThemedStyleSheet(placeholder, [] {
      const auto &t = PaleoTheme::tokens();
      return PaleoTheme::metricStyleSheet(QStringLiteral(
          "color: %1; border: 1px dashed %2; border-radius: {rounded.sm}px; font-size: {typography.body}pt;"))
          .arg(t.textDisabled.name(), t.border.name());
    });
    lay->addWidget(placeholder, row, col);
    m_placeholders << placeholder;
  }

  m_overlay->setGeometry(rect());
  m_overlay->setVisible(m_showCorrelation && cap > 1);
  m_overlay->raise();
}

int MultiWellView::setPanel(int slot, WellCompositePanel *panel)
{
  if (m_mode == LayoutMode::Row && slot >= m_panels.size()) m_panels.resize(slot + 1);
  const int cap = capacity();
  if (slot < 0 || slot >= cap)
    slot = cap - 1;

  // 解绑旧面板：先隐藏再摘父——setParent(nullptr) 会把它变成顶层窗口，
  // 不隐藏就以可见的浮动窗口叠在新面板之上（D.8）。
  if (m_panels.at(slot))
  {
    WellCompositePanel *old = m_panels.at(slot);
    old->hide();
    disconnect(old->canvas(), nullptr, this, nullptr);
    old->setParent(nullptr);
    m_panels[slot] = nullptr;
  }

  m_panels[slot] = panel;
  if (panel)
  {
    panel->setParent(this);
    connect(panel->canvas(), &WellCompositeCanvas::viewportChanged,
            this, &MultiWellView::onPanelViewportChanged);
  }
  relayout();
  return slot;
}

WellCompositePanel *MultiWellView::panelAt(int slot) const
{
  return (slot >= 0 && slot < m_panels.size()) ? m_panels.at(slot) : nullptr;
}

int MultiWellView::panelCount() const
{
  int n = 0;
  for (auto *p : m_panels)
    if (p)
      ++n;
  return n;
}

void MultiWellView::setLinkScroll(bool link)
{
  if (m_linkScroll == link)
    return;
  m_linkScroll = link;
  emit linkScrollChanged(m_linkScroll);
}

void MultiWellView::setShowCorrelationLines(bool on)
{
  if (m_showCorrelation == on)
    return;
  m_showCorrelation = on;
  m_overlay->setVisible(on && capacity() > 1);
  m_overlay->update();
}

WellCompositePanel *MultiWellView::panelForSender(QObject *sender) const
{
  for (auto *p : m_panels)
    if (p && p->canvas() == sender)
      return p;
  return nullptr;
}

void MultiWellView::onPanelViewportChanged(double top, double bottom, double span)
{
  // D5.1/D2.9 锁步：源面板视口顶深广播到其它面板（防重入）
  if (!m_linkScroll || m_syncingScroll)
    return;

  WellCompositePanel *src = panelForSender(sender());
  if (!src)
    return;

  m_syncingScroll = true;
  for (auto *p : m_panels)
  {
    if (!p || p == src)
      continue;
    if (m_mode == LayoutMode::Row) {
      const double ppm = src->canvas()->pxPerMeter();
      p->canvas()->setZoomFactor(p->canvas()->zoomFactor() * ppm / p->canvas()->pxPerMeter());
      p->canvas()->setScrollDepth(top - displayOffset(src) + displayOffset(p));
    } else p->canvas()->setScrollDepth(top);
  }
  m_syncingScroll = false;
  m_overlay->update();
}

void MultiWellView::setCorrelationLinkSets(const QVector<CorrelationLinkSet> &sets)
{
  m_linkSets = sets;
  if (m_overlay)
    m_overlay->update();
}

const CorrelationLinkSet *MultiWellView::correlationLinkSet(qlonglong leftWellId,
                                                            qlonglong rightWellId) const
{
  for (const auto &set : m_linkSets)
    if (set.leftWellId == leftWellId && set.rightWellId == rightWellId)
      return &set;
  return nullptr;
}

QVector<QPair<QString, QString>> MultiWellView::correlationPairs() const
{
  QVector<QPair<QString, QString>> pairs;
  QList<QPair<int, WellCompositeCanvas *>> active;
  for (int i = 0; i < m_panels.size() && i < capacity(); ++i)
    if (m_panels.at(i) && m_panels.at(i)->canvas())
      active << qMakePair(i, m_panels.at(i)->canvas());

  for (int g = 1; g < active.size(); ++g)
  {
    const auto *lc = active.at(g - 1).second;
    const auto *rc = active.at(g).second;
    for (const auto &lm : lc->markerLines())
      for (const auto &rm : rc->markerLines())
        if (lm.second == rm.second && !lm.second.isEmpty())
          pairs << qMakePair(lm.second, rm.second);
  }
  return pairs;
}

bool MultiWellView::alignToDatum(const QString &markerName)
{
  bool any = false;
  // 校平是「各井各滚各的」——临时断开锁步广播，否则后设的井滚动会把前面的井拉回
  const bool wasLinked = m_linkScroll;
  m_linkScroll = false;
  // D5.4 语义修正：同名标志层「同屏高」按像素对齐——共同深度偏移 K 取第一
  // 个有该标志层井的 0.4×span，各井 scroll = marker − K。旧实现各井用自己
  // 的 span，双栏体高差几像素（布局圆整/滚动条不对称）就把 40% 位错开
  //（tst_wellcomposite_multiwell::testDatumAlign 实测 y1−y2≈5.6px）。
  double commonOffset = -1.0;
  for (auto *p : m_panels)
  {
    if (!p)
      continue;
    WellCompositeCanvas *canvas = p->canvas();
    const double markerDepth = [canvas, markerName]() {
      for (const auto &m : canvas->markerLines())
        if (m.second == markerName)
          return m.first;
      return -1.0;
    }();
    if (markerDepth < 0)
      continue;
    if (commonOffset < 0.0)
      commonOffset = canvas->visibleDepthSpan() * 0.4;
    // 视口使标志层位于共同基准位（同 ppm 下像素级同高）
    canvas->setScrollDepth(markerDepth - commonOffset);
    any = true;
  }
  m_linkScroll = wasLinked;
  m_overlay->update();
  if (any)
    m_datumMarker = markerName;
  return any;
}

void MultiWellView::clearDatum()
{
  m_datumMarker.clear();
}

void MultiWellView::setAvailableWells(const QStringList &wells)
{
  m_availableWells = wells;
}

void MultiWellView::setSelectedWells(const QStringList &wells)
{
  m_selectedWells = wells;
}

QString MultiWellView::deltaTableText() const
{
  // D5.7 井间层段厚度差表：行 = 标志层段（上->下），列 = 各井厚度
  // 标志层并集按深度排序；厚度 = 相邻同名标志层深度差
  struct Col
  {
    QString well;
    WellCompositeCanvas *canvas;
  };
  QList<Col> cols;
  QStringList header;
  header << tr("层段"); // #871
  for (int i = 0; i < m_panels.size() && i < capacity(); ++i)
  {
    auto *p = m_panels.at(i);
    if (!p || !p->canvas())
      continue;
    cols << Col{p->wellName(), p->canvas()};
    header << p->wellName();
  }
  if (cols.size() < 2)
    return QString();

  // 相邻标志层段并集（按 (upper,lower) 名对）
  QMap<QString, QVector<double>> thickness; // "T32->T35" → 各井厚度（NaN 缺）
  QStringList rowOrder;
  for (int c = 0; c < cols.size(); ++c)
  {
    const auto markers = cols.at(c).canvas->markerLines();
    for (int i = 1; i < markers.size(); ++i)
    {
      const QString key = QStringLiteral("%1->%2").arg(markers.at(i - 1).second, markers.at(i).second);
      if (!thickness.contains(key))
      {
        thickness.insert(key, QVector<double>(cols.size(), std::numeric_limits<double>::quiet_NaN()));
        rowOrder << key;
      }
      thickness[key][c] = markers.at(i).first - markers.at(i - 1).first;
    }
  }

  QStringList lines;
  lines << header.join(QLatin1Char('\t'));
  for (const QString &key : rowOrder)
  {
    QStringList row;
    row << key;
    for (double v : thickness.value(key))
      row << (std::isnan(v) ? QStringLiteral("—") : QString::number(v, 'f', 1));
    lines << row.join(QLatin1Char('\t'));
  }
  return lines.join(QLatin1Char('\n'));
}

// ----------------------------------------------------------------------------
// D5.5 WellSelectionDialog
// ----------------------------------------------------------------------------
WellSelectionDialog::WellSelectionDialog(const QStringList &wells, const QStringList &referenceWells,
                                         const QStringList &initialSelection, QWidget *parent)
  : QDialog(parent), m_wells(wells), m_referenceWells(referenceWells), m_selected(initialSelection)
{
  setObjectName(QStringLiteral("wellCompositeWellSelectionDialog"));
  setWindowTitle(tr("选择对比井"));
  setMinimumSize(paleo::ui_detail::boundedToAvailable(
      QSize(fontMetrics().averageCharWidth() * 40, fontMetrics().lineSpacing() * 20),
      paleo::ui_detail::availableSizeFor(this))); // #881：字体推导 + 屏幕夹取

  auto *root = new QVBoxLayout(this);
  root->addWidget(new QLabel(tr("测区井（蓝）/ 参考井（琥珀）"), this));

  m_list = new QListWidget(this);
  m_list->setObjectName(QStringLiteral("wellSelectionList"));
  for (const QString &w : wells)
  {
    auto *item = new QListWidgetItem(w, m_list);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    const bool ref = referenceWells.contains(w);
    item->setCheckState(m_selected.contains(w) ? Qt::Checked : Qt::Unchecked);
    // D7.10 参考井/测区井视觉语义保持：琥珀/蓝
    PaleoTheme::setItemTextColor(item, ref ? PaleoTheme::ItemTextColor::Warning
                                         : PaleoTheme::ItemTextColor::Primary);
    item->setData(Qt::UserRole, ref ? QStringLiteral("ref") : QStringLiteral("survey"));
  }
  root->addWidget(m_list, 1);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);

  connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
    if (item->checkState() == Qt::Checked)
    {
      if (!m_selected.contains(item->text()))
        m_selected << item->text();
    }
    else
    {
      m_selected.removeAll(item->text());
    }
  });
}

void WellSelectionDialog::toggleWell(const QString &name, bool checked)
{
  for (int i = 0; i < m_list->count(); ++i)
  {
    auto *item = m_list->item(i);
    if (item->text() == name)
    {
      item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
      return;
    }
  }
}

} // namespace WellComposite
