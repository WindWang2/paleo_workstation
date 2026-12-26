// 层：视图
// token 例外：DESIGN 数据符号例外：参考井地层关联线的琥珀色数据叠加。（tools/ui-token-exceptions.json 精确计数）。
#include "../paleotheme.h"
#include "../windowsizing_internal.h"
#include "multiwellview.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFontMetrics>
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

// 状态色必须配文字：待复核 / 悬挂 / 已确认；人工连接再加「人工」，避免只剩实线。
QString linkStatusText(const CorrelationLinkDisplay &link)
{
  const char *ctx = "WellComposite::MultiWellView";
  const QString state = link.dangling ? QCoreApplication::translate(ctx, "悬挂")
                        : (link.status == QLatin1String("review")
                               ? QCoreApplication::translate(ctx, "待复核")
                               : QCoreApplication::translate(ctx, "已确认"));
  if (link.source == QLatin1String("manual"))
    return QCoreApplication::translate(ctx, "人工·%1").arg(state);
  return state;
}

void paintLinkStatus(QPainter &p, const QPainterPath &path, const QString &text,
                     const QColor &ink, const QColor &bg)
{
  p.save();
  const QFont font = PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt);
  p.setFont(font);
  const QFontMetricsF fm(font);
  const qreal padX = 4.0;
  const qreal w = fm.horizontalAdvance(text) + padX * 2.0;
  const qreal h = fm.height() + 2.0;
  const QPointF mid = path.pointAtPercent(0.5);
  const QRectF badge(mid.x() - w / 2.0, mid.y() - h / 2.0, w, h);
  p.fillRect(badge, bg);
  p.setPen(QPen(PaleoTheme::tokens().border, 1.0));
  p.drawRect(badge);
  p.setPen(ink);
  p.drawText(badge, Qt::AlignCenter, text);
  p.restore();
}

