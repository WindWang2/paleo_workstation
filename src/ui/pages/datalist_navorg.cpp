// 层：视图
// 导航树数据组织模块：有效类型解析、井下挂接资产分组、未关联井筒资料、
// 地震补充分支（断层/层位网格/地震子波）以及「待整理 / 其他数据」兜底分支。
// 从 datalist_tree.cpp 析出以控制文件与函数体规模，并让目录模式与数据基座
// 模式共享同一套资产组织规则（消除黑洞资产与双源退化）。
#include "datalist.h"
#include "datalist_navspec_internal.h"
#include "dataops/dataopstypes.h"
#include "pageshared.h"
#include "../../catalog/catalogroles.h"
#include "../../catalog/datacatalog_api.h"

#include <QSet>
#include <algorithm>
#include <functional>

using namespace paleo::pagesinternal;

QString DataListPanel::effectiveAssetType(const CatalogAsset &asset) const
{
  const QString ov = m_typeOv.overriddenType(asset.id);
  return ov.isEmpty() ? asset.type : ov;
}

void DataListPanel::appendWellLinkedAssetsNav(NavNodeSpec &wellItem, DataCatalog *cat,
                                              const QString &wellEntityId) const
{
  if (!cat || wellEntityId.isEmpty())
    return;
  QVector<EntityAssetLink> sortedLinks = cat->linksForEntity(wellEntityId);
  std::stable_sort(sortedLinks.begin(), sortedLinks.end(),
                   [](const EntityAssetLink &a, const EntityAssetLink &b) {
                     const int ra = catalogRoleOrder(a.role);
                     const int rb = catalogRoleOrder(b.role);
                     if (ra != rb)
                       return ra < rb;
                     if (a.ordinal != b.ordinal)
                       return a.ordinal < b.ordinal;
                     return false;
                   });

  QVector<EntityAssetLink> coreLinks;
  QVector<EntityAssetLink> ungroupedLinks;
  for (const EntityAssetLink &l : sortedLinks)
  {
    const CatalogAsset a = cat->assetById(l.assetId);
    if (a.id.isEmpty() || m_recycle.isRemoved(a.id))
      continue;
    if (l.role == QLatin1String("core"))
    {
      coreLinks.append(l);
      continue;
    }
    if (!catalogRoleInfo(l.role))
    {
      ungroupedLinks.append(l);
      continue;
    }
    NavNodeSpec sub;
    sub.id = a.id;
    sub.eid = wellEntityId;
    sub.type = l.role;
    describeWellAssetNode(sub, a, l);
    wellItem.children.append(sub);
  }

  if (!coreLinks.isEmpty())
  {
    NavNodeSpec branch;
    branch.type = QStringLiteral("category");
    branch.sub = QStringLiteral("well_attachments");
    branch.icon = QStringLiteral("mIconRaster.svg");
    int added = 0;
    for (const EntityAssetLink &l : coreLinks)
    {
      const CatalogAsset a = cat->assetById(l.assetId);
      if (a.id.isEmpty() || m_recycle.isRemoved(a.id))
        continue;
      NavNodeSpec leaf;
      leaf.id = a.id;
      leaf.eid = wellEntityId;
      leaf.type = l.role;
      leaf.text0 = a.displayName;
      leaf.text1 = tr("岩心照片");
      leaf.icon = QStringLiteral("mIconRaster.svg");
      if (l.unresolved)
      {
        leaf.warning = true;
        leaf.text1 = tr("未决关联");
      }
      branch.children.append(leaf);
      ++added;
    }
    if (added > 0)
    {
      branch.text0 = tr("岩心照片 (%1)").arg(added);
      wellItem.children.append(branch);
    }
  }

  if (!ungroupedLinks.isEmpty())
  {
    NavNodeSpec branch;
    branch.text0 = tr("未分组 (%1)").arg(ungroupedLinks.size());
    branch.text1 = tr("词表外角色（工程自定义）");
    branch.type = QStringLiteral("category");
    branch.sub = QStringLiteral("ungrouped");
    branch.icon = QStringLiteral("mActionFolder.svg");
    for (const EntityAssetLink &l : ungroupedLinks)
    {
      const CatalogAsset a = cat->assetById(l.assetId);
      if (a.id.isEmpty() || m_recycle.isRemoved(a.id))
        continue;
      NavNodeSpec leaf;
      leaf.id = a.id;
      leaf.eid = wellEntityId;
      leaf.type = l.role;
      leaf.text0 = a.displayName;
      leaf.text1 = l.role;
      leaf.icon = QStringLiteral("mActionOpenTable.svg");
      if (l.unresolved)
      {
        leaf.warning = true;
        leaf.text1 = tr("未决关联");
      }
      branch.children.append(leaf);
    }
    wellItem.children.append(branch);
  }
}

