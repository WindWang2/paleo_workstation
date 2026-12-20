// 层：视图
#pragma once
#include "linkage/selectioncontext.h"
#include "domain/stratigraphicunit.h"
#include <QComboBox>
#include <QLabel>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>

namespace paleo::ui_detail {
inline bool retiredAnalysisHorizon(const QObject *page, const QString &horizon)
{
  const auto *selection = qobject_cast<SelectionContext *>(page->property("paleo.selection").value<QObject *>());
  return selection ? selection->isRetiredAnalysisHorizon(horizon) : strat::isRetiredLayerHorizon(horizon);
}

inline QComboBox *createAnalysisUnitWidgets(QWidget *page, QVBoxLayout *lay, QLabel *captionLabel,
                                            const char *captionName, const char *unitLabelName,
                                            const QString &unitTip)
{
  captionLabel->setObjectName(QLatin1String(captionName));
  lay->addWidget(captionLabel);
  auto *unitLabel = new QLabel(page);
  unitLabel->setObjectName(QLatin1String(unitLabelName));
  unitLabel->setAccessibleName(QObject::tr("当前地震层段"));
  unitLabel->setToolTip(unitTip);
  unitLabel->hide();
  lay->addWidget(unitLabel);
  auto *horizons = new QComboBox(page);
  horizons->setObjectName(QStringLiteral("horizonCombo"));
  lay->addWidget(horizons);
  return horizons;
}

// Mirror ConstraintPage's honest analysis-scope display: when SelectionContext is
// wired, hide the legacy horizonCombo and show the active UnitSelection label.
inline void syncAnalysisUnitDisplay(QWidget *page, QComboBox *horizon, QLabel *unitLabel,
                                    QLabel *captionLabel, const QString &emptyPrompt)
{
  if (!page || !horizon || !unitLabel)
    return;
  auto *sel = qobject_cast<SelectionContext *>(page->property("paleo.selection").value<QObject *>());
  if (!sel)
    return;
  const auto unit = sel->activeUnit();
  horizon->hide();
  unitLabel->show();
  unitLabel->setText(unit.isValid()
                         ? (unit.displayName.isEmpty() ? strat::layerToken(unit) : unit.displayName)
                         : emptyPrompt);
  if (captionLabel)
    captionLabel->setText(QObject::tr("当前地震层段"));
}
}
