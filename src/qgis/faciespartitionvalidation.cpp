// 层：QGIS 封装
#include "faciespartitionvalidation.h"

#include "faciespartitionstate.h"
#include "../domain/faciescatalog.h"
#include "../domain/faciestaxonomy.h"

#include <QObject>
#include <cmath>
#include <qgsgeometrycollection.h>
#include <qgsexception.h>
#include <qgsvectorlayer.h>

namespace {
paleo::VoidResult fail(const QString &text) {
  return paleo::VoidResult::error(QStringLiteral("facies_partition_invalid"), text);
}
QVariantList schema(QgsVectorLayer *v) { return FaciesPartitionState::schema(v); }
bool pendingClusterFacies(const QgsFeature &f) {
  if (f.fields().indexOf("cluster_id") < 0 || f.fields().indexOf("assignment_status") < 0 ||
      !f.attribute("facies_code").isNull()) return false;
  const auto status = f.attribute("assignment_status").toString();
  return status == "unsupported" || status == "conflict" || status == "unassigned";
}
}

namespace FaciesPartitionEditor {
paleo::VoidResult validatePartition(QgsVectorLayer *v) {
  if (!v || v->geometryType() != Qgis::GeometryType::Polygon) return paleo::VoidResult::ok({});
  const auto classification = schema(v);
  if (FaciesPartitionState::isPartition(v) && v->fields().indexOf("facies_code") < 0)
    return fail(QObject::tr("相面缺少微相编码字段，请恢复字段后继续编辑"));
  auto *collection = new QgsGeometryCollection;
  QgsGeometry coverage(collection);
  auto it = v->getFeatures(); QgsFeature f;
  while (it.nextFeature(f)) {
    if (!classification.isEmpty() && !pendingClusterFacies(f)) {
      bool parsed = false; const auto code = f.attribute("facies_code").toDouble(&parsed);
      if (!parsed || !std::isfinite(code) || code < 1 || code > 32767 || code != std::round(code) ||
          !FaciesTaxonomy::complete(FaciesCatalog::find(classification, int(code))))
        return fail(QObject::tr("相面含缺失或未定义的微相编码，请先在完整三级分类中明确归属"));
    }
    if (f.geometry().type() != Qgis::GeometryType::Polygon || f.geometry().isEmpty() || !f.geometry().isGeosValid())
      return fail(QObject::tr("相面含空几何或无效几何，请修复后保存"));
    collection->addGeometry(f.geometry().constGet()->clone());
  }
  try {
    if (collection->numGeometries() > 1 && coverage.validateCoverage(0) != Qgis::CoverageValidityResult::Valid)
      return fail(QObject::tr("相面存在重叠或共边节点不匹配，本次修改不能保存"));
  } catch (const QgsNotSupportedException &) {
    return fail(QObject::tr("当前 QGIS/GEOS 不支持相面覆盖拓扑检查"));
  }
  if (FaciesPartitionState::hasFrozenFootprint(v)) {
    QgsGeometry baseline;
    baseline.fromWkb(QByteArray::fromBase64(FaciesPartitionState::frozenFootprint(v).toLatin1()));
    // The coverage check above already established matching edges and no
    // overlaps. GEOS can dissolve these faces without renoding the entire map.
    const auto current = coverage.unionCoverage();
    if (current.isEmpty() || !baseline.isGeosEqual(current))
      return fail(QObject::tr("相图覆盖范围发生变化，存在新增空洞、误删或越界；请撤销或使用覆盖绘制保持完整分区"));
  }
  return paleo::VoidResult::ok({});
}
} // namespace FaciesPartitionEditor
