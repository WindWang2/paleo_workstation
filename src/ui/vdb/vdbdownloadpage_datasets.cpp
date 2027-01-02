// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme_tokens.h"
#include "vdbdatasettree.h"
#include "vdbwidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

enum class ChoiceValue { Id, Code, Name };

QString choiceValue(const VdbChoice &choice, ChoiceValue which) {
  const QStringList order = which == ChoiceValue::Id    ? QStringList{choice.id, choice.code, choice.name}
                            : which == ChoiceValue::Code ? QStringList{choice.code, choice.id, choice.name}
                                                        : QStringList{choice.name, choice.code, choice.id};
  for (const QString &value : order)
    if (!value.isEmpty()) return value;
  return {};
}

void fillChoices(QComboBox *combo, const QString &allText, const QVector<VdbChoice> &choices, ChoiceValue which) {
  const QVariant previous = combo->currentData();
  const QSignalBlocker blocker(combo);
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

} // namespace

QWidget *VdbDownloadPage::buildDatasetsPane() {
  auto *pane = new QWidget(this);
  pane->setObjectName(QStringLiteral("vdbDatasetColumn"));
  auto *layout = new QVBoxLayout(pane);
  const auto &tokens = PaleoTheme::tokens();
  layout->setContentsMargins(tokens.spacingXs, 0, tokens.spacingXs, 0);
  layout->setSpacing(tokens.spacingSm);

  auto *title = new QLabel(tr("数据集导航树"), pane);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);

  m_selectAllDatasets = new QCheckBox(tr("全部选中"), pane);
  m_selectAllDatasets->setObjectName(QStringLiteral("vdbSelectAllDatasets"));
  m_selectAllDatasets->setTristate(true);
  layout->addWidget(m_selectAllDatasets);

  m_datasets = new QTreeWidget(pane);
  m_datasets->setObjectName(QStringLiteral("vdbDatasetTree"));
  m_datasets->setHeaderHidden(true);
  m_datasets->setMinimumHeight(48);
  layout->addWidget(m_datasets, 1);

  connect(m_selectAllDatasets, &QCheckBox::clicked, this, [this](bool) {
    if (!m_datasets) return;
    int total = 0;
    int checked = 0;
    for (int i = 0; i < m_datasets->topLevelItemCount(); ++i) {
      auto *cat = m_datasets->topLevelItem(i);
      total += cat->childCount();
      for (int j = 0; j < cat->childCount(); ++j)
        if (cat->child(j)->checkState(0) == Qt::Checked) ++checked;
    }
    const Qt::CheckState next = (total > 0 && checked == total) ? Qt::Unchecked : Qt::Checked;
    {
      const QSignalBlocker blocker(m_datasets);
      for (int i = 0; i < m_datasets->topLevelItemCount(); ++i) {
        auto *cat = m_datasets->topLevelItem(i);
        cat->setCheckState(0, next);
        for (int j = 0; j < cat->childCount(); ++j) cat->child(j)->setCheckState(0, next);
      }
    }
    syncSelectAllDatasetsCheck();
    refreshBotCombo();
    requery(true);
  });

  connect(m_datasets, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *, int) {
    syncSelectAllDatasetsCheck();
    refreshBotCombo();
    requery();
  });

  return pane;
}

void VdbDownloadPage::syncSelectAllDatasetsCheck() {
  if (!m_selectAllDatasets || !m_datasets) return;
  int total = 0;
  int checked = 0;
  for (int i = 0; i < m_datasets->topLevelItemCount(); ++i) {
    auto *cat = m_datasets->topLevelItem(i);
    total += cat->childCount();
    for (int j = 0; j < cat->childCount(); ++j)
      if (cat->child(j)->checkState(0) == Qt::Checked) ++checked;
  }
  const QSignalBlocker blocker(m_selectAllDatasets);
  m_selectAllDatasets->setEnabled(total > 0);
  if (total == 0 || checked == 0) m_selectAllDatasets->setCheckState(Qt::Unchecked);
  else if (checked == total) m_selectAllDatasets->setCheckState(Qt::Checked);
  else m_selectAllDatasets->setCheckState(Qt::PartiallyChecked);
}

