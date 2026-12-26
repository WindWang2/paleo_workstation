// 层：视图
#include "ui/seismicsection/seismicsectioninspectorwidget.h"

#include "domain/seismic/seismicsectionobject.h"
#include "ui/notifications/paleonotify.h"
#include "ui/paleotheme.h"
#include "ui/seismicsection/seismicsectionobjectdialogs.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace seismic {
namespace {

using paleo::seismicobj::MarkerSymbolShape;
using paleo::seismicobj::SeismicSectionObject;
using paleo::seismicobj::StratBindingMode;
using paleo::seismicobj::SeismicSectionObjectController;

template <typename R>
bool checkResult(QWidget *parent, const QString &action, const R &res) {
  if (res.hasValue()) return true;
  PaleoNotify::warning(parent, action, res.message());
  return false;
}

QLabel *makeSectionHeading(const QString &text, QWidget *parent) {
  auto *lbl = new QLabel(text, parent);
  PaleoTheme::styleSectionTitle(lbl);
  return lbl;
}

void populateMarkerCategories(QComboBox *cbo) {
  cbo->setEditable(true);
  cbo->addItems({SeismicSectionInspectorWidget::tr("亮点"),
                 SeismicSectionInspectorWidget::tr("构造高点"),
                 SeismicSectionInspectorWidget::tr("岩性异常"),
                 SeismicSectionInspectorWidget::tr("断层断点"),
                 SeismicSectionInspectorWidget::tr("井位标志"),
                 SeismicSectionInspectorWidget::tr("自定义")});
}

void populateMarkerShapes(QComboBox *cbo) {
  cbo->addItem(SeismicSectionInspectorWidget::tr("菱形"), static_cast<int>(MarkerSymbolShape::Diamond));
  cbo->addItem(SeismicSectionInspectorWidget::tr("三角"), static_cast<int>(MarkerSymbolShape::Triangle));
  cbo->addItem(SeismicSectionInspectorWidget::tr("星形"), static_cast<int>(MarkerSymbolShape::Star));
  cbo->addItem(SeismicSectionInspectorWidget::tr("靶心"), static_cast<int>(MarkerSymbolShape::Target));
  cbo->addItem(SeismicSectionInspectorWidget::tr("图钉"), static_cast<int>(MarkerSymbolShape::Pin));
}

void populateZoneCategories(QComboBox *cbo) {
  cbo->setEditable(true);
  cbo->addItems({SeismicSectionInspectorWidget::tr("异常带"),
                 SeismicSectionInspectorWidget::tr("河道砂体"),
                 SeismicSectionInspectorWidget::tr("亮点带"),
                 SeismicSectionInspectorWidget::tr("断块区"),
                 SeismicSectionInspectorWidget::tr("储层目标段")});
}

QString fmtOpt(double v, int prec = 1) {
  return std::isfinite(v) ? QString::number(v, 'f', prec) : QStringLiteral("—");
}

} // namespace

SeismicSectionInspectorWidget::SeismicSectionInspectorWidget(
    SeismicSectionObjectController *controller, QWidget *parent)
    : QWidget(parent), m_controller(controller) {
  setObjectName(QStringLiteral("seismicSectionInspectorWidget"));
  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingSm);

  buildMetaSection(this);
  buildStrataSection(this);
  buildSelectionSection(this);

  if (m_controller) {
    connect(m_controller, &SeismicSectionObjectController::collectionChanged,
            this, &SeismicSectionInspectorWidget::refresh);
    connect(m_controller, &SeismicSectionObjectController::sectionUpdated,
            this, &SeismicSectionInspectorWidget::refresh);
    connect(m_controller, &SeismicSectionObjectController::activeSectionChanged,
            this, &SeismicSectionInspectorWidget::refresh);
    connect(m_controller, &SeismicSectionObjectController::activeMarkerChanged,
            this, &SeismicSectionInspectorWidget::refresh);
    connect(m_controller, &SeismicSectionObjectController::activeZoneChanged,
            this, &SeismicSectionInspectorWidget::refresh);
  }
  refresh();
}

