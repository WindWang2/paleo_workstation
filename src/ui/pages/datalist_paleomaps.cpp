// 层：视图
#include "datalist_navspec_internal.h"
#include "../mapoutputtitle_internal.h"
#include "../../services/previewdoc.h"
#include "../../catalog/datacatalog.h"
#include "../../domain/mappinghorizons.h"
QVector<DataListPanel::NavNodeSpec> DataListPanel::buildPaleomapNavSpec() const {
  if (!m_doc || !m_doc->catalog()) return {};
  auto *cat = m_doc->catalog(); NavNodeSpec root;
  root.text0 = tr("现有古地理图"); root.type = "category"; root.sub = "paleomaps"; root.icon = "mIconPolygonLayer.svg";
  QMap<QString, QVector<NavNodeSpec>> byHorizon; int count = 0;
  for (const auto &asset : cat->assets()) {
    if (asset.type != "paleogeographic_map" || m_recycle.isRemoved(asset.id)) continue;
    const auto v = cat->currentVersion(asset.id); const auto h = v.extra.value("horizon").toString();
    NavNodeSpec leaf; leaf.id = asset.id; leaf.type = "paleomap"; leaf.text0 = asset.displayName;
    leaf.text1 = v.extra.value("mapping_product").toBool()
        ? tr("v%1 · 三级相／系统纹理").arg(v.versionNumber)
        : tr("v%1 · 原图参考").arg(v.versionNumber);
    leaf.tooltip0 = tr("层位：%1\n%2").arg(h, v.path); leaf.icon = "mIconPolygonLayer.svg";
    byHorizon[h].append(leaf); ++count;
  }
  auto horizons = mappingHorizons(); for (auto it = byHorizon.begin(); it != byHorizon.end(); ++it) if (!horizons.contains(it.key())) horizons << it.key();
  for (const auto &h : horizons) {
    if (!byHorizon.contains(h)) continue;
    NavNodeSpec group; group.type = "category"; group.sub = "paleomap_horizon_" + h;
    group.text0 = h.isEmpty() ? tr("未指定层位") : h; group.text1 = tr("%1 项").arg(byHorizon[h].size());
    group.icon = "mActionFolder.svg"; group.children = byHorizon[h]; root.children << group;
  }
  root.text1 = tr("%1 项 · 按层位管理").arg(count);
  NavNodeSpec output; output.type = "category"; output.sub = "project_map_outputs"; output.text0 = tr("工区图件输出"); output.icon = "mActionSaveMapAsImage.svg";
  QMap<QString, QVector<NavNodeSpec>> figures;
  for (const auto &asset : cat->assets()) {
    if (m_recycle.isRemoved(asset.id)) continue;
    const auto version = cat->currentVersion(asset.id);
    if (version.stage != "OUTPUT" || version.extra.value("map_exports").toList().isEmpty()) continue;
    QString h = version.extra.value("horizon").toString();
    if (h.isEmpty()) h = version.extra.value("unitPath").toString();
    NavNodeSpec leaf;
    const QString title = paleo::ui_detail::mapOutputTitle(version);
    leaf.id = asset.id; leaf.type = "map_output";
    leaf.text0 = title.isEmpty() ? asset.displayName : title;
    leaf.text1 = tr("%1 · v%2 · %3").arg(asset.format.toUpper()).arg(version.versionNumber).arg(version.id);
    if (!version.fileName.isEmpty() && version.fileName != leaf.text0)
      leaf.text1.prepend(version.fileName + QStringLiteral(" · "));
    leaf.icon = "mActionSaveMapAsImage.svg";
    leaf.tooltip0 = leaf.text0 + QLatin1Char('\n') + leaf.text1 + QLatin1Char('\n') + version.path;
    figures[h] << leaf;
  }
  for (auto it = figures.begin(); it != figures.end(); ++it) { NavNodeSpec group; group.type = "category"; group.sub = "outputs_" + it.key();
    group.text0 = it.key().isEmpty() ? tr("未指定层位") : it.key(); group.children = it.value(); output.children << group;
  }
  return {root, output};
}