QWidget *VdbDownloadPage::buildFiltersBar() {
  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("vdbDownloadFilters"));
  auto *layout = new QVBoxLayout(bar);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  m_filtersTitle = new QLabel(tr("筛选条件"), bar);
  m_filtersTitle->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(m_filtersTitle);

  m_queryGrid = new QGridLayout;
  m_queryGrid->setContentsMargins(0, 0, 0, 0);
  m_queryGrid->setSpacing(PaleoTheme::tokens().spacingXs);

  m_botLabel = new QLabel(tr("对象类型"), bar);
  m_botCombo = new QComboBox(bar);
  m_botCombo->setObjectName(QStringLiteral("vdbBotFilter"));
  m_botCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_botCombo->setMinimumContentsLength(4);
  m_objectLabel = new QLabel(tr("对象名称"), bar);
  m_objectCombo = new VdbCheckableComboBox(bar);
  m_objectCombo->setObjectName(QStringLiteral("vdbObjectFilter"));
  m_objectCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_objectCombo->setMinimumContentsLength(4);
  m_projectLabel = new QLabel(tr("项目"), bar);
  m_projectCombo = new QComboBox(bar);
  m_projectCombo->setObjectName(QStringLiteral("vdbProjectFilter"));
  m_projectCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_projectCombo->setMinimumContentsLength(4);
  m_nameLabel = new QLabel(tr("名称"), bar);
  m_search = new QLineEdit(bar);
  m_search->setObjectName(QStringLiteral("vdbSearch"));
  m_search->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_search->setPlaceholderText(tr("数据名称关键字"));
  m_searchButton = new QPushButton(tr("搜索"), bar);
  m_searchButton->setObjectName(QStringLiteral("vdbSearchButton"));
  m_searchButton->setAutoDefault(false);
  m_searchButton->setDefault(false);
  m_requeryTimer = new QTimer(this);
  m_requeryTimer->setObjectName(QStringLiteral("vdbFilterDebounce"));
  m_requeryTimer->setSingleShot(true);
  m_requeryTimer->setInterval(300);
  connect(m_requeryTimer, &QTimer::timeout, this, &VdbDownloadPage::emitResourceQueries);
  layout->addLayout(m_queryGrid);
  reflowFilters(true);

  connect(m_botCombo, &QComboBox::currentIndexChanged, this, [this] {
    if (m_loadingCatalog) return;
    emitObjectsQuery();
    requery();
  });
  connect(m_projectCombo, &QComboBox::currentIndexChanged, this, [this] {
    if (m_loadingCatalog) return;
    emitObjectsQuery();
    requery();
  });
  connect(m_objectCombo, &VdbCheckableComboBox::selectionChanged, this, [this](const QStringList &) {
    if (!m_loadingCatalog) requery();
  });
  connect(m_search, &QLineEdit::returnPressed, this, [this] { requery(true); });
  connect(m_searchButton, &QPushButton::clicked, this, [this] { requery(true); });

  return bar;
}

