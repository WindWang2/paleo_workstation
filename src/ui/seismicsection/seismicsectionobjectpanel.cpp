// 层：视图
#include "ui/seismicsection/seismicsectionobjectpanel.h"
#include "ui/seismicsection/seismicsectionobjectdialogs.h"
#include "ui/notifications/paleonotify.h"
#include "ui/paleotheme_tokens.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace paleo::seismicobj {

namespace {

void configureReadOnlyTable(QTableWidget *table) {
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setAlternatingRowColors(true);
  table->verticalHeader()->setVisible(false);
  table->horizontalHeader()->setStretchLastSection(true);
}

QString emptySectionHint() {
  return SeismicSectionObjectPanel::tr("尚未建立剖面。请使用「捕获当前剖面」或「新建」。");
}

QString sectionSyncReadyHint() {
  return SeismicSectionObjectPanel::tr("剖面 ⇄ 平面联动就绪（悬停或点击即可同步定位）");
}

QToolButton *makeActionBtn(const QString &text, const QString &objectName,
                           QWidget *parent, bool checkable = false) {
  auto *btn = new QToolButton(parent);
  btn->setObjectName(objectName);
  btn->setText(text);
  btn->setCheckable(checkable);
  btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
  return btn;
}

} // namespace

SeismicSectionObjectPanel::SeismicSectionObjectPanel(SeismicSectionObjectController *controller,
                                                     QWidget *parent)
    : QWidget(parent), m_ctl(controller) {
  setObjectName(QStringLiteral("seismicSectionObjectPanel"));
  buildUi();

  if (m_ctl) {
    connect(m_ctl, &SeismicSectionObjectController::collectionChanged,
            this, &SeismicSectionObjectPanel::refreshAll);
    connect(m_ctl, &SeismicSectionObjectController::activeSectionChanged,
            this, [this] {
              refreshSectionTable();
              refreshDetailTabs();
            });
    connect(m_ctl, &SeismicSectionObjectController::sectionUpdated,
            this, &SeismicSectionObjectPanel::refreshAll);
    connect(m_ctl, &SeismicSectionObjectController::activeMarkerChanged,
            this, [this](const QString &, const QString &) {
              refreshMarkersTable(m_ctl->activeSection());
            });
    connect(m_ctl, &SeismicSectionObjectController::mapCursorPositionChanged,
            this, [this](bool visible, double x, double y, const QString &crs) {
              if (!visible) {
                const bool empty = !m_ctl || m_ctl->collection().sections.isEmpty();
                setMapSyncStatus(empty ? emptySectionHint() : sectionSyncReadyHint());
              } else {
                setMapSyncStatus(tr("剖面光标 → 平面 (%1, %2) %3")
                                     .arg(QString::number(x, 'f', 1),
                                          QString::number(y, 'f', 1), crs));
              }
            });
    connect(m_ctl, &SeismicSectionObjectController::sectionPositionFocused,
            this, [this](const QString &, double frac, double distM, const QString &markerId) {
              const QString tag = markerId.isEmpty() ? tr("测线位置") : tr("标注点 %1").arg(markerId);
              setMapSyncStatus(tr("已双向定位：%1 · 位置 %2% · 累计 %3 m")
                                   .arg(tag,
                                        QString::number(frac * 100.0, 'f', 1),
                                        QString::number(distM, 'f', 1)));
            });
  }
  refreshAll();
}

