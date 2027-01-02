// 层：视图
#include "datalist.h"
#include "../dialogs/dataexportdialog.h"
#include "domain/workspace/dataitemref.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/host/viewregistry.h"
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include "../paleotheme.h"
#include "../paleoicons.h"
#include <QToolButton>
#include "../../workflow/dataexportworkflow.h"
#include "../../services/paleotaskservice.h"
#include "../../services/previewdoc.h" // m_doc->… 成员调用需完整类型
#include "datalistops.h"
#include "../../catalog/datacatalog.h"
#include "../../workflow/dataopscommandservice.h"
#include "dataops/dataopsexport.h"
#include "dataops/dataopstypes.h"
#include "dataopspanelops.h"
#include "dataops/dataopsselection.h"
#include "dataopsviews.h"

#include <QAction>
#include <QCursor>
#include <QDesktopServices>
#include <QDialog>
#include <QFileInfo>
#include "../paleoprompt.h"
#include <QLineEdit>
#include <QMenu>
#include <QTableWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include "../dialogs/depthanchordialog.h"
#include "../notifications/paleonotify.h"
#include <QUrl>
#include "wellattachmentpanel.h"
#include "../../workflow/wellattachmentops.h"

#include <cmath>

namespace {
void addOpenWithViewSubmenu(QMenu *menu,
                            DataListPanel *panel,
                            paleo::workspace::ViewRegistry *registry,
                            const QString &assetId,
                            const QString &effectiveType)
{
  if (!menu || !panel || !registry || assetId.isEmpty())
    return;
  using namespace paleo::workspace;
  const DataItemRef ref{QString::fromLatin1(DataItemKinds::kCatalogAsset), assetId, {}, {}};
  const auto matches = registry->matchingDescriptors(ref, effectiveType);
  QList<ViewTypeDescriptor> openable;
  for (const ViewTypeDescriptor &desc : matches) {
    const auto role = desc.matchDataItem(ref, effectiveType).role;
    if (role == ViewBindingRole::Primary || role == ViewBindingRole::Secondary)
      openable.append(desc);
  }
  if (openable.isEmpty())
    return;
  QMenu *openWith = menu->addMenu(DataListPanel::tr("打开方式"));
  openWith->setObjectName(QStringLiteral("openWithViewMenu"));
  for (int i = 0; i < openable.size(); ++i) {
    const ViewTypeDescriptor &desc = openable.at(i);
    const QString label = i == 0 ? DataListPanel::tr("%1（默认）").arg(desc.displayName) : desc.displayName;
    QAction *act = openWith->addAction(label);
    act->setObjectName(QStringLiteral("openWithView.") + desc.viewTypeId);
    const QString viewTypeId = desc.viewTypeId;
    QObject::connect(act, &QAction::triggered, panel, [panel, assetId, viewTypeId] {
      panel->notifyOpenAssetWithViewRequested(assetId, viewTypeId);
    });
  }
  openWith->addSeparator();
  auto *splitRightAct = openWith->addAction(DataListPanel::tr("右侧同屏打开"));
  splitRightAct->setObjectName(QStringLiteral("openAssetSplitRightAction"));
  QObject::connect(splitRightAct, &QAction::triggered, panel, [panel, assetId] {
    panel->notifyOpenAssetSplitRightRequested(assetId);
  });
}

void addOverlayOnMapAction(QMenu *menu,
                           DataListPanel *panel,
                           const QString &assetId,
                           const QString &effectiveType)
{
  static const QSet<QString> kOverlayTypes{
      QStringLiteral("source_sink_system"),   QStringLiteral("paleogeographic_map"),
      QStringLiteral("existing_paleomap"),    QStringLiteral("facies_polygons"),
      QStringLiteral("edited_facies"),        QStringLiteral("composed_facies"),
      QStringLiteral("single_factor_raster"), QStringLiteral("contour_lines"),
      QStringLiteral("seismic_prediction"),   QStringLiteral("facies_fusion_raster"),
      QStringLiteral("horizon"),              QStringLiteral("horizon_grid"),
      QStringLiteral("boundary"),             QStringLiteral("fault_set"),
      QStringLiteral("fault"),                QStringLiteral("fault_polygons"),
      QStringLiteral("seismic_volume"),       QStringLiteral("well_head"),
      QStringLiteral("geojson"),              QStringLiteral("vector"),
      QStringLiteral("raster"),               QStringLiteral("shapefile")};
  if (!menu || !panel || assetId.isEmpty() || !kOverlayTypes.contains(effectiveType))
    return;
  auto *overlayAct = menu->addAction(DataListPanel::tr("叠加到当前地图（辅助参考）"));
  overlayAct->setObjectName(QStringLiteral("overlayAssetOnMapAction"));
  QObject::connect(overlayAct, &QAction::triggered, panel, [panel, assetId] {
    panel->notifyOverlayAssetOnMapRequested(assetId);
  });
}

void addPaleomapEditAndSplitActions(QMenu *menu,
                                    DataListPanel *panel,
                                    const QString &assetId,
                                    const QString &effectiveType,
                                    bool writable)
{
  static const QSet<QString> kEditableTypes{
      QStringLiteral("paleogeographic_map"), QStringLiteral("existing_paleomap"),
      QStringLiteral("facies_polygons"),     QStringLiteral("edited_facies"),
      QStringLiteral("composed_facies")};
  if (kEditableTypes.contains(effectiveType)) {
    auto *editMapAct = menu->addAction(DataListPanel::tr("在地图上编辑此古地理图"));
    editMapAct->setObjectName(QStringLiteral("editPaleomapOnMapAction"));
    editMapAct->setEnabled(writable);
    if (!writable) editMapAct->setToolTip(DataListPanel::tr("工程处于只读模式"));
    QObject::connect(editMapAct, &QAction::triggered, panel, [panel, assetId] {
      panel->notifyEditPaleomapOnMapRequested(assetId);
    });
  }
}

const char *contextMenuActionTitle(const QString &key)
{
  static const struct { const char *key; const char *text; } kTitles[] = {
    {"openPreview", QT_TR_NOOP("打开预览")},
    {"renameAsset", QT_TR_NOOP("重命名数据对象…")},
    {"showVersions", QT_TR_NOOP("版本与回滚…")},
    {"gridHorizon", QT_TR_NOOP("网格化…")},
    {"editTops", QT_TR_NOOP("编辑分层…")},
    {"editDepthAnchor", QT_TR_NOOP("编辑锚深…")},
    {"openPreviewAll", QT_TR_NOOP("批量打开预览（前 8 项）")},
    {"attachToEntity", QT_TR_NOOP("挂接到实体…")},
    {"detachLink", QT_TR_NOOP("解除挂接")},
    {"setPrimary", QT_TR_NOOP("设为主关联")},
    {"editRole", QT_TR_NOOP("调整资料归属与用途…")},
    {"transferLink", QT_TR_NOOP("转移到其它实体…")},
    {"addTag", QT_TR_NOOP("打标签…")},
    {"changeType", QT_TR_NOOP("改类型…")},
    {"exportManifest", QT_TR_NOOP("导出清单 CSV/JSON…")},
    {"removeSoft", QT_TR_NOOP("删除（可恢复）…")},
    {"removeFromCatalog", QT_TR_NOOP("从目录移除（保留文件）…")},
    {"showInFolder", QT_TR_NOOP("在文件管理器中显示")},
    {"openExternal", QT_TR_NOOP("用系统程序打开")},
    {"renameEntity", QT_TR_NOOP("重命名实体…")},
    {"editCoords", QT_TR_NOOP("编辑坐标/备注…")},
    {"deleteEntity", QT_TR_NOOP("删除实体…")},
    {"focusEntities", QT_TR_NOOP("定位选中实体")},
    {"selectAll", QT_TR_NOOP("全选可见项")},
    {"invertSelection", QT_TR_NOOP("反选")},
    {"showRecycleBin", QT_TR_NOOP("可回收清单…")},
  };
  for (const auto &t : kTitles)
    if (key == QLatin1String(t.key))
      return t.text;
  return nullptr;
}

bool openAssetPathExternally(PreviewDocService *doc, const QSet<QString> &ids, bool folderOnly)
{
  if (ids.isEmpty() || !doc || !doc->catalog())
    return false;
  const QString id = *ids.constBegin();
  QString abs;
  if (!folderOnly) {
    for (const CatalogVersion &v : doc->catalog()->versionsForAsset(id))
      if (v.stage == QLatin1String("RAW")) {
        abs = doc->absolutePathForVersion(v);
        break;
      }
  }
  if (abs.isEmpty())
    abs = doc->absolutePathForVersion(doc->catalog()->currentVersion(id));
  if (abs.isEmpty())
    return false;
  return QDesktopServices::openUrl(
      QUrl::fromLocalFile(folderOnly ? QFileInfo(abs).absolutePath() : abs));
}
} // namespace

