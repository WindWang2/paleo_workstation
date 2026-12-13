// 层：功能
// 编辑版本保存 façade/宿主适配：MappingWorkbench 公共 API 原样保留，
// EditSaveJournal 两阶段状态机与保存重入互斥委托 MappingEditingVersionService
//（#978 批 5）。本 TU 不恢复宿主地图类型；工作图层状态由既有地图债面 TU 的
// editingVersionLayerState 窄口类型擦除后注入。
#include "mappingworkbench.h"

#include <memory>

void MappingWorkbench::wireEditingVersionService() {
  m_editingVersionService = std::make_unique<MappingEditingVersionService>(this);
  MappingEditingVersionService::Hooks hooks;
  hooks.ready = [this](const QString &horizon, QString *error) {
    return readyForAnalysisResult(horizon, error);
  };
  hooks.horizon = [this](const QString &layerId) {
    return declaration(layerId).horizon;
  };
  hooks.versionForLayer = [this](const QString &layerId) {
    return versionForLayer(layerId);
  };
  hooks.registerVersion = [this](const QString &layerId, const QString &token,
                                 QString *error) {
    return registerEditingVersion(layerId, token, error);
  };
  hooks.syncWellAttributes = [this](const CatalogVersion &version, QString *error) {
    return syncSavedWellAttributes(version, error);
  };
  hooks.committedWorkingRevision = [this](const QString &layerId) {
    return committedWorkingRevision(layerId);
  };
  hooks.hasPendingExplanationAdoption = [this](const QString &layerId) {
    return hasPendingExplanationAdoption(layerId);
  };
  hooks.workingLayerState = [this](const QString &layerId) {
    return editingVersionLayerState(layerId);
  };
  m_editingVersionService->setHooks(hooks);
  connect(m_editingVersionService.get(), &MappingEditingVersionService::displayChanged,
          this, &MappingWorkbench::displayChanged);
}

bool MappingWorkbench::reserveEditSave(const QString &id, QString *newToken) const {
  return m_editingVersionService->reserveEditSave(id, newToken);
}

void MappingWorkbench::discardEditSaveReservation(const QString &id, const QString &token) const {
  m_editingVersionService->discardEditSaveReservation(id, token);
}

MappingWorkbench::EditSaveStage MappingWorkbench::pendingEditSave(const QString &id) const {
  return m_editingVersionService->pendingEditSave(id);
}

bool MappingWorkbench::saveEditingVersion(const QString &id, QString *error) {
  return m_editingVersionService->saveEditingVersion(id, error);
}