void VdbDownloadPage::reflowFilters(bool stacked) {
  if (m_datasets) m_datasets->setMinimumHeight(stacked ? 48 : 220);
  if (m_queryGrid) {
    while (QLayoutItem *it = m_queryGrid->takeAt(0)) delete it;
    for (int c = 0; c < 10; ++c) m_queryGrid->setColumnStretch(c, 0);
    if (stacked) {
      m_queryGrid->addWidget(m_botLabel, 0, 0);
      m_queryGrid->addWidget(m_botCombo, 0, 1, 1, 2);
      m_queryGrid->addWidget(m_objectLabel, 1, 0);
      m_queryGrid->addWidget(m_objectCombo, 1, 1, 1, 2);
      m_queryGrid->addWidget(m_projectLabel, 2, 0);
      m_queryGrid->addWidget(m_projectCombo, 2, 1, 1, 2);
      m_queryGrid->addWidget(m_nameLabel, 3, 0);
      m_queryGrid->addWidget(m_search, 3, 1);
      m_queryGrid->addWidget(m_searchButton, 3, 2);
      m_queryGrid->setColumnStretch(1, 1);
    } else {
      m_queryGrid->addWidget(m_botLabel, 0, 0);
      m_queryGrid->addWidget(m_botCombo, 0, 1);
      m_queryGrid->addWidget(m_objectLabel, 0, 2);
      m_queryGrid->addWidget(m_objectCombo, 0, 3);
      m_queryGrid->addWidget(m_projectLabel, 0, 4);
      m_queryGrid->addWidget(m_projectCombo, 0, 5);
      m_queryGrid->addWidget(m_nameLabel, 0, 6);
      m_queryGrid->addWidget(m_search, 0, 7);
      m_queryGrid->addWidget(m_searchButton, 0, 8);
      m_queryGrid->setColumnStretch(1, 1);
      m_queryGrid->setColumnStretch(3, 1);
      m_queryGrid->setColumnStretch(5, 1);
      m_queryGrid->setColumnStretch(7, 2);
    }
    m_queryGrid->invalidate();
    m_queryGrid->activate();
  }
}

void VdbDownloadPage::populateDatasetsTree(const QVector<VdbDataset> &datasets, bool defaultChecked) {
  static const QSet<QString> kSupportedDownloadCodes{
      QStringLiteral("VDB_1"),    QStringLiteral("VDB_3"),    QStringLiteral("VDB_4"),
      QStringLiteral("VDB_5"),    QStringLiteral("VDB_6"),    QStringLiteral("VDB_7"),
      QStringLiteral("VDB_8"),    QStringLiteral("VDB_10"),   QStringLiteral("VDB_11"),
      QStringLiteral("VDB_15"),   QStringLiteral("VDB_16"),   QStringLiteral("VDB_17"),
      QStringLiteral("VDB_18"),   QStringLiteral("VDB_2034"), QStringLiteral("VDB_2067"),
      QStringLiteral("VDB_301"),  QStringLiteral("VDB_302"),  QStringLiteral("VDB_303"),
      QStringLiteral("VDB_304"),  QStringLiteral("VDB_305"),  QStringLiteral("VDB_306"),
      QStringLiteral("VDB_308"),  QStringLiteral("VDB_313"),  QStringLiteral("VDB_314"),
      QStringLiteral("VDB_315"),  QStringLiteral("VDB_316"),  QStringLiteral("VDB_2201"),
      QStringLiteral("VDB_2205"), QStringLiteral("VDB_2206"), QStringLiteral("VDB_2208"),
      QStringLiteral("VDB_2216"), QStringLiteral("VDB_2217"), QStringLiteral("VDB_2268")};
  static const QSet<QString> kDefaultCheckedCodes{
      QStringLiteral("VDB_1"), QStringLiteral("VDB_3"), QStringLiteral("VDB_4"),
      QStringLiteral("VDB_5"), QStringLiteral("VDB_16")};
  m_datasetCatalog = datasets;
  populateVdbDatasetTree(m_datasets, datasets, defaultChecked, kSupportedDownloadCodes, kDefaultCheckedCodes);
  syncSelectAllDatasetsCheck();
  refreshBotCombo();
}

void VdbDownloadPage::setDatasets(const QVector<VdbDataset> &datasets) {
  const bool hasLast = !m_loadingCatalog;
  // 空数据集 = 该包确实没有数据集：不得回退到首批包数据集（会与当前包错配）。
  if (!datasets.isEmpty()) m_permissionDenied = false;
  populateDatasetsTree(datasets, true);
  if (hasLast) requery(true);
  updateEmptyState();
}

