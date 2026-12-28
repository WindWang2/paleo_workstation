// 层：视图
// datalist_vdb — DataList 与 VDB 的系统侧结合：树节点 provenance 标注，
// 以及右键「添加到 VDB 上传清单」收集的井/资产意图。不改 VDB 页内容。
#include "datalist.h"
#include "datalist_navspec_internal.h"

#include "../../catalog/datacatalog_api.h"
#include "../../services/previewdoc.h"
#include "dataops/vdbprovenance.h"

#include <QSet>
#include <QTableWidgetItem>
#include <functional>

using paleo::dataops::VdbProvenance;
using paleo::dataops::vdbProvenanceFromExtra;
using paleo::dataops::vdbTooltipLines;
using paleo::dataops::withVdbBadge;

QVector<DataListPanel::NavNodeSpec> DataListPanel::navTreeSpecsWithVdb() const
{
  QVector<NavNodeSpec> specs = buildNavTreeSpec();
  const CatalogQuery cat = m_doc ? m_doc->catalogQuery() : CatalogQuery();
  const std::function<void(NavNodeSpec &)> annotate = [&](NavNodeSpec &node) {
    if (cat && !node.id.isEmpty())
    {
      const CatalogVersion v = cat->currentVersion(node.id);
      if (!v.id.isEmpty())
      {
        const VdbProvenance vp = vdbProvenanceFromExtra(v.extra);
        if (vp.present)
        {
          node.text1 = withVdbBadge(node.text1, true);
          const QString tip = vdbTooltipLines(vp);
          if (!tip.isEmpty())
          {
            if (node.tooltip0.isEmpty())
              node.tooltip0 = tip;
            else if (!node.tooltip0.contains(QStringLiteral("来源：VDB")))
              node.tooltip0 = node.tooltip0 + QLatin1Char('\n') + tip;
          }
        }
      }
    }
    for (NavNodeSpec &child : node.children)
      annotate(child);
  };
  for (NavNodeSpec &top : specs)
    annotate(top);
  return specs;
}

QStringList DataListPanel::wellIdsForVdbUploadIntent() const
{
  QSet<QString> wells;
  for (const QString &eid : currentEntitySelection())
  {
    if (!eid.isEmpty())
      wells.insert(eid);
  }
  if (!m_doc || !m_doc->catalogQuery())
    return QStringList(wells.begin(), wells.end());
  const CatalogQuery cat = m_doc->catalogQuery();
  for (const QString &assetId : currentAssetSelection())
  {
    for (const EntityAssetLink &link : cat->linksForAsset(assetId))
    {
      if (link.unresolved || link.entityId.isEmpty())
        continue;
      wells.insert(link.entityId);
    }
  }
  QStringList out = QStringList(wells.begin(), wells.end());
  out.sort();
  return out;
}

void DataListPanel::setVdbUploadHandler(
    std::function<void(const QStringList &wellIds, const QStringList &assetIds)> handler)
{
  m_vdbUpload = std::move(handler);
}

void DataListPanel::requestVdbUploadForSelection()
{
  if (!m_vdbUpload)
    return;
  const QStringList wells = wellIdsForVdbUploadIntent();
  QStringList assets = QStringList(currentAssetSelection().values());
  assets.sort();
  if (wells.isEmpty() && assets.isEmpty())
  {
    emit statusMessage(tr("请先选择井或资料，再添加到 VDB 上传清单"));
    return;
  }
  if (wells.isEmpty())
  {
    emit statusMessage(tr("所选资料未关联井，无法加入 VDB 上传清单"));
    return;
  }
  m_vdbUpload(wells, assets);
}

void DataListPanel::applyAssetNameVdbDecoration(QTableWidgetItem *nameItem,
                                                const CatalogAsset &asset,
                                                const CatalogVersion &version) const
{
  if (!nameItem)
    return;
  QString tip;
  if (!version.id.isEmpty())
    tip = version.managed ? tr("受管 %1").arg(version.path)
                          : tr("外部链接 %1").arg(version.path);
  const VdbProvenance vp = vdbProvenanceFromExtra(version.extra);
  if (vp.present)
  {
    nameItem->setText(asset.displayName + QStringLiteral(" · ") + paleo::dataops::vdbBadgeText());
    const QString vdbTip = vdbTooltipLines(vp);
    tip = tip.isEmpty() ? vdbTip : tip + QLatin1Char('\n') + vdbTip;
  }
  if (!tip.isEmpty())
    nameItem->setToolTip(tip);
}