void DataListPanel::notifyOverlayAssetOnMapRequested(const QString &assetId)
{
  emit overlayAssetOnMapRequested(assetId);
}

void DataListPanel::notifyEditPaleomapOnMapRequested(const QString &assetId)
{
  emit editPaleomapOnMapRequested(assetId);
}

void DataListPanel::notifyOpenAssetSplitRightRequested(const QString &assetId)
{
  emit openAssetSplitRightRequested(assetId);
}

void DataListPanel::notifyOpenAssetWithViewRequested(const QString &assetId, const QString &viewTypeId)
{
  emit openAssetWithViewRequested(assetId, viewTypeId);
}

void DataListPanel::setViewRegistry(paleo::workspace::ViewRegistry *registry)
{
  m_viewRegistry = registry;
}

void DataListPanel::batchAttachToEntity()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid())
    return;
  EntityPickerDialog dlg(this);
  dlg.loadEntities(m_ctx.cat, m_entityOv, QString());
  if (dlg.exec() != QDialog::Accepted)
    return;
  const QString target = dlg.selectedEntityId();
  if (target.isEmpty())
    return;
  applyEntityDrop(QStringList(ids.values()), target);
}

void DataListPanel::batchChangeType()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid())
    return;
  // 类型词表 = 库内类型 ∪ 标准规范类型词表（不含关联角色 "tops"）。
  QStringList vocab;
  for (const AssetRowInfo &r : m_rows)
    if (!vocab.contains(r.effectiveType) && !r.effectiveType.isEmpty())
      vocab << r.effectiveType;
  vocab << paleo::dataops::standardChangeTypeVocabulary();
  vocab.removeDuplicates();
  vocab.sort();
  QStringList names;
  for (const QString &id : ids)
  {
    const CatalogAsset a = m_ctx.cat->assetById(id);
    names << a.displayName;
  }
  BatchTypeDialog dlg(names, vocab, this);
  dlg.setNote(tr("改型写入视图层改写表（可撤销，可清除回原型）；catalog 资产"
                 "记录的类型字段不动。"));
  if (dlg.exec() != QDialog::Accepted)
    return;
  const QString newType = dlg.chosenType();
  if (newType.isEmpty())
    return;
  // P1-W4/W6：不再「先改 store 再包装命令」——服务先保存前态、一次侧车提交，
  // 回执确认后界面才更新与报成功。
  const paleo::dataops::BatchReceipt receipt = m_cmdSvc.setTypeOverrides(
      QStringList(ids.constBegin(), ids.constEnd()), newType);
  QStringList failures;
  QSet<QString> changedIds;
  for (const paleo::dataops::ReceiptItem &it : receipt.items)
  {
    if (it.outcome == paleo::dataops::OpOutcome::FailedRecovered ||
        it.outcome == paleo::dataops::OpOutcome::FailedPartial)
      failures << QStringLiteral("%1: %2").arg(it.targetId, it.reason);
    if (it.outcome == paleo::dataops::OpOutcome::Changed)
      changedIds.insert(it.targetId);
  }

  QVector<AssetRowInfo> updatedRows;
  // 先写回行快照，类型过滤和虚拟视图才能读取同一个有效类型。
  if (m_virtualView && !changedIds.isEmpty())
    for (AssetRowInfo &row : m_rows)
      if (changedIds.contains(row.assetId)) {
        row.effectiveType = newType;
        updatedRows.append(row);
      }

  // 方向 52 B 线：增量通道更新——若虚拟视图在用，走 updateRows 增量发射
  // dataChanged 保留滚动；但改型会改变类型过滤/按类型排序下的行集与表视图
  // 的类型列，增量通道表达不了行进出——必须重算过滤口径（图标/分组视图
  // 由此拿到过滤后的行集，不再喂全量行破坏当前过滤态），同页时重灌表体
  // 保选区。无虚拟视图或全量重构时回落 refreshAssetTable。
  if (m_virtualView && !updatedRows.isEmpty())
  {
    m_virtualView->updateRows(updatedRows);
    m_tableDirty = true; // 类型列文案按新行快照重灌（samePage 不挡脏标记）
    applyListFilter();
    refreshAssetTree(); // 同步重分类导航树（树不可见时自动标脏）
    emit entityRefreshRequested();
  }
  else
  {
    refreshAssetTable();
    emit entityRefreshRequested();
  }

  const QString typeLabel = PaleoFolderConfirm::folderTypeLabel(newType);
  if (receipt.changedCount() > 0 && m_history)
    m_history->push(tr("批量改类型 → %1（%2 项）").arg(typeLabel).arg(receipt.changedCount()));
  if (!failures.isEmpty())
  {
    showBatchFailureDetail(this, tr("批量改类型"), failures);
    emit statusMessage(receiptStatusText(receipt));
  }
  else if (receipt.changedCount() > 0)
    emit statusMessage(tr("已把 %1 个资产类型改为 %2（可撤销）")
                           .arg(receipt.changedCount())
                           .arg(typeLabel));
  else
    emit statusMessage(receiptStatusText(receipt));
}