void SeismicSectionObjectPanel::buildUi() {
  const auto &tok = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(tok.spacingSm, tok.spacingSm, tok.spacingSm, tok.spacingSm);
  root->setSpacing(tok.spacingXs);

  setupObjectToolbar(root);

  auto *splitter = new QSplitter(Qt::Vertical, this);
  splitter->setChildrenCollapsible(false);

  m_sectionTable = new QTableWidget(0, 5, splitter);
  m_sectionTable->setObjectName(QStringLiteral("sectionObjectTable"));
  m_sectionTable->setHorizontalHeaderLabels({tr("名称"), tr("类型"), tr("线长(m)"), tr("地层"), tr("点位")});
  configureReadOnlyTable(m_sectionTable);
  connect(m_sectionTable, &QTableWidget::itemSelectionChanged, this, [this] {
    if (m_syncing || !m_ctl) return;
    const QString id = selectedSectionId();
    if (!id.isEmpty()) m_ctl->setActiveSection(id);
  });
  connect(m_sectionTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
    if (!m_ctl || row < 0) return;
    auto *item = m_sectionTable->item(row, 0);
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    if (id.isEmpty()) return;
    m_ctl->activateSectionView(id);
    emit mapFocusSectionRequested(id);
  });
  splitter->addWidget(m_sectionTable);

  m_tabs = new QTabWidget(splitter);
  m_tabs->setObjectName(QStringLiteral("sectionObjectDetailTabs"));
  setupMetaTab();
  setupStrataTab();
  setupMarkersTab();
  splitter->addWidget(m_tabs);
  splitter->setStretchFactor(0, 2);
  splitter->setStretchFactor(1, 3);
  root->addWidget(splitter, 1);

  m_lblSyncStatus = new QLabel(sectionSyncReadyHint(), this);
  m_lblSyncStatus->setObjectName(QStringLiteral("sectionObjectSyncLabel"));
  m_lblSyncStatus->setWordWrap(true);
  root->addWidget(m_lblSyncStatus);
}

void SeismicSectionObjectPanel::setupObjectToolbar(QLayout *parentLayout) {
  const auto &tok = PaleoTheme::tokens();
  auto *row1 = new QHBoxLayout();
  row1->setSpacing(tok.spacingXs);

  m_btnCapture = makeActionBtn(tr("捕获当前剖面"), QStringLiteral("btnCaptureSection"), this);
  m_btnNew = makeActionBtn(tr("新建"), QStringLiteral("btnNewSectionObj"), this);
  m_btnEdit = makeActionBtn(tr("编辑"), QStringLiteral("btnEditSectionObj"), this);
  m_btnOpenSection = makeActionBtn(tr("打开剖面"), QStringLiteral("btnOpenSectionObj"), this);
  m_btnFocusMap = makeActionBtn(tr("定位平面"), QStringLiteral("btnFocusSectionMap"), this);
  m_btnOverlayToggle = makeActionBtn(tr("地图叠加"), QStringLiteral("btnToggleSectionOverlay"), this, true);
  m_btnOverlayToggle->setChecked(true);
  m_btnDelete = makeActionBtn(tr("删除"), QStringLiteral("btnDeleteSectionObj"), this);

  row1->addWidget(m_btnCapture);
  row1->addWidget(m_btnNew);
  row1->addWidget(m_btnEdit);
  row1->addWidget(m_btnOpenSection);
  row1->addWidget(m_btnFocusMap);
  row1->addWidget(m_btnOverlayToggle);
  row1->addWidget(m_btnDelete);
  row1->addStretch();

  auto *vbox = qobject_cast<QVBoxLayout *>(parentLayout);
  if (vbox) vbox->addLayout(row1);

  connect(m_btnCapture, &QToolButton::clicked, this, &SeismicSectionObjectPanel::captureCurrentSectionRequested);
  connect(m_btnNew, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onCreateSection);
  connect(m_btnEdit, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onEditSection);
  connect(m_btnDelete, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onDeleteSection);
  connect(m_btnOpenSection, &QToolButton::clicked, this, [this] {
    const QString id = selectedSectionId();
    if (m_ctl && !id.isEmpty()) m_ctl->activateSectionView(id);
  });
  connect(m_btnFocusMap, &QToolButton::clicked, this, [this] {
    const QString id = selectedSectionId();
    if (!id.isEmpty()) emit mapFocusSectionRequested(id);
  });
  connect(m_btnOverlayToggle, &QToolButton::toggled, this, &SeismicSectionObjectPanel::mapOverlayVisibleToggled);
}

void SeismicSectionObjectPanel::setupMetaTab() {
  const auto &tok = PaleoTheme::tokens();
  auto *tab = new QWidget(m_tabs);
  auto *lay = new QVBoxLayout(tab);
  lay->setContentsMargins(tok.spacingXs, tok.spacingXs, tok.spacingXs, tok.spacingXs);
  lay->setSpacing(tok.spacingXs);

  m_metaTable = new QTableWidget(0, 2, tab);
  m_metaTable->setObjectName(QStringLiteral("sectionMetaTable"));
  m_metaTable->setHorizontalHeaderLabels({tr("属性项"), tr("值")});
  configureReadOnlyTable(m_metaTable);
  lay->addWidget(m_metaTable);

  m_tabs->addTab(tab, tr("剖面与平面信息"));
}

