// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScopeGuard>
#include <QSet>
#include <QSignalBlocker>
#include <QStringList>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

// 一期支持下载的五类；其余置灰提示“本期暂不支持”。
const struct { const char *code; const char *name; } kSupportedDatasets[] = {
    {"VDB_1", "井头"}, {"VDB_3", "井分层"}, {"VDB_4", "井斜"}, {"VDB_5", "测井"}, {"VDB_16", "时深"}};

bool isSupportedDataset(const QString &code) {
  for (const auto &entry : kSupportedDatasets)
    if (code == QLatin1String(entry.code)) return true;
  return false;
}

// 下拉的值取哪一项：来源软件取代码（平台查询按 source 过滤），上传记录和工区取标识；对象取名称——
// 资源列表按对象名称（资源的 bo）匹配 bos，拿平台内部 id 去筛一条都筛不到。首选为空时退到其余两项。
enum class ChoiceValue { Id, Code, Name };

QString choiceValue(const VdbChoice &choice, ChoiceValue which) {
  const QStringList order = which == ChoiceValue::Id    ? QStringList{choice.id, choice.code, choice.name}
                            : which == ChoiceValue::Code ? QStringList{choice.code, choice.id, choice.name}
                                                        : QStringList{choice.name, choice.code, choice.id};
  for (const QString &value : order)
    if (!value.isEmpty()) return value;
  return QString();
}

// 重填下拉，保留原来选中的值。
void fillChoices(QComboBox *combo, const QString &allText, const QVector<VdbChoice> &choices,
                  ChoiceValue which) {
  const QVariant previous = combo->currentData();
  combo->clear();
  combo->addItem(allText, QString());
  for (const VdbChoice &choice : choices) {
    const QString value = choiceValue(choice, which);
    combo->addItem(choice.name.isEmpty() ? value : choice.name, value);
  }
  const int index = combo->findData(previous);
  if (index >= 0) combo->setCurrentIndex(index);
}

void restoreChoice(QComboBox *combo, const QString &value) {
  if (value.isEmpty()) return;
  const int index = combo->findData(value);
  if (index >= 0) combo->setCurrentIndex(index);
}

// 分组的勾选状态跟着它下面可选数据集走；没有可选数据集的分组不可勾。
void refreshGroupCheck(QTreeWidgetItem *group) {
  int checkable = 0, checked = 0;
  for (int i = 0; i < group->childCount(); ++i) {
    QTreeWidgetItem *child = group->child(i);
    if (!(child->flags() & Qt::ItemIsUserCheckable)) continue;
    ++checkable;
    if (child->checkState(0) == Qt::Checked) ++checked;
  }
  group->setFlags(checkable > 0 ? Qt::ItemIsEnabled | Qt::ItemIsUserCheckable : Qt::ItemIsEnabled);
  group->setCheckState(0, checked == 0 ? Qt::Unchecked
                                       : (checked == checkable ? Qt::Checked : Qt::PartiallyChecked));
}

} // namespace

QWidget *VdbDownloadPage::buildFilters() {
  auto *filters = new QWidget(this);
  auto *layout = new QVBoxLayout(filters);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *title = new QLabel(tr("筛选"), filters);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);
  auto *form = new QFormLayout;
  form->setSpacing(PaleoTheme::tokens().spacingSm);
  m_source = new QComboBox(filters);
  m_source->setObjectName(QStringLiteral("vdbSourceFilter"));
  m_package = new QComboBox(filters);
  m_package->setObjectName(QStringLiteral("vdbPackageFilter"));
  m_workArea = new QComboBox(filters);
  m_workArea->setObjectName(QStringLiteral("vdbWorkAreaFilter"));
  m_object = new QComboBox(filters);
  m_object->setObjectName(QStringLiteral("vdbObjectFilter"));
  form->addRow(tr("来源软件"), m_source);
  form->addRow(tr("上传记录"), m_package);
  form->addRow(tr("工区"), m_workArea);
  form->addRow(tr("对象"), m_object);
  layout->addLayout(form);
  m_search = new QLineEdit(filters);
  m_search->setObjectName(QStringLiteral("vdbSearch"));
  m_search->setPlaceholderText(tr("输入资源名称关键字"));
  layout->addWidget(m_search);
  layout->addStretch(1);
  m_source->addItem(tr("全部来源"), QString());
  m_package->addItem(tr("全部上传记录"), QString());
  m_workArea->addItem(tr("全部工区"), QString());
  m_object->addItem(tr("全部对象"), QString());
  return filters;
}

QWidget *VdbDownloadPage::buildDatasets() {
  auto *datasets = new QWidget(this);
  auto *layout = new QVBoxLayout(datasets);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);
  auto *title = new QLabel(tr("数据集"), datasets);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);
  m_datasets = new QTreeWidget(datasets);
  m_datasets->setObjectName(QStringLiteral("vdbDatasetTree"));
  m_datasets->setHeaderLabel(tr("本期可下载的数据集"));
  m_datasets->setColumnCount(1);
  connect(m_datasets, &QTreeWidget::itemChanged, this, &VdbDownloadPage::syncDatasetChecks);
  layout->addWidget(m_datasets, 1);
  return datasets;
}

