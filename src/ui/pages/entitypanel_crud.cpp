// 层：视图
// EntityPanel D4.6 实体 CRUD（新建/重命名/删除；file-budget 拆分自 entitypanel.cpp）

#include "entitypanel.h"
#include "../../workflow/assetassociation.h"
#include "../../workflow/derivationworkflow.h"
#include <QHideEvent>
#include <QSet>
#include <QShowEvent>
#include "datalistops.h"
#include "derivationgraph.h"
#include "pageshared.h"
#include "../paleotheme.h"
#include "../../services/previewdoc_api.h"
#include "../../services/paleotaskservice.h" // F3：GeoJSON 统计任务池路径
#include "../../catalog/datacatalog.h"
#include "../../catalog/entityview.h"
#include "dataopspanelextra.h"
#include "dataopspanelops.h"
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include "../notifications/paleonotify.h"
#include <QDialog>  // 原经 <QMessageBox> 传递引入
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QFile>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <memory>
#include <tuple>

using namespace paleo::pagesinternal;

void EntityPanel::setDerivationWorkflow(DerivationWorkflow *workflow)
{
  if (m_derivationWorkflow == workflow)
    return;
  if (m_derivationWorkflow)
    m_derivationWorkflow->disconnect(this);
  m_derivationWorkflow = workflow;
  if (!m_derivationWorkflow) {
    m_derivationData = {};
    if (m_derivation) {
      paleo::derivation::Graph missing;
      missing.message = tr("血缘查询编排未注入");
      m_derivation->setGraph(missing);
    }
    return;
  }
  connect(m_derivationWorkflow, &DerivationWorkflow::ready, this, [this](const paleo::derivation::Graph &graph) {
    if (!m_derivation) return;
    m_derivationData = graph; m_derivation->setGraph(graph);
    if (!m_graphSelected.isEmpty())
      m_derivation->graphView()->highlight(m_graphSelected,
          paleo::derivation::Service::selectionClosure(nullptr, graph, m_graphSelected));
  });
  refreshDerivation();
}

// P1（data-commands）：共享操作面绑定（含命令服务指针，可空——未接线时
// CRUD 走既有直推路径）。自 entitypanel.cpp 移入（file-budget 只缩不涨）。
void EntityPanel::setSharedOps(const paleo::dataops::DataOpsContext &ctx,
                               paleo::dataops::DataOpsUndoStack *stack,
                               paleo::dataops::OperationsHistory *history,
                               paleo::dataops::DataOpsCommandService *service)
{
  m_ctx = ctx;
  m_stack = stack;
  m_history = history;
  m_cmdSvc = service;
}

