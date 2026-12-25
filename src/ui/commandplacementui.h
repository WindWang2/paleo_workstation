// 层：视图
// ui/commandplacementui.h — 从 CommandPlacementRegistry 创建带文案/提示/图标/objectName 的 QAction。
#pragma once

#include "../services/commandplacement.h"
#include "../services/commandspec.h"
#include "paleoicons.h"

#include <QAction>
#include <QCoreApplication>
#include <QIcon>
#include <QObject>
#include <QString>

namespace paleo::ui::commandplacement {

inline QString resolvedText(const paleo::command::CommandPlacement &placement) {
  if (placement.uiText && *placement.uiText) {
    const char *ctx = (placement.uiContext && *placement.uiContext) ? placement.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, placement.uiText);
  }
  const auto spec = paleo::command::CommandRegistry::spec(placement.commandId);
  return spec.isValid() ? QCoreApplication::translate("PaleoCommands", spec.title) : placement.commandId;
}

inline QString resolvedTooltip(const paleo::command::CommandPlacement &placement) {
  if (placement.uiTooltip && *placement.uiTooltip) {
    const char *ctx = (placement.uiContext && *placement.uiContext) ? placement.uiContext : "PaleoMainWindow";
    return QCoreApplication::translate(ctx, placement.uiTooltip);
  }
  const auto spec = paleo::command::CommandRegistry::spec(placement.commandId);
  return (spec.isValid() && spec.tooltip && *spec.tooltip)
             ? QCoreApplication::translate("PaleoCommands", spec.tooltip)
             : QString();
}

inline QIcon resolvedIcon(const paleo::command::CommandPlacement &placement) {
  if (placement.iconName.isEmpty()) return {};
  if (placement.iconName.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))
    return PaleoIcons::qgisTheme(placement.iconName);
  return PaleoIcons::commandIcon(placement.iconName);
}

inline QAction *createPlacedAction(const QString &commandId, QObject *parent,
                                   const QIcon &fallbackIcon = {}) {
  const auto placement = paleo::command::CommandPlacementRegistry::placement(commandId);
  QIcon icon = resolvedIcon(placement);
  if (icon.isNull()) icon = fallbackIcon;
  auto *action = new QAction(icon, resolvedText(placement), parent);
  if (!placement.actionObjectName.isEmpty())
    action->setObjectName(placement.actionObjectName);
  const QString tip = resolvedTooltip(placement);
  if (!tip.isEmpty()) {
    action->setToolTip(tip);
    action->setWhatsThis(tip);
  }
  return action;
}

} // namespace paleo::ui::commandplacement