void DataListPanel::appendWellUnlinkedCatalogBranches(NavNodeSpec &wellRoot, DataCatalog *cat) const
{
  if (!cat)
    return;
  const auto linkedToAuxEntity = [cat](const QString &assetId) {
    for (const EntityAssetLink &l : cat->linksForAsset(assetId))
      if (!l.entityId.isEmpty() &&
          cat->entityById(l.entityId).entityType == QLatin1String("auxiliary"))
        return true;
    return false;
  };
  const auto linkedToWell = [cat](const QString &assetId) {
    for (const EntityAssetLink &l : cat->linksForAsset(assetId))
      if (!l.unresolved && !l.entityId.isEmpty() &&
          cat->entityById(l.entityId).entityType == QLatin1String("well"))
        return true;
    return false;
  };

  QList<CatalogAsset> logAssets;
  QList<CatalogAsset> compositeAssets;
  QList<QPair<CatalogAsset, QString>> unlinkedWellAssets;
  for (const CatalogAsset &a : cat->assets())
  {
    if (m_recycle.isRemoved(a.id))
      continue;
    const QString eff = effectiveAssetType(a);
    if (eff == QLatin1String("well_log") ||
        a.displayName.endsWith(QLatin1String(".las"), Qt::CaseInsensitive))
    {
      if (!linkedToWell(a.id))
        logAssets.append(a);
    }
    else if ((a.displayName.contains(QStringLiteral("柱状图")) ||
              (a.displayName.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive) &&
               a.displayName.contains(QStringLiteral("综合")))) &&
             !linkedToAuxEntity(a.id))
    {
      compositeAssets.append(a);
    }
    else if (paleo::dataops::isStandaloneWellAssetType(eff) &&
             !linkedToWell(a.id) && !linkedToAuxEntity(a.id))
    {
      unlinkedWellAssets.append({a, eff});
    }
  }

  const auto byName = [](const CatalogAsset &a, const CatalogAsset &b) {
    return naturalNameSort(a.displayName, b.displayName);
  };
  std::sort(logAssets.begin(), logAssets.end(), byName);
  std::sort(compositeAssets.begin(), compositeAssets.end(), byName);
  std::sort(unlinkedWellAssets.begin(), unlinkedWellAssets.end(),
            [](const auto &x, const auto &y) {
              return naturalNameSort(x.first.displayName, y.first.displayName);
            });

  if (!compositeAssets.isEmpty())
  {
    NavNodeSpec compBranch;
    compBranch.text0 = tr("综合柱状图 (%1)").arg(compositeAssets.size());
    compBranch.text1 = tr("多井道地质综合柱状图 (ResFormStar 规范)");
    compBranch.type = QStringLiteral("category");
    compBranch.icon = QStringLiteral("mIconLineLayer.svg");
    compBranch.expanded = true;
    for (const CatalogAsset &a : compositeAssets)
    {
      NavNodeSpec it;
      it.text0 = a.displayName;
      it.text1 = tr("多井道地质综合柱状图");
      it.id = a.id;
      it.type = QStringLiteral("composite_log");
      it.icon = QStringLiteral("mIconLineLayer.svg");
      compBranch.children.append(it);
    }
    wellRoot.children.append(compBranch);
  }

  if (!logAssets.isEmpty())
  {
    NavNodeSpec curveBranch;
    curveBranch.text0 = tr("未关联曲线 (%1)").arg(logAssets.size());
    curveBranch.text1 = tr("无已决井链接的 LAS（拖到井节点挂接）");
    curveBranch.type = QStringLiteral("category");
    curveBranch.icon = QStringLiteral("mIconLineLayer.svg");
    curveBranch.expanded = true;
    for (const CatalogAsset &a : logAssets)
    {
      NavNodeSpec it;
      it.text0 = a.displayName;
      it.text1 = tr("测井曲线 (GR/AC/DEN/电阻率等)");
      it.id = a.id;
      it.type = QStringLiteral("well_log");
      it.icon = QStringLiteral("mIconLineLayer.svg");
      curveBranch.children.append(it);
    }
    wellRoot.children.append(curveBranch);
  }

  if (!unlinkedWellAssets.isEmpty())
  {
    NavNodeSpec miscBranch;
    miscBranch.text0 = tr("未关联井筒资料 (%1)").arg(unlinkedWellAssets.size());
    miscBranch.text1 = tr("井斜 / 分层 / 时深 / 井位（拖到井节点挂接）");
    miscBranch.type = QStringLiteral("category");
    miscBranch.sub = QStringLiteral("unlinked_well_assets");
    miscBranch.icon = QStringLiteral("mActionFolder.svg");
    miscBranch.expanded = true;
    for (const auto &entry : unlinkedWellAssets)
    {
      NavNodeSpec it;
      it.text0 = entry.first.displayName;
      it.text1 = paleo::dataops::assetTypeShortLabel(entry.second) + tr(" · 拖到井节点挂接");
      it.id = entry.first.id;
      it.type = entry.second;
      it.icon = QStringLiteral("mActionOpenTable.svg");
      miscBranch.children.append(it);
    }
    wellRoot.children.append(miscBranch);
  }
}