void SeismicSectionObjectPanel::setupStrataTab() {
  const auto &tok = PaleoTheme::tokens();
  auto *tab = new QWidget(m_tabs);
  auto *lay = new QVBoxLayout(tab);
  lay->setContentsMargins(tok.spacingXs, tok.spacingXs, tok.spacingXs, tok.spacingXs);
  lay->setSpacing(tok.spacingXs);

  auto *bar = new QHBoxLayout();
  bar->setSpacing(tok.spacingXs);
  m_btnAddStratum = makeActionBtn(tr("新增地层"), QStringLiteral("btnAddStratum"), tab);
  m_btnEditStratum = makeActionBtn(tr("编辑"), QStringLiteral("btnEditStratum"), tab);
  m_btnDelStratum = makeActionBtn(tr("删除"), QStringLiteral("btnDelStratum"), tab);
  bar->addWidget(m_btnAddStratum);
  bar->addWidget(m_btnEditStratum);
  bar->addWidget(m_btnDelStratum);
  bar->addStretch();
  lay->addLayout(bar);

  m_strataTable = new QTableWidget(0, 5, tab);
  m_strataTable->setObjectName(QStringLiteral("sectionStrataTable"));
  m_strataTable->setHorizontalHeaderLabels({tr("地层名"), tr("顶/底界面"), tr("岩性"), tr("沉积相"), tr("TWT/厚度")});
  configureReadOnlyTable(m_strataTable);
  connect(m_strataTable, &QTableWidget::cellDoubleClicked, this, [this](int, int) { onEditStratum(); });
  lay->addWidget(m_strataTable);

  connect(m_btnAddStratum, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onAddStratum);
  connect(m_btnEditStratum, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onEditStratum);
  connect(m_btnDelStratum, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onRemoveStratum);

  m_tabs->addTab(tab, tr("地层属性"));
}

void SeismicSectionObjectPanel::setupMarkersTab() {
  const auto &tok = PaleoTheme::tokens();
  auto *tab = new QWidget(m_tabs);
  auto *lay = new QVBoxLayout(tab);
  lay->setContentsMargins(tok.spacingXs, tok.spacingXs, tok.spacingXs, tok.spacingXs);
  lay->setSpacing(tok.spacingXs);

  auto *bar = new QHBoxLayout();
  bar->setSpacing(tok.spacingXs);
  m_btnPickPointMode = makeActionBtn(tr("剖面拾取标注"), QStringLiteral("btnPickPointMode"), tab, true);
  m_btnAddMarker = makeActionBtn(tr("新增点位"), QStringLiteral("btnAddMarker"), tab);
  m_btnEditMarker = makeActionBtn(tr("编辑"), QStringLiteral("btnEditMarker"), tab);
  m_btnLocateMarker = makeActionBtn(tr("联动定位"), QStringLiteral("btnLocateMarker"), tab);
  m_btnDelMarker = makeActionBtn(tr("删除"), QStringLiteral("btnDelMarker"), tab);
  bar->addWidget(m_btnPickPointMode);
  bar->addWidget(m_btnAddMarker);
  bar->addWidget(m_btnEditMarker);
  bar->addWidget(m_btnLocateMarker);
  bar->addWidget(m_btnDelMarker);
  bar->addStretch();
  lay->addLayout(bar);

  m_markersTable = new QTableWidget(0, 6, tab);
  m_markersTable->setObjectName(QStringLiteral("sectionMarkersTable"));
  m_markersTable->setHorizontalHeaderLabels({tr("点位名称"), tr("类别"), tr("位置%"), tr("TWT(ms)"), tr("平面(X,Y)"), tr("地层")});
  configureReadOnlyTable(m_markersTable);
  connect(m_markersTable, &QTableWidget::itemSelectionChanged, this, [this] {
    if (m_syncing || !m_ctl) return;
    const QString markerId = selectedMarkerId();
    if (!markerId.isEmpty() && !m_ctl->activeSectionId().isEmpty())
      m_ctl->selectMarker(m_ctl->activeSectionId(), markerId);
  });
  connect(m_markersTable, &QTableWidget::cellDoubleClicked, this, [this](int, int) { onLocateMarker(); });
  lay->addWidget(m_markersTable);

  connect(m_btnPickPointMode, &QToolButton::toggled, this, &SeismicSectionObjectPanel::pointPickModeToggled);
  connect(m_btnAddMarker, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onAddMarker);
  connect(m_btnEditMarker, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onEditMarker);
  connect(m_btnLocateMarker, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onLocateMarker);
  connect(m_btnDelMarker, &QToolButton::clicked, this, &SeismicSectionObjectPanel::onRemoveMarker);

  m_tabs->addTab(tab, tr("点位标注"));
}

