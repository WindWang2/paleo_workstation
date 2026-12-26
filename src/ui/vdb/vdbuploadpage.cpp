// 层：视图
#include "vdbuploadpage.h"
#include "../paleotheme.h"
#include "vdbdatasettree.h"
#include "vdbwidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace paleo::vdb {
namespace {

constexpr int kWideWidth = 720;

QWidget *findScrollViewport(const QWidget *page) {
  for (QWidget *p = page->parentWidget(); p; p = p->parentWidget())
    if (auto *area = qobject_cast<QScrollArea *>(p)) return area->viewport();
  return nullptr;
}

} // namespace

VdbUploadPage::VdbUploadPage(QWidget *parent) : QWidget(parent), m_confirm(vdbModalConfirm(this)) {
  setObjectName(QStringLiteral("vdbUploadPage"));
  m_rootGrid = new QGridLayout(this);
  m_rootGrid->setContentsMargins(0, 0, 0, 0);
  m_rootGrid->setSpacing(PaleoTheme::tokens().spacingSm);

  m_rootGrid->addWidget(buildHeader(), 0, 0);

  m_requestError = new QLabel(this);
  m_requestError->setObjectName(QStringLiteral("vdbUploadRequestError"));
  m_requestError->setWordWrap(true);
  m_requestError->hide();
  PaleoTheme::applyThemedStyleSheet(m_requestError, [] {
    return QStringLiteral("QLabel { color: %1; }").arg(PaleoTheme::tokens().errorText.name().toUpper());
  });
  m_rootGrid->addWidget(m_requestError, 1, 0);

  m_datasetColumn = buildDatasetColumn();
  m_list = buildList();
  m_splitter = new QSplitter(Qt::Vertical, this);
  m_splitter->setChildrenCollapsible(false);
  m_splitter->setHandleWidth(PaleoTheme::tokens().spacingXs);
  m_splitter->addWidget(m_datasetColumn);
  m_splitter->addWidget(m_list);
  m_splitter->setStretchFactor(0, 0);
  m_splitter->setStretchFactor(1, 1);
  m_rootGrid->addWidget(m_splitter, 2, 0);
  m_rootGrid->setRowStretch(2, 1);

  reflowHeader(true);
  reflowActions(true);
  updateDatasetTree();
  updateReceivers();
  updateActions();
}

QWidget *VdbUploadPage::buildHeader() {
  auto *box = new QWidget(this);
  box->setObjectName(QStringLiteral("vdbUploadHeader"));
  m_headerGrid = new QGridLayout(box);
  m_headerGrid->setContentsMargins(0, 0, 0, 0);
  m_headerGrid->setSpacing(PaleoTheme::tokens().spacingXs);

  m_headerSoftwareLbl = new QLabel(tr("接收软件"), box);
  m_receiverSoftware = new QComboBox(box);
  m_receiverSoftware->setObjectName(QStringLiteral("vdbReceiverSoftware"));
  m_receiverSoftware->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_receiverSoftware->setMinimumContentsLength(4);
  m_receiverSoftware->addItem(tr("常规回传（不直发）"), QString());

  m_headerReceiverLbl = new QLabel(tr("接收用户"), box);
  m_receiversButton = new QPushButton(tr("未选择"), box);
  m_receiversButton->setObjectName(QStringLiteral("vdbReceiversButton"));
  m_receiversButton->setAutoDefault(false);
  m_receiversButton->setDefault(false);
  m_receiversButton->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

  m_headerCrsLbl = new QLabel(tr("坐标系"), box);
  m_crsByCode = new QCheckBox(tr("按 Code 搜索"), box);
  m_crsByCode->setObjectName(QStringLiteral("vdbUploadCrsByCode"));
  m_crsKeyword = new QLineEdit(box);
  m_crsKeyword->setObjectName(QStringLiteral("vdbUploadCrsSearch"));
  m_crsKeyword->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_crsKeyword->setPlaceholderText(tr("坐标系名称或 Code 回车搜索"));
  m_crsCombo = new QComboBox(box);
  m_crsCombo->setObjectName(QStringLiteral("vdbUploadCrs"));
  m_crsCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_crsCombo->setMinimumContentsLength(4);

  m_add = new QPushButton(tr("从项目添加…"), box);
  m_add->setObjectName(QStringLiteral("vdbAddButton"));
  m_add->setAutoDefault(false);
  m_add->setDefault(false);
  m_batchEdit = new QPushButton(tr("批量编辑"), box);
  m_batchEdit->setObjectName(QStringLiteral("vdbBatchEditButton"));
  m_batchEdit->setAutoDefault(false);
  m_batchEdit->setDefault(false);

  connect(m_receiverSoftware, &QComboBox::currentIndexChanged, this, [this] {
    updateReceivers();
    updateActions();
    if (!m_loadingCatalog) emit receiverSoftwareChanged(receiverSoftware());
  });
  connect(m_receiversButton, &QPushButton::clicked, this, [this] {
    emit receiversRequested(m_receivers);
  });
  connect(m_crsKeyword, &QLineEdit::returnPressed, this, [this] {
    emit crsSearchRequested(m_crsByCode->isChecked(), m_crsKeyword->text().trimmed());
  });
  connect(m_add, &QPushButton::clicked, this, &VdbUploadPage::pickRequested);
  connect(m_batchEdit, &QPushButton::clicked, this, [this] {
    const auto rows = checkedRows();
    if (!rows.isEmpty()) emit batchEditRequested(rows);
  });

  return box;
}

