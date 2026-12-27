// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "services/commandplacement.h"
#include "services/commandspec.h"

#include <QAbstractButton>
#include <QIcon>
#include <QString>
#include <QVariantMap>
#include <QWidget>

#include <functional>

class QAction;
class QMenu;

namespace paleo::chrome {

struct WorkbenchCommandBridge {
  std::function<bool(const QString &commandId, const QVariantMap &params)> trigger;
  std::function<paleo::command::CommandState(const QString &commandId)> queryState;
  std::function<bool(const QString &commandId)> isCommandVisible;
  std::function<QMenu *(const QString &commandId)> submenuFor;
};

class PALEO_UI_KIT_EXPORT ChromePanel : public QWidget {
  Q_OBJECT
public:
  enum class Surface { Surface, SurfaceAlt, SurfaceAltRaised };

  explicit ChromePanel(Surface surface = Surface::Surface, QWidget *parent = nullptr);
  void setSurface(Surface surface);
  void setBorderEdges(Qt::Edges edges);

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  Surface m_surface = Surface::Surface;
  Qt::Edges m_edges;
};

class PALEO_UI_KIT_EXPORT ChromeDivider final : public QWidget {
  Q_OBJECT
public:
  explicit ChromeDivider(Qt::Orientation orientation = Qt::Vertical, QWidget *parent = nullptr);

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  Qt::Orientation m_orientation = Qt::Vertical;
};

class PALEO_UI_KIT_EXPORT ChromeCapsule final : public QWidget {
  Q_OBJECT
public:
  enum class Kind { Neutral, Success, Warning, Error };

  explicit ChromeCapsule(QWidget *parent = nullptr);
  void setKind(Kind kind);
  Kind kind() const { return m_kind; }
  void setText(const QString &text);
  QString text() const { return m_text; }
  void setInteractive(bool interactive);

signals:
  void clicked();

protected:
  void paintEvent(QPaintEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;

private:
  void syncSize();

  Kind m_kind = Kind::Neutral;
  QString m_text;
  bool m_interactive = false;
};

class PALEO_UI_KIT_EXPORT ChromeAppMark final : public QWidget {
  Q_OBJECT
public:
  explicit ChromeAppMark(QWidget *parent = nullptr);

protected:
  void paintEvent(QPaintEvent *event) override;
};

class PALEO_UI_KIT_EXPORT ChromeSysButton final : public QAbstractButton {
  Q_OBJECT
public:
  enum class Glyph { Minimize, Maximize, Restore, Close };

  explicit ChromeSysButton(Glyph glyph, QWidget *parent = nullptr);
  void setGlyph(Glyph glyph);
  Glyph glyph() const { return m_glyph; }

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  Glyph m_glyph = Glyph::Minimize;
};

PALEO_UI_KIT_EXPORT QString resolveCommandText(const paleo::command::CommandPlacement &cp);
PALEO_UI_KIT_EXPORT QString resolveCommandTooltip(const paleo::command::CommandPlacement &cp);
PALEO_UI_KIT_EXPORT QIcon resolveCommandIcon(const paleo::command::CommandPlacement &cp,
                                             int size = 16);
PALEO_UI_KIT_EXPORT QAction *makeCommandAction(const paleo::command::CommandPlacement &cp,
                                               const WorkbenchCommandBridge &bridge,
                                               QObject *parent);
PALEO_UI_KIT_EXPORT void syncCommandActionState(QAction *action,
                                                const WorkbenchCommandBridge &bridge);
PALEO_UI_KIT_EXPORT void applyLabelColor(QWidget *widget, const QColor &color);
PALEO_UI_KIT_EXPORT QString commandIdProperty(const QObject *action);

} // namespace paleo::chrome
