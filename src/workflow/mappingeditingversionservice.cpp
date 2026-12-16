// 层：功能
// MappingEditingVersionService 的编辑版本保存/恢复编排。宿主 feature/geometry
// 扫描、版本登记与井属性写入仍留在宿主债面能力中，经 Hooks 在 owner 线程回调；
// 本 TU 不直接出现宿主地图 API 符号。
#include "mappingeditingversionservice.h"

#include "../catalog/datacatalog.h"
#include "../metadata/editsavejournal.h"

#include <QScopeGuard>

MappingEditingVersionService::MappingEditingVersionService(QObject *parent)
    : QObject(parent) {}

void MappingEditingVersionService::setHooks(const Hooks &hooks) {
  m_hooks = hooks;
}

void MappingEditingVersionService::bind(CatalogQuery catalog, const QString &projectDir) {
  m_catalog = catalog;
  m_projectDir = projectDir;
  // 保存是同步编排，没有可跨工程泄漏的在飞 worker。m_savingDrafts 不在
  // rebind 清空：record/productReady 允许同线程重入，若旧工程保存仍在调用栈
  // 上，互斥必须继续挡住同一 draft 的嵌套保存直到外层返回。
}

bool MappingEditingVersionService::hooksBound() const {
  return m_hooks.ready && m_hooks.horizon && m_hooks.versionForLayer &&
         m_hooks.registerVersion && m_hooks.syncWellAttributes &&
         m_hooks.committedWorkingRevision &&
         m_hooks.hasPendingExplanationAdoption && m_hooks.workingLayerState;
}

MappingEditingVersionService::WorkingLayerState
MappingEditingVersionService::layerState(const QString &draftId) const {
  return m_hooks.workingLayerState ? m_hooks.workingLayerState(draftId)
                                   : WorkingLayerState{};
}

bool MappingEditingVersionService::reserveEditSave(const QString &draftId,
                                                   QString *newToken) const {
  if (m_projectDir.isEmpty())
    return false;
  QString token;
  bool created = false;
  if (!EditSaveJournal(m_projectDir, draftId).reserve(token, created))
    return false;
  if (newToken)
    *newToken = created ? token : QString{};
  return true;
}

void MappingEditingVersionService::discardEditSaveReservation(
    const QString &draftId, const QString &token) const {
  if (m_projectDir.isEmpty())
    return;
  EditSaveJournal(m_projectDir, draftId).clear(token);
}

MappingEditingVersionService::EditSaveStage
MappingEditingVersionService::pendingEditSave(const QString &draftId) const {
  if (m_projectDir.isEmpty())
    return EditSaveStage::Idle;
  const auto record = EditSaveJournal(m_projectDir, draftId).read();
  if (record.state == EditSaveJournal::State::Absent ||
      record.state == EditSaveJournal::State::InvalidLocation)
    return EditSaveStage::Idle;
  if (record.state == EditSaveJournal::State::Ready && m_hooks.versionForLayer &&
      m_hooks.versionForLayer(draftId)
              .extra.value(QStringLiteral("edit_save_token"))
              .toString() == record.token)
    return EditSaveStage::WellSync;
  // journal 已就绪但无法证明版本已登记时，一律按 Registration 保守处理：
  // 宁可继续阻止导出/删除，也不能把未登记工作副本误判为干净。
  return EditSaveStage::Registration;
}

