// 层：视图
#include "chromeprimitives.h"

#include "ui/paleoicons.h"
#include "ui/paleotheme_tokens.h"

#include <QAction>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPolygonF>

namespace paleo::chrome {
namespace {

constexpr const char *kCommandIdProp = "paleoCommandId";
constexpr int kMarkSize = 20;
constexpr int kCapsuleHeight = 20;
constexpr int kSysBtnWidth = 46;
constexpr int kSysBtnHeight = 40;
constexpr int kGlyphHalf = 5;

QString shellIconNameForCommand(const QString &commandId) {
  if (commandId == QLatin1String("edit.undo") ||
      commandId == QLatin1String("stratigraphy.undoEdit"))
    return QStringLiteral("action/undo");
  if (commandId == QLatin1String("edit.redo") ||
      commandId == QLatin1String("stratigraphy.redoEdit"))
    return QStringLiteral("action/redo");
  if (commandId == QLatin1String("project.save") ||
      commandId == QLatin1String("edit.save") ||
      commandId == QLatin1String("stratigraphy.saveVersion"))
    return QStringLiteral("action/save");
  if (commandId == QLatin1String("map.pan"))
    return QStringLiteral("action/drag");
  if (commandId == QLatin1String("map.zoomIn"))
    return QStringLiteral("action/zoom-in");
  if (commandId == QLatin1String("map.zoomOut"))
    return QStringLiteral("action/zoom-out");
  if (commandId == QLatin1String("map.zoomFull") ||
      commandId == QLatin1String("stratigraphy.fitAll"))
    return QStringLiteral("action/zoom-fit");
  if (commandId == QLatin1String("map.identify") ||
      commandId == QLatin1String("edit.select"))
    return QStringLiteral("navigation/crosshair");
  if (commandId == QLatin1String("edit.cancel"))
    return QStringLiteral("action/close-small");
  if (commandId == QLatin1String("edit.vertex") ||
      commandId == QLatin1String("edit.mode"))
    return QStringLiteral("misc/pen");
  if (commandId == QLatin1String("edit.splitFeature"))
    return QStringLiteral("action/crop");
  if (commandId == QLatin1String("edit.topological") ||
      commandId == QLatin1String("edit.crossLayerTopo"))
    return QStringLiteral("misc/magnet");
  if (commandId == QLatin1String("view.theme.dark"))
    return QStringLiteral("misc/moon");
  if (commandId == QLatin1String("view.params") ||
      commandId == QLatin1String("edit.cad"))
    return QStringLiteral("misc/tool");
  if (commandId == QLatin1String("view.stage.data"))
    return QStringLiteral("misc/library");
  if (commandId == QLatin1String("view.stage.correlation"))
    return QStringLiteral("misc/tracklist");
  if (commandId == QLatin1String("view.stage.predict"))
    return QStringLiteral("misc/function-curve");
  if (commandId == QLatin1String("view.stage.seismic"))
    return QStringLiteral("misc/wave");
  if (commandId == QLatin1String("view.stage.compose"))
    return QStringLiteral("misc/globe");
  if (commandId == QLatin1String("data.list.unresolved"))
    return QStringLiteral("action/filter");
  if (commandId == QLatin1String("data.list.refresh"))
    return QStringLiteral("action/refresh");
  if (commandId == QLatin1String("data.graph.open"))
    return QStringLiteral("misc/items-tree");
  return {};
}

} // namespace

ChromePanel::ChromePanel(Surface surface, QWidget *parent)
    : QWidget(parent), m_surface(surface) {}

void ChromePanel::setSurface(Surface surface) {
  if (m_surface == surface)
    return;
  m_surface = surface;
  update();
}

void ChromePanel::setBorderEdges(Qt::Edges edges) {
  if (m_edges == edges)
    return;
  m_edges = edges;
  update();
}

void ChromePanel::paintEvent(QPaintEvent *) {
  const auto &t = PaleoTheme::tokens();
  QPainter p(this);
  const QColor bg = m_surface == Surface::Surface      ? t.surface
                    : m_surface == Surface::SurfaceAlt ? t.surfaceAlt
                                                       : t.surfaceAltRaised;
  p.fillRect(rect(), bg);
  if (m_edges.testFlag(Qt::TopEdge))
    p.fillRect(QRect(0, 0, width(), 1), t.border);
  if (m_edges.testFlag(Qt::BottomEdge))
    p.fillRect(QRect(0, height() - 1, width(), 1), t.border);
  if (m_edges.testFlag(Qt::LeftEdge))
    p.fillRect(QRect(0, 0, 1, height()), t.border);
  if (m_edges.testFlag(Qt::RightEdge))
    p.fillRect(QRect(width() - 1, 0, 1, height()), t.border);
}

ChromeDivider::ChromeDivider(Qt::Orientation orientation, QWidget *parent)
    : QWidget(parent), m_orientation(orientation) {
  if (m_orientation == Qt::Vertical) {
    setFixedWidth(1);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
  } else {
    setFixedHeight(1);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }
}

void ChromeDivider::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.fillRect(rect(), PaleoTheme::tokens().border);
}