void VdbUploadPage::reflowHeader(bool stacked) {
  if (!m_headerGrid) return;
  while (QLayoutItem *it = m_headerGrid->takeAt(0)) delete it;
  for (int c = 0; c < 10; ++c) m_headerGrid->setColumnStretch(c, 0);
  if (stacked) {
    m_headerGrid->addWidget(m_headerSoftwareLbl, 0, 0);
    m_headerGrid->addWidget(m_receiverSoftware, 0, 1);
    m_headerGrid->addWidget(m_headerReceiverLbl, 1, 0);
    m_headerGrid->addWidget(m_receiversButton, 1, 1);
    m_headerGrid->addWidget(m_headerCrsLbl, 2, 0);
    m_headerGrid->addWidget(m_crsCombo, 2, 1);
    m_headerGrid->addWidget(m_crsByCode, 3, 0);
    m_headerGrid->addWidget(m_crsKeyword, 3, 1);
    m_headerGrid->addWidget(m_add, 4, 0, 1, 2);
    m_headerGrid->addWidget(m_batchEdit, 5, 0, 1, 2);
    m_headerGrid->setColumnStretch(1, 1);
  } else {
    m_headerGrid->addWidget(m_headerSoftwareLbl, 0, 0);
    m_headerGrid->addWidget(m_receiverSoftware, 0, 1);
    m_headerGrid->addWidget(m_headerCrsLbl, 0, 2);
    m_headerGrid->addWidget(m_crsCombo, 0, 3, 1, 2);
    m_headerGrid->addWidget(m_add, 0, 5);
    m_headerGrid->addWidget(m_batchEdit, 0, 6);
    m_headerGrid->addWidget(m_headerReceiverLbl, 1, 0);
    m_headerGrid->addWidget(m_receiversButton, 1, 1);
    m_headerGrid->addWidget(m_crsByCode, 1, 3);
    m_headerGrid->addWidget(m_crsKeyword, 1, 4, 1, 3);
    m_headerGrid->setColumnStretch(1, 2);
    m_headerGrid->setColumnStretch(4, 3);
  }
}

QWidget *VdbUploadPage::buildDatasetColumn() {
  auto *col = new QWidget(this);
  col->setObjectName(QStringLiteral("vdbUploadDatasetColumn"));
  col->setMinimumWidth(196);
  auto *layout = new QVBoxLayout(col);
  const auto &tokens = PaleoTheme::tokens();
  layout->setContentsMargins(0, 0, tokens.spacingXs, 0);
  layout->setSpacing(tokens.spacingSm);

  auto *title = new QLabel(tr("数据集"), col);
  title->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().titlePt));
  layout->addWidget(title);

  m_datasets = new QTreeWidget(col);
  m_datasets->setObjectName(QStringLiteral("vdbUploadDatasets"));
  m_datasets->setHeaderHidden(true);
  m_datasets->setMinimumHeight(140);
  layout->addWidget(m_datasets, 1);

  connect(m_datasets, &QTreeWidget::itemChanged, this, &VdbUploadPage::onDatasetTreeItemChanged);
  return col;
}