void SeismicSectionInspectorWidget::buildMetaSection(QWidget *parent) {
  auto *lay = qobject_cast<QVBoxLayout *>(layout());
  lay->addWidget(makeSectionHeading(tr("剖面对象"), parent));

  auto *form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  form->setHorizontalSpacing(PaleoTheme::tokens().spacingSm);
  form->setVerticalSpacing(PaleoTheme::tokens().spacingXs);

  m_editLineCode = new QLineEdit(parent);
  m_editLineCode->setObjectName(QStringLiteral("ssiLineCode"));
  m_editName = new QLineEdit(parent);
  m_editName->setObjectName(QStringLiteral("ssiName"));

  auto *endRow = new QHBoxLayout;
  endRow->setSpacing(PaleoTheme::tokens().spacingXs);
  m_editStartLabel = new QLineEdit(parent);
  m_editStartLabel->setPlaceholderText(QStringLiteral("A"));
  m_editEndLabel = new QLineEdit(parent);
  m_editEndLabel->setPlaceholderText(QStringLiteral("A'"));
  endRow->addWidget(m_editStartLabel);
  endRow->addWidget(new QLabel(QStringLiteral("—"), parent));
  endRow->addWidget(m_editEndLabel);

  m_chkVisibleOnMap = new QCheckBox(tr("在平面图显示测线"), parent);
  m_lblStats = new QLabel(QStringLiteral("—"), parent);
  m_lblStats->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_lblStats);

  form->addRow(tr("编号"), m_editLineCode);
  form->addRow(tr("名称"), m_editName);
  form->addRow(tr("端标"), endRow);
  form->addRow(QString(), m_chkVisibleOnMap);
  form->addRow(tr("统计"), m_lblStats);
  lay->addLayout(form);

  auto *row1 = new QHBoxLayout;
  row1->setSpacing(PaleoTheme::tokens().spacingXs);
  m_btnSaveMeta = new QPushButton(tr("保存"), parent);
  m_btnSaveMeta->setObjectName(QStringLiteral("ssiSaveMeta"));
  m_btnLocateMap = new QPushButton(tr("定位测线"), parent);
  m_btnLocateMap->setObjectName(QStringLiteral("ssiLocateMap"));
  row1->addWidget(m_btnSaveMeta);
  row1->addWidget(m_btnLocateMap);
  lay->addLayout(row1);

  auto *row2 = new QHBoxLayout;
  row2->setSpacing(PaleoTheme::tokens().spacingXs);
  m_btnProject3D = new QPushButton(tr("投影到 3D"), parent);
  m_btnProject3D->setObjectName(QStringLiteral("ssiProject3D"));
  m_btnRefreshHorizons = new QPushButton(tr("从层位刷新"), parent);
  m_btnRefreshHorizons->setObjectName(QStringLiteral("ssiRefreshHorizons"));
  row2->addWidget(m_btnProject3D);
  row2->addWidget(m_btnRefreshHorizons);
  lay->addLayout(row2);

  auto *row3 = new QHBoxLayout;
  row3->setSpacing(PaleoTheme::tokens().spacingXs);
  m_btnPublishGis = new QPushButton(tr("发布 GIS 图层"), parent);
  m_btnPublishGis->setObjectName(QStringLiteral("ssiPublishGis"));
  m_btnExportGeoJson = new QPushButton(tr("导出 GeoJSON/CSV"), parent);
  m_btnExportGeoJson->setObjectName(QStringLiteral("ssiExportGeoJson"));
  m_btnExportPresentation = new QPushButton(tr("汇报出图…"), parent);
  m_btnExportPresentation->setObjectName(QStringLiteral("ssiExportPresentation"));
  row3->addWidget(m_btnPublishGis);
  row3->addWidget(m_btnExportGeoJson);
  row3->addWidget(m_btnExportPresentation);
  lay->addLayout(row3);

  connect(m_btnPublishGis, &QPushButton::clicked, this,
          &SeismicSectionInspectorWidget::publishGisLayerRequested);
  connect(m_btnExportGeoJson, &QPushButton::clicked, this, [this] {
    emit exportGeoJsonCsvRequested(effectiveSectionId());
  });
  connect(m_btnExportPresentation, &QPushButton::clicked, this, [this] {
    const QString secId = effectiveSectionId();
    if (!secId.isEmpty()) emit exportPresentationRequested(secId);
  });

  connect(m_btnSaveMeta, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::applyMetaEdits);
  connect(m_chkVisibleOnMap, &QCheckBox::toggled, this, [this](bool on) {
    if (m_syncing || !m_controller) return;
    const QString secId = effectiveSectionId();
    if (secId.isEmpty()) return;
    if (checkResult(this, tr("平面显隐"), m_controller->setSectionMapVisible(secId, on)))
      return;
    m_syncing = true;
    m_chkVisibleOnMap->setChecked(!on);
    m_syncing = false;
  });
  connect(m_btnLocateMap, &QPushButton::clicked, this, [this] {
    const QString secId = effectiveSectionId();
    if (!secId.isEmpty()) emit focusSectionOnMapRequested(secId);
  });
  connect(m_btnProject3D, &QPushButton::clicked, this, [this] {
    const QString secId = effectiveSectionId();
    if (!secId.isEmpty()) emit projectTo3DRequested(secId);
  });
  connect(m_btnRefreshHorizons, &QPushButton::clicked, this, [this] {
    const QString secId = effectiveSectionId();
    if (!secId.isEmpty()) emit refreshStrataFromHorizonsRequested(secId);
  });
}

