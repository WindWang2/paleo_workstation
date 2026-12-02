// 层：视图
#pragma once
#include "linkage/selectioncontext.h"
#include <QVariant>

namespace paleo::ui_detail {
inline bool retiredAnalysisHorizon(const QObject *page, const QString &horizon)
{
  const auto *selection = qobject_cast<SelectionContext *>(page->property("paleo.selection").value<QObject *>());
  return selection ? selection->isRetiredAnalysisHorizon(horizon) : strat::isRetiredLayerHorizon(horizon);
}
}