void EntityPanel::beginCreateEntity()
{
  using namespace paleo::dataops;
  if (!m_ctx.valid())
  {
    emit statusMessage(tr("工程未打开——无法新建实体"));
    return;
  }
  EntityCreateDialog dlg(this);
  dlg.setStorageContext(m_project);
  // 重名校验（D4.1 同口径：井名唯一性按 catalog 现有名）。
  const QString type = dlg.chosenType();
  Q_UNUSED(type);
  if (dlg.exec() != QDialog::Accepted)
    return;
  const QString name = dlg.chosenName();
  if (name.isEmpty())
  {
    emit statusMessage(tr("实体名不能为空"));
    return;
  }
  for (const CatalogEntity &e : m_ctx.cat->entities(dlg.chosenType()))
  {
    const QString existing = m_ctx.entityOverrides
                                 ? m_ctx.entityOverrides->displayName(e)
                                 : e.name;
    if (existing.compare(name, Qt::CaseInsensitive) == 0)
    {
      PaleoNotify::warning(this, tr("重名"),
                           tr("已存在同名实体「%1」").arg(name));
      return;
    }
  }
  CatalogEntity e;
  e.entityType = dlg.chosenType();
  e.name = name;
  e.hasSurface = e.entityType == QLatin1String("well") ||
                 e.entityType == QLatin1String("planned"); // 计划井带井口坐标
  e.surfaceX = dlg.chosenX();
  e.surfaceY = dlg.chosenY();
  e.id = m_ctx.cat->nextEntityId(e.entityType == QLatin1String("well")
                                     ? QStringLiteral("well")
                                 : e.entityType == QLatin1String("planned")
                                     ? QStringLiteral("planned")
                                     : QStringLiteral("aux"));
  bool undoable = false;
  if (m_cmdSvc)
  {
    // P1-W6：走命令服务（守卫/回执确认后再报成功）。
    const BatchReceipt r = m_cmdSvc->createEntity(e);
    if (r.anyFailure() || r.historyInvalidated || r.changedCount() == 0)
    {
      emit statusMessage(tr("新建实体失败：%1")
                             .arg(r.items.isEmpty() ? tr("未知原因")
                                                    : r.items.first().reason));
      return;
    }
    undoable = r.undoable;
    if (m_history)
      m_history->push(tr("新建实体 %1").arg(name));
  }
  else if (m_stack)
  {
    // finding-130：接住 push() 失败——命令未入栈时不再谎报「已新建（可撤销）」。
    if (!m_stack->push(new EntityCreateCmd(m_ctx, e)))
    {
      emit statusMessage(tr("新建实体失败：%1").arg(m_stack->lastError()));
      return;
    }
    undoable = true;
    if (m_history)
      m_history->push(tr("新建实体 %1").arg(name));
  }
  else
  {
    QString err;
    if (!paleo::assetassociation::addEntity(m_ctx.cat, e, &err))
    {
      emit statusMessage(tr("新建实体失败：%1").arg(err));
      return;
    }
  }
  refresh();
  emit entityRefreshRequested();
  emit statusMessage(undoable ? tr("已新建实体「%1」（可撤销）").arg(name)
                              : tr("已新建实体「%1」").arg(name));
}

void EntityPanel::beginRenameEntity(const QString &entityId)
{
  using namespace paleo::dataops;
  if (!m_ctx.valid())
  {
    emit statusMessage(tr("工程未打开——无法重命名实体"));
    return;
  }
  if (entityId.isEmpty())
  {
    emit statusMessage(tr("未选中实体——无法重命名"));
    return;
  }
  const CatalogEntity e = m_ctx.cat->entityById(entityId);
  if (e.id.isEmpty())
  {
    emit statusMessage(tr("实体已不在目录中——无法重命名"));
    return;
  }
  EntityEditDialog dlg(this);
  dlg.setStorageContext(m_project);
  dlg.loadEntity(e, m_ctx.entityOverrides ? m_ctx.entityOverrides->overrideFor(e.id)
                                          : EntityOverride());
  if (dlg.exec() != QDialog::Accepted)
    return;
  const QString newName = dlg.editedName();
  // D4.1 重名校验：新名不与其它同类实体撞名。
  for (const CatalogEntity &o : m_ctx.cat->entities(e.entityType))
    if (o.id != e.id)
    {
      const QString existing = m_ctx.entityOverrides
                                   ? m_ctx.entityOverrides->displayName(o)
                                   : o.name;
      if (existing.compare(newName, Qt::CaseInsensitive) == 0)
      {
        PaleoNotify::warning(this, tr("重名"),
                             tr("已存在同名实体「%1」").arg(newName));
        return;
      }
    }
  EntityOverride next;
  next.name = newName;
  next.hasCoords = true;
  next.surfaceX = dlg.editedX();
  next.surfaceY = dlg.editedY();
  next.note = dlg.editedNote();
  if (m_cmdSvc)
  {
    // P1-W6：走命令服务（守卫/回执确认后再报成功）。
    const BatchReceipt r = m_cmdSvc->editEntityOverride(
        e.id, next,
        m_ctx.entityOverrides ? m_ctx.entityOverrides->overrideFor(e.id)
                              : EntityOverride(),
        false);
    if (r.anyFailure() || r.historyInvalidated)
    {
      emit statusMessage(tr("实体更新失败：%1")
                             .arg(r.items.isEmpty() ? tr("未知原因")
                                                    : r.items.first().reason));
      return;
    }
    if (r.changedCount() == 0)
    {
      // 幂等命中≠失败：如实提示未变化（旧路径误报成功，两代都不准确）。
      emit statusMessage(tr("实体值未变化"));
      refresh();
      emit entityRefreshRequested();
      return;
    }
    if (m_history)
      m_history->push(tr("编辑实体 %1").arg(newName));
  }
  else if (m_stack)
  {
    // finding-130：接住 push() 失败——不谎报「已更新（可撤销）」。
    if (!m_stack->push(new EntityEditCmd(m_ctx, e.id, next,
                                         m_ctx.entityOverrides
                                             ? m_ctx.entityOverrides->overrideFor(e.id)
                                             : EntityOverride(),
                                         false)))
    {
      emit statusMessage(tr("实体更新失败：%1").arg(m_stack->lastError()));
      return;
    }
    if (m_history)
      m_history->push(tr("编辑实体 %1").arg(newName));
  }
  else
  {
    // finding-130：无栈兜底——直接落 override 并保存（与 EntityEditCmd::redo
    // 同口径）；失败不再谎报成功（m_ctx.valid() 已保证 entityOverrides 非空）。
    m_ctx.entityOverrides->setOverride(e.id, next);
    if (!m_ctx.entityOverrides->save())
    {
      emit statusMessage(tr("实体更新失败：sidecar 写入失败"));
      return;
    }
  }
  refresh();
  emit entityRefreshRequested();
  emit statusMessage(tr("实体「%1」已更新（可撤销）").arg(newName));
}