void VdbUploadPage::setCatalog(const VdbCatalogSnapshot &snapshot) {
  m_loadingCatalog = true;
  m_directDeliveryError = snapshot.directDeliveryError;
  setUploadDatasets(snapshot.uploadDatasets);
  populateCrsCombo(snapshot.coordinateSystems);

  const QString previous = receiverSoftware();
  {
    const QSignalBlocker blocker(m_receiverSoftware);
    m_receiverSoftware->clear();
    m_receiverSoftware->addItem(tr("常规回传（不直发）"), QString());
    int defaultMatch = -1;
    const QString curSw = snapshot.currentSoftware.trimmed();
    for (const VdbChoice &sw : snapshot.relatedSoftware) {
      const QString id = !sw.id.isEmpty() ? sw.id : sw.code;
      const QString name = sw.name.isEmpty() ? id : sw.name;
      if (id.isEmpty()) continue;
      const QString label = sw.version.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, sw.version);
      m_receiverSoftware->addItem(label, id);
      if (defaultMatch < 0 && !curSw.isEmpty() &&
          (sw.code.compare(curSw, Qt::CaseInsensitive) == 0 ||
           sw.name.compare(curSw, Qt::CaseInsensitive) == 0 ||
           sw.id.compare(curSw, Qt::CaseInsensitive) == 0))
        defaultMatch = m_receiverSoftware->count() - 1;
    }
    const int idx = !previous.isEmpty() ? m_receiverSoftware->findData(previous) : defaultMatch;
    m_receiverSoftware->setCurrentIndex(idx >= 0 ? idx : 0);
  }
  m_loadingCatalog = false;
  updateReceivers();
  updateActions();
}

void VdbUploadPage::setUploadDatasets(const QVector<VdbDataset> &datasets) {
  showError({});
  m_uploadDatasets = datasets;
  m_datasetNames.clear();
  m_botsByCode.clear();
  m_authorized.clear();
  for (const VdbDataset &ds : datasets) {
    if (ds.typeCode.isEmpty()) continue;
    if (!m_datasetNames.contains(ds.typeCode))
      m_datasetNames.insert(ds.typeCode, vdbDatasetDisplayName(ds));
    if (!m_authorized.contains(ds.typeCode)) m_authorized.append(ds.typeCode);
    auto &bots = m_botsByCode[ds.typeCode];
    if (!ds.bot.isEmpty() && !bots.contains(ds.bot)) bots.append(ds.bot);
    for (const QString &b : ds.bots)
      if (!b.isEmpty() && !bots.contains(b)) bots.append(b);
  }
  updateDatasetTree();
  updateActions();
}

void VdbUploadPage::updateDatasetTree() {
  m_syncingTree = true;
  const QStringList wasChecked = checkedVdbDatasetCodes(m_datasets);
  populateVdbDatasetTree(m_datasets, m_uploadDatasets, false);
  const QSet<QString> checkedSet(wasChecked.cbegin(), wasChecked.cend());
  for (int i = 0; i < m_datasets->topLevelItemCount(); ++i) {
    auto *cat = m_datasets->topLevelItem(i);
    for (int j = 0; j < cat->childCount(); ++j) {
      auto *leaf = cat->child(j);
      const QString code = leaf->data(0, kDatasetCodeRole).toString();
      if (checkedSet.contains(code)) leaf->setCheckState(0, Qt::Checked);
    }
  }
  m_syncingTree = false;
}

void VdbUploadPage::setUploadable(const QVector<VdbUploadable> &uploadable, const QString &error) {
  m_uploadable = uploadable;
  m_uploadableError = error;
  updateActions();
}

void VdbUploadPage::setLocalUploadable(const VdbExchangeWorkflow::UploadPreparation &prep) {
  m_localPool = prep.items;
  const QStringList checkedCodes = checkedVdbDatasetCodes(m_datasets);
  for (const QString &code : checkedCodes) syncDatasetRows(code, true);
}

