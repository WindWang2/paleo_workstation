// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../services/previewdoc.h"
#include "pages/datapage.h"
#include "pages/datalist.h"
#include "pages/mappingworkbenchpage.h"
#include "notifications/paleonotify.h"
#include "dialogs/importsourcedialog.h"
#include "../catalog/datacatalog.h"
#include "../domain/horizonhierarchy.h"
#include "../domain/mappinghorizons.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgisuiutils.h"
#include "../services/areainventory.h"
#include "../services/stratigraphicsubintervals.h"
#include "../services/subintervalfactors.h"
#include "../workflow/mappingworkbench.h"
#include "../workflow/paleomaplibrary.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include "paleodialog.h"
#include <QPushButton>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include "actionguard.h"
#include "paleonotify.h"

namespace {

bool pickAreaModelMapDialog(QWidget *parent, const DataCatalog *catalog,
                            PaleoMapLibrary::AreaMapCandidate *selectedOut) {
  QDialog dlg(parent);
  dlg.setObjectName(QStringLiteral("areaModelMapPickerDialog"));
  dlg.setWindowTitle(QObject::tr("从数据底座选取古地理图"));
  dlg.resize(680, 420);
  auto *lay = new QVBoxLayout(&dlg);
  auto *filterRow = new QHBoxLayout;
  auto *typeEdit = new QLineEdit(&dlg);
  typeEdit->setObjectName(QStringLiteral("areaMapTypeFilter"));
  typeEdit->setPlaceholderText(QObject::tr("按类型筛选（留空全部）"));
  auto *stratumEdit = new QLineEdit(&dlg);
  stratumEdit->setObjectName(QStringLiteral("areaMapStratumFilter"));
  stratumEdit->setPlaceholderText(QObject::tr("按层位筛选（留空全部）"));
  auto *searchBtn = new QPushButton(QObject::tr("筛选"), &dlg);
  filterRow->addWidget(typeEdit, 1);
  filterRow->addWidget(stratumEdit, 1);
  filterRow->addWidget(searchBtn);
  lay->addLayout(filterRow);

  auto *tree = new QTreeWidget(&dlg);
  tree->setObjectName(QStringLiteral("areaMapPickerTree"));
  tree->setRootIsDecorated(false);
  tree->setHeaderLabels({QObject::tr("图名"), QObject::tr("类型"), QObject::tr("层位"), QObject::tr("文件")});
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  lay->addWidget(tree, 1);

  auto *status = new QLabel(&dlg);
  lay->addWidget(status);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
  auto *okBtn = buttons->button(QDialogButtonBox::Ok);
  okBtn->setText(QObject::tr("选取"));
  okBtn->setEnabled(false);
  buttons->button(QDialogButtonBox::Cancel)->setText(QObject::tr("取消"));
  lay->addWidget(buttons);

  QVector<PaleoMapLibrary::AreaMapCandidate> rows;
  const auto reload = [&] {
    tree->clear();
    rows.clear();
    const paleo::VoidResult listResult = PaleoMapLibrary::listExternalAreaMaps(
        catalog, typeEdit->text(), stratumEdit->text(), &rows);
    if (!listResult) {
      status->setText(listResult.message());
      okBtn->setEnabled(false);
      return;
    }
    for (int i = 0; i < rows.size(); ++i) {
      const auto &r = rows[i];
      auto *item = new QTreeWidgetItem(tree);
      item->setText(0, r.mapName);
      item->setText(1, r.mapType);
      item->setText(2, r.stratigraphicNames.join(QStringLiteral(" / ")));
      item->setText(3, QFileInfo(r.absSourceFile).fileName());
      item->setData(0, Qt::UserRole, i);
    }
    status->setText(rows.isEmpty() ? QObject::tr("没有可从数据底座导入的新图件")
                                   : QObject::tr("找到 %1 幅未入库图件").arg(rows.size()));
    if (tree->topLevelItemCount() > 0)
      tree->setCurrentItem(tree->topLevelItem(0));
    okBtn->setEnabled(tree->currentItem() != nullptr);
  };
  QObject::connect(searchBtn, &QPushButton::clicked, &dlg, reload);
  QObject::connect(tree, &QTreeWidget::itemSelectionChanged, &dlg,
                   [&] { okBtn->setEnabled(tree->currentItem() != nullptr); });
  QObject::connect(tree, &QTreeWidget::itemDoubleClicked, &dlg, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  reload();
  if (dlg.exec() != QDialog::Accepted || !tree->currentItem())
    return false;
  const int idx = tree->currentItem()->data(0, Qt::UserRole).toInt();
  if (idx < 0 || idx >= rows.size())
    return false;
  if (selectedOut) *selectedOut = rows[idx];
  return true;
}

bool askStoreTargetAction(QWidget *parent, const QString &displayName, bool *saveAsNewOut) {
  // UI 优化 P2：三选一确认改用 PaleoDialog 底座（原为裸 QMessageBox）。
  PaleoDialog dlg(parent);
  dlg.setObjectName(QStringLiteral("paleomapStoreTargetDialog"));
  dlg.setHeaderTitle(QObject::tr("存入古地理图库"));
  auto *body = new QLabel(QObject::tr("检测到来源图件「%1」。\n选择更新来源图件为新版本，或另存为新图件。")
                              .arg(displayName), &dlg);
  body->setWordWrap(true);
  body->setTextFormat(Qt::PlainText);
  dlg.contentLayout()->addWidget(body);
  QPushButton *updateBtn = dlg.setAcceptButton(QObject::tr("更新来源图件"));
  dlg.setRejectButton(QObject::tr("取消"));
  auto *newBtn = new QPushButton(QObject::tr("另存为新图件"), &dlg);
  newBtn->setObjectName(QStringLiteral("paleomapStoreAsNew"));
  newBtn->setAutoDefault(false);
  dlg.addFooterWidget(newBtn);
  bool saveAsNew = false;
  QObject::connect(newBtn, &QPushButton::clicked, &dlg, [&dlg, &saveAsNew] {
    saveAsNew = true;
    dlg.done(QDialog::Accepted + 1);
  });
  Q_UNUSED(updateBtn);
  const int rc = dlg.exec();
  if (saveAsNew && rc == QDialog::Accepted + 1) { *saveAsNewOut = true; return true; }
  if (rc == QDialog::Accepted) { *saveAsNewOut = false; return true; }
  return false;
}

bool showNormalizeDialog(QWidget *parent, int count, QString *microFieldOut) {
  QDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("paleomapNormalizeDialog"));
  dialog.setWindowTitle(QObject::tr("整理三级相与系统纹理"));
  auto *layout = new QVBoxLayout(&dialog);
  auto *hint = new QLabel(
      QObject::tr("整理选中的 %1 套现有古地理图，沿用各自层位。从工程保存的原件识别微相，"
                  "补齐相 → 亚相 → 微相，并应用系统纹理和分级图例。生成新的三级相版本，"
                  "原图及历史版本保留。无法识别的类别会报告原因，不猜测归属。").arg(count), &dialog);
  hint->setWordWrap(true); hint->setTextFormat(Qt::PlainText); layout->addWidget(hint);
  auto *form = new QFormLayout;
  auto *field = new QLineEdit(&dialog);
  field->setObjectName(QStringLiteral("paleomapNormalizeField"));
  field->setPlaceholderText(QObject::tr("自动识别；自定义字段如 SEDCLASS"));
  form->addRow(QObject::tr("微相字段"), field); layout->addLayout(form);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("开始整理"));
  buttons->button(QDialogButtonBox::Cancel)->setText(QObject::tr("取消"));
  layout->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) return false;
  *microFieldOut = field->text().trimmed();
  return true;
}

