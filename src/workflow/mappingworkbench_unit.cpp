// 层：功能
#include "mappingworkbench.h"
#include "../catalog/datacatalog.h"
#include "../catalog/catalogversionunit.h"
#include "constraintanalysisidentity.h"

namespace
{
// 约束过程/导入源与输入快照按 #972 的兼容裁决继续以界面/界线名归档；
// 它们不是可归属单元的正式分析成果。除此之外，凡经 MappingWorkbench::record
// 发布的新版本在已有地层方案的工程里都必须携带与 horizon 键一致的有效单元。
bool boundaryKeyedCompatibilityRecordKind(const QString &kind)
{
  return kind == QLatin1String("input_snapshot") ||
         kind == QLatin1String("constraint_snapshot") ||
         kind == QLatin1String("constraint_source");
}
} // namespace

DataCatalog *MappingWorkbench::catalog() const { return m_catalog.data(); }

bool MappingWorkbench::requireAnalysisUnitHorizon(const QString &horizon,
                                                  const paleo::strat::UnitSelection &unit,
                                                  QString *error) const
{
  if (!paleo::constraint_identity::projectHasAnalysisScheme(m_dir))
    return true;
  if (unit.isValid() && horizon == paleo::strat::analysisLayerKey(unit))
    return true;
  if (error)
    *error = tr("工程已启用分析层段，正式分析成果必须绑定有效分析层段并使用分析层段键，不能使用界线名");
  return false;
}

bool MappingWorkbench::readyForAnalysisResult(const QString &horizon, QString *error,
                                              const paleo::strat::UnitSelection *sourceUnit) const
{
  const auto &unit = sourceUnit ? *sourceUnit : m_analysisUnit;
  return ready(horizon, error, &unit) && requireAnalysisUnitHorizon(horizon, unit, error);
}

bool MappingWorkbench::prepareRecordUnit(const QString &horizon, const QString &kind,
                                         const QStringList &parents, QVariantMap &extra,
                                         QString *error)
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
  paleo::strat::UnitSelection declared;
  if (extra.contains("unitSelection")) {
    declared = paleo::strat::fromMap(extra.value("unitSelection").toMap());
    if (!declared.isValid() || (derivedUnit.isValid() && declared != derivedUnit)) {
      if (error) *error = tr("成果分析层段与父版本不一致，已拒绝发布");
      return false;
    }
  }
  // 发布侧兜底：即使某个入口漏做单元键校验，正式成果也不能在已有地层
  // 方案的工程里以界线名/无单元身份落库。legacy 约束与输入快照按显式
  // 兼容口径豁免；读出仍可用，但不能冒充单元成果。
  if (!boundaryKeyedCompatibilityRecordKind(kind) &&
      !requireAnalysisUnitHorizon(horizon, declared, error))
    return false;
  return true;
}

void MappingWorkbench::notifyFaciesEdited(const QString &layerId)
{
  emit faciesEdited(layerId);
}