void EntityPanel::beginDeleteEntity(const QString &entityId)
{
  using namespace paleo::dataops;
  if (!m_ctx.valid())
  {
    emit statusMessage(tr("工程未打开——无法删除实体"));
    return;
  }
  if (entityId.isEmpty())
  {
    emit statusMessage(tr("未选中实体——无法删除"));
    return;
  }
  const CatalogEntity e = m_ctx.cat->entityById(entityId);
  if (e.id.isEmpty())
  {
    emit statusMessage(tr("实体已不在目录中——无法删除"));
    return;
  }
  const int assetCount = int(m_ctx.cat->linksForEntity(entityId).size());
  EntityDeleteDialog dlg(assetCount, this);
  if (dlg.exec() != QDialog::Accepted)
    return;
  QList<DataOpCommand *> parts;
  if (dlg.assetsToRecycle())
  {
    // 资产一并软删。D-01：过滤 unresolved（幽灵回收条目）+ 按资产去重。
    QSet<QString> recycled;
    for (const EntityAssetLink &l : m_ctx.cat->linksForEntity(entityId))
    {
      if (l.unresolved || recycled.contains(l.assetId))
        continue;
      recycled.insert(l.assetId);
      const CatalogAsset a = m_ctx.cat->assetById(l.assetId);
      parts.append(new SoftDeleteCmd(m_ctx, a.id, a.displayName, a.type, true));
    }
  }
  else
  {
    // 保留资产：解除全部关联（可撤销）。
    for (const EntityAssetLink &l : m_ctx.cat->linksForEntity(entityId))
      if (!l.unresolved)
        parts.append(new DetachLinkCmd(m_ctx, l.assetId, l.role, l.entityId));
  }
  // 实体本身：sidecar 软删（可恢复；catalog 无 removeEntity API——GAPS）。
  parts.append(new SoftDeleteCmd(m_ctx, e.id, e.name, e.entityType, true));
  // PW-049：删除实体 = 一条宏命令，一次撤销完整复原。
  if (!m_stack)
  {
    qDeleteAll(parts);
    emit statusMessage(tr("删除实体失败：撤销栈未接线，无法执行可撤销删除"));
    return;
  }
  if (!m_stack->push(new DataOpMacro(tr("删除实体 %1").arg(e.name), parts)))
  {
    emit statusMessage(tr("删除实体失败：%1").arg(m_stack->lastError()));
    refresh();
    return;
  }
  if (m_history)
    m_history->push(tr("删除实体 %1（软删）").arg(e.name));
  refresh();
  emit entityRefreshRequested();
  emit statusMessage(tr("实体「%1」已移入可回收清单（可撤销）").arg(e.name));
}