void DataListPanel::batchRemoveSoft()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid() || m_ctx.cat->refusesWrites())
    return;
  // D5.5：软删可撤销——确认说明这一点（不是破坏性删除）。
  if (!PaleoNotify::ask(this, tr("删除数据"),
                        tr("将选中的 %1 项数据删除到可回收清单？\n"
                           "（软删：可从「可回收清单」恢复，可撤销；"
                           "catalog 记录保留）").arg(ids.size())))
    return;
  removeAssetsSoft(QStringList(ids.constBegin(), ids.constEnd()));
}

// 软删执行面（树多选与井附件面板 removeRequested 共用）：单命令批量
//（一次落盘、整组可撤销）。
void DataListPanel::removeAssetsSoft(const QStringList &assetIds)
{
  using namespace paleo::dataops;
  if (assetIds.isEmpty())
    return;
  // P1-W6：软删走命令服务——提交失败/只读不再谎报「已移除（可撤销）」。
  const BatchReceipt r = m_cmdSvc.softRemove(assetIds, tr("批量移除"));
  refreshAssetTable(); // 批次一次收口（原 pushCommand 附带刷新，不能丢）
  emit entityRefreshRequested();
  if (r.changedCount() > 0 && m_history)
    m_history->push(tr("批量移除 %1 项（软删）").arg(r.changedCount()));
  // 成功文案仅在确有变更且无任何失败/拒绝时出现（守卫整批拒绝不得报「已移除」）。
  if (r.changedCount() > 0 && !r.anyFailure() && !r.historyInvalidated &&
      r.rejectedCount() == 0)
    emit statusMessage(tr("已移除 %1 个资产到可回收清单（可撤销）")
                           .arg(r.changedCount()));
  else
    emit statusMessage(receiptStatusText(r));
}

