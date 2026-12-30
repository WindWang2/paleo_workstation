// 层：视图
#pragma once
#include "datalist.h"

#include "../../catalog/datacatalog_api.h"
#include "../../domain/horizonhierarchy.h"
#include "../../services/wellreadiness.h"
#include "../paleoemptystate.h"
#include "datalistops.h"
#include "dataops/dataopsmodel.h"
#include <QHash>
#include <QLabel>
#include <QMap>
#include <QPushButton>
#include <QSet>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <algorithm>
#include <functional>

inline void syncDataTreeEmptyState(QTreeWidget *tree, bool filtering = false,
                                   const QString &needle = {},
                                   const std::function<void()> &onClear = {})
{
  if (!tree) return;
  auto *empty = tree->findChild<QLabel *>(QStringLiteral("dataTreeEmptyLabel"));
  if (!empty) return;
  bool anyVisible = false;
  for (int i = 0; i < tree->topLevelItemCount() && !anyVisible; ++i)
    if (const QTreeWidgetItem *it = tree->topLevelItem(i); it && !it->isHidden()) anyVisible = true;
  auto *clearBtn = tree->findChild<QPushButton *>(QStringLiteral("dataTreeClearFilterBtn"));
  if (!clearBtn && onClear) {
    clearBtn = new QPushButton(QObject::tr("清除筛选"), tree);
    clearBtn->setObjectName(QStringLiteral("dataTreeClearFilterBtn"));
    clearBtn->adjustSize();
    QObject::connect(clearBtn, &QPushButton::clicked, tree, [onClear] { onClear(); });
  }
  const auto setEmptyText = [empty](const QString &msg) {
    if (auto *card = dynamic_cast<PaleoEmptyStateLabel *>(empty)) card->setDetailText(msg);
    else empty->setText(msg);
  };
  if (!anyVisible && filtering) {
    empty->setVisible(true);
    setEmptyText(needle.isEmpty()
                     ? QObject::tr("当前筛选条件下无匹配数据")
                     : QObject::tr("未找到匹配「%1」的数据").arg(needle));
    if (clearBtn) {
      clearBtn->adjustSize();
      const int btnY = qMin(qMax(8, tree->height() - clearBtn->height() - 8),
                            empty->y() + empty->height() + 8);
      clearBtn->move(qMax(8, (tree->width() - clearBtn->width()) / 2), btnY);
      clearBtn->raise();
      clearBtn->setVisible(true);
    }
  } else {
    setEmptyText(QObject::tr("暂无工区数据\n点击「导入」或拖入文件"));
    empty->setVisible(!anyVisible);
    if (clearBtn) clearBtn->setVisible(false);
  }
}

inline int countItemNodes(const QTreeWidgetItem *item)
{
  int count = 1;
  for (int i = 0; i < item->childCount(); ++i)
    count += countItemNodes(item->child(i));
  return count;
}

struct DataListPanel::NavNodeSpec
{
  QString id;      // Qt::UserRole（资产/集合 id；分类节点空）
  QString eid;     // Qt::UserRole + 1（井/实体 id）
  QString type;    // Qt::UserRole + 2（节点类型标记）
  QString sub;     // Qt::UserRole + 3（子标记：well_attachments/ungrouped/inline/…）
  QVariant role4;  // Qt::UserRole + 4（realization 成员 idx / 统计 token；无效 = 清除）
  QString text0;
  QString text1;
  QString tooltip0;
  QString icon;    // qgis 主题图标名（PaleoIcons::qgisTheme 输入）
  bool expanded = false;   // 构建默认展开（仅新建项生效；存量项不碰用户态）
  bool monoDetail = false; // text1 走 mono 字体（坐标列，DESIGN.md）
  bool warning = false;    // text0 走警色（未决关联）
  bool enabled = true;     // false = 禁选（realization 缺席成员）
  // text1 列状态着色（井就绪标识：1=Success 曲线+时深齐备 / 2=Warning 缺项；
  // DESIGN.md:117 状态必带文字，语义色唯一出口 ItemTextColor，禁裸色点）。
  int status1 = 0;
  bool checkable1 = false;
  bool checked1 = false;
  QString tooltip1;
  QVector<NavNodeSpec> children;
};