bool showPaleomapImportSettingsDialog(QWidget *parent, const QString &preferredHorizon,
                                      const QString &activeHorizon,
                                      const paleo::strat::UnitSelection &activeUnit,
                                      const QString &projectDir,
                                      bool pickedFromAreaModel,
                                      PaleoMapLibrary::Request *request) {
  QDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("paleomapImportDialog"));
  dialog.setWindowTitle(QObject::tr("古地理图层位／层段归属"));
  auto *layout = new QVBoxLayout(&dialog); auto *form = new QFormLayout;
  auto *horizon = new QComboBox(&dialog);
  horizon->setObjectName(QStringLiteral("paleomapImportHorizon"));
  QVector<paleo::strat::UnitSelection> unitItems;
  int selectedIdx = -1;
  const QString activeUnitKey = activeUnit.isValid() ? paleo::strat::layerToken(activeUnit) : QString();
  if (!projectDir.isEmpty()) {
    paleo::data::StratigraphicScheme scheme;
    if (paleo::strat::loadProjectSchemeFromDir(projectDir, activeUnit.schemeId, activeUnit.revision, scheme)) {
      QStringList primaryNames;
      for (const auto &b : scheme.boundaries)
        primaryNames.append(QString::fromStdString(b.name));
      const auto secondaryByParent = paleo::inventory::secondaryHorizonsByParent(projectDir, primaryNames);
      for (const auto &opt : paleo::strat::selectorOptions(scheme)) {
        const auto l1 = paleo::strat::makeSelection(scheme, opt.intervalId);
        if (!l1.isValid()) continue;
        const QString l1Label = paleo::strat::unitDisplayPath(l1);
        const int rowIdx = unitItems.size();
        horizon->addItem(QObject::tr("[一级] %1").arg(l1Label), paleo::strat::analysisLayerKey(l1));
        unitItems.append(l1);
        if (!activeUnitKey.isEmpty() && paleo::strat::layerToken(l1) == activeUnitKey)
          selectedIdx = rowIdx;
        const QString parentKey = (!l1.topBoundary.isEmpty() && !l1.bottomBoundary.isEmpty())
                                      ? (l1.topBoundary + QStringLiteral("–") + l1.bottomBoundary)
                                      : QString();
        const auto secs = parentKey.isEmpty() ? QStringList{} : secondaryByParent.value(parentKey);
        const auto pairs = parentKey.isEmpty()
                               ? QVector<paleo::horizon::HorizonBoundaryPair>{}
                               : paleo::horizon::deriveSecondaryIntervals(l1.topBoundary, l1.bottomBoundary, secs);
        for (const auto &pair : pairs) {
          auto l2 = l1;
          l2.secondaryTop = pair.top;
          l2.secondaryBottom = pair.bottom;
          l2.displayName = paleo::strat::unitDisplayPath(l2);
          const int l2Idx = unitItems.size();
          horizon->addItem(QObject::tr("[二级] %1").arg(l2.displayName), paleo::strat::analysisLayerKey(l2));
          unitItems.append(l2);
          if (!activeUnitKey.isEmpty() && paleo::strat::layerToken(l2) == activeUnitKey)
            selectedIdx = l2Idx;
        }
      }
    }
  }
  if (unitItems.isEmpty()) {
    for (const QString &h : mappingHorizons()) {
      horizon->addItem(h, h);
      unitItems.append(paleo::strat::UnitSelection{});
    }
  }
  if (selectedIdx >= 0) {
    horizon->setCurrentIndex(selectedIdx);
  } else if (!preferredHorizon.isEmpty()) {
    const int hit = horizon->findData(preferredHorizon);
    horizon->setCurrentIndex(hit >= 0 ? hit : qMax(0, horizon->findText(preferredHorizon)));
  } else if (!activeHorizon.isEmpty()) {
    const int hit = horizon->findData(activeHorizon);
    horizon->setCurrentIndex(hit >= 0 ? hit : qMax(0, horizon->findText(activeHorizon)));
  }
  form->addRow(QObject::tr("所属地层（一级／二级）"), horizon); layout->addLayout(form);
  auto *infer = new QCheckBox(QObject::tr("优先按目录或文件名识别层位"), &dialog);
  infer->setChecked(!pickedFromAreaModel && !activeUnit.isValid()); layout->addWidget(infer);
  auto *normalize = new QCheckBox(QObject::tr("识别微相，补齐相／亚相并使用系统纹理"), &dialog);
  normalize->setObjectName(QStringLiteral("paleomapNormalizeFacies"));
  normalize->setChecked(true); layout->addWidget(normalize);
  auto *microField = new QLineEdit(&dialog);
  microField->setObjectName(QStringLiteral("paleomapMicrofaciesField"));
  microField->setPlaceholderText(QObject::tr("自动识别；也可填写自定义微相字段名"));
  form->addRow(QObject::tr("微相字段"), microField);
  QObject::connect(normalize, &QCheckBox::toggled, microField, &QWidget::setEnabled);
  auto *hint = new QLabel(
      QObject::tr("Shapefile 按一套图件管理，须保留同名 SHP、SHX、DBF；配套坐标和样式文件会一并保存。"
                  "选定一级/二级层段后，图件将严格挂钩该层段（与源汇系统取汇一致）。"
                  "微相优先匹配工程分类，再匹配内置模板；不能确定归属时保留原图并提示。"
                  "三级相副本另存为 GeoPackage，原始数据不改。未配准图片和 PDF 作为参考图管理。"), &dialog);
  hint->setWordWrap(true); hint->setTextFormat(Qt::PlainText); layout->addWidget(hint);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  layout->addWidget(buttons);
  buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("开始导入"));
  buttons->button(QDialogButtonBox::Cancel)->setText(QObject::tr("取消"));
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) return false;
  request->normalizeFacies = normalize->isChecked();
  request->microfaciesField = microField->text().trimmed();
  const int chosen = horizon->currentIndex();
  if (chosen >= 0 && chosen < unitItems.size() && unitItems[chosen].isValid()) {
    request->unitSelection = unitItems[chosen];
    request->horizon = paleo::strat::analysisLayerKey(unitItems[chosen]);
    request->inferHorizons = false;
  } else {
    request->unitSelection = {};
    request->horizon = horizon->currentData().toString().isEmpty()
                           ? horizon->currentText()
                           : horizon->currentData().toString();
    request->inferHorizons = infer->isChecked();
  }
  return true;
}

} // namespace