// overlay：透明覆盖层画 correlation 线（D5.3）。连井编辑模式下转为交互
// 态——捕获鼠标做人工连接拖画/弯折调整/右键菜单，退出恢复透明穿透。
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

  // 编辑手势产物回调（owner 构造时注入，转发为 MultiWellView 信号——
  // 匿名命名空间类不能是 QObject 友元）。
  std::function<void(qlonglong, double, qlonglong, double)> onManualLink;
  std::function<void(const QString &, double)> onBendLink;
  std::function<void(const QString &, const QPoint &)> onLinkMenu;

  void setEditMode(bool on)
  {
    if (m_editMode == on)
      return;
    m_editMode = on;
    setAttribute(Qt::WA_TransparentForMouseEvents, !on);
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
    m_drag = Drag::None;
    update();
  }

  // 面板画布矩形（容器坐标，与 paint 共用同一份几何事实）。
  QList<QPair<WellCompositePanel *, QRect>> panelGeometries() const
  {
    QList<QPair<WellCompositePanel *, QRect>> geom;
    for (int i = 0; i < m_owner->slotCount(); ++i)
    {
      WellCompositePanel *panel = m_owner->panelAt(i);
      if (!panel || !panel->isVisible())
        continue;
      QWidget *canvas = panel->canvas()->depthViewport();
      if (!canvas)
        continue;
      const QPoint tl = canvas->mapTo(m_owner, QPoint(0, 0));
      geom << qMakePair(panel, QRect(tl, canvas->size()));
    }
    return geom;
  }

  // 一条持久连接的显示几何（弯折后）。hit-test 与 paint 共用。
  static QPainterPath linkPath(const QPointF &start, const QPointF &end,
                               double controlOffset, double gapWidth)
  {
    QPainterPath path(start);
    if (std::abs(controlOffset) > 1e-9)
    {
      const QPointF control((start.x() + end.x()) * 0.5 + controlOffset * gapWidth,
                            (start.y() + end.y()) * 0.5);
      path.quadTo(control, end);
    }
    else
      path.lineTo(end);
    return path;
  }

  struct LinkGeometry
  {
    const CorrelationLinkDisplay *link = nullptr;
    QPointF start, end;
    double gapWidth = 1.0;
    QPainterPath path;
  };

  // 指定相邻井对的可见持久连接几何（含弯折与实时拖动预览）。
  QList<LinkGeometry> linkGeometries(WellCompositePanel *leftPanel, const QRect &leftRect,
                                     WellCompositePanel *rightPanel, const QRect &rightRect,
                                     const CorrelationLinkSet &set) const
  {
    QList<LinkGeometry> rows;
    WellCompositeCanvas *lc = leftPanel->canvas();
    WellCompositeCanvas *rc = rightPanel->canvas();
    const double gapWidth = double(rightRect.left() - leftRect.right());
    for (const auto &link : set.links)
    {
      if (link.leftMd < lc->visibleTopDepth() || link.leftMd > lc->visibleBottomDepth())
        continue;
      if (link.rightMd < rc->visibleTopDepth() || link.rightMd > rc->visibleBottomDepth())
        continue;
      LinkGeometry row;
      row.link = &link;
      row.start = QPointF(leftRect.right(), leftRect.top() + lc->depthToY(link.leftMd));
      row.end = QPointF(rightRect.left(), rightRect.top() + rc->depthToY(link.rightMd));
      row.gapWidth = gapWidth;
      double offset = link.controlOffset;
      if (m_drag == Drag::Bend && m_bendLinkId == link.linkId)
        offset = m_bendLive;
      row.path = linkPath(row.start, row.end, offset, gapWidth);
      rows.append(row);
    }
    return rows;
  }

  // 命中持久连接（6px 阈值，折线化采样）。空串 = 未命中。
  QString hitLink(const QPointF &pt) const
  {
    const auto geom = panelGeometries();
    QString best;
    double bestDist = 6.0;
    for (int g = 1; g < geom.size(); ++g)
    {
      const auto &left = geom.at(g - 1);
      const auto &right = geom.at(g);
      const qlonglong leftId = left.first->property("wellId").toLongLong();
      const qlonglong rightId = right.first->property("wellId").toLongLong();
      const CorrelationLinkSet *set =
          (leftId && rightId) ? m_owner->correlationLinkSet(leftId, rightId) : nullptr;
      if (!set)
        continue;
      for (const auto &row : linkGeometries(left.first, left.second, right.first, right.second, *set))
      {
        for (const auto &polygon : row.path.toSubpathPolygons())
          for (int k = 1; k < polygon.size(); ++k)
          {
            const QPointF prev = polygon[k - 1], cur = polygon[k];
            const QPointF d = cur - prev;
            const double len2 = QPointF::dotProduct(d, d);
            double u = len2 > 0.0 ? QPointF::dotProduct(pt - prev, d) / len2 : 0.0;
            u = qBound(0.0, u, 1.0);
            const double dist = QLineF(pt, prev + u * d).length();
            if (dist < bestDist)
            {
              bestDist = dist;
              best = row.link->linkId;
            }
          }
      }
    }
    return best;
  }

  // 命中面板画布 → 面板与深度（MD）；不在任何画布内 → nullptr。
  WellCompositePanel *panelAtPoint(const QPointF &pt, double *depthOut,
                                   QList<QPair<WellCompositePanel *, QRect>> *geomOut = nullptr) const
  {
    const auto geom = panelGeometries();
    if (geomOut)
      *geomOut = geom;
    for (const auto &[panel, rect] : geom)
      if (rect.contains(pt.toPoint()))
      {
        if (depthOut)
          *depthOut = panel->canvas()->yToDepth(pt.y() - rect.top());
        return panel;
      }
    return nullptr;
  }

  void paintEvent(QPaintEvent *) override
  {
    if (!m_owner || !m_owner->showCorrelationLines())
      return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QStringLiteral("#B45309")), 1.4, Qt::DashDotLine));

    const auto geom = panelGeometries();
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
        const auto &t = PaleoTheme::tokens();
        for (const auto &row : linkGeometries(left.first, left.second, right.first, right.second, *set))
        {
          const auto &link = *row.link;
          // warning = 待复核；error = 悬挂；warningText = 已确认。文字与色一起画。
          QColor color = t.warningText;
          QColor ink = t.warningText;
          QColor chip = t.surface;
          Qt::PenStyle style = Qt::SolidLine;
          double width = 1.4;
          if (link.status == QLatin1String("review"))
          {
            color = t.warning;
            ink = t.warningText;
            chip = t.warningBg;
            style = Qt::DashDotLine;
          }
          if (link.dangling)
          {
            color = t.error;
            ink = t.errorText;
            chip = t.errorBg;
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
          p.drawPath(row.path);
          paintLinkStatus(p, row.path, linkStatusText(link), ink, chip);
        }
        continue;
      }

      p.setPen(QPen(PaleoTheme::tokens().warningText, 1.4, Qt::DashDotLine));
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

    // 连井编辑手势的实时几何反馈：新连接皮筋（弯折预览已编进路径）。
    if (m_drag == Drag::NewLink)
    {
      p.setPen(QPen(PaleoTheme::tokens().primary, 1.6, Qt::DashLine));
      p.drawLine(m_dragStartPos, m_mousePos);
    }
  }

  void mousePressEvent(QMouseEvent *e) override
  {
    if (!m_editMode)
      return;
    if (e->button() == Qt::RightButton)
    {
      const QString hit = hitLink(e->pos());
      if (!hit.isEmpty() && onLinkMenu)
        onLinkMenu(hit, e->globalPosition().toPoint());
      return;
    }
    if (e->button() != Qt::LeftButton)
      return;

    // 弯折优先于新建：落在既有连接附近即拖动弯折。
    const QString hit = hitLink(e->pos());
    if (!hit.isEmpty())
    {
      const auto geom = panelGeometries();
      for (int g = 1; g < geom.size() && m_drag != Drag::Bend; ++g)
      {
        const auto &left = geom.at(g - 1);
        const auto &right = geom.at(g);
        const qlonglong leftId = left.first->property("wellId").toLongLong();
        const qlonglong rightId = right.first->property("wellId").toLongLong();
        const CorrelationLinkSet *set =
            (leftId && rightId) ? m_owner->correlationLinkSet(leftId, rightId) : nullptr;
        if (!set)
          continue;
        for (const auto &row : linkGeometries(left.first, left.second, right.first, right.second, *set))
          if (row.link->linkId == hit)
          {
            m_drag = Drag::Bend;
            m_bendLinkId = hit;
            m_bendGapWidth = row.gapWidth;
            m_bendMidX = (row.start.x() + row.end.x()) * 0.5;
            m_bendLive = row.link->controlOffset;
            break;
          }
      }
      if (m_drag == Drag::Bend)
      {
        m_mousePos = e->pos();
        update();
        return;
      }
    }

    double depth = 0.0;
    if (auto *panel = panelAtPoint(e->pos(), &depth))
    {
      m_drag = Drag::NewLink;
      m_dragWell = panel->property("wellId").toLongLong();
      m_dragDepth = depth;
      m_dragStartPos = e->pos();
      m_mousePos = e->pos();
      update();
    }
  }

  void mouseMoveEvent(QMouseEvent *e) override
  {
    if (m_drag == Drag::None)
      return;
    m_mousePos = e->pos();
    if (m_drag == Drag::Bend)
    {
      // 视觉弯折顶点是二次贝塞尔控制点位移的一半——让顶点跟随鼠标，
      // 控制量取位移两倍折算缝宽比例，夹取 [-1, 1]。
      m_bendLive = qBound(-1.0, 2.0 * (e->pos().x() - m_bendMidX) / qMax(1.0, m_bendGapWidth), 1.0);
    }
    update();
  }

  void mouseReleaseEvent(QMouseEvent *e) override
  {
    if (e->button() != Qt::LeftButton || m_drag == Drag::None)
      return;
    if (m_drag == Drag::Bend)
    {
      if (onBendLink)
        onBendLink(m_bendLinkId, m_bendLive);
      m_drag = Drag::None;
      update();
      return;
    }
    // 新建连接：落点必须在相邻的另一口井画布内。
    QList<QPair<WellCompositePanel *, QRect>> geom;
    double endDepth = 0.0;
    auto *endPanel = panelAtPoint(e->pos(), &endDepth, &geom);
    const qlonglong endWell = endPanel ? endPanel->property("wellId").toLongLong() : 0;
    if (endPanel && endWell && m_dragWell && endWell != m_dragWell)
    {
      int startIndex = -1, endIndex = -1;
      for (int i = 0; i < geom.size(); ++i)
      {
        if (geom.at(i).first->property("wellId").toLongLong() == m_dragWell)
          startIndex = i;
        if (geom.at(i).first == endPanel)
          endIndex = i;
      }
      if (startIndex >= 0 && endIndex >= 0 && std::abs(endIndex - startIndex) == 1 && onManualLink)
      {
        // 统一按显示序左→右发出，壳层不必判断方向。
        if (startIndex < endIndex)
          onManualLink(m_dragWell, m_dragDepth, endWell, endDepth);
        else
          onManualLink(endWell, endDepth, m_dragWell, m_dragDepth);
      }
    }
    m_drag = Drag::None;
    update();
  }