void SeismicSectionObjectPanel::refreshAll() {
  refreshSectionTable();
  refreshDetailTabs();
  updateWriteButtons();
}

void SeismicSectionObjectPanel::refreshSectionTable() {
  m_syncing = true;
  m_sectionTable->clearSpans();
  m_sectionTable->setRowCount(0);
  const auto showEmpty = [this] {
    auto *hint = new QTableWidgetItem(emptySectionHint());
    hint->setFlags(Qt::ItemIsEnabled);
    hint->setToolTip(hint->text());
    m_sectionTable->insertRow(0);
    m_sectionTable->setItem(0, 0, hint);
    m_sectionTable->setSpan(0, 0, 1, m_sectionTable->columnCount());
    if (!m_lblSyncStatus) return;
    const QString cur = m_lblSyncStatus->text();
    if (cur.isEmpty() || cur == sectionSyncReadyHint())
      m_lblSyncStatus->setText(emptySectionHint());
  };
  if (!m_ctl) {
    showEmpty();
    m_syncing = false;
    return;
  }
  const auto &list = m_ctl->collection().sections;
  if (list.isEmpty()) {
    showEmpty();
    m_syncing = false;
    return;
  }
  const QString activeId = m_ctl->activeSectionId();
  int activeRow = -1;
  for (int i = 0; i < list.size(); ++i) {
    const auto &sec = list[i];
    m_sectionTable->insertRow(i);
    auto *nameItem = new QTableWidgetItem(sec.name);
    nameItem->setData(Qt::UserRole, sec.id);
    m_sectionTable->setItem(i, 0, nameItem);
    m_sectionTable->setItem(i, 1, new QTableWidgetItem(sectionKindDisplayName(sec.profile.kind)));
    m_sectionTable->setItem(i, 2, new QTableWidgetItem(QString::number(sec.planar.totalLengthM, 'f', 1)));
    m_sectionTable->setItem(i, 3, new QTableWidgetItem(QString::number(sec.strata.size())));
    m_sectionTable->setItem(i, 4, new QTableWidgetItem(QString::number(sec.markers.size())));
    if (sec.id == activeId) activeRow = i;
  }
  if (activeRow >= 0) m_sectionTable->selectRow(activeRow);
  if (m_lblSyncStatus && m_lblSyncStatus->text() == emptySectionHint())
    m_lblSyncStatus->setText(sectionSyncReadyHint());
  m_syncing = false;
}

void SeismicSectionObjectPanel::refreshDetailTabs() {
  const SeismicSectionObject *sec = m_ctl ? m_ctl->activeSection() : nullptr;
  refreshMetaSummary(sec);
  refreshStrataTable(sec);
  refreshMarkersTable(sec);
}

void SeismicSectionObjectPanel::refreshMetaSummary(const SeismicSectionObject *sec) {
  m_metaTable->setRowCount(0);
  if (!sec) return;
  const QList<QPair<QString, QString>> rows = {
      {tr("对象 ID"), sec->id},
      {tr("剖面名称"), sec->name},
      {tr("剖面类型"), sectionKindDisplayName(sec->profile.kind)},
      {tr("线号 / 切片"), QString::number(sec->profile.lineIndex)},
      {tr("地震道 × 样点"), QStringLiteral("%1 × %2").arg(sec->profile.traceCount).arg(sec->profile.sampleCount)},
      {tr("时间窗 (TWT)"), QStringLiteral("%1 – %2 ms (Δ%3 ms)")
                               .arg(QString::number(sec->profile.startTimeMs, 'f', 1),
                                    QString::number(sec->profile.endTimeMs, 'f', 1),
                                    QString::number(sec->profile.sampleIntervalMs, 'f', 2))},
      {tr("源地震体"), sec->profile.sourceVolumePath},
      {tr("关联井位"), sec->profile.wellIds.join(QStringLiteral(", "))},
      {tr("平面坐标系"), sec->planar.crs.isEmpty() ? tr("工程局部坐标系") : sec->planar.crs},
      {tr("测线长度 / 方位角"), QStringLiteral("%1 m · %2°")
                                    .arg(QString::number(sec->planar.totalLengthM, 'f', 1),
                                         QString::number(sec->planar.azimuthDeg, 'f', 1))},
      {tr("平面顶点数"), QString::number(sec->planar.polyline.size())},
      {tr("说明备注"), sec->description},
  };
  for (int i = 0; i < rows.size(); ++i) {
    m_metaTable->insertRow(i);
    m_metaTable->setItem(i, 0, new QTableWidgetItem(rows[i].first));
    m_metaTable->setItem(i, 1, new QTableWidgetItem(rows[i].second));
  }
}