// 井附件管理面板（方向 79）：树「岩心照片 (N)」双击跳转入口。面板按需
// 创建（非模态、复用同一实例），软删意图回本命令栈执行。
void DataListPanel::showWellAttachments(const QString &wellId)
{
  if (!m_ctx.valid())
    return;
  if (!m_attachments)
  {
    m_attachments = new WellAttachmentPanel(m_ctx.cat, &m_recycle, this);
    // #773：缩略图解码走任务服务专用池（可取消/退出排空），不用全局池。
    m_attachments->setTaskService(m_doc ? m_doc->taskService() : nullptr);
    connect(m_attachments, &WellAttachmentPanel::removeRequested, this,
            [this](const QStringList &ids) {
              if (PaleoNotify::ask(
                      this, tr("移除附件"),
                      tr("把 %1 个附件移入可回收清单？\n"
                         "（软删：可从「可回收清单」恢复，可撤销；"
                         "磁盘文件不动）").arg(ids.size())))
              {
                removeAssetsSoft(ids);
                m_attachments->refresh();
                refreshAssetTable();
              }
            });
  }
  m_attachments->setWell(wellId);
}

void DataListPanel::buildSearchActions(QWidget *searchRow, QHBoxLayout *layout, QWidget *advanced)
{
  auto *row = new QWidget(advanced); row->setObjectName("dataAssetActions");
  auto *actions = new QGridLayout(row); actions->setContentsMargins(0, 0, 0, 0);
  actions->setSpacing(PaleoTheme::tokens().spacingXs);
  actions->setColumnStretch(0, 1);
  actions->setColumnStretch(1, 1);
  qobject_cast<QVBoxLayout *>(advanced->layout())->insertWidget(0, row);
  auto *exportData = new QToolButton(row);
  exportData->setObjectName("dataExportButton");
  exportData->setText(tr("导出数据…"));
  exportData->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  exportData->setToolTip(tr("导出所选数据；未选择时导出筛选后的可见数据"));
  connect(exportData, &QToolButton::clicked, this, &DataListPanel::batchExportData);
  actions->addWidget(exportData, 0, 0);
  auto *remove = new QToolButton(row);
  remove->setObjectName("dataDeleteButton"); remove->setText(tr("删除…"));
  remove->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  const QString removeActionTip = tr("删除选中数据到可回收清单，可撤销或恢复；永久清理在可回收清单中操作");
  remove->setToolTip(removeActionTip);
  remove->setEnabled(false);
  // §35/D-11（full-audit-20261020）：禁用必须带 reason tooltip。
  connect(this, &DataListPanel::selectionCountChanged, remove, [this, remove, removeActionTip](int count, int) {
    const bool writable = m_doc && m_doc->catalog() && !m_doc->catalog()->refusesWrites();
    remove->setEnabled(count > 0 && writable);
    remove->setToolTip(count <= 0    ? tr("请先在列表中选择数据")
                       : !writable   ? tr("工程只读，不能删除")
                                     : removeActionTip);
  });
  connect(remove, &QToolButton::clicked, this, &DataListPanel::batchRemoveSoft);
  actions->addWidget(remove, 0, 1);
  auto *normalize = new QToolButton(row);
  normalize->setObjectName("dataNormalizePaleomapButton"); normalize->setText(tr("三级相…"));
  normalize->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  const QString normalizeActionTip = tr("将选中现有古地理图整理为相／亚相／微相，使用系统纹理");
  normalize->setToolTip(normalizeActionTip);
  normalize->setEnabled(false);
  // §35/D-11：启用条件可见——需选中现有古地理图且工程可写（DESIGN 2026-10-19）。
  connect(this, &DataListPanel::selectionCountChanged, normalize, [this, normalize, normalizeActionTip](int, int) {
    bool enabled = false;
    const bool writable = m_doc && m_doc->catalog() && !m_doc->catalog()->refusesWrites();
    if (writable)
      for (const auto &id : currentAssetSelection())
        enabled |= m_doc->catalog()->assetById(id).type == "paleogeographic_map";
    normalize->setEnabled(enabled);
    normalize->setToolTip(enabled                  ? normalizeActionTip
                          : !writable              ? tr("工程只读，不能整理三级相")
                          : currentAssetSelection().isEmpty() ? tr("请先在列表中选择数据")
                                                    : tr("选中现有古地理图后可用"));
  });
  connect(normalize, &QToolButton::clicked, this, &DataListPanel::normalizeSelectedPaleomaps);
  actions->addWidget(normalize, 1, 0);
  auto *recycle = new QToolButton(row); recycle->setObjectName("dataRecycleButton");
  recycle->setText(tr("可回收清单…")); recycle->setToolTip(tr("恢复已删除数据，或永久删除选中数据及其受管配套文件"));
  recycle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  connect(recycle, &QToolButton::clicked, this, &DataListPanel::showRecycleBin);
  actions->addWidget(recycle, 1, 1);
  auto *options = new QToolButton(searchRow);
  options->setObjectName(QStringLiteral("dataListOptionsButton"));
  options->setIcon(PaleoIcons::shellIcon(QStringLiteral("navigation/sliders-horizontal"), 16));
  options->setIconSize(QSize(16, 16));
  options->setAutoRaise(true);
  options->setFixedSize(PaleoTheme::tokens().spacingLg, PaleoTheme::tokens().spacingLg);
  options->setToolTip(tr("展开筛选、视图、排序与标签选项"));
  options->setAccessibleName(options->toolTip());
  options->setCheckable(true);
  layout->addWidget(options);
  connect(options, &QToolButton::toggled, advanced, &QWidget::setVisible);
  organizeAdvancedOptionsDrawer(advanced);
}