void VdbDownloadPage::refreshBotCombo() {
  if (!m_botCombo) return;
  const QString previous = m_botCombo->currentData().toString();
  const QVector<VdbDataset> checked = checkedVdbDatasets(m_datasets, m_datasetCatalog);
  const QStringList bots = extractVdbBots(checked.isEmpty() ? m_datasetCatalog : checked);

  const QSignalBlocker blocker(m_botCombo);
  m_botCombo->clear();
  m_botCombo->addItem(tr("全部"), QString());
  for (const QString &bot : bots) m_botCombo->addItem(vdbBotDisplayName(bot), bot);
  const int idx = m_botCombo->findData(previous);
  m_botCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void VdbDownloadPage::emitObjectsQuery() {
  const QString bot = m_botCombo ? m_botCombo->currentData().toString() : QString();
  const QString projectId = m_projectCombo ? m_projectCombo->currentData().toString() : QString();
  emit objectsRequested(bot, projectId, QString());
}

void VdbDownloadPage::setObjects(const QVector<VdbChoice> &objects) {
  if (!m_objectCombo) return;
  QVector<QPair<QString, QString>> choices;
  choices.reserve(objects.size());
  for (const VdbChoice &obj : objects) {
    const QString value = !obj.name.isEmpty() ? obj.name : (!obj.code.isEmpty() ? obj.code : obj.id);
    const QString label = obj.name.isEmpty() ? value : obj.name;
    if (!value.isEmpty()) choices.append({value, label});
  }
  const QSignalBlocker blocker(m_objectCombo);
  m_objectCombo->setChoices(choices, true);
}

QString VdbDownloadPage::objectFilter() const {
  if (!m_objectCombo || m_objectCombo->allSelected()) return {};
  const QStringList values = m_objectCombo->selectedValues();
  return values.isEmpty() ? QString() : values.first();
}

void VdbDownloadPage::setCatalog(const VdbCatalogSnapshot &snapshot) {
  m_loadingCatalog = true;
  m_allCatalogDatasets = snapshot.datasets;
  // 下载侧数据集只按单个数据包拉取：两边都空才说明平台没授权任何数据集。
  m_permissionDenied = snapshot.datasets.isEmpty() && snapshot.uploadDatasets.isEmpty();

  fillChoices(m_source, tr("全部"), snapshot.sources, ChoiceValue::Code);
  {
    const QSignalBlocker projBlocker(m_projectCombo);
    m_projectCombo->clear();
    m_projectCombo->addItem(tr("全部"), QString());
    for (const VdbProject &project : snapshot.projects) {
      const QString label = project.name.isEmpty() ? project.id : project.name;
      m_projectCombo->addItem(label, project.id);
    }
  }
  setObjects(snapshot.objects);

  if (!snapshot.packages.isEmpty()) {
    if (!snapshot.lastSelection.package.isEmpty()) m_selectedPackageId = snapshot.lastSelection.package;
    setPackages(snapshot.packages, snapshot.packagesTotal, 1, kVdbPageSize, false);
  } else {
    setPackages({}, 0, 1, kVdbPageSize, false);
  }

  populateDatasetsTree(snapshot.datasets, true);
  restoreChoice(m_source, snapshot.lastSelection.source);
  restoreChoice(m_projectCombo, snapshot.lastSelection.workArea);
  if (!snapshot.lastSelection.object.isEmpty() && m_objectCombo)
    m_objectCombo->setSelectedValues({snapshot.lastSelection.object});
  if (!snapshot.lastSelection.datasetIds.isEmpty()) {
    const QSet<QString> wanted(snapshot.lastSelection.datasetIds.cbegin(), snapshot.lastSelection.datasetIds.cend());
    const QSignalBlocker treeBlocker(m_datasets);
    for (int i = 0; i < m_datasets->topLevelItemCount(); ++i) {
      auto *cat = m_datasets->topLevelItem(i);
      for (int j = 0; j < cat->childCount(); ++j) {
        auto *leaf = cat->child(j);
        const QString id = leaf->data(0, kDatasetIdRole).toString();
        leaf->setCheckState(0, wanted.contains(id) ? Qt::Checked : Qt::Unchecked);
      }
      int checkedCount = 0;
      for (int j = 0; j < cat->childCount(); ++j)
        if (cat->child(j)->checkState(0) == Qt::Checked) ++checkedCount;
      cat->setCheckState(0, checkedCount == 0 ? Qt::Unchecked
                                              : (checkedCount == cat->childCount() ? Qt::Checked : Qt::PartiallyChecked));
    }
    syncSelectAllDatasetsCheck();
    refreshBotCombo();
  }
  m_loadingCatalog = false;
  requery(true);
}

void VdbDownloadPage::requery(bool immediate) {
  if (m_loadingCatalog) return;
  m_page = 1;
  if (immediate) {
    if (m_requeryTimer) m_requeryTimer->stop();
    emitResourceQueries();
    return;
  }
  if (m_requeryTimer) m_requeryTimer->start();
}

void VdbDownloadPage::emitResourceQueries() {
  const QVector<VdbDataset> checked = checkedVdbDatasets(m_datasets, m_datasetCatalog);
  if (checked.isEmpty()) {
    clearResults();
    emit filtersChanged({});
    return;
  }

  const QString selectedBot = m_botCombo ? m_botCombo->currentData().toString() : QString();
  const QString projectId = m_projectCombo ? m_projectCombo->currentData().toString() : QString();
  const QString source = m_source ? m_source->currentData().toString() : QString();
  const QString keyword = m_search ? m_search->text().trimmed() : QString();
  // 「全部取消勾选」= 明确 0 条，不得折叠成空 bos（空 bos 表示不过滤、返回全部）。
  const bool objectFilterActive = m_objectCombo && !m_objectCombo->allSelected();
  const QStringList bos = objectFilterActive ? m_objectCombo->selectedValues() : QStringList{};
  if (objectFilterActive && bos.isEmpty()) {
    clearResults();
    emit filtersChanged({});
    return;
  }

  QMap<QString, QStringList> grouped;
  QMap<QString, QStringList> groupedCodes;
  for (const VdbDataset &dataset : checked) {
    if (dataset.typeId.isEmpty()) continue;
    QStringList targetBots;
    if (!selectedBot.isEmpty()) {
      if (dataset.bot == selectedBot || dataset.bots.contains(selectedBot) ||
          (dataset.bot.isEmpty() && dataset.bots.isEmpty()))
        targetBots.append(selectedBot);
    } else if (!dataset.bot.isEmpty()) {
      targetBots.append(dataset.bot);
    } else if (!dataset.bots.isEmpty()) {
      targetBots.append(dataset.bots.first());
    } else {
      // 没有 bot 元数据的数据集不能生成空 bot 查询：编排与传输层会拒绝空 bot，并让整页扇出报错。
      continue;
    }
    for (const QString &b : targetBots) {
      if (!grouped[b].contains(dataset.typeId)) grouped[b].append(dataset.typeId);
      if (!dataset.typeCode.isEmpty() && !groupedCodes[b].contains(dataset.typeCode))
        groupedCodes[b].append(dataset.typeCode);
    }
  }

  QVector<VdbResourceQuery> queries;
  for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
    if (it.value().isEmpty()) continue;
    VdbResourceQuery query;
    query.bot = it.key();
    query.typeIds = it.value();
    query.allowForeignTypeId = true;
    query.expectedTypeCodes = groupedCodes.value(it.key());
    query.packageId = m_selectedPackageId;
    query.projectId = projectId;
    query.source = source;
    query.bos = bos;
    query.resourceName = keyword;
    query.current = m_page;
    query.size = kVdbPageSize;
    queries.append(std::move(query));
  }
  emit filtersChanged(queries);
}

} // namespace paleo::vdb