void SeismicSectionObjectPanel::refreshStrataTable(const SeismicSectionObject *sec) {
  m_strataTable->setRowCount(0);
  if (!sec) return;
  for (int i = 0; i < sec->strata.size(); ++i) {
    const auto &st = sec->strata[i];
    m_strataTable->insertRow(i);
    auto *nameItem = new QTableWidgetItem(st.name);
    nameItem->setData(Qt::UserRole, st.id);
    m_strataTable->setItem(i, 0, nameItem);
    m_strataTable->setItem(i, 1, new QTableWidgetItem(QStringLiteral("%1 / %2").arg(st.topHorizonName, st.bottomHorizonName)));
    m_strataTable->setItem(i, 2, new QTableWidgetItem(st.lithology));
    m_strataTable->setItem(i, 3, new QTableWidgetItem(st.facies));
    m_strataTable->setItem(i, 4, new QTableWidgetItem(QStringLiteral("%1 ms / %2 m")
                                                          .arg(QString::number(st.avgTwtMs, 'f', 1),
                                                               QString::number(st.thicknessM, 'f', 1))));
  }
}

void SeismicSectionObjectPanel::refreshMarkersTable(const SeismicSectionObject *sec) {
  m_syncing = true;
  m_markersTable->setRowCount(0);
  if (!sec || !m_ctl) {
    m_syncing = false;
    return;
  }
  const QString activeMarker = m_ctl->activeMarkerId();
  int activeRow = -1;
  for (int i = 0; i < sec->markers.size(); ++i) {
    const auto &m = sec->markers[i];
    m_markersTable->insertRow(i);
    auto *nameItem = new QTableWidgetItem(m.name);
    nameItem->setData(Qt::UserRole, m.id);
    m_markersTable->setItem(i, 0, nameItem);
    m_markersTable->setItem(i, 1, new QTableWidgetItem(m.category));
    m_markersTable->setItem(i, 2, new QTableWidgetItem(QString::number(m.traceFrac * 100.0, 'f', 1)));
    m_markersTable->setItem(i, 3, new QTableWidgetItem(QString::number(m.twtMs, 'f', 1)));
    const QString xy = (std::isfinite(m.mapX) && std::isfinite(m.mapY))
                           ? QStringLiteral("%1, %2").arg(QString::number(m.mapX, 'f', 1),
                                                          QString::number(m.mapY, 'f', 1))
                           : QString();
    m_markersTable->setItem(i, 4, new QTableWidgetItem(xy));
    QString stratTxt = m.stratumName;
    if (m.strat.mode != StratBindingMode::Unbound) {
      if (stratTxt.isEmpty() && !m.strat.unitId.isEmpty()) stratTxt = m.strat.unitId;
      if (stratTxt.isEmpty() && (!m.strat.topHorizonName.isEmpty() || !m.strat.bottomHorizonName.isEmpty()))
        stratTxt = QStringLiteral("%1–%2").arg(m.strat.topHorizonName, m.strat.bottomHorizonName);
      if (m.strat.stale)
        stratTxt = stratTxt.isEmpty() ? tr("待复核") : (stratTxt + tr(" · 待复核"));
    } else if (stratTxt.isEmpty()) {
      stratTxt = tr("未绑定");
    }
    m_markersTable->setItem(i, 5, new QTableWidgetItem(stratTxt));
    if (m.id == activeMarker) activeRow = i;
  }
  if (activeRow >= 0) m_markersTable->selectRow(activeRow);
  m_syncing = false;
}