int DataListPanel::appendSeismicSupplementBranches(NavNodeSpec &seismicRoot, DataCatalog *cat) const
{
  if (!cat)
    return 0;
  QList<QPair<CatalogAsset, QString>> faults;
  QList<QPair<CatalogAsset, QString>> grids;
  QList<QPair<CatalogAsset, QString>> wavelets;
  for (const CatalogAsset &a : cat->assets())
  {
    if (m_recycle.isRemoved(a.id))
      continue;
    const QString eff = effectiveAssetType(a);
    if (paleo::dataops::isSeismicFaultType(eff))
      faults.append({a, eff});
    else if (paleo::dataops::isSeismicGridType(eff))
      grids.append({a, eff});
    else if (paleo::dataops::isSeismicWaveletType(eff))
      wavelets.append({a, eff});
  }
  const auto byName = [](const auto &x, const auto &y) {
    return naturalNameSort(x.first.displayName, y.first.displayName);
  };
  const auto addGroup = [&](const QList<QPair<CatalogAsset, QString>> &items,
                            const QString &title,
                            const QString &detail,
                            const QString &sub,
                            const QString &icon) {
    if (items.isEmpty())
      return;
    NavNodeSpec grp;
    grp.text0 = tr("%1 (%2)").arg(title).arg(items.size());
    grp.text1 = detail;
    grp.type = QStringLiteral("category");
    grp.sub = sub;
    grp.icon = icon;
    grp.expanded = true;
    for (const auto &entry : items)
    {
      NavNodeSpec leaf;
      leaf.text0 = entry.first.displayName;
      leaf.text1 = paleo::dataops::assetTypeShortLabel(entry.second);
      leaf.id = entry.first.id;
      leaf.type = entry.second;
      leaf.icon = icon;
      grp.children.append(leaf);
    }
    seismicRoot.children.append(grp);
  };
  std::sort(faults.begin(), faults.end(), byName);
  std::sort(grids.begin(), grids.end(), byName);
  std::sort(wavelets.begin(), wavelets.end(), byName);
  addGroup(faults, tr("断层与构造"), tr("断层 / 断层集 / 断层多边形"),
           QStringLiteral("seismic_faults"), QStringLiteral("mIconLineLayer.svg"));
  addGroup(grids, tr("层位网格"), tr("时间 / 深度域层位网格"),
           QStringLiteral("seismic_horizon_grids"), QStringLiteral("mIconRasterLayer.svg"));
  addGroup(wavelets, tr("地震子波"), tr("子波振幅谱与提取参数"),
           QStringLiteral("seismic_wavelets"), QStringLiteral("mIconLineLayer.svg"));
  return int(faults.size() + grids.size() + wavelets.size());
}

void DataListPanel::appendUncategorizedNavBranch(QVector<NavNodeSpec> &tops, DataCatalog *cat) const
{
  if (!cat)
    return;
  QSet<QString> placedIds;
  const std::function<void(const NavNodeSpec &)> collect = [&](const NavNodeSpec &node) {
    if (!node.id.isEmpty())
      placedIds.insert(node.id);
    for (const NavNodeSpec &c : node.children)
      collect(c);
  };
  for (const NavNodeSpec &top : tops)
    collect(top);

  QList<QPair<CatalogAsset, QString>> leftovers;
  for (const CatalogAsset &a : cat->assets())
  {
    if (m_recycle.isRemoved(a.id) || placedIds.contains(a.id))
      continue;
    const QString eff = effectiveAssetType(a);
    const CatalogVersion v = cat->currentVersion(a.id);
    if (paleo::dataops::isInternalProcessAssetType(eff, v.extra))
      continue;
    leftovers.append({a, eff});
  }
  if (leftovers.isEmpty())
    return;

  std::sort(leftovers.begin(), leftovers.end(),
            [](const auto &x, const auto &y) {
              return naturalNameSort(x.first.displayName, y.first.displayName);
            });
  NavNodeSpec root;
  root.text0 = tr("待整理 / 其他数据 (%1)").arg(leftovers.size());
  root.text1 = tr("未归类/表格/VDB 业务表 · 右键改类型或归属");
  root.type = QStringLiteral("category");
  root.sub = QStringLiteral("uncategorized_assets");
  root.icon = QStringLiteral("mActionFolder.svg");
  root.expanded = true;
  for (const auto &entry : leftovers)
  {
    const CatalogAsset &a = entry.first;
    const QString &eff = entry.second;
    NavNodeSpec leaf;
    leaf.text0 = a.displayName;
    leaf.text1 = paleo::dataops::assetTypeShortLabel(eff);
    leaf.id = a.id;
    leaf.type = eff.isEmpty() ? QStringLiteral("unknown") : eff;
    leaf.icon = QStringLiteral("mActionOpenTable.svg");
    root.children.append(leaf);
  }
  tops.append(root);
}