void SeismicSectionInspectorWidget::buildStrataSection(QWidget *parent) {
  auto *lay = qobject_cast<QVBoxLayout *>(layout());
  auto *hdr = new QHBoxLayout;
  hdr->addWidget(makeSectionHeading(tr("地层属性"), parent), 1);
  m_btnAddStratum = new QPushButton(tr("新增"), parent);
  m_btnDelStratum = new QPushButton(tr("删除"), parent);
  hdr->addWidget(m_btnAddStratum);
  hdr->addWidget(m_btnDelStratum);
  lay->addLayout(hdr);

  m_strataTable = new QTableWidget(0, 4, parent);
  m_strataTable->setObjectName(QStringLiteral("ssiStrataTable"));
  m_strataTable->setHorizontalHeaderLabels({tr("名称"), tr("均TWT"), tr("范围"), tr("厚度")});
  m_strataTable->horizontalHeader()->setStretchLastSection(true);
  m_strataTable->verticalHeader()->setVisible(false);
  m_strataTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_strataTable->setSelectionMode(QAbstractItemView::SingleSelection);
  m_strataTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_strataTable->setMaximumHeight(160);
  lay->addWidget(m_strataTable);

  connect(m_btnAddStratum, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::onAddStratum);
  connect(m_btnDelStratum, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::onRemoveStratum);
}