private:
  enum class Drag { None, NewLink, Bend };
  MultiWellView *m_owner = nullptr;
  bool m_editMode = false;
  Drag m_drag = Drag::None;
  qlonglong m_dragWell = 0;
  double m_dragDepth = 0.0;
  QPointF m_dragStartPos;
  QPointF m_mousePos;
  QString m_bendLinkId;
  double m_bendGapWidth = 1.0;
  double m_bendMidX = 0.0;
  double m_bendLive = 0.0;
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
  auto *overlay = static_cast<CorrelationOverlay *>(m_overlay);
  overlay->onManualLink = [this](qlonglong lw, double ld, qlonglong rw, double rd) {
    emit manualLinkDragged(lw, ld, rw, rd);
  };
  overlay->onBendLink = [this](const QString &id, double offset) {
    emit linkBendDragged(id, offset);
  };
  overlay->onLinkMenu = [this](const QString &id, const QPoint &pos) {
    emit linkMenuRequested(id, pos);
  };
  m_overlay->hide();
  relayout();
}

MultiWellView::~MultiWellView()
{
  m_linkScroll = false;
  for (WellCompositePanel *panel : m_panels)
    if (panel && panel->canvas())
      panel->canvas()->disconnect(this);
  m_panels.clear();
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

void MultiWellView::setLinkEditMode(bool on)
{
  if (m_linkEditMode == on)
    return;
  m_linkEditMode = on;
  static_cast<CorrelationOverlay *>(m_overlay)->setEditMode(on);
  emit linkEditModeChanged(on);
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