ChromeCapsule::ChromeCapsule(QWidget *parent) : QWidget(parent) {
  setFixedHeight(kCapsuleHeight);
  syncSize();
}

void ChromeCapsule::setKind(Kind kind) {
  if (m_kind == kind)
    return;
  m_kind = kind;
  update();
}

void ChromeCapsule::setText(const QString &text) {
  if (m_text == text)
    return;
  m_text = text;
  syncSize();
  update();
}

void ChromeCapsule::setInteractive(bool interactive) {
  m_interactive = interactive;
  setCursor(interactive ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void ChromeCapsule::syncSize() {
  const auto &t = PaleoTheme::tokens();
  QFontMetrics fm(PaleoTheme::bodyFont(t.labelPt));
  setFixedWidth(qMax(kCapsuleHeight, fm.horizontalAdvance(m_text) + t.spacingMd));
}

void ChromeCapsule::paintEvent(QPaintEvent *) {
  const auto &t = PaleoTheme::tokens();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  QColor bg = t.surfaceAltRaised;
  QColor fg = t.textMuted;
  QColor bd = t.border;
  switch (m_kind) {
  case Kind::Success:
    bg = t.successBg;
    fg = t.successText;
    bd = t.success;
    break;
  case Kind::Warning:
    bg = t.warningBg;
    fg = t.warningText;
    bd = t.warning;
    break;
  case Kind::Error:
    bg = t.errorBg;
    fg = t.errorText;
    bd = t.error;
    break;
  case Kind::Neutral:
    break;
  }
  const QRectF r = rect().adjusted(0.5, 0.5, -0.5, -0.5);
  p.setPen(QPen(bd, 1.0));
  p.setBrush(bg);
  p.drawRoundedRect(r, r.height() / 2.0, r.height() / 2.0);
  p.setPen(fg);
  p.setFont(PaleoTheme::bodyFont(t.labelPt));
  p.drawText(rect(), Qt::AlignCenter, m_text);
}

void ChromeCapsule::mouseReleaseEvent(QMouseEvent *event) {
  if (m_interactive && event->button() == Qt::LeftButton && rect().contains(event->pos()))
    emit clicked();
  QWidget::mouseReleaseEvent(event);
}

ChromeAppMark::ChromeAppMark(QWidget *parent) : QWidget(parent) {
  setFixedSize(kMarkSize, kMarkSize);
}

void ChromeAppMark::paintEvent(QPaintEvent *) {
  const auto &t = PaleoTheme::tokens();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.setBrush(t.primary);
  const qreal r = t.radiusSm;
  p.drawRoundedRect(rect(), r, r);
  p.setPen(t.onPrimary);
  QFont f = PaleoTheme::bodyFont(t.bodyPt);
  f.setWeight(QFont::DemiBold);
  p.setFont(f);
  p.drawText(rect(), Qt::AlignCenter, QStringLiteral("P"));
}

ChromeSysButton::ChromeSysButton(Glyph glyph, QWidget *parent)
    : QAbstractButton(parent), m_glyph(glyph) {
  setFixedSize(kSysBtnWidth, kSysBtnHeight);
  setAttribute(Qt::WA_Hover, true);
  setFocusPolicy(Qt::NoFocus);
}

void ChromeSysButton::setGlyph(Glyph glyph) {
  if (m_glyph == glyph)
    return;
  m_glyph = glyph;
  update();
}

void ChromeSysButton::paintEvent(QPaintEvent *) {
  const auto &t = PaleoTheme::tokens();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  const bool hot = underMouse();
  if (hot)
    p.fillRect(rect(), m_glyph == Glyph::Close ? t.error : t.surfaceAltRaised);
  const QColor fg = (hot && m_glyph == Glyph::Close) ? t.onPrimary : t.text;
  p.setPen(QPen(fg, 1.3));
  const int cx = width() / 2;
  const int cy = height() / 2;
  switch (m_glyph) {
  case Glyph::Minimize:
    p.drawLine(cx - kGlyphHalf, cy + 1, cx + kGlyphHalf, cy + 1);
    break;
  case Glyph::Maximize:
    p.drawRect(cx - kGlyphHalf, cy - kGlyphHalf, kGlyphHalf * 2, kGlyphHalf * 2);
    break;
  case Glyph::Restore:
    p.drawRect(cx - kGlyphHalf, cy - 3, 8, 8);
    p.drawPolyline(QPolygonF{QPointF(cx - 3, cy - kGlyphHalf),
                             QPointF(cx + kGlyphHalf, cy - kGlyphHalf),
                             QPointF(cx + kGlyphHalf, cy + 3),
                             QPointF(cx + 3, cy + 3)});
    break;
  case Glyph::Close:
    p.drawLine(cx - kGlyphHalf, cy - kGlyphHalf, cx + kGlyphHalf, cy + kGlyphHalf);
    p.drawLine(cx + kGlyphHalf, cy - kGlyphHalf, cx - kGlyphHalf, cy + kGlyphHalf);
    break;
  }
}

QString resolveCommandText(const paleo::command::CommandPlacement &cp) {
  if (cp.uiText && *cp.uiText) {
    const char *ctx = (cp.uiContext && *cp.uiContext) ? cp.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, cp.uiText);
  }
  const auto spec = paleo::command::CommandRegistry::spec(cp.commandId);
  return spec.isValid() && spec.title && *spec.title
             ? QCoreApplication::translate("PaleoCommands", spec.title)
             : cp.commandId;
}

QString resolveCommandTooltip(const paleo::command::CommandPlacement &cp) {
  if (cp.uiTooltip && *cp.uiTooltip) {
    const char *ctx = (cp.uiContext && *cp.uiContext) ? cp.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, cp.uiTooltip);
  }
  const auto spec = paleo::command::CommandRegistry::spec(cp.commandId);
  return spec.isValid() && spec.tooltip && *spec.tooltip
             ? QCoreApplication::translate("PaleoCommands", spec.tooltip)
             : QString();
}