void SeismicSectionObjectPanel::setPointPickModeActive(bool active) {
  if (m_btnPickPointMode) m_btnPickPointMode->setChecked(active);
}

bool SeismicSectionObjectPanel::isPointPickModeActive() const {
  return m_btnPickPointMode && m_btnPickPointMode->isChecked();
}

void SeismicSectionObjectPanel::setReadOnly(bool readOnly) {
  m_readOnly = readOnly;
  updateWriteButtons();
}

void SeismicSectionObjectPanel::setMapSyncStatus(const QString &text) {
  if (m_lblSyncStatus) m_lblSyncStatus->setText(text);
}

void SeismicSectionObjectPanel::updateWriteButtons() {
  const bool hasActive = m_ctl && m_ctl->activeSection() != nullptr;
  const QString roReason = tr("只读工程模式下禁止修改");
  const QString noSection = tr("未选择剖面");
  const auto tuneWrite = [&](QToolButton *btn, bool needActive, const QString &usage) {
    if (!btn) return;
    const bool on = !m_readOnly && (!needActive || hasActive);
    btn->setEnabled(on);
    btn->setToolTip(on ? usage : (m_readOnly ? roReason : noSection));
  };
  tuneWrite(m_btnCapture, false, tr("把当前剖面捕获为剖面对象"));
  tuneWrite(m_btnNew, false, tr("新建剖面对象"));
  tuneWrite(m_btnEdit, true, tr("编辑所选剖面"));
  tuneWrite(m_btnDelete, true, tr("删除所选剖面对象"));
  tuneWrite(m_btnAddStratum, true, tr("为当前剖面新增地层"));
  tuneWrite(m_btnEditStratum, true, tr("编辑所选地层"));
  tuneWrite(m_btnDelStratum, true, tr("删除所选地层"));
  tuneWrite(m_btnPickPointMode, true, tr("在剖面上拾取点位标注"));
  tuneWrite(m_btnAddMarker, true, tr("新增点位标注"));
  tuneWrite(m_btnEditMarker, true, tr("编辑所选点位"));
  tuneWrite(m_btnDelMarker, true, tr("删除所选点位"));
  const auto tuneView = [&](QToolButton *btn, const QString &usage) {
    if (!btn) return;
    btn->setEnabled(hasActive);
    btn->setToolTip(hasActive ? usage : noSection);
  };
  tuneView(m_btnOpenSection, tr("打开所选剖面"));
  tuneView(m_btnFocusMap, tr("在平面图定位所选剖面"));
  tuneView(m_btnLocateMarker, tr("联动定位所选点位"));
}

QString SeismicSectionObjectPanel::selectedSectionId() const {
  const int row = m_sectionTable ? m_sectionTable->currentRow() : -1;
  if (row < 0) return {};
  auto *item = m_sectionTable->item(row, 0);
  return item ? item->data(Qt::UserRole).toString() : QString();
}

QString SeismicSectionObjectPanel::selectedMarkerId() const {
  const int row = m_markersTable ? m_markersTable->currentRow() : -1;
  if (row < 0) return {};
  auto *item = m_markersTable->item(row, 0);
  return item ? item->data(Qt::UserRole).toString() : QString();
}

int SeismicSectionObjectPanel::sectionRowCount() const {
  if (!m_sectionTable) return 0;
  const int n = m_sectionTable->rowCount();
  if (n == 1) {
    const auto *item = m_sectionTable->item(0, 0);
    if (item && !(item->flags() & Qt::ItemIsSelectable)) return 0;
  }
  return n;
}

int SeismicSectionObjectPanel::stratumRowCount() const {
  return m_strataTable ? m_strataTable->rowCount() : 0;
}

int SeismicSectionObjectPanel::markerRowCount() const {
  return m_markersTable ? m_markersTable->rowCount() : 0;
}

void SeismicSectionObjectPanel::onCreateSection() {
  if (!m_ctl) return;
  SectionPlanarEditDialog dlg({}, this);
  if (dlg.exec() != QDialog::Accepted) return;
  if (const auto res = m_ctl->createSection(dlg.result()); !res)
    PaleoNotify::warning(this, tr("创建剖面对象失败"), res.message());
}

