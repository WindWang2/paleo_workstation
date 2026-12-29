// 层：视图
#include "vdbdatasettree.h"

#include <QCoreApplication>
#include <QHash>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItem>

namespace paleo::vdb {
namespace {

QString uiText(const char *source) {
  return QCoreApplication::translate("paleo::vdb::VdbDatasetTree", source);
}

QString canonicalDatasetName(const QString &code) {
  if (code == QLatin1String("VDB_1")) return uiText("井头信息");
  if (code == QLatin1String("VDB_3")) return uiText("井分层");
  if (code == QLatin1String("VDB_4")) return uiText("井斜数据");
  if (code == QLatin1String("VDB_5")) return uiText("测井曲线");
  if (code == QLatin1String("VDB_6")) return uiText("井壁取心");
  if (code == QLatin1String("VDB_7")) return uiText("取心信息");
  if (code == QLatin1String("VDB_8")) return uiText("测井解释");
  if (code == QLatin1String("VDB_10")) return uiText("录井解释");
  if (code == QLatin1String("VDB_11")) return uiText("岩心物性分析");
  if (code == QLatin1String("VDB_15")) return uiText("岩性剖面");
  if (code == QLatin1String("VDB_16")) return uiText("时深关系");
  if (code == QLatin1String("VDB_17")) return uiText("单井相");
  if (code == QLatin1String("VDB_18")) return uiText("岩屑录井");
  if (code == QLatin1String("VDB_2034")) return uiText("压汞毛管压力实验");
  if (code == QLatin1String("VDB_2067")) return uiText("地震数据体_3D");
  if (code == QLatin1String("VDB_301")) return uiText("断层_时间域_3D");
  if (code == QLatin1String("VDB_302")) return uiText("断层_深度域_3D");
  if (code == QLatin1String("VDB_303")) return uiText("断层_时间域_2D");
  if (code == QLatin1String("VDB_304")) return uiText("断层_深度域_2D");
  if (code == QLatin1String("VDB_305")) return uiText("层位网格_时间域");
  if (code == QLatin1String("VDB_306")) return uiText("层位网格_深度域");
  if (code == QLatin1String("VDB_308")) return uiText("断层多边形");
  if (code == QLatin1String("VDB_313")) return uiText("解释层位_时间域_3D");
  if (code == QLatin1String("VDB_314")) return uiText("解释层位_深度域_3D");
  if (code == QLatin1String("VDB_315")) return uiText("解释层位_时间域_2D");
  if (code == QLatin1String("VDB_316")) return uiText("解释层位_深度域_2D");
  if (code == QLatin1String("VDB_504")) return uiText("沉积相");
  if (code == QLatin1String("VDB_2201")) return uiText("地震数据");
  if (code == QLatin1String("VDB_2205")) return uiText("岩性");
  if (code == QLatin1String("VDB_2206")) return uiText("油水解释");
  if (code == QLatin1String("VDB_2208")) return uiText("断层多边形-地震解释体");
  if (code == QLatin1String("VDB_2216")) return uiText("原油性质");
  if (code == QLatin1String("VDB_2217")) return uiText("地震子波（历史兼容）");
  if (code == QLatin1String("VDB_2268")) return uiText("地震子波");
  return {};
}

} // namespace

QString vdbDatasetDisplayName(const VdbDataset &dataset) {
  const QString name = dataset.typeName.trimmed();
  if (!name.isEmpty() && name != dataset.typeCode && name != dataset.typeId) return name;
  const QString canonical = canonicalDatasetName(dataset.typeCode);
  if (!canonical.isEmpty()) return canonical;
  return !name.isEmpty() ? name : (!dataset.typeCode.isEmpty() ? dataset.typeCode : dataset.typeId);
}

QString vdbDatasetCategoryName(const QString &typeCode) {
  if (typeCode == QLatin1String("VDB_5")) return uiText("测井数据");
  if (typeCode == QLatin1String("VDB_305") || typeCode == QLatin1String("VDB_306")) return uiText("网格文件");
  if (typeCode == QLatin1String("VDB_2034")) return uiText("实验分析");
  if (typeCode == QLatin1String("VDB_2067") || typeCode == QLatin1String("VDB_2201")) return uiText("地震数据");
  if (typeCode == QLatin1String("VDB_504")) return uiText("区域地质");
  if (typeCode == QLatin1String("VDB_301") || typeCode == QLatin1String("VDB_302") ||
      typeCode == QLatin1String("VDB_303") || typeCode == QLatin1String("VDB_304") ||
      typeCode == QLatin1String("VDB_308") || typeCode == QLatin1String("VDB_313") ||
      typeCode == QLatin1String("VDB_314") || typeCode == QLatin1String("VDB_315") ||
      typeCode == QLatin1String("VDB_316") || typeCode == QLatin1String("VDB_2208") ||
      typeCode == QLatin1String("VDB_2217") || typeCode == QLatin1String("VDB_2268"))
    return uiText("地震解释");
  if (typeCode == QLatin1String("VDB_1") || typeCode == QLatin1String("VDB_3") ||
      typeCode == QLatin1String("VDB_4") || typeCode == QLatin1String("VDB_6") ||
      typeCode == QLatin1String("VDB_7") || typeCode == QLatin1String("VDB_8") ||
      typeCode == QLatin1String("VDB_10") || typeCode == QLatin1String("VDB_11") ||
      typeCode == QLatin1String("VDB_15") || typeCode == QLatin1String("VDB_16") ||
      typeCode == QLatin1String("VDB_17") || typeCode == QLatin1String("VDB_18") ||
      typeCode == QLatin1String("VDB_2205") || typeCode == QLatin1String("VDB_2206") ||
      typeCode == QLatin1String("VDB_2216"))
    return uiText("井筒信息");
  return uiText("其他数据");
}

QString vdbBotDisplayName(const QString &bot) {
  const QString lower = bot.trimmed().toLower();
  if (lower == QLatin1String("well") || bot == QStringLiteral("井")) return uiText("井");
  if (lower == QLatin1String("wellbore") || bot == QStringLiteral("井筒")) return uiText("井筒");
  if (lower == QLatin1String("well_log") || lower == QLatin1String("log")) return uiText("测井");
  if (lower == QLatin1String("workarea") || lower == QLatin1String("work_area")) return uiText("工区");
  if (lower == QLatin1String("horizon")) return uiText("层位");
  if (lower == QLatin1String("fault")) return uiText("断层");
  return bot;
}

QString vdbFormatCrsChoice(const VdbCrs &crs) {
  const QString code = vdbNormalizeCrsCode(crs.code);
  const QString desc = crs.description.trimmed();
  if (code.isEmpty()) return desc;
  if (desc.isEmpty() || desc == code) return code;
  return QStringLiteral("%1 (%2)").arg(code, desc);
}

QString vdbNormalizeCrsCode(const QString &raw) {
  const QString trimmed = raw.trimmed();
  if (trimmed.isEmpty()) return {};
  bool digits = true;
  for (const QChar c : trimmed) {
    if (!c.isDigit()) { digits = false; break; }
  }
  return digits ? QStringLiteral("EPSG:") + trimmed : trimmed;
}

void populateVdbDatasetTree(QTreeWidget *tree, const QVector<VdbDataset> &datasets, bool defaultChecked,
                            const QSet<QString> &supportedCodes,
                            const QSet<QString> &defaultCheckedCodes) {
  if (!tree) return;
  const QSignalBlocker blocker(tree);
  tree->clear();

  struct MergedDataset {
    VdbDataset primary;
    QStringList bots;
  };
  QVector<MergedDataset> ordered;
  QHash<QString, int> byKey;
  for (const VdbDataset &dataset : datasets) {
    const QString key = !dataset.typeId.isEmpty() ? dataset.typeId : dataset.typeCode;
    if (key.isEmpty()) continue;
    auto it = byKey.find(key);
    if (it == byKey.end()) {
      MergedDataset entry;
      entry.primary = dataset;
      if (!dataset.bot.isEmpty()) entry.bots.append(dataset.bot);
      for (const QString &b : dataset.bots)
        if (!b.isEmpty() && !entry.bots.contains(b)) entry.bots.append(b);
      byKey.insert(key, ordered.size());
      ordered.append(std::move(entry));
    } else {
      MergedDataset &entry = ordered[it.value()];
      if (!dataset.bot.isEmpty() && !entry.bots.contains(dataset.bot)) entry.bots.append(dataset.bot);
      for (const QString &b : dataset.bots)
        if (!b.isEmpty() && !entry.bots.contains(b)) entry.bots.append(b);
    }
  }

  QHash<QString, QTreeWidgetItem *> categories;
  const QStringList preferredOrder{uiText("井筒信息"), uiText("测井数据"), uiText("地震解释"),
                                   uiText("地震数据"), uiText("网格文件"), uiText("实验分析"),
                                   uiText("区域地质"), uiText("其他数据")};
  auto ensureCategory = [&](const QString &catName) -> QTreeWidgetItem * {
    auto existing = categories.value(catName, nullptr);
    if (existing) return existing;
    auto *item = new QTreeWidgetItem(tree, QStringList{catName});
    item->setFlags((item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate) & ~Qt::ItemIsSelectable);
    item->setCheckState(0, defaultChecked ? Qt::Checked : Qt::Unchecked);
    categories.insert(catName, item);
    return item;
  };
  Q_UNUSED(preferredOrder);

  for (const MergedDataset &entry : ordered) {
    const QString catName = vdbDatasetCategoryName(entry.primary.typeCode);
    QTreeWidgetItem *parent = ensureCategory(catName);
    const bool supported = supportedCodes.isEmpty() || supportedCodes.contains(entry.primary.typeCode);
    const QString label = vdbDatasetDisplayName(entry.primary);
    auto *leaf = new QTreeWidgetItem(parent, QStringList{label});
    leaf->setFlags(leaf->flags() | Qt::ItemIsUserCheckable);
    leaf->setData(0, kDatasetIdRole, entry.primary.typeId);
    leaf->setData(0, kDatasetCodeRole, entry.primary.typeCode);
    leaf->setData(0, kDatasetBotsRole, entry.bots);
    leaf->setData(0, kDatasetSupportedRole, supported);
    leaf->setToolTip(0, supported ? entry.primary.typeCode
                                  : QStringLiteral("%1（%2）").arg(entry.primary.typeCode,
                                                                  uiText("当前版本仅支持浏览/预览，暂不支持导入")));
    const bool leafChecked = defaultChecked && supported &&
                             (defaultCheckedCodes.isEmpty() || defaultCheckedCodes.contains(entry.primary.typeCode));
    leaf->setCheckState(0, leafChecked ? Qt::Checked : Qt::Unchecked);
  }
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    auto *cat = tree->topLevelItem(i);
    int checkedCount = 0;
    for (int j = 0; j < cat->childCount(); ++j) {
      if (cat->child(j)->checkState(0) == Qt::Checked) ++checkedCount;
    }
    cat->setCheckState(0, checkedCount == 0 ? Qt::Unchecked
                                            : (checkedCount == cat->childCount() ? Qt::Checked : Qt::PartiallyChecked));
  }
  tree->expandAll();
}