// E.4/E.5：层位分组分支（从 DataListPanel::buildNavTreeSpec 拆出——巨型文件
// 1100>1094 与函数体 679>676 双闸只缩不涨）。地震解释层位归入地震分类，
// 资产仍保持 horizon 类型与层序界面关联；网格规格不在 catalog 里（按文件名
// 臆造 411×641 已回收）——如实标类型。成员内联定义保持 tr() 上下文为
// "DataListPanel"（翻译键不变）。
inline void DataListPanel::appendHorizonNavBranch(NavNodeSpec &seismicRoot,
                                                  const QList<CatalogAsset> &horAssets) const
{
  QStringList primaryNames;
  QList<CatalogAsset> primaryAssets;
  QList<CatalogAsset> secondaryAssets;
  for (const CatalogAsset &a : horAssets)
  {
    if (paleo::horizon::classifyHorizonLevel(a.displayName) == paleo::horizon::HorizonLevel::Secondary)
      secondaryAssets.append(a);
    else
    {
      primaryAssets.append(a);
      primaryNames.append(a.displayName);
    }
  }
  NavNodeSpec horRoot;
  horRoot.text0 = tr("层位 (%1)").arg(horAssets.size());
  horRoot.text1 = secondaryAssets.isEmpty()
                      ? tr("解释层位数据")
                      : tr("一级 %1 / 二级 %2").arg(primaryAssets.size()).arg(secondaryAssets.size());
  horRoot.type = QStringLiteral("category");
  horRoot.icon = QStringLiteral("mActionOpenTable.svg");
  horRoot.expanded = false;

  if (secondaryAssets.isEmpty())
  {
    for (const CatalogAsset &a : primaryAssets)
    {
      NavNodeSpec hItem;
      hItem.text0 = a.displayName; hItem.id = a.id;
      hItem.type = QStringLiteral("horizon"); hItem.icon = QStringLiteral("mActionOpenTable.svg");
      hItem.text1 = tr("一级层位");
      horRoot.children.append(hItem);
    }
  }
  else
  {
    QHash<QString, QMap<QString, QVector<NavNodeSpec>>> byTop;
    QVector<NavNodeSpec> unresolved;
    for (const CatalogAsset &a : secondaryAssets)
    {
      const auto parsed = paleo::horizon::parseSecondaryHorizonName(a.displayName, primaryNames);
      NavNodeSpec hItem;
      hItem.text0 = paleo::horizon::shortHorizonDisplayName(a.displayName);
      hItem.tooltip0 = parsed.resolvedParents()
                           ? tr("%1\n所属层段：%2").arg(a.displayName, parsed.parentIntervalKey())
                           : a.displayName;
      hItem.id = a.id; hItem.type = QStringLiteral("horizon"); hItem.icon = QStringLiteral("mIconLineLayer.svg");
      hItem.text1 = parsed.sourceIndex > 0 ? tr("#%1 · 二级层位").arg(parsed.sourceIndex) : tr("二级层位");
      if (parsed.resolvedParents())
        byTop[parsed.canonicalTop.trimmed().toLower()][parsed.parentIntervalKey()].append(hItem);
      else
        unresolved.append(hItem);
    }
    QSet<QString> consumedTops;
    for (const CatalogAsset &a : primaryAssets)
    {
      NavNodeSpec hItem;
      hItem.text0 = a.displayName; hItem.id = a.id;
      hItem.type = QStringLiteral("horizon"); hItem.icon = QStringLiteral("mActionOpenTable.svg");
      const QString topKey = a.displayName.trimmed().toLower();
      const auto intervals = byTop.value(topKey);
      if (intervals.isEmpty())
      {
        hItem.text1 = tr("一级层位");
      }
      else if (intervals.size() == 1)
      {
        consumedTops.insert(topKey);
        const auto it = intervals.cbegin();
        hItem.text1 = tr("%1 (%2 二级)").arg(it.key()).arg(it.value().size());
        hItem.children = it.value();
      }
      else
      {
        consumedTops.insert(topKey);
        int total = 0;
        for (auto it = intervals.cbegin(); it != intervals.cend(); ++it)
        {
          total += it.value().size();
          NavNodeSpec g;
          g.text0 = tr("%1 (%2)").arg(it.key()).arg(it.value().size());
          g.text1 = tr("二级解释层位"); g.type = QStringLiteral("category");
          g.sub = QStringLiteral("horizons_secondary:") + it.key();
          g.icon = QStringLiteral("mActionFolder.svg"); g.children = it.value();
          hItem.children.append(g);
        }
        hItem.text1 = tr("一级 · %1 二级").arg(total);
      }
      horRoot.children.append(hItem);
    }
    for (auto topIt = byTop.cbegin(); topIt != byTop.cend(); ++topIt)
      if (!consumedTops.contains(topIt.key()))
        for (auto it = topIt.value().cbegin(); it != topIt.value().cend(); ++it)
          unresolved.append(it.value());
    if (!unresolved.isEmpty())
    {
      NavNodeSpec unk;
      unk.text0 = tr("未匹配一级层段 (%1)").arg(unresolved.size());
      unk.text1 = tr("需核对一级界面命名"); unk.type = QStringLiteral("category");
      unk.sub = QStringLiteral("horizons_secondary_unresolved"); unk.icon = QStringLiteral("mActionFolder.svg");
      unk.children = unresolved; horRoot.children.append(unk);
    }
  }
  seismicRoot.children.append(horRoot);
  appendSeismicSectionsNavBranch(seismicRoot);
}