void SeismicSectionObjectPanel::onEditSection() {
  if (!m_ctl || !m_ctl->activeSection()) return;
  SectionPlanarEditDialog dlg(*m_ctl->activeSection(), this);
  if (dlg.exec() != QDialog::Accepted) return;
  if (const auto res = m_ctl->updateSection(dlg.result()); !res)
    PaleoNotify::warning(this, tr("更新剖面对象失败"), res.message());
}

void SeismicSectionObjectPanel::onDeleteSection() {
  const QString id = selectedSectionId();
  if (!m_ctl || id.isEmpty()) return;
  if (const auto res = m_ctl->deleteSection(id); !res)
    PaleoNotify::warning(this, tr("删除剖面对象失败"), res.message());
}

void SeismicSectionObjectPanel::onAddStratum() {
  if (!m_ctl || !m_ctl->activeSection()) return;
  SectionStratumEditDialog dlg({}, this);
  if (dlg.exec() != QDialog::Accepted) return;
  if (const auto res = m_ctl->upsertStratum(m_ctl->activeSectionId(), dlg.result()); !res)
    PaleoNotify::warning(this, tr("新增地层属性失败"), res.message());
}

void SeismicSectionObjectPanel::onEditStratum() {
  const auto *sec = m_ctl ? m_ctl->activeSection() : nullptr;
  const int row = m_strataTable ? m_strataTable->currentRow() : -1;
  if (!sec || row < 0) return;
  const QString stId = m_strataTable->item(row, 0)->data(Qt::UserRole).toString();
  const auto *existing = sec->findStratum(stId);
  if (!existing) return;
  SectionStratumEditDialog dlg(*existing, this);
  if (dlg.exec() != QDialog::Accepted) return;
  if (const auto res = m_ctl->upsertStratum(sec->id, dlg.result()); !res)
    PaleoNotify::warning(this, tr("更新地层属性失败"), res.message());
}

void SeismicSectionObjectPanel::onRemoveStratum() {
  const int row = m_strataTable ? m_strataTable->currentRow() : -1;
  if (!m_ctl || m_ctl->activeSectionId().isEmpty() || row < 0) return;
  const QString stId = m_strataTable->item(row, 0)->data(Qt::UserRole).toString();
  if (const auto res = m_ctl->removeStratum(m_ctl->activeSectionId(), stId); !res)
    PaleoNotify::warning(this, tr("删除地层属性失败"), res.message());
}

void SeismicSectionObjectPanel::onAddMarker() {
  const auto *sec = m_ctl ? m_ctl->activeSection() : nullptr;
  if (!sec) return;
  QStringList strata;
  for (const auto &s : sec->strata) strata << s.name;
  SectionPointMarkerEditDialog dlg({}, strata, this);
  if (dlg.exec() != QDialog::Accepted) return;
  if (const auto res = m_ctl->addMarker(sec->id, dlg.result()); !res)
    PaleoNotify::warning(this, tr("新增点位标注失败"), res.message());
}

void SeismicSectionObjectPanel::onEditMarker() {
  const auto *sec = m_ctl ? m_ctl->activeSection() : nullptr;
  const QString markerId = selectedMarkerId();
  if (!sec || markerId.isEmpty()) return;
  const auto *existing = sec->findMarker(markerId);
  if (!existing) return;
  QStringList strata;
  for (const auto &s : sec->strata) strata << s.name;
  SectionPointMarkerEditDialog dlg(*existing, strata, this);
  if (dlg.exec() != QDialog::Accepted) return;
  if (const auto res = m_ctl->updateMarker(sec->id, dlg.result()); !res)
    PaleoNotify::warning(this, tr("更新点位标注失败"), res.message());
}

void SeismicSectionObjectPanel::onRemoveMarker() {
  const QString markerId = selectedMarkerId();
  if (!m_ctl || m_ctl->activeSectionId().isEmpty() || markerId.isEmpty()) return;
  if (const auto res = m_ctl->removeMarker(m_ctl->activeSectionId(), markerId); !res)
    PaleoNotify::warning(this, tr("删除点位标注失败"), res.message());
}

void SeismicSectionObjectPanel::onLocateMarker() {
  const QString markerId = selectedMarkerId();
  if (!m_ctl || m_ctl->activeSectionId().isEmpty() || markerId.isEmpty()) return;
  m_ctl->locateMarker(m_ctl->activeSectionId(), markerId);
}

} // namespace paleo::seismicobj