void VdbUploadPage::onDatasetTreeItemChanged(QTreeWidgetItem *item, int column) {
  if (m_syncingTree || !item || column != 0) return;
  const QString code = item->data(0, kDatasetCodeRole).toString();
  if (code.isEmpty()) return;
  syncDatasetRows(code, item->checkState(0) == Qt::Checked);
}

void VdbUploadPage::syncDatasetRows(const QString &typeCode, bool checked) {
  if (typeCode.isEmpty()) return;
  QVector<VdbUploadEntry> next = m_items;
  QVector<bool> nextChecked = m_checked;
  QStringList nextStatuses = m_runStatuses;
  QVector<int> nextOutcomes = m_runOutcomes;

  if (!checked) {
    for (int i = next.size() - 1; i >= 0; --i) {
      if (next.at(i).dataset == typeCode) {
        next.removeAt(i);
        if (i < nextChecked.size()) nextChecked.removeAt(i);
        if (i < nextStatuses.size()) nextStatuses.removeAt(i);
        if (i < nextOutcomes.size()) nextOutcomes.removeAt(i);
      }
    }
  } else {
    QSet<QString> existing;
    for (const auto &it : next)
      existing.insert(recordKey(it.wellId, it.dataset, it.versionId));
    const QString crs = selectedCrs();
    for (VdbUploadEntry entry : m_localPool) {
      if (entry.dataset != typeCode) continue;
      const QString key = recordKey(entry.wellId, entry.dataset, entry.versionId);
      if (existing.contains(key)) continue;
      existing.insert(key);
      if (entry.dataset == QLatin1String("VDB_1") && entry.crs.isEmpty() && !crs.isEmpty())
        entry.crs = crs;
      next.append(entry);
      nextChecked.append(true);
      nextStatuses.append(QString());
      nextOutcomes.append(-1);
    }
  }
  m_items = std::move(next);
  m_checked = std::move(nextChecked);
  m_runStatuses = std::move(nextStatuses);
  m_runOutcomes = std::move(nextOutcomes);
  rebuildRows();
  emit itemsChanged(m_items);
}

void VdbUploadPage::populateCrsCombo(const QVector<VdbCrs> &systems) {
  if (!m_crsCombo) return;
  m_crsSystems = systems;
  const QString previous = m_crsCombo->currentData().toString();
  const QSignalBlocker blocker(m_crsCombo);
  m_crsCombo->clear();
  if (m_hasGeoreference && !m_projectCrs.isEmpty())
    m_crsCombo->addItem(tr("工程坐标系 (%1)").arg(m_projectCrs), vdbNormalizeCrsCode(m_projectCrs));
  else
    m_crsCombo->addItem(tr("沿用数据来源坐标系"), QString());
  for (const VdbCrs &crs : systems) {
    const QString code = vdbNormalizeCrsCode(crs.code);
    if (!code.isEmpty() && m_crsCombo->findData(code) < 0)
      m_crsCombo->addItem(vdbFormatCrsChoice(crs), code);
  }
  if (!previous.isEmpty()) {
    const int idx = m_crsCombo->findData(previous);
    if (idx >= 0) m_crsCombo->setCurrentIndex(idx);
  }
}

void VdbUploadPage::setCoordinateSystems(const QVector<VdbCrs> &systems) {
  showError({});
  populateCrsCombo(systems);
}

void VdbUploadPage::showError(const QString &text) {
  if (!m_requestError) return;
  m_requestError->setText(text);
  m_requestError->setVisible(!text.isEmpty());
}

void VdbUploadPage::setReceivers(const QStringList &userNames) {
  setReceivers(userNames, userNames);
}

void VdbUploadPage::setReceivers(const QStringList &userNames, const QStringList &displayNames) {
  m_receivers = userNames;
  m_receiverDisplayNames = displayNames;
  updateReceivers();
  updateActions();
}

void VdbUploadPage::updateReceivers() {
  if (!m_receiversButton) return;
  if (m_directDeliveryError.has()) {
    m_receiversButton->setText(tr("直发名单不可用"));
    m_receiversButton->setToolTip(m_directDeliveryError.message);
    m_receiversButton->setEnabled(false);
    return;
  }
  m_receiversButton->setToolTip(QString());
  m_receiversButton->setEnabled(m_connected && !m_busy);
  if (m_receivers.isEmpty()) {
    m_receiversButton->setText(tr("未选择"));
  } else {
    const QStringList &labels = m_receiverDisplayNames.isEmpty() ? m_receivers : m_receiverDisplayNames;
    m_receiversButton->setText(labels.size() <= 2
                                   ? labels.join(QStringLiteral("、"))
                                   : tr("已选 %1 人").arg(labels.size()));
    m_receiversButton->setToolTip(labels.join(QStringLiteral("\n")));
  }
}