DataListPanel::NavNodeSpec DataListPanel::buildOverviewNavSpec() const
{
  NavNodeSpec root;
  root.text0 = tr("工区概况"); root.text1 = tr("看板 / 工区地图");
  root.type = QStringLiteral("category"); root.sub = QStringLiteral("project_overview");
  root.icon = QStringLiteral("mIconPolygonLayer.svg"); root.expanded = true;
  NavNodeSpec dashboard;
  dashboard.text0 = tr("工区看板"); dashboard.text1 = tr("统计与项目进度");
  dashboard.id = QStringLiteral("project_dashboard"); dashboard.type = QStringLiteral("survey_area");
  dashboard.icon = QStringLiteral("mLayoutItemChart.svg");
  root.children.append(dashboard);
  NavNodeSpec map;
  map.text0 = tr("工区全景地图"); map.text1 = tr("QGIS 地图画布");
  map.id = QStringLiteral("survey_area"); map.type = QStringLiteral("survey_area");
  map.icon = QStringLiteral("mActionZoomFullExtent.svg"); root.children.append(map);
  return root;
}

void DataListPanel::normalizeSelectedPaleomaps()
{
  if (!m_doc || !m_doc->catalog() || m_doc->catalog()->refusesWrites()) return;
  QStringList ids;
  for (const auto &id : currentAssetSelection())
    if (m_doc->catalog()->assetById(id).type == "paleogeographic_map") ids << id;
  if (ids.isEmpty()) { emit statusMessage(tr("请先选择现有古地理图")); return; }
  ids.sort();
  emit normalizePaleomapsRequested(ids);
}

DataListPanel::NavNodeSpec DataListPanel::buildSourceSinkNavSpec() const
{
  NavNodeSpec root;
  root.text0 = tr("源汇系统");
  root.type = QStringLiteral("category");
  root.sub = QStringLiteral("source_sink_systems");
  root.icon = QStringLiteral("mIconPointLayer.svg");
  if (!m_doc || !m_doc->catalog())
  {
    root.text1 = tr("0 项 · 按格架单元管理");
    return root;
  }
  auto *cat = m_doc->catalog();
  QMap<QString, QVector<NavNodeSpec>> byUnit;
  int count = 0;
  for (const auto &asset : cat->assets())
  {
    if (asset.type != QLatin1String("source_sink_system") || m_recycle.isRemoved(asset.id))
      continue;
    const auto v = cat->currentVersion(asset.id);
    const QString unitPath = v.extra.value(QStringLiteral("unitPath")).toString();
    const int srcCount = v.extra.value(QStringLiteral("source_count")).toInt();
    const int snkCount = v.extra.value(QStringLiteral("sink_count")).toInt();
    const bool stale = v.extra.value(QStringLiteral("stale")).toBool();
    const QString topH = v.extra.value(QStringLiteral("topHorizon")).toString();
    const QString baseH = v.extra.value(QStringLiteral("baseHorizon")).toString();

    NavNodeSpec leaf;
    leaf.id = asset.id;
    leaf.type = QStringLiteral("source_sink");
    leaf.text0 = asset.displayName;
    leaf.text1 = tr("v%1 · 源 %2 / 汇 %3%4")
                     .arg(v.versionNumber)
                     .arg(srcCount)
                     .arg(snkCount)
                     .arg(stale ? tr(" · 格架已变更") : QString());
    leaf.icon = QStringLiteral("mIconPointLayer.svg");
    leaf.tooltip0 = tr("格架单元：%1\n层位范围：%2 ~ %3\n源：%4 · 汇：%5\n%6")
                        .arg(unitPath.isEmpty() ? tr("未指定格架单元") : unitPath,
                             topH.isEmpty() ? QStringLiteral("-") : topH,
                             baseH.isEmpty() ? QStringLiteral("-") : baseH)
                        .arg(srcCount)
                        .arg(snkCount)
                        .arg(v.path);
    byUnit[unitPath].append(leaf);
    ++count;
  }
  for (auto it = byUnit.constBegin(); it != byUnit.constEnd(); ++it)
  {
    NavNodeSpec group;
    group.type = QStringLiteral("category");
    group.sub = QStringLiteral("source_sink_unit_") + it.key();
    group.text0 = it.key().isEmpty() ? tr("未指定格架单元") : it.key();
    group.text1 = tr("%1 项").arg(it.value().size());
    group.icon = QStringLiteral("mActionFolder.svg");
    group.children = it.value();
    root.children.append(group);
  }
  root.text1 = tr("%1 项 · 按格架单元管理").arg(count);
  return root;
}
