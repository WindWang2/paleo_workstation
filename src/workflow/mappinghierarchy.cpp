// 层：功能
#include "../domain/faciescatalog.h"
#include "../domain/facieshierarchy.h"
#include "../qgis/facieslayerops.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprojectservice.h"
#include "mappingworkbench.h"
#include "../services/faciesdisplaysettings.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QUuid>
namespace {
bool reject(QString *error, const QString &message) {
  if (error)
    *error = message;
  return false;
}
QVariantList decode(const QVariant &json) {
  return QJsonDocument::fromJson(json.toString().toUtf8()).toVariant().toList();
}
QString encode(const QVariantList &list) {
  return QString::fromUtf8(
      QJsonDocument::fromVariant(list).toJson(QJsonDocument::Compact));
}
} // namespace
QString MappingWorkbench::displayMode(const QString &id) const {
  return FaciesHierarchy::productDisplayMode(
      versionForLayer(id).extra.value("kind").toString(),
      paleo::qgis::layerCustomProperty(
          m_layers, id, QStringLiteral("paleo/faciesDisplayMode"), QStringLiteral("auto"))
          .toString());
}
QString MappingWorkbench::resolvedLevel(const QString &id) const {
  return FaciesHierarchy::resolveLevel(displayMode(id), m_displayScale, displayThresholds());
}
FaciesHierarchy::ScaleThresholds MappingWorkbench::displayThresholds() const {
  return FaciesDisplaySettings::instance().thresholds();
}
bool MappingWorkbench::setDisplayThresholds(double facies, double micro, QString *error) {
  return FaciesDisplaySettings::instance().save({facies, micro}, error);
}
QVariantList MappingWorkbench::displayLegend(const QString &id) const {
  if (!m_layers->layer(id))
    return {};
  const auto cached = paleo::qgis::layerCustomProperty(
      m_layers, id, QStringLiteral("paleo/faciesDisplayLegend"));
  return cached.isValid()
             ? cached.toList()
             : paleo::qgis::faciesHierarchyLegend(
                   m_layers, id, versionForLayer(id).extra.value("facies").toList(),
                   resolvedLevel(id));
}
bool MappingWorkbench::setDisplayMode(const QString &id, const QString &mode,
                                      QString *error) {
  if (mode != "auto" && !FaciesHierarchy::levels().contains(mode))
    return reject(error, tr("请选择自动、相、亚相或微相"));
  if (!supportsFaciesDisplay(id))
    return reject(error, tr("请选择相图件"));
  if (!paleo::qgis::setLayerCustomProperty(
          m_layers, id, QStringLiteral("paleo/faciesDisplayMode"), mode))
    return reject(error, tr("请选择相图件"));
  paleo::qgis::markProjectDirty(m_project);
  styleLayer(id);
  emit displayChanged(id);
  return true;
}
QVariantMap MappingWorkbench::pinnedLevels(const QString &id) const {
  return FaciesHierarchy::parsePins(
      paleo::qgis::layerCustomProperty(
          m_layers, id, QStringLiteral("paleo/faciesPinnedLevels"))
          .toString());
}
bool MappingWorkbench::setPinnedLevel(const QString &id, const QString &nodeKey,
                                      const QString &mode, QString *error) {
  // #741：被拒时也发 displayChanged，视图（固定列表组合框）按真实数据回滚，
  // 不再停留在被拒选项上。
  const auto refused = [this, &id, error](const QString &message) {
    reject(error, message);
    if (m_layers->layer(id))
      emit displayChanged(id);
    return false;
  };
  const bool remove = mode.isEmpty() || mode == "auto";
  if (!remove && !FaciesHierarchy::levels().contains(mode))
    return refused(tr("请选择相、亚相或微相"));
  if (!supportsFaciesDisplay(id))
    return refused(tr("请选择相图件"));
  bool known = false;
  for (const auto &node : FaciesHierarchy::pinCandidates(versionForLayer(id).extra.value("facies").toList()))
    known |= node.toMap().value("key").toString() == nodeKey;
  if (!known && !(remove && pinnedLevels(id).contains(nodeKey)))
    return refused(tr("请选择当前图件分类中的相类"));
  if (!m_layers->instantiate(id, error))
    return refused(tr("请选择相图件"));
  auto pins = pinnedLevels(id);
  if (remove ? !pins.contains(nodeKey) : pins.value(nodeKey).toString() == mode) {
    emit displayChanged(id); // 无变化：不入撤销栈，视图照常对齐
    return true;
  }
  if (remove)
    pins.remove(nodeKey);
  else
    pins.insert(nodeKey, mode);
  const auto encoded = FaciesHierarchy::encodePins(pins);
  // 清空时写入 "{}" 而非删除属性：显式清空不应被版本记录中的固定项重新带回。
  const QVariant before = paleo::qgis::layerCustomProperty(
      m_layers, id, QStringLiteral("paleo/faciesPinnedLevels"));
  const QVariant after = encoded.isEmpty() ? QStringLiteral("{}") : encoded;
  if (!applyPinnedRaw(id, after))
    return refused(tr("请选择相图件"));
  m_propertyEdits.record(remove ? tr("取消相类固定显示层级") : tr("固定相类显示层级"),
                         [this, id, before] { return applyPinnedRaw(id, before); },
                         [this, id, after] { return applyPinnedRaw(id, after); });
  return true;
}
bool MappingWorkbench::applyPinnedRaw(const QString &id, const QVariant &raw) {
  const bool ok = raw.isValid()
                      ? static_cast<bool>(paleo::qgis::setLayerCustomProperty(
                            m_layers, id, QStringLiteral("paleo/faciesPinnedLevels"), raw))
                      : paleo::qgis::removeLayerCustomProperty(
                            m_layers, id, QStringLiteral("paleo/faciesPinnedLevels"));
  if (!ok)
    return false;
  paleo::qgis::markProjectDirty(m_project);
  styleLayer(id);
  emit displayChanged(id);
  return true;
}
bool MappingWorkbench::isFaciesPolygon(const QString &id) const {
  return paleo::qgis::isPolygonVectorLayer(m_layers, id) && supportsFaciesDisplay(id);
}
QString MappingWorkbench::featureDisplayMode(const QString &id, qint64 featureId) const {
  const auto mode = paleo::qgis::readFeatureStringAttribute(
      m_layers, id, featureId, QStringLiteral("facies_display_level"));
  return FaciesHierarchy::levels().contains(mode) ? mode : QStringLiteral("auto");
}
bool MappingWorkbench::setFeatureDisplayMode(const QString &id, const QList<qint64> &ids,
                                            const QString &mode, QString *error) {
  if (mode != "auto" && !FaciesHierarchy::levels().contains(mode))
    return reject(error, tr("请选择跟随图层、相、亚相或微相"));
  if (!id.startsWith("draft.") || ids.isEmpty() ||
      versionForLayer(id).extra.value("facies").toList().isEmpty())
    return reject(error, tr("请在相面编辑副本中选择要锁定的面"));
  if (const auto r = paleo::qgis::setVectorFeatureDisplayMode(
          m_layers, id, ids, mode, tr("设置选中相面的显示层级")); !r)
    return reject(error, r.message());
  return true;
}
void MappingWorkbench::updateDisplayScale(double scale) {
  m_displayScale = scale;
  for (const auto &d : m_layers->declared()) {
    const QVariant curResolved = paleo::qgis::layerCustomProperty(
        m_layers, d.layerId, QStringLiteral("paleo/faciesResolvedLevel"));
    if (!curResolved.isValid())
      continue;
    const auto level = resolvedLevel(d.layerId);
    if (curResolved.toString() != level) {
      styleLayer(d.layerId);
      emit displayChanged(d.layerId);
    }
  }
}
bool MappingWorkbench::selectHierarchyMembers(const QString &id,
                                              const QString &level,
                                              QString *error) {
  const QList<qint64> sel = paleo::qgis::selectedVectorFeatureIds(m_layers, id);
  if (!FaciesHierarchy::levels().contains(level) || sel.isEmpty())
    return reject(error, tr("请先在画布选中相要素"));
  const auto schema = versionForLayer(id).extra.value("facies").toList();
  QSet<QString> keys;
  for (qint64 fid : sel)
    keys.insert(FaciesHierarchy::key(
        FaciesCatalog::find(
            schema, paleo::qgis::readFeatureStringAttribute(
                        m_layers, id, fid, QStringLiteral("facies_code"))),
        level));
  if (const auto r = paleo::qgis::selectMatchingFeatures(
          m_layers, id, {},
          [&keys, &schema, &level](const QVariantMap &attrs) {
            return keys.contains(FaciesHierarchy::key(
                FaciesCatalog::find(schema, attrs.value(QStringLiteral("facies_code"))), level));
          }); !r)
    return reject(error, r.message());
  return true;
}
bool MappingWorkbench::assignHierarchy(const QString &id,
                                       const QList<qint64> &ids, int code,
                                       const QString &level, QString *error) {
  if (!FaciesHierarchy::levels().contains(level))
    return reject(error, tr("请选择编辑层级"));
  if (!id.startsWith("draft.") || ids.isEmpty())
    return reject(error, tr("请在编辑副本中选择要素"));
  const auto schema = versionForLayer(id).extra.value("facies").toList();
  bool defined = false;
  for (const auto &f : schema)
    defined |= f.toMap().value("code").toInt() == code;
  if (!defined)
    return reject(error, tr("请选择当前图件分类中的目标类别"));
  if (const auto r = paleo::qgis::checkEditableVectorLayer(m_layers, id, ids, false); !r)
    return reject(error, r.message());
  // Parent edits apply to the entire selected parent class, including
  // unselected leaves.
  QSet<QString> selected;
  for (qint64 fid : ids)
    selected.insert(FaciesHierarchy::key(
        FaciesCatalog::find(
            schema, paleo::qgis::readFeatureStringAttribute(
                        m_layers, id, fid, QStringLiteral("facies_code"))),
        level));
  if (const auto r = paleo::qgis::editVectorFeatures(
          m_layers, id, ids, tr("同步相、亚相、微相分类"), false,
          [&ids, &selected, &schema, &level, code](const QVariantMap &attrs, qint64 fid,
                                                   bool *skip, QVariantMap *updates) {
            const int oldCode = attrs.value(QStringLiteral("facies_code")).toInt();
            const bool match = (level == QLatin1String("micro_facies"))
                                   ? ids.contains(fid)
                                   : selected.contains(FaciesHierarchy::key(
                                         FaciesCatalog::find(schema, oldCode), level));
            if (!match) {
              *skip = true;
              return paleo::VoidResult::ok(paleo::Unit{});
            }
            const int newCode = FaciesHierarchy::reassignedCode(schema, oldCode, code, level);
            if (newCode != oldCode) {
              for (const auto &field : {"value_min", "value_max", "confidence", "probability"})
                if (attrs.contains(QLatin1String(field)))
                  updates->insert(QLatin1String(field), QVariant());
            }
            updates->insert(QStringLiteral("facies_code"), newCode);
            const auto catAttrs = FaciesCatalog::attributes(schema, newCode);
            for (auto a = catAttrs.cbegin(); a != catAttrs.cend(); ++a)
              updates->insert(a.key(), a.value());
            if (attrs.contains(QStringLiteral("facies_intervals"))) {
              auto intervals = decode(attrs.value(QStringLiteral("facies_intervals")));
              for (auto &interval : intervals) {
                auto value = interval.toMap();
                value.insert(QStringLiteral("code"), newCode);
                interval = value;
              }
              updates->insert(QStringLiteral("facies_intervals"), encode(intervals));
            }
            return paleo::VoidResult::ok(paleo::Unit{});
          },
          [this, &id](const QVariantMap &beforeAttrs, const QVariantMap &updates, qint64 fid) {
            QString editError;
            if (recordInterpretationEdit(
                    id, fid, beforeAttrs.value(QStringLiteral("facies_code")).toInt(),
                    updates.value(QStringLiteral("facies_code")).toInt(), &editError))
              return paleo::VoidResult::ok(paleo::Unit{});
            return paleo::VoidResult::error(
                QStringLiteral("mapping_edit_failed"), editError,
                QVariantMap{{QStringLiteral("operation"), QStringLiteral("assignHierarchy")}});
          },
          true, false); !r) {
    if (error) *error = r.message();
    return reject(error, error && !error->isEmpty()
                             ? tr("已撤销本次修改：%1").arg(*error)
                             : tr("三级相分类更新失败，已撤销本次修改"));
  }
  emit faciesEdited(id);
  return true;
}
QList<qint64> MappingWorkbench::selectedFeatures(const QString &id) const {
  return paleo::qgis::selectedVectorFeatureIds(m_layers, id);
}
