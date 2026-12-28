// 层：视图
#include "actionguard.h"

#include "paleonotify.h"

#include <QAction>
#include <QVariant>
#include <QWidget>

namespace paleo::ui
{
namespace
{
const char kLatchedProp[] = "paleoReadOnlyLatched";
const char kPrevEnabledProp[] = "paleoReadOnlyLatchPrevEnabled";
void applyLatch(QObject *target, bool enabledNow, bool readOnly,
                const std::function<void(bool)> &setEnabled)
{
    if (!target)
        return;
    const bool latched = target->property(kLatchedProp).toBool();
    if (readOnly)
    {
        if (!latched)
        {
            target->setProperty(kPrevEnabledProp, enabledNow);
            target->setProperty(kLatchedProp, true);
        }
        setEnabled(false);
        return;
    }
    if (latched)
    {
        const QVariant prev = target->property(kPrevEnabledProp);
        setEnabled(!prev.isValid() || prev.toBool());
        target->setProperty(kLatchedProp, false);
    }
}
} // namespace

bool ActionGuard::requireAll(QWidget *host, const QVector<Precondition> &rules)
{
    for (const Precondition &rule : rules)
    {
        if (rule.check && !rule.check())
        {
            PaleoNotify::warning(host, rule.failureMessage);
            return false;
        }
    }
    return true;
}

void ActionGuard::bindReadOnlyLatch(QAction *action, const std::function<bool()> &isReadOnly)
{
    if (!action)
        return;
    applyLatch(action, action->isEnabled(), isReadOnly && isReadOnly(),
               [action](bool on) { action->setEnabled(on); });
}

void ActionGuard::bindReadOnlyLatch(QWidget *widget, const std::function<bool()> &isReadOnly)
{
    if (!widget)
        return;
    applyLatch(widget, widget->isEnabled(), isReadOnly && isReadOnly(),
               [widget](bool on) { widget->setEnabled(on); });
}

void ActionGuard::refreshReadOnlyLatch(QAction *action, bool readOnly)
{
    if (!action)
        return;
    applyLatch(action, action->isEnabled(), readOnly, [action](bool on) { action->setEnabled(on); });
}

void ActionGuard::refreshReadOnlyLatch(QWidget *widget, bool readOnly)
{
    if (!widget)
        return;
    applyLatch(widget, widget->isEnabled(), readOnly, [widget](bool on) { widget->setEnabled(on); });
}

bool ActionGuard::isReadOnlyLatched(const QObject *target)
{
    return target && target->property(kLatchedProp).toBool();
}

} // namespace paleo::ui
