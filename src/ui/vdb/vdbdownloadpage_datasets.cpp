// 层：视图
#include "vdbdownloadpage.h"
#include "../paleotheme.h"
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
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *title = new QLabel(tr("数据集导航树"), pane);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);

  m_datasets = new QTreeWidget(pane);
  m_datasets->setObjectName(QStringLiteral("vdbDatasetTree"));
  m_datasets->setHeaderHidden(true);
  m_datasets->setMinimumHeight(60);
  layout->addWidget(m_datasets, 1);

  connect(m_datasets, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *, int) {
    refreshBotCombo();
    requery();
  });

  return pane;
}

QWidget *VdbDownloadPage::buildFiltersBar() {
  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("vdbDownloadFilters"));
  auto *layout = new QVBoxLayout(bar);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(PaleoTheme::tokens().spacingXs);

  m_crsLayout = new QGridLayout;
  m_crsLayout->setContentsMargins(0, 0, 0, 0);
  m_crsLayout->setSpacing(PaleoTheme::tokens().spacingXs);
  m_crsTitle = new QLabel(tr("选择坐标系"), bar);
  m_crsByCode = new QCheckBox(tr("按Code搜索"), bar);
  m_crsByCode->setObjectName(QStringLiteral("vdbCrsByCode"));
  m_crsKeyword = new QLineEdit(bar);
  m_crsKeyword->setObjectName(QStringLiteral("vdbCrsSearch"));
  m_crsKeyword->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_crsKeyword->setPlaceholderText(tr("输入名称或 EPSG Code 回车搜索"));
  m_targetCrs = new QComboBox(bar);
  m_targetCrs->setObjectName(QStringLiteral("vdbTargetCrs"));
  m_targetCrs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_targetCrs->setMinimumContentsLength(4);

  m_crsLayout->addWidget(m_crsTitle, 0, 0);
  m_crsLayout->addWidget(m_crsByCode, 0, 1);
  m_crsLayout->addWidget(m_crsKeyword, 1, 0);
  m_crsLayout->addWidget(m_targetCrs, 1, 1);
  m_crsLayout->setColumnStretch(0, 1);
  m_crsLayout->setColumnStretch(1, 1);
  layout->addLayout(m_crsLayout);

  m_queryGrid = new QGridLayout;
  m_queryGrid->setContentsMargins(0, 0, 0, 0);
  m_queryGrid->setSpacing(PaleoTheme::tokens().spacingXs);

  m_botCombo = new QComboBox(bar);
  m_botCombo->setObjectName(QStringLiteral("vdbBotFilter"));
  m_botCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_botCombo->setMinimumContentsLength(4);
  m_projectCombo = new QComboBox(bar);
  m_projectCombo->setObjectName(QStringLiteral("vdbProjectFilter"));
  m_projectCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_projectCombo->setMinimumContentsLength(4);
  m_objectCombo = new VdbCheckableComboBox(bar);
  m_objectCombo->setObjectName(QStringLiteral("vdbObjectFilter"));
  m_objectCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_objectCombo->setMinimumContentsLength(4);
  m_search = new QLineEdit(bar);
  m_search->setObjectName(QStringLiteral("vdbSearch"));
  m_search->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_search->setPlaceholderText(tr("数据名称关键字"));
  m_searchButton = new QPushButton(tr("搜索"), bar);
  m_searchButton->setObjectName(QStringLiteral("vdbSearchButton"));
  m_requeryTimer = new QTimer(this);
  m_requeryTimer->setObjectName(QStringLiteral("vdbFilterDebounce"));
  m_requeryTimer->setSingleShot(true);
  m_requeryTimer->setInterval(300);
  connect(m_requeryTimer, &QTimer::timeout, this, &VdbDownloadPage::emitResourceQueries);

  m_queryGrid->addWidget(new QLabel(tr("对象类型"), bar), 0, 0);
  m_queryGrid->addWidget(m_botCombo, 0, 1);
  m_queryGrid->addWidget(new QLabel(tr("项目"), bar), 1, 0);
  m_queryGrid->addWidget(m_projectCombo, 1, 1);
  m_queryGrid->addWidget(new QLabel(tr("对象名称"), bar), 2, 0);
  m_queryGrid->addWidget(m_objectCombo, 2, 1);
  m_queryGrid->addWidget(new QLabel(tr("名称"), bar), 3, 0);
  auto *kwRow = new QHBoxLayout;
  kwRow->setContentsMargins(0, 0, 0, 0);
  kwRow->setSpacing(PaleoTheme::tokens().spacingXs);
  kwRow->addWidget(m_search, 1);
  kwRow->addWidget(m_searchButton);
  m_queryGrid->addLayout(kwRow, 3, 1);
  m_queryGrid->setColumnStretch(1, 1);
  layout->addLayout(m_queryGrid);

  connect(m_crsKeyword, &QLineEdit::returnPressed, this, [this] {
    emit crsSearchRequested(m_crsByCode->isChecked(), m_crsKeyword->text().trimmed());
  });
  connect(m_targetCrs, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (!m_populatingCrs && !m_loadingCatalog)
      m_targetCrsChosen = !(m_hasGeoreference && !m_projectCrs.isEmpty() && index == 1);
  });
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

