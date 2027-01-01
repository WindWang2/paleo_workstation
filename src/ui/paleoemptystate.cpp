// 层：视图
#include "paleoemptystate.h"

#include "paleotheme.h"

#include <QEvent>

PaleoEmptyStateLabel::PaleoEmptyStateLabel(const QString &text, QWidget *host,
                                           Kind kind)
  : QLabel(text, host), m_kind(kind)
{
    setAlignment(Qt::AlignCenter);
    setTextFormat(Qt::PlainText);
    setWordWrap(true);
    setObjectName(kind == Kind::Error     ? QStringLiteral("emptyStateCardError")
                  : kind == Kind::Degraded ? QStringLiteral("emptyStateCardDegraded")
                                           : QStringLiteral("emptyStateCard"));
    // 空态卡片 = 语义色字 + surface 卡片底（失败/降级用 error/warning 字），
    // 圆角 8px（DESIGN.md 卡片档）。活体样式：换主题自动重算。
    PaleoTheme::applyThemedStyleSheet(this, [this] {
      const auto &t = PaleoTheme::tokens();
      const QColor fg = m_kind == Kind::Error    ? t.errorText
                        : m_kind == Kind::Degraded ? t.warningText
                                                    : t.textMuted;
      return PaleoTheme::metricStyleSheet(QStringLiteral(
                 "background: rgba(%1,%2,%3,0.9); color: %4; padding: {spacing.md}px {spacing.md}px;"
                 " border: 1px solid %5; border-radius: {rounded.md}px;"))
          .arg(t.surface.red())
          .arg(t.surface.green())
          .arg(t.surface.blue())
          .arg(fg.name().toUpper(), t.border.name().toUpper());
    });
    if (host)
    {
      host->installEventFilter(this);
      recenter(host->size());
    }
}

void PaleoEmptyStateLabel::setDetailText(const QString &text)
{
    setText(text);
    if (parentWidget())
      recenter(parentWidget()->size());
}

bool PaleoEmptyStateLabel::eventFilter(QObject *obj, QEvent *ev)
{
    if (ev->type() == QEvent::Resize)
      if (auto *w = qobject_cast<QWidget *>(obj))
        recenter(w->size());
    return QLabel::eventFilter(obj, ev);
}

void PaleoEmptyStateLabel::recenter(const QSize &host)
{
    // Bound after measuring: adjustSize() after resize() restores the wide
    // size hint and used to clip guidance in narrow docks.
    ensurePolished();
    updateGeometry();
    const int maxW = qMax(1, host.width() - 24);
    const int w = qMin(maxW, qMax(140, sizeHint().width()));
    const int pad = PaleoTheme::tokens().spacingMd + 2;
    const QMargins cm = contentsMargins();
    const int innerW = qMax(1, w - cm.left() - cm.right() - 2 * pad);
    const int textH = fontMetrics().boundingRect(QRect(0, 0, innerW, 10000),
                                                 Qt::TextWordWrap | Qt::AlignCenter, text()).height()
                      + cm.top() + cm.bottom() + 2 * pad + 8;
    const int h = qMin(qMax(1, host.height() - 8),
                       qMax(56, qMax(qMax(heightForWidth(w), textH), sizeHint().height() + 8)));
    resize(w, h);
    move(qMax(0, (host.width() - w) / 2),
         qMax(0, (host.height() - h) / 2));
}