void SeismicSectionInspectorWidget::buildSelectionSection(QWidget *parent) {
  auto *lay = qobject_cast<QVBoxLayout *>(layout());
  lay->addWidget(makeSectionHeading(tr("标注详情"), parent));

  m_lblEmptyAnnotation = new QLabel(tr("在剖面画布点选标注或区间后可在此就地编辑"), parent);
  m_lblEmptyAnnotation->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_lblEmptyAnnotation);
  lay->addWidget(m_lblEmptyAnnotation);

  // Marker editor
  m_markerBox = new QWidget(parent);
  m_markerBox->setObjectName(QStringLiteral("ssiMarkerEditor"));
  auto *mForm = new QFormLayout(m_markerBox);
  mForm->setContentsMargins(0, 0, 0, 0);
  mForm->setVerticalSpacing(PaleoTheme::tokens().spacingXs);
  m_editMarkerName = new QLineEdit(m_markerBox);
  m_editMarkerName->setObjectName(QStringLiteral("ssiMarkerName"));
  m_cboMarkerCategory = new QComboBox(m_markerBox);
  populateMarkerCategories(m_cboMarkerCategory);
  m_cboMarkerShape = new QComboBox(m_markerBox);
  populateMarkerShapes(m_cboMarkerShape);
  m_editMarkerNote = new QLineEdit(m_markerBox);
  m_lblMarkerEvidence = new QLabel(QStringLiteral("—"), m_markerBox);
  m_lblMarkerEvidence->setObjectName(QStringLiteral("ssiMarkerEvidence"));
  m_lblMarkerEvidence->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_lblMarkerEvidence);
  mForm->addRow(tr("名称"), m_editMarkerName);
  mForm->addRow(tr("分类"), m_cboMarkerCategory);
  mForm->addRow(tr("符号"), m_cboMarkerShape);
  mForm->addRow(tr("备注"), m_editMarkerNote);
  mForm->addRow(tr("证据"), m_lblMarkerEvidence);
  m_lblMarkerStrat = new QLabel(QStringLiteral("—"), m_markerBox);
  m_lblMarkerStrat->setObjectName(QStringLiteral("ssiMarkerStrat"));
  m_lblMarkerStrat->setWordWrap(true);
  mForm->addRow(tr("地层格架"), m_lblMarkerStrat);
  auto *mBtns = new QHBoxLayout;
  m_btnApplyMarker = new QPushButton(tr("应用"), m_markerBox);
  m_btnApplyMarker->setObjectName(QStringLiteral("ssiApplyMarker"));
  m_btnLocateMarker = new QPushButton(tr("定位"), m_markerBox);
  m_btnMarkEvidence = new QPushButton(tr("记为证据"), m_markerBox);
  m_btnMarkEvidence->setObjectName(QStringLiteral("ssiMarkEvidence"));
  m_btnDelMarker = new QPushButton(tr("删除"), m_markerBox);
  mBtns->addWidget(m_btnApplyMarker);
  mBtns->addWidget(m_btnLocateMarker);
  mBtns->addWidget(m_btnMarkEvidence);
  mBtns->addWidget(m_btnDelMarker);
  mForm->addRow(mBtns);
  m_markerBox->setVisible(false);
  lay->addWidget(m_markerBox);

  // Zone editor
  m_zoneBox = new QWidget(parent);
  m_zoneBox->setObjectName(QStringLiteral("ssiZoneEditor"));
  auto *zForm = new QFormLayout(m_zoneBox);
  zForm->setContentsMargins(0, 0, 0, 0);
  zForm->setVerticalSpacing(PaleoTheme::tokens().spacingXs);
  m_editZoneName = new QLineEdit(m_zoneBox);
  m_editZoneName->setObjectName(QStringLiteral("ssiZoneName"));
  m_cboZoneCategory = new QComboBox(m_zoneBox);
  populateZoneCategories(m_cboZoneCategory);
  m_editZoneNote = new QLineEdit(m_zoneBox);
  m_lblZoneRange = new QLabel(QStringLiteral("—"), m_zoneBox);
  zForm->addRow(tr("名称"), m_editZoneName);
  zForm->addRow(tr("分类"), m_cboZoneCategory);
  zForm->addRow(tr("范围"), m_lblZoneRange);
  zForm->addRow(tr("备注"), m_editZoneNote);
  auto *zBtns = new QHBoxLayout;
  m_btnApplyZone = new QPushButton(tr("应用"), m_zoneBox);
  m_btnDelZone = new QPushButton(tr("删除"), m_zoneBox);
  zBtns->addWidget(m_btnApplyZone);
  zBtns->addWidget(m_btnDelZone);
  zForm->addRow(zBtns);
  m_zoneBox->setVisible(false);
  lay->addWidget(m_zoneBox);

  connect(m_btnApplyMarker, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::applyMarkerEdits);
  connect(m_btnLocateMarker, &QPushButton::clicked, this, [this] {
    const QString secId = effectiveSectionId();
    if (m_controller && !secId.isEmpty() && !m_editingMarkerId.isEmpty()) {
      m_controller->locateMarker(secId, m_editingMarkerId);
    }
  });
  connect(m_btnMarkEvidence, &QPushButton::clicked, this, [this] {
    const QString secId = effectiveSectionId();
    if (!secId.isEmpty() && !m_editingMarkerId.isEmpty()) {
      emit markAsEvidenceRequested(secId, m_editingMarkerId);
    }
  });
  connect(m_btnDelMarker, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::deleteSelectedAnnotation);
  connect(m_btnApplyZone, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::applyZoneEdits);
  connect(m_btnDelZone, &QPushButton::clicked, this, &SeismicSectionInspectorWidget::deleteSelectedAnnotation);
}

void SeismicSectionInspectorWidget::setSectionId(const QString &sectionId) {
  if (m_explicitSectionId == sectionId) return;
  m_explicitSectionId = sectionId;
  refresh();
}