void VdbUploadPage::setConnected(bool connected) {
  m_connected = connected;
  updateReceivers();
  updateActions();
}

void VdbUploadPage::setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs) {
  m_projectOpen = open;
  m_hasGeoreference = hasGeoreference;
  m_projectCrs = projectCrs;
  populateCrsCombo(m_crsSystems);
  if (!open) {
    m_uploadable.clear();
    m_localPool.clear();
    m_uploadableError.clear();
    clearItems();
  }
  updateDatasetTree();
  updateActions();
}

void VdbUploadPage::setBusy(bool busy) {
  m_busy = busy;
  setProperty("vdbBusy", busy);
  if (m_progress) m_progress->setVisible(busy);
  if (m_cancel) {
    m_cancel->setEnabled(busy);
    m_cancel->setToolTip(busy ? tr("取消正在进行的上传") : tr("当前没有进行中的上传"));
  }
  updateReceivers();
  updateActions();
}

void VdbUploadPage::setConfirm(const VdbConfirm &confirm) { m_confirm = confirm; }

QString VdbUploadPage::receiverSoftware() const {
  return m_receiverSoftware ? m_receiverSoftware->currentData().toString() : QString();
}

QStringList VdbUploadPage::receivers() const { return m_receivers; }

QString VdbUploadPage::selectedCrs() const {
  return m_crsCombo ? m_crsCombo->currentData().toString() : QString();
}

QStringList VdbUploadPage::authorizedBotsFor(const QString &typeCode) const {
  return m_botsByCode.value(typeCode);
}

QString VdbUploadPage::recordKey(const QString &wellId, const QString &dataset, const QString &versionId) {
  return wellId + QLatin1Char('|') + dataset + QLatin1Char('|') + versionId;
}

bool VdbUploadPage::isStratification(const VdbUploadEntry &item) {
  return item.dataset == QLatin1String("VDB_3");
}

void VdbUploadPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  QWidget *host = findScrollViewport(this);
  if (host && host != m_scrollHost) {
    if (m_scrollHost) m_scrollHost->removeEventFilter(this);
    m_scrollHost = host;
    m_scrollHost->installEventFilter(this);
  }
  reflow();
}

void VdbUploadPage::hideEvent(QHideEvent *event) {
  QWidget::hideEvent(event);
  relayout(true);
}

void VdbUploadPage::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  reflow();
}

bool VdbUploadPage::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_scrollHost && event->type() == QEvent::Resize) reflow();
  return QWidget::eventFilter(watched, event);
}

void VdbUploadPage::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::ApplicationPaletteChange)
    recolorRequiredHeaders();
}

void VdbUploadPage::reflow() {
  const int w = vdbAvailableWidth(this, m_scrollHost);
  if (w <= 0) return;
  relayout(w < kWideWidth);
}

void VdbUploadPage::relayout(bool stacked) {
  if (m_stacked == stacked || !m_splitter) return;
  m_stacked = stacked;
  m_splitter->setOrientation(stacked ? Qt::Vertical : Qt::Horizontal);
  if (!stacked) {
    const int sw = qMax(900, m_splitter->width());
    m_splitter->setSizes({220, sw - 220});
  }
  reflowHeader(stacked);
  reflowActions(stacked);
  if (m_headerGrid) { m_headerGrid->invalidate(); m_headerGrid->activate(); }
  if (m_actionGrid) { m_actionGrid->invalidate(); m_actionGrid->activate(); }
  if (m_list && m_list->layout()) { m_list->layout()->invalidate(); m_list->layout()->activate(); }
  if (m_splitter) m_splitter->updateGeometry();
  if (m_rootGrid) { m_rootGrid->invalidate(); m_rootGrid->activate(); }
  updateGeometry();
}

} // namespace paleo::vdb
