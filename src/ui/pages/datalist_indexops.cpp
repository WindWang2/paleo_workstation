// 层：视图
// DataListPanel 部分类（datalist_* 拆分先例）：数据对象重命名与索引级删除的
// 处理器。命令走共享 undo 栈；索引级删除不可撤销（确认文案明示）。
#include "datalist.h"
#include "../../workflow/dataopscommandservice.h"
#include "../../workflow/assetops.h"
#include "../notifications/paleonotify.h"
#include "../paleoprompt.h"
#include <QLineEdit>

void DataListPanel::renameSelectedAsset()
{
  using namespace paleo::dataops;
  const QSet<QString> ids = currentAssetSelection();
  if (ids.size() != 1 || !m_ctx.valid() || m_ctx.cat->refusesWrites())
    return;
  const QString id = *ids.constBegin();
  const QString prev = m_ctx.cat->assetById(id).displayName;
  if (prev.isEmpty())
    return;
  PaleoPrompt::TextOptions opt;
  opt.text = prev;
  opt.acceptText = tr("重命名");
  const auto entered = PaleoPrompt::getText(this, tr("重命名数据对象"),
                                            tr("新名称（物理文件名不变）："), opt);
  if (!entered)
    return;
  const QString next = entered->trimmed();
  if (next.isEmpty() || next == prev)
    return;
  // P1-W6：重命名走命令服务（守卫+回执确认后再报成功）。
  const paleo::dataops::BatchReceipt r = m_cmdSvc.renameAsset(id, next);
  refreshAssetTable(); // 单操作同样收口刷新（原 pushCommand 附带）
  emit entityRefreshRequested();
  if (r.changedCount() > 0)
  {
    if (m_history)
      m_history->push(tr("重命名 %1 → %2").arg(prev, next));
    emit statusMessage(tr("已重命名为「%1」（可撤销）").arg(next));
  }
  else
    emit statusMessage(receiptStatusText(r));
}

void DataListPanel::removeFromCatalogKeepFiles()
{
  const QSet<QString> ids = currentAssetSelection();
  if (ids.isEmpty() || !m_ctx.valid() || m_ctx.cat->refusesWrites())
    return;
  if (!PaleoNotify::ask(this, tr("从目录移除（保留文件）"),
                        tr("将从目录移除 %1 项数据对象的索引记录（含挂接关系）：\n"
                           "· 所有本地文件一律不动（外链源文件与工程内受管副本均保留）；\n"
                           "· 工程内受管副本将成为孤立文件，可在存储治理中查看与回收；\n"
                           "· 此操作不可撤销——如需可恢复，请改用「删除（可恢复）…」。\n"
                           "确定继续？").arg(ids.size())))
    return;
  QString err;
  const QStringList list(ids.constBegin(), ids.constEnd());
  if (!paleo::assetops::removeAssetsKeepFiles(m_ctx.cat, list, &err))
  {
    PaleoNotify::warning(this, tr("从目录移除失败"), err);
    return;
  }
  if (m_history)
    m_history->push(tr("从目录移除 %1 项（保留文件）").arg(list.size()));
  emit statusMessage(tr("已从目录移除 %1 项索引记录；文件均未改动").arg(list.size()));
}