QString SeismicSectionInspectorWidget::effectiveSectionId() const {
  if (!m_explicitSectionId.isEmpty()) return m_explicitSectionId;
  return m_controller ? m_controller->activeSectionId() : QString();
}

void SeismicSectionInspectorWidget::setReadOnly(bool readOnly) {
  m_readOnly = readOnly;
  updateWriteState();
}

void SeismicSectionInspectorWidget::refresh() {
  const QString secId = effectiveSectionId();
  m_syncing = true;
  refreshMeta(secId);
  refreshStrata(secId);
  refreshSelectionEditor(secId);
  m_syncing = false;
  updateWriteState();
}

void SeismicSectionInspectorWidget::refreshMeta(const QString &secId) {
  const auto *sec = (m_controller && !secId.isEmpty()) ? m_controller->sectionById(secId) : nullptr;
  if (!sec) {
    m_editLineCode->clear();
    m_editName->clear();
    m_editStartLabel->clear();
    m_editEndLabel->clear();
    m_chkVisibleOnMap->setChecked(false);
    m_lblStats->setText(tr("尚未选择剖面对象"));
    return;
  }
  m_editLineCode->setText(sec->lineCode);
  m_editName->setText(sec->name);
  m_editStartLabel->setText(sec->planar.startLabel);
  m_editEndLabel->setText(sec->planar.endLabel);
  m_chkVisibleOnMap->setChecked(sec->planar.visibleOnMap);
  const QString len = sec->planar.isValid()
                          ? QStringLiteral("%1 m").arg(QString::number(sec->planar.totalLengthM, 'f', 0))
                          : QStringLiteral("—");
  m_lblStats->setText(tr("%1 · %2 · %3 点位 / %4 区间")
                          .arg(paleo::seismicobj::sectionKindDisplayName(sec->profile.kind), len)
                          .arg(sec->markers.size())
                          .arg(sec->zones.size()));
}

void SeismicSectionInspectorWidget::refreshStrata(const QString &secId) {
  m_strataTable->setRowCount(0);
  const auto *sec = (m_controller && !secId.isEmpty()) ? m_controller->sectionById(secId) : nullptr;
  if (!sec) return;
  m_strataTable->setRowCount(static_cast<int>(sec->strata.size()));
  for (int i = 0; i < sec->strata.size(); ++i) {
    const auto &st = sec->strata.at(i);
    auto *nameItem = new QTableWidgetItem(st.name);
    nameItem->setData(Qt::UserRole, st.id);
    m_strataTable->setItem(i, 0, nameItem);
    m_strataTable->setItem(i, 1, new QTableWidgetItem(fmtOpt(st.avgTwtMs)));
    m_strataTable->setItem(i, 2, new QTableWidgetItem(
                                     QStringLiteral("%1~%2").arg(fmtOpt(st.minTwtMs), fmtOpt(st.maxTwtMs))));
    m_strataTable->setItem(i, 3, new QTableWidgetItem(fmtOpt(st.thicknessM)));
  }
}