QStringList checkedVdbDatasetIds(const QTreeWidget *tree) {
  QStringList ids;
  if (!tree) return ids;
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    const auto *cat = tree->topLevelItem(i);
    for (int j = 0; j < cat->childCount(); ++j) {
      const auto *leaf = cat->child(j);
      if (leaf->checkState(0) == Qt::Checked) {
        const QString id = leaf->data(0, kDatasetIdRole).toString();
        if (!id.isEmpty() && !ids.contains(id)) ids.append(id);
      }
    }
  }
  return ids;
}

QStringList checkedVdbDatasetCodes(const QTreeWidget *tree) {
  QStringList codes;
  if (!tree) return codes;
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    const auto *cat = tree->topLevelItem(i);
    for (int j = 0; j < cat->childCount(); ++j) {
      const auto *leaf = cat->child(j);
      if (leaf->checkState(0) == Qt::Checked) {
        const QString code = leaf->data(0, kDatasetCodeRole).toString();
        if (!code.isEmpty() && !codes.contains(code)) codes.append(code);
      }
    }
  }
  return codes;
}

QVector<VdbDataset> checkedVdbDatasets(const QTreeWidget *tree, const QVector<VdbDataset> &allDatasets) {
  QSet<QString> ids;
  QSet<QString> codes;
  if (tree) {
    for (const QString &id : checkedVdbDatasetIds(tree)) ids.insert(id);
    for (const QString &code : checkedVdbDatasetCodes(tree)) codes.insert(code);
  }
  QVector<VdbDataset> out;
  for (const VdbDataset &dataset : allDatasets) {
    if ((!dataset.typeId.isEmpty() && ids.contains(dataset.typeId)) ||
        (dataset.typeId.isEmpty() && codes.contains(dataset.typeCode)))
      out.append(dataset);
  }
  return out;
}

QStringList extractVdbBots(const QVector<VdbDataset> &datasets) {
  QStringList bots;
  for (const VdbDataset &dataset : datasets) {
    if (!dataset.bot.isEmpty() && !bots.contains(dataset.bot)) bots.append(dataset.bot);
    for (const QString &b : dataset.bots)
      if (!b.isEmpty() && !bots.contains(b)) bots.append(b);
  }
  return bots;
}

} // namespace paleo::vdb