// 数据管理只显示资料是否存在，算法适用性由实际计算入口检查。
// 从 buildNavTreeSpec 拆出（file_budget 只缩不涨）；tr() 上下文保持
// "DataListPanel"。
inline void DataListPanel::applyWellReadinessBadge(
    NavNodeSpec &item, const paleo::WellReadiness &ready) const
{
  const QString readinessText = QStringList{
      ready.hasCurves ? tr("有曲线") : tr("缺曲线"),
      ready.hasTimeDepth ? tr("有时深") : tr("缺时深")}.join(QStringLiteral(" · "));
  item.status1 = ready.hasCurves && ready.hasTimeDepth ? 1 : 2;
  item.text1 = item.text1.isEmpty()
                   ? readinessText
                   : readinessText + QStringLiteral(" · ") + item.text1;
}

// 井实体的可见收集（软删回收站滤除）+ 记忆排序（D2.5：时间档实体无时间面
// 保持稳定序，名称档按改写显示名自然序）。从 buildNavTreeSpec 拆出。
inline QVector<CatalogEntity> DataListPanel::visibleWellsSortedForNav(
    DataCatalog *cat, const paleo::dataops::EntityOverrideStore *ovStore) const
{
  QVector<CatalogEntity> wells = cat->entities(QStringLiteral("well"));
  QVector<CatalogEntity> wellsVisible;
  for (const CatalogEntity &e : wells)
    if (!m_recycle.isRemoved(e.id))
      wellsVisible.append(e);
  std::sort(wellsVisible.begin(), wellsVisible.end(),
            [this, ovStore](const CatalogEntity &a, const CatalogEntity &b) {
              if (m_treeSort == paleo::dataops::TreeSortKind::Time)
                return false; // 实体无时间面——保持稳定序
              return paleo::pagesinternal::naturalNameSort(ovStore->displayName(a),
                                                    ovStore->displayName(b));
            });
  return wellsVisible;
}
