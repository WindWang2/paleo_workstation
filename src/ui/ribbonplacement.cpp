// 层：视图
#include "ribbonplacement.h"

#include "../services/commandspec.h"
#include "paleoicons.h"
#include "paleoribbon.h"

#include <QAction>
#include <QCoreApplication>
#include <SARibbon.h>

namespace paleo::ui::ribbonplacement {

QString resolvedText(const paleo::command::CommandPlacement &placement) {
  if (placement.uiText && *placement.uiText) {
    const char *ctx = (placement.uiContext && *placement.uiContext) ? placement.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, placement.uiText);
  }
  const auto spec = paleo::command::CommandRegistry::spec(placement.commandId);
  return spec.isValid() ? QCoreApplication::translate("PaleoCommands", spec.title) : placement.commandId;
}

QString resolvedTooltip(const paleo::command::CommandPlacement &placement) {
  if (placement.uiTooltip && *placement.uiTooltip) {
    const char *ctx = (placement.uiContext && *placement.uiContext) ? placement.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, placement.uiTooltip);
  }
  const auto spec = paleo::command::CommandRegistry::spec(placement.commandId);
  return (spec.isValid() && spec.tooltip && *spec.tooltip)
             ? QCoreApplication::translate("PaleoCommands", spec.tooltip)
             : QString();
}

QIcon resolvedIcon(const paleo::command::CommandPlacement &placement) {
  if (placement.iconName.isEmpty()) return {};
  if (placement.iconName.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
    return PaleoIcons::qgisTheme(placement.iconName);
  }
  return PaleoIcons::commandIcon(placement.iconName);
}

QAction *createPlacedAction(const QString &commandId, QObject *parent, const QIcon &fallbackIcon) {
  const auto placement = paleo::command::CommandPlacementRegistry::placement(commandId);
  QIcon icon = resolvedIcon(placement);
  if (icon.isNull()) icon = fallbackIcon;
  auto *action = new QAction(icon, resolvedText(placement), parent);
  if (!placement.actionObjectName.isEmpty()) {
    action->setObjectName(placement.actionObjectName);
  }
  const QString tip = resolvedTooltip(placement);
  if (!tip.isEmpty()) {
    action->setToolTip(tip);
    action->setWhatsThis(tip);
  }
  return action;
}

void addPlacedActionToPanel(SARibbonPanel *panel, QAction *action,
                            const paleo::command::CommandPlacement &placement) {
  if (!panel || !action) return;
  if (placement.ribbonMode == paleo::command::RibbonButtonMode::Small) {
    panel->addSmallAction(action);
  } else {
    panel->addLargeAction(action);
    if (placement.primaryRun) {
      PaleoRibbon::markRun(PaleoRibbon::buttonFor(panel, action));
    }
  }
}

} // namespace paleo::ui::ribbonplacement
