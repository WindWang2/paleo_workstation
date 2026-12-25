// 层：视图
#include "actionmirror.h"

#include <QAbstractButton>
#include <QAction>
#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QVariant>
#include <QWidget>

namespace
{
  class ButtonMirror : public QObject
  {
  public:
    ButtonMirror(QAction *action, QAbstractButton *button, bool syncText)
      : QObject(action), m_action(action), m_button(button), m_buttonId(button),
        m_syncText(syncText), m_baseTip(action->toolTip())
    {
      setObjectName(QStringLiteral("paleoButtonMirror"));
      button->installEventFilter(this);
      QObject::connect(action, &QAction::triggered, this, [this] {
        if (!m_action || m_action->property("paleoCommandId").isValid())
          return;
        activate();
      });
      QObject::connect(button, &QAbstractButton::toggled, this, [this](bool checked) {
        if (m_action)
          m_action->setChecked(checked);
      });
      QObject::connect(button, &QObject::destroyed, this, [this] {
        if (!m_action)
          return;
        m_action->setEnabled(false);
        m_action->setToolTip(QCoreApplication::translate(
            "PaleoActionMirror", "命令源按钮已销毁；切换页签或重建面板后恢复"));
      });
      sync();
    }

    void resync() { sync(); }

    bool activate(int targetChecked = -1)
    {
      if (!m_button || !m_button->isEnabled())
        return false;
      if (targetChecked >= 0 && m_button->isCheckable() && m_button->isChecked() == bool(targetChecked))
        return true;
      m_button->click();
      return true;
    }

  protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
      if ((ev->type() == QEvent::EnabledChange || ev->type() == QEvent::ToolTipChange) &&
          obj == m_buttonId)
        sync();
      return QObject::eventFilter(obj, ev);
    }

  private:
    void sync()
    {
      if (!m_button || !m_action)
        return;
      const QString gate = m_action->property("paleoGateReason").toString();
      m_action->setEnabled(m_button->isEnabled() && gate.isEmpty());
      if (m_syncText && !m_button->text().isEmpty())
        m_action->setText(m_button->text());
      const QString tip = m_button->toolTip();
      m_action->setToolTip(!gate.isEmpty() ? gate : (tip.isEmpty() ? m_baseTip : tip));
      QString help = m_button->whatsThis();
      if (help.isEmpty())
        help = m_button->accessibleDescription();
      if (!help.isEmpty())
        m_action->setWhatsThis(help);
      m_action->setCheckable(m_button->isCheckable());
      if (m_button->isCheckable())
        m_action->setChecked(m_button->isChecked());
      else if (m_action->isChecked())
        m_action->setChecked(false);
    }

    QPointer<QAction> m_action;
    QPointer<QAbstractButton> m_button;
    const QObject *m_buttonId;
    bool m_syncText;
    QString m_baseTip;
  };

  class VisibilityFollower : public QObject
  {
  public:
    VisibilityFollower(QAction *action, QWidget *widget)
      : QObject(action), m_action(action), m_widgetId(widget)
    {
      widget->installEventFilter(this);
      action->setChecked(!widget->isHidden());
    }

  protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
      if ((ev->type() == QEvent::ShowToParent || ev->type() == QEvent::HideToParent) &&
          obj == m_widgetId && m_action)
        m_action->setChecked(ev->type() == QEvent::ShowToParent);
      return QObject::eventFilter(obj, ev);
    }

  private:
    QPointer<QAction> m_action;
    const QObject *m_widgetId;
  };
} // namespace

namespace PaleoActionMirror
{
  void syncMirrors(QWidget *root)
  {
    if (!root)
      return;
    for (auto *a : root->findChildren<QAction *>())
      if (auto *m = a->findChild<QObject *>(QStringLiteral("paleoButtonMirror")))
        static_cast<ButtonMirror *>(m)->resync();
  }

  bool activateMirror(QAction *action, int targetChecked)
  {
    auto *m = action ? action->findChild<QObject *>(QStringLiteral("paleoButtonMirror")) : nullptr;
    return m && static_cast<ButtonMirror *>(m)->activate(targetChecked);
  }

  void applyGate(QAction *action, const QString &reason)
  {
    if (!action)
      return;
    action->setProperty("paleoGateReason", reason);
    if (auto *m = action->findChild<QObject *>(QStringLiteral("paleoButtonMirror")))
    {
      static_cast<ButtonMirror *>(m)->resync();
      return;
    }
    if (!reason.isEmpty() && !action->property("paleoGateSavedTip").isValid())
      action->setProperty("paleoGateSavedTip", action->toolTip());
    action->setEnabled(reason.isEmpty());
    if (!reason.isEmpty())
      action->setToolTip(reason);
    else if (action->property("paleoGateSavedTip").isValid())
    {
      action->setToolTip(action->property("paleoGateSavedTip").toString());
      action->setProperty("paleoGateSavedTip", QVariant());
    }
  }

  void mirror(QAction *action, QAbstractButton *button, bool syncText, bool hideSource)
  {
    if (!action)
      return;
    if (auto *old = action->findChild<QObject *>(QStringLiteral("paleoButtonMirror")))
      delete old;
    if (!button)
    {
      action->setEnabled(false);
      action->setToolTip(QCoreApplication::translate(
          "PaleoActionMirror", "命令源不可用；切换页签或重建面板后恢复"));
      return;
    }
    new ButtonMirror(action, button, syncText);
    if (hideSource)
      button->hide();
  }

  void followVisibility(QAction *checkable, QWidget *widget)
  {
    if (checkable && widget)
      new VisibilityFollower(checkable, widget);
  }
} // namespace PaleoActionMirror