void SeismicSectionInspectorWidget::refreshSelectionEditor(const QString &secId) {
  m_editingMarkerId.clear();
  m_editingZoneId.clear();
  const auto *sec = (m_controller && !secId.isEmpty()) ? m_controller->sectionById(secId) : nullptr;
  const bool activeMatch = (m_controller && m_controller->activeSectionId() == secId);
  if (sec && activeMatch && !m_controller->activeMarkerId().isEmpty()) {
    if (const auto *mk = sec->findMarker(m_controller->activeMarkerId())) {
      m_editingMarkerId = mk->id;
      m_editMarkerName->setText(mk->name);
      m_cboMarkerCategory->setCurrentText(mk->category);
      const int shapeIdx = m_cboMarkerShape->findData(static_cast<int>(mk->symbolShape));
      m_cboMarkerShape->setCurrentIndex(shapeIdx >= 0 ? shapeIdx : 0);
      m_editMarkerNote->setText(mk->note);
      m_lblMarkerEvidence->setText(
          mk->evidenceId.isEmpty()
              ? tr("未挂接解释证据")
              : tr("已挂接证据 · %1").arg(mk->evidenceId.left(18)));
      QString stratTxt;
      if (mk->strat.mode == StratBindingMode::Unbound) {
        stratTxt = mk->stratumName.isEmpty() ? tr("未绑定") : mk->stratumName;
      } else {
        stratTxt = !mk->strat.unitId.isEmpty() ? mk->strat.unitId : mk->stratumName;
        const bool hasRange = !mk->strat.topHorizonName.isEmpty() ||
                              !mk->strat.bottomHorizonName.isEmpty();
        if (stratTxt.isEmpty()) {
          if (hasRange)
            stratTxt = QStringLiteral("%1–%2").arg(mk->strat.topHorizonName, mk->strat.bottomHorizonName);
        } else if (hasRange) {
          stratTxt += QStringLiteral(" · %1–%2").arg(mk->strat.topHorizonName, mk->strat.bottomHorizonName);
        }
        if (std::isfinite(mk->strat.relativePosition))
          stratTxt += QStringLiteral(" · %1").arg(QString::number(mk->strat.relativePosition, 'f', 2));
        stratTxt += mk->strat.mode == StratBindingMode::Manual ? tr(" · 手动") : tr(" · 自动");
        if (mk->strat.stale) stratTxt += tr(" · 待复核");
      }
      m_lblMarkerStrat->setText(stratTxt);
      m_markerBox->setVisible(true);
      m_zoneBox->setVisible(false);
      m_lblEmptyAnnotation->setVisible(false);
      return;
    }
  }
  if (sec && activeMatch && !m_controller->activeZoneId().isEmpty()) {
    if (const auto *z = sec->findZone(m_controller->activeZoneId())) {
      m_editingZoneId = z->id;
      m_editZoneName->setText(z->name);
      m_cboZoneCategory->setCurrentText(z->category);
      m_editZoneNote->setText(z->note);
      m_lblZoneRange->setText(QStringLiteral("%1–%2% · %3–%4 ms")
                                  .arg(QString::number(z->startFrac * 100.0, 'f', 0),
                                       QString::number(z->endFrac * 100.0, 'f', 0),
                                       fmtOpt(z->topTwtMs), fmtOpt(z->bottomTwtMs)));
      m_markerBox->setVisible(false);
      m_zoneBox->setVisible(true);
      m_lblEmptyAnnotation->setVisible(false);
      return;
    }
  }
  m_markerBox->setVisible(false);
  m_zoneBox->setVisible(false);
  m_lblEmptyAnnotation->setVisible(true);
}

void SeismicSectionInspectorWidget::applyMetaEdits() {
  const QString secId = effectiveSectionId();
  if (!m_controller || secId.isEmpty() || m_readOnly) return;
  const auto *sec = m_controller->sectionById(secId);
  if (!sec) return;
  SeismicSectionObject next = *sec;
  next.lineCode = m_editLineCode->text().trimmed();
  if (!m_editName->text().trimmed().isEmpty()) next.name = m_editName->text().trimmed();
  next.planar.startLabel = m_editStartLabel->text().trimmed();
  next.planar.endLabel = m_editEndLabel->text().trimmed();
  next.planar.visibleOnMap = m_chkVisibleOnMap->isChecked();
  checkResult(this, tr("编辑剖面元信息"),
              m_controller->applySectionSnapshot(next, tr("编辑剖面元信息")));
}

void SeismicSectionInspectorWidget::onAddStratum() {
  const QString secId = effectiveSectionId();
  if (!m_controller || secId.isEmpty() || m_readOnly) return;
  paleo::seismicobj::SectionStratumEditDialog dlg({}, this);
  if (dlg.exec() != QDialog::Accepted) return;
  checkResult(this, tr("新增地层"), m_controller->upsertStratum(secId, dlg.result()));
}

void SeismicSectionInspectorWidget::onRemoveStratum() {
  const QString secId = effectiveSectionId();
  if (!m_controller || secId.isEmpty() || m_readOnly) return;
  const int row = m_strataTable->currentRow();
  if (row < 0) return;
  if (auto *item = m_strataTable->item(row, 0)) {
    const QString stId = item->data(Qt::UserRole).toString();
    if (!stId.isEmpty())
      checkResult(this, tr("删除地层"), m_controller->removeStratum(secId, stId));
  }
}

