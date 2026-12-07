// 层：功能
#include "mappingworkbench.h"
#include "../catalog/catalogversionunit.h"

bool MappingWorkbench::prepareRecordUnit(const QString &horizon, const QStringList &parents,
                                         QVariantMap &extra, QString *error)
{
  paleo::strat::UnitSelection derivedUnit;
  bool conflict = false;
  if (!resolveDerivedAnalysisUnit(m_catalog, parents, extra, &derivedUnit, &conflict)) {
    if (error)
      *error = conflict
          ? tr("成果父版本的分析层段不一致或声明无效，已拒绝发布")
          : tr("成果分析层段解析失败，已拒绝发布");
    return false;
  }
  if (derivedUnit.isValid())
    extra.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(derivedUnit));
  if (extra.contains("unitSelection") && extra.value("unitSelection").toMap().isEmpty())
    extra.remove("unitSelection");
  if (!extra.contains("unitSelection") && parents.isEmpty() && m_analysisUnit.isValid() &&
      horizon == paleo::strat::analysisLayerKey(m_analysisUnit))
    extra.insert("unitSelection", paleo::strat::toMap(m_analysisUnit));
  if (extra.contains("unitSelection")) {
    const auto declared = paleo::strat::fromMap(extra.value("unitSelection").toMap());
    if (!declared.isValid() || (derivedUnit.isValid() && declared != derivedUnit)) {
      if (error) *error = tr("成果分析层段与父版本不一致，已拒绝发布");
      return false;
    }
  }
  return true;
}

void MappingWorkbench::notifyFaciesEdited(const QString &layerId)
{
  emit faciesEdited(layerId);
}