void VdbDownloadPage::setCatalog(const VdbCatalogSnapshot &snapshot) {
  {
    const QSignalBlocker blockSource(m_source), blockPackage(m_package);
    const QSignalBlocker blockArea(m_workArea), blockObject(m_object);
    fillChoices(m_source, tr("全部来源"), snapshot.sources, ChoiceValue::Code);
    fillChoices(m_package, tr("全部上传记录"), snapshot.packages, ChoiceValue::Id);
    fillChoices(m_workArea, tr("全部工区"), snapshot.workAreas, ChoiceValue::Id);
    fillChoices(m_object, tr("全部对象"), snapshot.objects, ChoiceValue::Name);
    restoreChoice(m_source, snapshot.lastSelection.source);
    restoreChoice(m_package, snapshot.lastSelection.package);
    restoreChoice(m_workArea, snapshot.lastSelection.workArea);
    restoreChoice(m_object, snapshot.lastSelection.object);
  }

  // 数据集树按对象类型分组（设计 §5.3-2）：分组顺序 = 目录里第一次出现的顺序。
  m_syncingTree = true;
  const auto guard = qScopeGuard([this] { m_syncingTree = false; });
  m_datasets->clear();
  QStringList bots;
  QSet<QString> seen;
  QSet<QString> present;
  int authorized = 0;
  for (const VdbDataset &dataset : snapshot.datasets) {
    if (dataset.bot.isEmpty() || dataset.typeCode.isEmpty()) continue;
    if (seen.contains(dataset.bot + QLatin1Char('/') + dataset.typeCode)) continue;
    seen.insert(dataset.bot + QLatin1Char('/') + dataset.typeCode);
    if (!bots.contains(dataset.bot)) {
      bots.append(dataset.bot);
      auto *group = new QTreeWidgetItem(m_datasets);
      group->setText(0, dataset.bot);
      group->setData(0, Qt::UserRole, dataset.bot);
    }
    auto *item = new QTreeWidgetItem(m_datasets->topLevelItem(bots.indexOf(dataset.bot)));
    item->setText(0, tr("%1（%2）").arg(dataset.typeName.isEmpty() ? dataset.typeCode : dataset.typeName,
                                        dataset.typeCode));
    item->setData(0, Qt::UserRole, dataset.typeCode);
    item->setData(0, Qt::UserRole + 1, dataset.typeId);
    if (!isSupportedDataset(dataset.typeCode)) {
      item->setFlags(Qt::NoItemFlags);
      item->setToolTip(0, tr("本期暂不支持"));
      continue;
    }
    present.insert(dataset.typeCode);
    // 平台列了这一类但没给类型标识：等于没授权。
    if (dataset.typeId.isEmpty()) {
      item->setFlags(Qt::ItemIsEnabled);
      item->setToolTip(0, tr("平台未授权"));
      continue;
    }
    ++authorized;
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    item->setCheckState(0, Qt::Checked); // 一期支持的五类默认勾选
  }
  QTreeWidgetItem *denied = nullptr; // 平台没返回的可支持数据集
  for (const auto &entry : kSupportedDatasets) {
    if (present.contains(QLatin1String(entry.code))) continue;
    if (!denied) {
      denied = new QTreeWidgetItem(m_datasets);
      denied->setText(0, tr("平台未授权"));
      denied->setFlags(Qt::ItemIsEnabled);
    }
    auto *item = new QTreeWidgetItem(denied);
    item->setText(0, tr("%1（%2）").arg(tr(entry.name), QLatin1String(entry.code)));
    item->setData(0, Qt::UserRole, QLatin1String(entry.code));
    item->setFlags(Qt::ItemIsEnabled);
    item->setToolTip(0, tr("平台未授权"));
  }
  for (int i = 0; i < m_datasets->topLevelItemCount(); ++i) {
    if (auto *group = m_datasets->topLevelItem(i); group->childCount() > 0) refreshGroupCheck(group);
  }
  m_datasets->expandAll();
  m_permissionDenied = authorized == 0;
  updateEmptyState();
  if (auto *debounce = findChild<QTimer *>("vdbFilterDebounce")) debounce->start();
}

void VdbDownloadPage::syncDatasetChecks(QTreeWidgetItem *item, int) {
  if (m_syncingTree) return;
  m_syncingTree = true;
  const auto guard = qScopeGuard([this] { m_syncingTree = false; });
  if (item->childCount() > 0) {
    // 分组：勾/取消等于勾/取消它下面全部可选数据集。
    const bool on = item->checkState(0) == Qt::Checked;
    for (int i = 0; i < item->childCount(); ++i) {
      QTreeWidgetItem *child = item->child(i);
      if (child->flags() & Qt::ItemIsUserCheckable) child->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
    }
    return;
  }
  if (item->parent()) refreshGroupCheck(item->parent());
}

void VdbDownloadPage::requery() {
  QVector<VdbResourceQuery> queries;
  // 资源查询一次只能针对一个对象类型：每个勾选了数据集的分组各发一条。
  for (int g = 0; g < m_datasets->topLevelItemCount(); ++g) {
    const QTreeWidgetItem *group = m_datasets->topLevelItem(g);
    VdbResourceQuery query;
    query.bot = group->data(0, Qt::UserRole).toString();
    if (query.bot.isEmpty()) continue;
    for (int i = 0; i < group->childCount(); ++i) {
      const QTreeWidgetItem *item = group->child(i);
      if (!(item->flags() & Qt::ItemIsUserCheckable) || item->checkState(0) != Qt::Checked) continue;
      const QString typeId = item->data(0, Qt::UserRole + 1).toString();
      if (!typeId.isEmpty()) query.typeIds.append(typeId);
    }
    if (!query.typeIds.isEmpty()) queries.append(query);
  }
  for (VdbResourceQuery &query : queries) {
    query.source = m_source->currentData().toString();
    query.packageId = m_package->currentData().toString();
    query.projectId = m_workArea->currentData().toString();
    const QString object = m_object->currentData().toString();
    if (!object.isEmpty()) query.bos.append(object);
    query.resourceName = m_search->text().trimmed();
    query.current = m_page;
    query.size = kVdbPageSize;
  }
  emit filtersChanged(queries);
}

} // namespace paleo::vdb
