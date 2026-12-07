// 层：数据
#pragma once
#include "../domain/stratigraphicunit.h"

#include <QStringList>
#include <QVariantMap>

class DataCatalog;
struct CatalogVersion;

// Resolve a version's explicit unit, or the common unit of its immutable parents.
// An empty result with inconsistent set distinguishes conflicting or malformed
// evidence from a legacy version with no registered unit.
paleo::strat::UnitSelection analysisResultUnitSelection(const DataCatalog *catalog,
    const CatalogVersion &version, bool *inconsistent = nullptr);

// Resolve the unit a new derived version must carry. An explicit declaration
// must agree with every parent; otherwise the common parent unit is inherited.
// False means malformed/conflicting lineage, not merely a legacy empty unit.
bool resolveDerivedAnalysisUnit(const DataCatalog *catalog,
    const QStringList &parentVersionIds, const QVariantMap &declaredExtra,
    paleo::strat::UnitSelection *out, bool *conflict = nullptr);