QIcon resolveCommandIcon(const paleo::command::CommandPlacement &cp, int size) {
  if (cp.commandId == QLatin1String("data.preview.maximize"))
    return PaleoIcons::maximize();
  const QString shellName = shellIconNameForCommand(cp.commandId);
  if (!shellName.isEmpty())
    return PaleoIcons::shellIcon(shellName, size);
  if (!cp.iconName.isEmpty()) {
    if (cp.iconName.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))
      return PaleoIcons::qgisTheme(cp.iconName);
    return PaleoIcons::commandIcon(cp.iconName);
  }
  return {};
}

QAction *makeCommandAction(const paleo::command::CommandPlacement &cp,
                           const WorkbenchCommandBridge &bridge,
                           QObject *parent) {
  auto *act = new QAction(resolveCommandIcon(cp), resolveCommandText(cp), parent);
  act->setObjectName(QStringLiteral("workbenchCmd.") + cp.commandId);
  act->setProperty(kCommandIdProp, cp.commandId);
  const QString tip = resolveCommandTooltip(cp);
  act->setProperty("paleo.baseToolTip", tip);
  if (!tip.isEmpty())
    act->setToolTip(tip);
  act->setVisible(cp.initiallyVisible);
  QObject::connect(act, &QAction::triggered, act,
                   [id = cp.commandId, trigger = bridge.trigger, act](bool checked) {
                     if (!trigger)
                       return;
                     QVariantMap params;
                     if (act->isCheckable())
                       params.insert(QStringLiteral("checked"), checked);
                     trigger(id, params);
                   });
  syncCommandActionState(act, bridge);
  return act;
}

void syncCommandActionState(QAction *action, const WorkbenchCommandBridge &bridge) {
  if (!action)
    return;
  const QString id = commandIdProperty(action);
  if (id.isEmpty())
    return;
  if (bridge.isCommandVisible)
    action->setVisible(bridge.isCommandVisible(id));
  if (!bridge.queryState)
    return;
  const auto st = bridge.queryState(id);
  action->setEnabled(st.enabled);
  if (st.checkable) {
    action->setCheckable(true);
    action->setChecked(st.checked);
  }
  if (!action->property("paleo.baseToolTip").isValid())
    action->setProperty("paleo.baseToolTip", action->toolTip());
  if (!st.enabled && !st.reason.isEmpty())
    action->setToolTip(st.reason);
  else
    action->setToolTip(action->property("paleo.baseToolTip").toString());
}

void applyLabelColor(QWidget *widget, const QColor &color) {
  if (!widget)
    return;
  QPalette pal = widget->palette();
  pal.setColor(QPalette::WindowText, color);
  pal.setColor(QPalette::Text, color);
  widget->setPalette(pal);
}

QString commandIdProperty(const QObject *action) {
  return action ? action->property(kCommandIdProp).toString() : QString();
}

} // namespace paleo::chrome
