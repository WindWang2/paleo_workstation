// 层：功能
#include "../domain/faciescatalog.h"
#include "../catalog/datacatalog.h"
#include "../io/projectwelllogread.h"
#include "../domain/wellnumeric.h"
#include "../qgis/facieslayerops.h"
#include "../qgis/mappingartifactwriter.h"
#include "../qgis/qgislayerservice.h"
#include "mappingworkbench.h"
#include "mappingreadcache.h"
#include <QFileInfo>

LasDoc MappingWorkbench::predictionLog(const QString &versionId) const {
  LasDoc result;
  if (!m_catalog || !m_catalog->isOpen() || versionId.isEmpty())
    return result;
  if (m_readCache->cachedLogVersion() == versionId)
    return m_readCache->cachedLog();
  const auto path = DataCatalog::resolvedVersionPath(
      m_dir, m_catalog->versionById(versionId));
  LasHeaderInfo header;
  result.ok = ProjectWellLogRead::parse(path, header, result.curves, &result.error);
  result.curveNames = header.curveNames;
  // 米制归一对全部格式生效：预测区间的入库侧（normalizeDepthCurve）对 LAS 与
  // 文本曲线都已归一到米，对比视图必须同口径，否则英尺井的曲线与相带错轴。
  // 空单位与入库侧同约定按米（不猜未知非空单位，如实拒收）。
  if (result.ok) {
    const QString unit = result.curves.isEmpty() ? QString()
                                                 : result.curves.first().unit.trimmed();
    const auto scale = result.curves.isEmpty() ? std::optional<double>()
        : unit.isEmpty() ? std::optional<double>(1.0)
                         : paleo::wellnumeric::depthScaleToMetres(unit);
    if (header.indexBasis != QLatin1String("MD") || !scale) {
      result.ok = false;
      result.error = tr("%1：测井预测对比需要已声明米或英尺单位的 MD 测深；当前索引为 %2，单位为 %3，请先转换后查看。")
          .arg(QFileInfo(path).fileName(), header.indexBasis.isEmpty() ? tr("未声明") : header.indexBasis,
               result.curves.isEmpty() ? tr("未知") : result.curves.first().unit);
      result.curves.clear();
    } else {
      if (*scale != 1.0)
        for (double &depth : result.curves.first().values) depth *= *scale;
      result.curves.first().unit = QStringLiteral("m");
    }
  }
  m_readCache->setCachedLog(versionId, result);
  return result;
}
bool MappingWorkbench::isWellPrediction(const QString &id) const {
  if (paleo::qgis::hasVectorField(m_layers, id, QStringLiteral("facies_intervals")))
    return true;
  const auto extra = versionForLayer(id).extra;
  return extra.value("kind") == "wells_prediction" ||
      extra.value("result_kind") == "formation_prediction" ||
      extra.value("result_kind") == "dominant_facies";
}
QVariantList MappingWorkbench::wellPredictions(const QString &id) const {
  if (!m_catalog || !m_catalog->isOpen() || declaration(id).type != "vector")
    return {};
  const auto schema = versionForLayer(id).extra.value("facies").toList();
  const auto horizon = declaration(id).horizon;
  return paleo::qgis::readWellPredictionRows(
      m_layers, id, [&schema, &horizon](const QVariantMap &source, qint64 fid) {
        auto row = FaciesCatalog::formationPrediction(source, schema, horizon);
        // 旧图件也只读最终相及当前地层范围；不向井道返回逐采样井段。
        row.insert("intervals", QVariantList{QVariantMap{
            {"top", row.value("formation_top")}, {"bottom", row.value("formation_base")},
            {"code", row.value("facies_code")}, {"label", row.value("facies_label")}}});
        row.insert("feature_id", fid);
        return row;
      });
}
bool MappingWorkbench::assignFacies(const QString &id, const QList<qint64> &ids,
                                    int code, QString *error) {
  auto reject = [error](const QString &reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (!id.startsWith("draft.") || ids.isEmpty())
    return reject(tr("请在人工编辑副本中选择要素"));
  const auto schema = versionForLayer(id).extra.value("facies").toList();
  bool defined = false;
  for (const auto &v : schema)
    defined = defined || v.toMap().value("code").toInt() == code;
  if (!defined)
    return reject(tr("请选择图件所属分类中的相"));
  const auto horizon = declaration(id).horizon;
  if (const auto r = paleo::qgis::editVectorFeatures(
          m_layers, id, ids, tr("更改相类别"), false,
          [code, &schema, &horizon](const QVariantMap &beforeAttrs, qint64, bool *,
                                    QVariantMap *updates) {
            updates->insert(QStringLiteral("facies_code"), code);
            const auto values = FaciesCatalog::attributes(schema, code);
            for (auto it = values.cbegin(); it != values.cend(); ++it)
              updates->insert(it.key(), it.value());
            if (beforeAttrs.contains(QStringLiteral("facies_intervals"))) {
              QVariantMap source = beforeAttrs;
              for (auto it = updates->cbegin(); it != updates->cend(); ++it)
                source.insert(it.key(), it.value());
              source.insert(QStringLiteral("prediction_status"), QStringLiteral("已修订"));
              source.insert(QStringLiteral("prediction_reason"), QString());
              const auto final = FaciesCatalog::formationPrediction(source, schema, horizon);
              for (auto a = final.cbegin(); a != final.cend(); ++a)
                if (beforeAttrs.contains(a.key())) updates->insert(a.key(), a.value());
            }
            return paleo::VoidResult::ok(paleo::Unit{});
          },
          [this, &id, code](const QVariantMap &beforeAttrs, const QVariantMap &,
                            qint64 fid) {
            QString editError;
            if (recordInterpretationEdit(
                    id, fid, beforeAttrs.value(QStringLiteral("facies_code")).toInt(), code, &editError))
              return paleo::VoidResult::ok(paleo::Unit{});
            return paleo::VoidResult::error(
                QStringLiteral("mapping_edit_failed"), editError,
                QVariantMap{{QStringLiteral("operation"), QStringLiteral("assignFacies")}});
          },
          false, true); !r) {
    if (error) *error = r.message();
    return error && !error->isEmpty() ? false : reject(tr("相属性更新失败，已撤销本次修改"));
  }
  emit faciesEdited(id);
  return true;
}
bool MappingWorkbench::reviseWellInterval(const QString &id,
                                          const QString &wellId, int index,
                                          int code, QString *error) {
  auto reject = [error](const QString &reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (!id.startsWith("draft."))
    return reject(tr("先复制预测结果，再修订预测相"));
  const auto schema = versionForLayer(id).extra.value("facies").toList();
  bool defined = false;
  for (const auto &v : schema)
    defined = defined || v.toMap().value("code").toInt() == code;
  if (!defined)
    return reject(tr("请选择图件所属分类中的相"));
  qint64 fid = -1;
  if (const auto r = paleo::qgis::findFeatureIdByStringAttribute(
          m_layers, id, QStringLiteral("id"), wellId, true, &fid); !r)
    return reject(r.message());
  if (index != 0)
    return reject(tr("每井每地层只有一条预测相，请选择该结果"));
  return assignFacies(id, {fid}, code, error);
}