void DataListPanel::batchExportData()
{
  if (!m_doc || !m_doc->catalog() || !m_doc->catalog()->isOpen()) {
    emit statusMessage(tr("请先打开工程")); return;
  }
  QStringList ids = currentAssetSelection().values();
  if (ids.isEmpty())
    for (const auto &row : m_filteredRows) ids << row.assetId;
  ids.removeDuplicates(); ids.sort();
  if (ids.isEmpty()) { emit statusMessage(tr("当前没有可导出的数据")); return; }
  const auto directory = m_doc->catalog()->projectDir();
  const auto session = m_doc->taskService() ? m_doc->taskService()->session() : 0;
  DataExportDialog dialog(m_doc->catalog(), ids, m_doc->taskService(), this);
  if (dialog.exec() != QDialog::Accepted) return;
  if (m_doc->catalog()->projectDir() != directory || !m_doc->taskService() || m_doc->taskService()->session() != session) {
    emit statusMessage(tr("工程已切换，请重新选择导出数据")); return;
  }
  QString error;
  auto *task = startDataExport(m_doc->catalog(), m_doc->taskService(), dialog.request(), this,
      [this, directory](const paleo::exporting::Result &result) {
    if (!m_doc || !m_doc->catalog() || m_doc->catalog()->projectDir() != directory) return;
    if (result.cancelled) { emit statusMessage(tr("数据导出已取消")); return; }
    const auto summary = tr("数据导出：成功 %1 项，问题 %2 项\n%3")
        .arg(result.succeeded).arg(result.failures.size()).arg(result.directory);
    emit statusMessage(summary);
    if (!result.error.isEmpty() || !result.failures.isEmpty())
      PaleoNotify::warning(this, tr("数据导出结果"), summary + "\n" + result.error + "\n" + result.failures.join("\n"));
    else PaleoNotify::report(this, tr("数据导出完成"), summary + "\n" + result.warnings.join("\n"));
  }, &error);
  emit statusMessage(task ? tr("数据正在后台导出，可在任务中心查看进度或取消") : error);
}

void DataListPanel::batchExportManifest()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  QVector<AssetRowInfo> rows;
  for (const AssetRowInfo &r : m_rows)
    if (ids.isEmpty() || ids.contains(r.assetId))
      rows.append(r);
  if (rows.isEmpty())
    return;
  const QString path = exportRowsToFile(this, rows);
  if (!path.isEmpty())
    emit statusMessage(tr("清单已导出：%1").arg(path));
}

void DataListPanel::batchOpenPreview()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty())
    return;
  const auto plan = batchOpenPreviewPlan(QStringList(ids.values()));
  for (const QString &id : plan.first)
    emit assetActivated(id);
  if (plan.second > 0)
    emit statusMessage(tr("已打开前 %1 项预览；其余 %2 项未打开（防标签爆炸）")
                           .arg(plan.first.size()).arg(plan.second));
}

void DataListPanel::batchAddTag()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid())
    return;
  PaleoPrompt::TextOptions opt;
  opt.allowEmpty = true; // 与原 QInputDialog 一致：确认空标签仍交给批量服务判定
  const auto entered = PaleoPrompt::getText(this, tr("打标签"),
                                            tr("标签名（选中 %1 个资产）:").arg(ids.size()), opt);
  if (!entered)
    return;
  const QString tag = *entered;
  // P1-W4：预写 store + N 次落盘已移除——服务先保存前态、单次侧车提交，
  // 回执确认后再报成功与「可撤销」。
  const paleo::dataops::BatchReceipt r =
      m_cmdSvc.addTags(QStringList(ids.constBegin(), ids.constEnd()), tag);
  refreshAssetTable();   // N 项一次收口刷新
  emit entityRefreshRequested();
  if (r.changedCount() > 0 && m_history)
    m_history->push(tr("打标签「%1」（%2 项）").arg(tag).arg(r.changedCount()));
  if (r.anyFailure() || r.historyInvalidated)
    emit statusMessage(receiptStatusText(r));
  else if (r.changedCount() > 0)
    emit statusMessage(tr("已给 %1 个资产打标签「%2」（可撤销）")
                           .arg(r.changedCount())
                           .arg(tag));
  else
    emit statusMessage(tr("标签未变化（已存在或为空）"));
}