void PaleoMainWindow::attachPaleomapLibrary(DataPage *page) {
  if (!page) return;
  const auto syncAreaMaps = [this] {
    if (!m_impl->m_previewDoc || !m_impl->m_taskSvc || isProjectReadOnly()) return;
    auto *catalog = m_impl->m_previewDoc->catalog();
    if (!PaleoMapLibrary::hasAreaModelMaps(catalog)) return;
    (void)PaleoMapLibrary::syncAreaModelMaps(catalog, m_impl->m_taskSvc, this,
                                             [this](int updated, const QStringList &errors) {
      if (!errors.isEmpty())
        paleo::ui::PaleoNotify::statusHint(this, tr("数据底座图件同步有警告：%1").arg(errors.join(QStringLiteral("；"))), 12000);
      else if (updated > 0)
        paleo::ui::PaleoNotify::statusHint(this, tr("已同步 %1 幅古地理图到数据底座").arg(updated), 8000);
    });
  };
  const auto restore = [this, syncAreaMaps] {
    if (m_impl->m_previewDoc) {
      const auto errors = PaleoMapLibrary::declareMaps(m_impl->m_previewDoc->catalog(), m_impl->m_layerSvc);
      if (!errors.isEmpty()) paleo::ui::PaleoNotify::statusHint(this, errors.join("\n"), 10000);
      syncAreaMaps();
    }
  };
  if (m_impl->m_projectSvc) connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this, restore);
  restore();

  bindCommand(QStringLiteral("compose.library.store"), [this, syncAreaMaps](const QVariantMap &params) {
    auto *catalog = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
    const QString writableMsg = tr("请先打开可写工程再存入图库");
    const QString workbenchMsg = tr("编图工作台未就绪");
    if (!paleo::ui::ActionGuard::requireAll(
            this, {{[this, catalog] {
                      return catalog && catalog->isOpen() && !isProjectReadOnly() && !catalog->refusesWrites();
                    },
                    writableMsg},
                   {[this] { return m_impl->m_workbench != nullptr; }, workbenchMsg}})) {
      const bool writable = catalog && catalog->isOpen() && !isProjectReadOnly() && !catalog->refusesWrites();
      if (writable) paleo::ui::PaleoNotify::statusHint(this, workbenchMsg, 8000);
      else {
        paleo::ui::PaleoNotify::statusHint(this, writableMsg, 10000);
      }
      return;
    }
    QString layerId = params.value(QStringLiteral("layer")).toString();
    if (layerId.isEmpty() && currentWorkbenchPage())
      layerId = currentWorkbenchPage()->selectedLayer();
    if (layerId.isEmpty() && m_impl->m_canvasCtl)
      layerId = paleo::qgis::canvasCurrentLayerPaleoId(m_impl->m_canvasCtl);
    const CatalogVersion ver = m_impl->m_workbench->versionForLayer(layerId);
    const QString versionMsg = tr("请先选择已登记版本的编图图层或工作副本");
    if (!paleo::ui::ActionGuard::requireAll(
            this, {{[&ver] { return !ver.id.isEmpty(); }, versionMsg}})) {
      paleo::ui::PaleoNotify::statusHint(this, versionMsg, 10000);
      return;
    }
    const bool editable = paleo::qgis::isVectorLayerEditable(paleo::qgis::layerObject(m_impl->m_layerSvc, layerId));
    const bool pending = layerId.startsWith(QLatin1String("draft.")) && m_impl->m_workbench->hasUnpublishedChanges(layerId);
    const QString srcAsset = PaleoMapLibrary::findSourceMapAsset(catalog, ver.id);
    bool saveAsNew = params.value(QStringLiteral("saveAsNew"), srcAsset.isEmpty()).toBool();
    if (!params.contains(QStringLiteral("saveAsNew")) && !srcAsset.isEmpty()) {
      if (!askStoreTargetAction(this, catalog->assetById(srcAsset).displayName, &saveAsNew))
        return;
    }
    PaleoMapLibrary::StoreEditedRequest req;
    req.versionId = ver.id;
    req.targetAssetId = srcAsset;
    req.saveAsNew = saveAsNew;
    req.layerEditable = editable;
    req.pendingRegistration = pending;
    req.titleOverride = params.value(QStringLiteral("title")).toString();
    const auto res = PaleoMapLibrary::storeEdited(catalog, m_impl->m_layerSvc, req);
    if (!res.ok) {
      PaleoNotify::warning(this, tr("存入图库"), res.error);
      paleo::ui::PaleoNotify::statusHint(this, res.error, 12000);
      return;
    }
    const QString msg = res.createdNewAsset
                            ? tr("已另存为古地理图库新图件（%1）").arg(res.assetId)
                            : tr("已存为来源图件新版本（%1）").arg(res.versionId);
    paleo::ui::PaleoNotify::statusHint(this, msg, 12000);
    syncAreaMaps();
  });

  connect(page->listPanel(), &DataListPanel::normalizePaleomapsRequested, this,
          [this, syncAreaMaps](const QStringList &ids) {
    auto *catalog = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
    if (!catalog || catalog->refusesWrites()) return;
    for (const QString &id : ids) {
      if (PaleoMapLibrary::versionHasManualEdits(catalog->currentVersion(id))) {
        const QString msg = tr("图件「%1」当前版本含人工编辑成果，已拒绝重新整理三级相以免覆盖人工成果")
                                .arg(catalog->assetById(id).displayName);
        PaleoNotify::warning(this, tr("三级相整理"), msg);
        paleo::ui::PaleoNotify::statusHint(this, msg, 12000);
        return;
      }
    }
    const auto directory = catalog->projectDir(); const auto sequence = catalog->mutationSeq();
    QString microField;
    if (!showNormalizeDialog(this, ids.size(), &microField)) return;
    if (!m_impl->m_previewDoc || m_impl->m_previewDoc->catalog() != catalog || catalog->projectDir() != directory || catalog->mutationSeq() != sequence) {
      PaleoNotify::warning(this, tr("三级相整理未开始"), tr("工程或目录已变化，请重新选择图件")); return;
    }
    PaleoMapLibrary::Request request; request.assetIds = ids; request.microfaciesField = microField;
    const auto importResult = PaleoMapLibrary::importMaps(catalog, m_impl->m_layerSvc, m_impl->m_taskSvc, request, this,
        [this, syncAreaMaps](const PaleoMapLibrary::Result &result) {
      const auto message = result.cancelled ? tr("三级相整理已取消")
          : tr("三级相整理：处理 %1 项，内容未变 %2 项，问题 %3 项").arg(result.assets.size()).arg(result.unchanged).arg(result.errors.size());
      paleo::ui::PaleoNotify::statusHint(this, message, 15000);
      if (!result.errors.isEmpty()) PaleoNotify::warning(this, tr("三级相整理"), message + "\n" + result.errors.join("\n"));
      if (!result.assets.isEmpty()) syncAreaMaps();
    });
    paleo::ui::PaleoNotify::statusHint(this, importResult ? tr("正在后台整理三级相与纹理，可在任务中心取消") : importResult.message(), 15000);
  });

  connect(page, &DataPage::importRequested, this, [this, syncAreaMaps](const QString &kind) {
    if (kind != "paleomap" && kind != "paleomap_folder") return;
    QString blocked;
    if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      blocked = tr("请先打开工程");
    else if (m_impl->m_projectSvc->isOpening())
      blocked = tr("工程正在打开，请稍候");
    else if (isProjectReadOnly())
      blocked = tr("当前工程只读，无法导入古地理图");
    if (!blocked.isEmpty()) {
      PaleoNotify::warning(this, tr("导入古地理图"), blocked);
      paleo::ui::PaleoNotify::statusHint(this, blocked, 8000);
      return;
    }
    const auto session = m_impl->m_projectSvc->sessionId();
    auto *catalog = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
    PaleoMapLibrary::Request request;
    QString preferredHorizon;
    ImportSourceDialog source(kind, this);
    bool pickedFromAreaModel = false;
    if (kind == QLatin1String("paleomap") && PaleoMapLibrary::hasAreaModelMaps(catalog)) {
      if (auto *box = source.findChild<QDialogButtonBox *>()) {
        auto *areaBtn = box->addButton(tr("从数据底座选取…"), QDialogButtonBox::ActionRole);
        areaBtn->setObjectName(QStringLiteral("importFromAreaModelBtn"));
        connect(areaBtn, &QPushButton::clicked, &source, [&] {
          PaleoMapLibrary::AreaMapCandidate picked;
          if (!pickAreaModelMapDialog(&source, catalog, &picked)) return;
          request.files = {picked.absSourceFile};
          request.titleOverride = picked.mapName;
          preferredHorizon = picked.stratigraphicNames.value(0);
          pickedFromAreaModel = true;
          source.reject();
        });
      }
    }
    const int srcCode = source.exec();
    if (m_impl->m_projectSvc->sessionId() != session) return;
    if (!pickedFromAreaModel) {
      if (srcCode != QDialog::Accepted) return;
      request.folder = source.folder();
      request.files = source.files();
    }
    if (request.folder.isEmpty() && request.files.isEmpty()) return;
    const QString activeHorizon = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
    const paleo::strat::UnitSelection activeUnit = m_impl->m_selection ? m_impl->m_selection->activeUnit() : paleo::strat::UnitSelection{};
    const QString projectDir = catalog ? catalog->projectDir() : QString();
    if (!showPaleomapImportSettingsDialog(this, preferredHorizon, activeHorizon, activeUnit, projectDir, pickedFromAreaModel, &request))
      return;
    if (m_impl->m_projectSvc->sessionId() != session || isProjectReadOnly()) {
      PaleoNotify::warning(this, tr("导入古地理图"), tr("工程已变化，请重新选择资料。")); return;
    }
    const auto importResult = PaleoMapLibrary::importMaps(catalog, m_impl->m_layerSvc, m_impl->m_taskSvc, request, this,
        [this, syncAreaMaps](const PaleoMapLibrary::Result &result) {
      const auto message = result.cancelled ? tr("古地理图导入已取消") : tr("已导入 %1 项，内容未变 %2 项，问题 %3 项").arg(result.assets.size()).arg(result.unchanged).arg(result.errors.size());
      paleo::ui::PaleoNotify::statusHint(this, message, 15000);
      if (!result.errors.isEmpty()) PaleoNotify::warning(this, tr("古地理图导入"), message + "\n" + result.errors.join("\n"));
      if (!result.assets.isEmpty()) syncAreaMaps();
    });
    paleo::ui::PaleoNotify::statusHint(this, importResult ? tr("古地理图正在后台导入，可在任务中心查看或取消") : importResult.message(), 15000);
  });
}