bool MappingEditingVersionService::saveEditingVersion(const QString &draftId,
                                                      QString *error) {
  if (error)
    error->clear();
  const auto reject = [error](const QString &message) {
    if (error)
      *error = message;
    return false;
  };
  if (!draftId.startsWith(QStringLiteral("draft.")))
    return reject(tr("只有人工编辑副本可以保存编辑版本"));
  if (!hooksBound())
    return reject(tr("编辑版本工作流未绑定"));
  if (!m_hooks.ready(m_hooks.horizon(draftId), error))
    return false;
  if (!m_catalog || m_projectDir.isEmpty())
    return reject(tr("请先打开可写工程"));
  if (m_catalog->refusesWrites())
    return reject(tr("当前工程只读，无法保存图件版本"));
  const EditSaveJournal journal(m_projectDir, draftId);
  const auto state = journal.read().state;
  if (state == EditSaveJournal::State::InvalidLocation)
    return reject(tr("无法定位工作副本保存记录"));
  if (layerState(draftId).editable && pendingEditSave(draftId) != EditSaveStage::WellSync)
    return reject(tr("请先点击“保存编辑”提交当前编辑，再保存图件版本"));
  if (m_savingDrafts.contains(draftId))
    return reject(tr("正在保存该工作副本"));
  m_savingDrafts.insert(draftId);
  const auto cleanup = qScopeGuard([this, draftId] { m_savingDrafts.remove(draftId); });
  QString token;
  if (state == EditSaveJournal::State::Corrupt)
    return reject(tr("工作副本的保存记录损坏，无法继续登记"));
  bool created = false;
  if (!journal.reserve(token, created))
    return reject(tr("工作副本已落盘，但无法写入版本登记记录"));
  // The token is part of the immutable version. A restart between publication and
  // projection resumes the same version, even if the editable layer has since changed.
  auto saved = m_hooks.versionForLayer(draftId);
  QString why;
  const bool resumingSync = saved.extra.value(QStringLiteral("edit_save_token")).toString() == token;
  if (!resumingSync) {
    if (!m_hooks.registerVersion(draftId, token, &why)) {
      emit displayChanged(draftId);
      return reject(tr("工作副本已保存，成果版本未登记。%1").arg(why));
    }
    saved = m_hooks.versionForLayer(draftId);
  }
  if (saved.extra.value(QStringLiteral("edit_save_token")).toString() == token &&
      !m_hooks.syncWellAttributes(saved, &why)) {
    emit displayChanged(draftId);
    return reject(tr("成果版本 %1 已登记，井属性尚未同步。%2").arg(saved.id, why));
  }
  if (resumingSync) {
    const auto revision = m_hooks.committedWorkingRevision(draftId);
    if (revision.isEmpty())
      return reject(tr("成果版本 %1 已同步，无法读取工作副本来核对最新修订。").arg(saved.id));
    if (saved.extra.value(QStringLiteral("edit_revision")).toString() != revision ||
        m_hooks.hasPendingExplanationAdoption(draftId)) {
      if (!journal.renew(token))
        return reject(tr("成果版本 %1 已同步，工作副本还有未登记的修订，更新保存记录失败。").arg(saved.id));
      emit displayChanged(draftId);
      return reject(tr("成果版本 %1 已同步，工作副本还有更新的修订，请登记当前工作副本。").arg(saved.id));
    }
  }
  if (!journal.clear(token))
    return reject(tr("成果版本 %1 已登记，保存记录尚未清理，可重试。").arg(saved.id));
  emit displayChanged(draftId);
  return true;
}

bool MappingEditingVersionService::hasUnpublishedEdits(const QString &draftId) const {
  if (pendingEditSave(draftId) == EditSaveStage::Registration)
    return true;
  if (!m_hooks.workingLayerState)
    return true; // 查询能力缺失时保守按有未发布编辑处理。
  const auto state = layerState(draftId);
  return state.editable || state.observerUnpublished;
}

bool MappingEditingVersionService::hasUnpublishedChanges(const QString &draftId) const {
  if (pendingEditSave(draftId) != EditSaveStage::Idle)
    return true;
  if (!m_hooks.hasPendingExplanationAdoption || !m_hooks.workingLayerState)
    return true; // 查询能力缺失时保守按有未发布修改处理。
  if (m_hooks.hasPendingExplanationAdoption(draftId))
    return true;
  const auto state = layerState(draftId);
  return state.modified || state.observerUnpublished;
}