// P1-W6：拖到标签（树拖放意图）——与批量打标签同一服务路径：单次侧车提交、
// 回执确认后再报成功与「可撤销」（失败不再谎报）。
void DataListPanel::handleAssetsDroppedOnTag(const QStringList &assetIds,
                                             const QString &tag)
{
  using namespace paleo::dataops;
  const BatchReceipt r = m_cmdSvc.addTags(assetIds, tag);
  refreshAssetTable(); // 多选打标签一次收口刷新
  emit entityRefreshRequested();
  if (r.changedCount() > 0 && m_history)
    m_history->push(tr("打标签「%1」（%2 项）").arg(tag).arg(r.changedCount()));
  if (r.anyFailure() || r.historyInvalidated)
    emit statusMessage(receiptStatusText(r));
  else if (r.changedCount() > 0)
    emit statusMessage(tr("已给 %1 个资产打标签「%2」（可撤销）")
                           .arg(r.changedCount())
                           .arg(tag));
  else
    emit statusMessage(tr("标签未变化（已存在或为空）"));
}

void DataListPanel::detachSingleAssetLink()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid())
    return;
  // 单操作语义：排序后首个选中资产的第一条已决链接（与服务侧确定序一致，
  // 多选时文案素材与实际操作对象不漂移）。
  QStringList ordered(ids.constBegin(), ids.constEnd());
  ordered.sort();
  for (const QString &id : ordered)
    for (const EntityAssetLink &l : m_ctx.cat->linksForAsset(id))
      if (!l.unresolved)
      {
        const QString asset = id, entity = l.entityId;
        const BatchReceipt r = m_cmdSvc.detachLinks(QStringList(ids.constBegin(), ids.constEnd()));
        refreshAssetTable(); // 单操作同样收口刷新（原 pushCommand 附带）
        emit entityRefreshRequested();
        if (r.changedCount() > 0)
          emit statusMessage(tr("已解挂 %1→%2（可撤销）").arg(asset, entity));
        else
          emit statusMessage(receiptStatusText(r));
        return;
      }
  emit statusMessage(tr("选中资产没有已决关联"));
}

void DataListPanel::setPrimaryForSelection()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid())
    return;
  // 前主关联的冻结与恢复由服务/命令侧承担（跨资产）。
  const BatchReceipt r = m_cmdSvc.setPrimary(QStringList(ids.constBegin(), ids.constEnd()));
  refreshAssetTable(); // 单操作同样收口刷新（原 pushCommand 附带）
  emit entityRefreshRequested();
  if (r.changedCount() > 0)
  {
    const QString id = r.items.isEmpty() ? QString() : r.items.first().targetId;
    emit statusMessage(tr("已把 %1 设为主关联（可撤销）").arg(id));
  }
  else
    emit statusMessage(receiptStatusText(r));
}

void DataListPanel::editDepthAnchorForSelection()
{
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid() || ids.size() != 1)
    return;
  const QString assetId = *ids.constBegin();
  const CatalogVersion v = m_ctx.cat->currentVersion(assetId);
  if (v.id.isEmpty())
  {
    emit statusMessage(tr("该附件没有版本可编辑"));
    return;
  }
  // 标题语境：挂接井名（core/lab_analysis 任一已决链接）。
  QString wellName;
  for (const EntityAssetLink &l : m_ctx.cat->linksForAsset(assetId))
    if (!l.unresolved && !l.entityId.isEmpty())
    {
      wellName = m_ctx.cat->entityById(l.entityId).name;
      break;
    }
  const QVariant depth = v.extra.value(QLatin1String("depthMd"));
  const bool hasAnchor =
      depth.isValid() && depth.toDouble() > 0.0 && std::isfinite(depth.toDouble());
  PaleoDepthAnchorDialog::Context ctx;
  ctx.wellName = wellName;
  ctx.fileName = v.fileName.isEmpty() ? m_ctx.cat->assetById(assetId).displayName
                                      : v.fileName;
  ctx.hasAnchor = hasAnchor;
  ctx.currentDepth = hasAnchor ? depth.toDouble() : 0.0;
  ctx.anchorSource = v.extra.value(QLatin1String("depthMd#source")).toString();
  ctx.imagePath = m_doc ? m_doc->absolutePathForVersion(v) : QString();

  PaleoDepthAnchorDialog::Result res;
  if (!PaleoDepthAnchorDialog::prompt(this, ctx, &res))
    return;
  paleo::WellAttachmentOps ops(m_ctx.cat);
  paleo::DepthInputStatus st = paleo::DepthInputStatus::Ok;
  QString err;
  const bool ok =
      ops.setDepthAnchor(v.id, res.clear ? QString() : QString::number(res.depth),
                         &st, &err);
  if (!ok)
  {
    const QString reason = paleo::WellAttachmentOps::reasonText(st);
    emit statusMessage(tr("锚深更新失败：%1").arg(reason.isEmpty() ? err : reason));
    return;
  }
  if (m_history)
    m_history->push(tr("锚深编辑 %1：%2 → %3")
                        .arg(assetId,
                             hasAnchor ? QString::number(depth.toDouble(), 'f', 2)
                                       : tr("未锚定"),
                             res.clear ? tr("未锚定")
                                       : QString::number(res.depth, 'f', 2)));
  refreshAssetTable();
  emit entityRefreshRequested();
  emit statusMessage(res.clear
                         ? tr("已清除锚深（%1 回到未锚定，可随时再补）").arg(ctx.fileName)
                         : tr("已更新锚深：%1 → %2 m").arg(ctx.fileName).arg(res.depth));
}