void VdbDownloadPage::populateDatasetsTree(const QVector<VdbDataset> &datasets, bool defaultChecked) {
  static const QSet<QString> kSupportedDownloadCodes{QStringLiteral("VDB_1"), QStringLiteral("VDB_3"),
                                                   QStringLiteral("VDB_4"), QStringLiteral("VDB_5"),
                                                   QStringLiteral("VDB_16")};
  m_datasetCatalog = datasets;
  populateVdbDatasetTree(m_datasets, datasets, defaultChecked, kSupportedDownloadCodes);
  refreshBotCombo();
}

void VdbDownloadPage::setDatasets(const QVector<VdbDataset> &datasets) {
  const bool hasLast = !m_loadingCatalog;
  populateDatasetsTree(datasets.isEmpty() ? m_allCatalogDatasets : datasets, true);
  if (hasLast) requery(true);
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

void VdbDownloadPage::populateCrsCombo(const QVector<VdbCrs> &systems) {
  if (!m_targetCrs) return;
  m_populatingCrs = true;
  m_crsSystems = systems;
  const QString previous = m_targetCrs->currentData().toString();
  const QSignalBlocker blocker(m_targetCrs);
  m_targetCrs->clear();
  m_targetCrs->addItem(tr("沿用来源"), QString());
  if (m_hasGeoreference && !m_projectCrs.isEmpty())
    m_targetCrs->addItem(tr("工程坐标系 (%1)").arg(m_projectCrs), vdbNormalizeCrsCode(m_projectCrs));
  for (const VdbCrs &crs : systems) {
    const QString code = vdbNormalizeCrsCode(crs.code);
    if (!code.isEmpty() && m_targetCrs->findData(code) < 0)
      m_targetCrs->addItem(vdbFormatCrsChoice(crs), code);
  }
  if (!m_targetCrsChosen && m_hasGeoreference && !m_projectCrs.isEmpty() && m_targetCrs->count() > 1) {
    m_targetCrs->setCurrentIndex(1);
  } else if (!previous.isEmpty()) {
    const int idx = m_targetCrs->findData(previous);
    if (idx >= 0) m_targetCrs->setCurrentIndex(idx);
  }
  m_populatingCrs = false;
}

void VdbDownloadPage::setCoordinateSystems(const QVector<VdbCrs> &systems) {
  populateCrsCombo(systems);
}

void VdbDownloadPage::setCatalog(const VdbCatalogSnapshot &snapshot) {
  m_loadingCatalog = true;
  m_allCatalogDatasets = snapshot.datasets;
  m_permissionDenied = snapshot.datasets.isEmpty();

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
  populateCrsCombo(snapshot.coordinateSystems);

  if (!snapshot.packages.isEmpty()) {
    if (!snapshot.lastSelection.package.isEmpty()) m_selectedPackageId = snapshot.lastSelection.package;
    setPackages(snapshot.packages, snapshot.packagesTotal, 1, kVdbPageSize, false);
  } else {
    setPackages({}, 0, 1, kVdbPageSize, false);
  }

  populateDatasetsTree(snapshot.datasets, true);
  restoreChoice(m_source, snapshot.lastSelection.source);
  if (!snapshot.lastSelection.targetCrs.isEmpty()) {
    restoreChoice(m_targetCrs, vdbNormalizeCrsCode(snapshot.lastSelection.targetCrs));
    m_targetCrsChosen = m_targetCrs->currentIndex() > 0;
  }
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
    }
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
  const QStringList bos = (m_objectCombo && !m_objectCombo->allSelected()) ? m_objectCombo->selectedValues() : QStringList{};

  QMap<QString, QStringList> grouped;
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
      targetBots.append(QString());
    }
    for (const QString &b : targetBots) {
      if (!grouped[b].contains(dataset.typeId)) grouped[b].append(dataset.typeId);
    }
  }

  QVector<VdbResourceQuery> queries;
  for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
    if (it.value().isEmpty()) continue;
    VdbResourceQuery query;
    query.bot = it.key();
    query.typeIds = it.value();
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