void SeismicSectionInspectorWidget::applyMarkerEdits() {
  const QString secId = effectiveSectionId();
  if (!m_controller || secId.isEmpty() || m_editingMarkerId.isEmpty() || m_readOnly) return;
  const auto *sec = m_controller->sectionById(secId);
  if (!sec) return;
  SeismicSectionObject next = *sec;
  auto *mk = next.findMarker(m_editingMarkerId);
  if (!mk) return;
  mk->name = m_editMarkerName->text().trimmed();
  mk->category = m_cboMarkerCategory->currentText().trimmed();
  mk->symbolShape = static_cast<MarkerSymbolShape>(m_cboMarkerShape->currentData().toInt());
  mk->note = m_editMarkerNote->text().trimmed();
  checkResult(this, tr("编辑点位"),
              m_controller->applySectionSnapshot(next, tr("编辑点位"), true));
}

void SeismicSectionInspectorWidget::applyZoneEdits() {
  const QString secId = effectiveSectionId();
  if (!m_controller || secId.isEmpty() || m_editingZoneId.isEmpty() || m_readOnly) return;
  const auto *sec = m_controller->sectionById(secId);
  if (!sec) return;
  SeismicSectionObject next = *sec;
  auto *z = next.findZone(m_editingZoneId);
  if (!z) return;
  z->name = m_editZoneName->text().trimmed();
  z->category = m_cboZoneCategory->currentText().trimmed();
  z->note = m_editZoneNote->text().trimmed();
  checkResult(this, tr("编辑区间"), m_controller->applySectionSnapshot(next, tr("编辑区间")));
}

void SeismicSectionInspectorWidget::deleteSelectedAnnotation() {
  const QString secId = effectiveSectionId();
  if (!m_controller || secId.isEmpty() || m_readOnly) return;
  if (!m_editingMarkerId.isEmpty()) {
    checkResult(this, tr("删除点位"), m_controller->removeMarker(secId, m_editingMarkerId));
  } else if (!m_editingZoneId.isEmpty()) {
    checkResult(this, tr("删除区间"), m_controller->removeZone(secId, m_editingZoneId));
  }
}

void SeismicSectionInspectorWidget::updateWriteState() {
  const bool hasSec = !effectiveSectionId().isEmpty() && m_controller &&
                      m_controller->sectionById(effectiveSectionId()) != nullptr;
  const bool writable = hasSec && !m_readOnly;
  const QString blocked = !hasSec ? tr("未选择剖面") : tr("只读工程不允许修改");
  const auto gate = [&](QWidget *w, bool on, const QString &usage) {
    w->setEnabled(on);
    w->setToolTip(on ? usage : blocked);
  };
  gate(m_editLineCode, writable, tr("编辑剖面编号"));
  gate(m_editName, writable, tr("编辑剖面名称"));
  gate(m_editStartLabel, writable, tr("编辑测线起点标注"));
  gate(m_editEndLabel, writable, tr("编辑测线终点标注"));
  gate(m_chkVisibleOnMap, writable, tr("在平面图显示或隐藏这条测线"));
  gate(m_btnSaveMeta, writable, tr("保存剖面元信息"));
  gate(m_btnLocateMap, hasSec, tr("在平面图定位这条测线"));
  gate(m_btnProject3D, hasSec, tr("把剖面投影到三维幕帘"));
  gate(m_btnRefreshHorizons, writable, tr("从层位刷新剖面地层"));
  gate(m_btnPublishGis, writable, tr("把测线发布为 GIS 图层"));
  gate(m_btnExportGeoJson, hasSec, tr("导出剖面 GeoJSON 与 CSV"));
  gate(m_btnExportPresentation, hasSec, tr("导出汇报图"));
  gate(m_btnAddStratum, writable, tr("新增地层"));
  gate(m_btnDelStratum, writable, tr("删除所选地层"));
  gate(m_btnApplyMarker, writable, tr("应用点位修改"));
  gate(m_btnMarkEvidence, writable, tr("把点位记为证据"));
  gate(m_btnDelMarker, writable, tr("删除所选点位"));
  gate(m_btnApplyZone, writable, tr("应用区间修改"));
  gate(m_btnDelZone, writable, tr("删除所选区间"));
}

} // namespace seismic