void DataListPanel::editRoleForSelection()
{
  editAssociationForSelection();
}

void DataListPanel::showAssetContextMenu(QObject *source, const QPoint &pos)
{
  using namespace paleo::dataops;
  if (source == m_tree && tryShowSeismicSectionContextMenu(pos))
    return;
  // 选择集（右键不改变选择——Qt 菜单口径：右键在选中项上保持多选）。
  const SelectionMix mix = currentSelectionMix();
  ContextMenuSpec spec;
  spec.hasAssets = !mix.assetIds.isEmpty();
  spec.hasEntities = !mix.entityIds.isEmpty();
  spec.assetCount = int(mix.assetIds.size());
  spec.entityCount = mix.entityIds.size();
  if (spec.assetCount == 1)
  {
    const QString id = *mix.assetIds.constBegin();
    for (const AssetRowInfo &r : m_rows)
      if (r.assetId == id)
      {
        spec.singleAssetUnresolved = r.unresolved;
        spec.singleAssetResolved = !r.entityNames.isEmpty();
        spec.singleAssetIsHorizon = r.effectiveType == QLatin1String("horizon");
        spec.singleAssetIsTops = r.effectiveType == QLatin1String("well_stratification");
        spec.singleAssetIsImage = r.effectiveType == QLatin1String("image_reference");
        break;
      }
  }
  spec.hasRecycleEntries = !m_recycle.entries().isEmpty();
  const QStringList keys = contextMenuActions(spec);
  if (keys.isEmpty())
    return;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("dataContextMenu"));
  bool hasPaleomap = false;
  if (m_doc && m_doc->catalog()) for (const auto &id : mix.assetIds)
    hasPaleomap |= m_doc->catalog()->assetById(id).type == "paleogeographic_map";
  bool hasOpenWithMenu = false;
  if (mix.assetIds.size() == 1) {
    const QString singleId = *mix.assetIds.constBegin();
    QString effType;
    for (const AssetRowInfo &r : m_rows)
      if (r.assetId == singleId) { effType = r.effectiveType; break; }
    addOpenWithViewSubmenu(&menu, this, m_viewRegistry.data(), singleId, effType);
    hasOpenWithMenu = menu.findChild<QMenu *>(QStringLiteral("openWithViewMenu")) != nullptr;
    const bool writable = m_doc && m_doc->catalog() && !m_doc->catalog()->refusesWrites();
    addPaleomapEditAndSplitActions(&menu, this, singleId, effType, writable);
    appendOverlayToOpenViewsSubmenu(
        &menu,
        paleo::workspace::DataItemRef{
            QString::fromLatin1(paleo::workspace::DataItemKinds::kCatalogAsset), singleId, {}, {}},
        effType);
    if (!m_openViewsProvider && !menu.findChild<QMenu *>(QStringLiteral("overlayToOpenViewsMenu")))
      addOverlayOnMapAction(&menu, this, singleId, effType);
    auto *graph = menu.addAction(tr("查看资料关联图谱"));
    connect(graph, &QAction::triggered, this, [this, id = *mix.assetIds.constBegin()] { emit graphRequested(id); });
    menu.addSeparator();
  } else if (mix.assetIds.isEmpty() && mix.entityIds.size() == 1) {
    appendSingleWellEntityContextActions(&menu, mix.entityIds.front());
  }
  if (hasPaleomap) {
    auto *normalize = menu.addAction(tr("整理三级相与系统纹理…"));
    normalize->setObjectName("normalizePaleomapsAction");
    normalize->setEnabled(!m_doc->catalog()->refusesWrites());
    connect(normalize, &QAction::triggered, this, &DataListPanel::normalizeSelectedPaleomaps);
    menu.addSeparator();
  }
  for (const QString &key : keys) {
    if (hasOpenWithMenu && key == QLatin1String("openPreview"))
      continue;
    if (const char *text = contextMenuActionTitle(key)) {
      QAction *act = menu.addAction(tr(text));
      act->setData(key);
      if (mix.assetIds.size() == 1 && key == QLatin1String("editRole"))
        act->setObjectName(QStringLiteral("editAssetAssociation"));
    }
  }
  if (!mix.assetIds.isEmpty() || (m_vdbUpload && !mix.entityIds.isEmpty())) {
    menu.addSeparator();
    if (!mix.assetIds.isEmpty()) {
      auto *exportData = menu.addAction(tr("导出数据／制作源数据…"));
      exportData->setData("exportData");
    }
    if (m_vdbUpload && (!mix.assetIds.isEmpty() || !mix.entityIds.isEmpty())) {
      auto *vdbUpload = menu.addAction(tr("添加到 VDB 上传清单"));
      vdbUpload->setObjectName(QStringLiteral("addToVdbUploadAction"));
      vdbUpload->setData(QStringLiteral("addToVdbUpload"));
    }
  }
  QWidget *src = qobject_cast<QWidget *>(source);
  const QPoint global = src ? src->mapToGlobal(pos) : QCursor::pos();
  QAction *picked = menu.exec(global);
  if (!picked)
    return;
  const QString key = picked->data().toString();
  if (key == QLatin1String("exportData"))
    batchExportData();
  else if (key == QLatin1String("addToVdbUpload"))
    requestVdbUploadForSelection();
  else if (key == QLatin1String("openPreview") || key == QLatin1String("openPreviewAll"))
    batchOpenPreview();
  else if (key == QLatin1String("renameAsset"))
    renameSelectedAsset();
  else if (key == QLatin1String("showVersions"))
    showVersionTable();
  else if (key == QLatin1String("gridHorizon"))
    emit gridHorizonRequested(*mix.assetIds.constBegin()); // 意图信号回壳（视图不干活）
  else if (key == QLatin1String("editTops"))
    emit topsEditRequested(*mix.assetIds.constBegin()); // 意图信号回壳（视图不干活）
  else if (key == QLatin1String("editDepthAnchor"))
    editDepthAnchorForSelection(); // 方向 79：图片附件锚深后补编辑
  else if (key == QLatin1String("attachToEntity"))
    batchAttachToEntity();
  else if (key == QLatin1String("detachLink"))
    detachSingleAssetLink();
  else if (key == QLatin1String("setPrimary"))
    setPrimaryForSelection();
  else if (key == QLatin1String("editRole"))
  {
    if (mix.assetIds.size() == 1)
      editAssociationForSelection();
    else
      editRoleForSelection();
  }
  else if (key == QLatin1String("transferLink"))
    batchAttachToEntity(); // 转移 = 选目标实体（与挂接同一对话框）
  else if (key == QLatin1String("addTag"))
    batchAddTag();
  else if (key == QLatin1String("changeType"))
    batchChangeType();
  else if (key == QLatin1String("exportManifest"))
    batchExportManifest();
  else if (key == QLatin1String("removeSoft"))
    batchRemoveSoft();
  else if (key == QLatin1String("removeFromCatalog"))
    removeFromCatalogKeepFiles();
  else if (key == QLatin1String("showInFolder")) {
    if (!openAssetPathExternally(m_doc, currentAssetSelection(), true))
      emit statusMessage(tr("无法在文件管理器中显示该资料"));
  } else if (key == QLatin1String("openExternal")) {
    if (!openAssetPathExternally(m_doc, currentAssetSelection(), false))
      emit statusMessage(tr("没有可用系统程序打开的文件"));
  }
  else if (key == QLatin1String("renameEntity"))
    emit entityRenameRequested(mix.entityIds.isEmpty() ? QString() : mix.entityIds.front());
  else if (key == QLatin1String("editCoords"))
    emit entityRenameRequested(mix.entityIds.isEmpty() ? QString() : mix.entityIds.front());
  else if (key == QLatin1String("deleteEntity"))
    emit entityDeleteRequested(mix.entityIds.isEmpty() ? QString() : mix.entityIds.front());
  else if (key == QLatin1String("focusEntities"))
    emit entitiesFocusRequested(mix.entityIds);
  else if (key == QLatin1String("selectAll"))
    selectAllVisibleAssets();
  else if (key == QLatin1String("invertSelection"))
    invertAssetSelection();
  else if (key == QLatin1String("showRecycleBin"))
    showRecycleBin();
}

void DataListPanel::focusModuleCategory(const QString &moduleId) {
  if (!m_tree)
    return;
  QStringList roots, childHints;
  if (moduleId == QLatin1String("correlation")) {
    roots << tr("测井") << tr("地震");
    childHints << tr("层位");
  } else if (moduleId == QLatin1String("predict") || moduleId == QLatin1String("constraint")) {
    roots << tr("测井");
  } else if (moduleId == QLatin1String("seismic")) {
    roots << tr("地震");
    childHints << tr("地震剖面");
  } else if (moduleId == QLatin1String("compose") || moduleId == QLatin1String("validate")) {
    roots << tr("成果图件") << tr("源汇系统");
  } else {
    roots << tr("工区概况");
  }
  QTreeWidgetItem *firstMatch = nullptr;
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
    QTreeWidgetItem *item = m_tree->topLevelItem(i);
    if (!item) continue;
    const QString txt = item->text(0);
    for (const QString &prefix : roots) {
      if (txt.startsWith(prefix)) {
        item->setExpanded(true);
        if (!firstMatch) firstMatch = item;
        for (int c = 0; c < item->childCount(); ++c) {
          QTreeWidgetItem *ch = item->child(c);
          if (!ch) continue;
          for (const QString &hint : childHints)
            if (ch->text(0).startsWith(hint))
              ch->setExpanded(true);
        }
        break;
      }
    }
  }
  if (firstMatch)
    m_tree->scrollToItem(firstMatch, QAbstractItemView::PositionAtTop);
}
