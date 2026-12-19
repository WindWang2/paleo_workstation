// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include "../catalog/catalogquery.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <functional>

struct CatalogVersion;

// MappingEditingVersionService — MappingWorkbench 的编辑版本保存/恢复子系统
//（#978 批 5）。
//
// 组件拥有 EditSaveJournal 两阶段状态机（Registration → WellSync）、保存中
// draft 重入互斥与工程上下文。宿主矢量图层、feature/observer 的类型恢复、
// 版本登记和井属性同步仍是宿主能力，经 Hooks 显式注入；本头与编排实现不
// 直接出现宿主地图 API 符号，因此可由窄依赖测试独立驱动。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingEditingVersionService : public QObject {
  Q_OBJECT
public:
  enum class EditSaveStage { Idle, Registration, WellSync };

  // 工作图层状态的类型擦除快照。editable/modified/observerUnpublished 的
  // 语义与既有宿主矢量图层编辑位/修改位及特征身份 observer 发布状态
  // 一一对应，但组件不需要命名那些宿主类型。
  struct WorkingLayerState {
    bool editable = false;
    bool modified = false;
    bool observerUnpublished = false;
  };

  using ReadyHook = std::function<bool(const QString &, QString *)>;
  using HorizonHook = std::function<QString(const QString &)>;
  using VersionForLayerHook = std::function<CatalogVersion(const QString &)>;
  using RegisterVersionHook =
      std::function<bool(const QString &, const QString &, QString *)>;
  using SyncWellAttributesHook =
      std::function<bool(const CatalogVersion &, QString *)>;
  using CommittedWorkingRevisionHook = std::function<QString(const QString &)>;
  using PendingExplanationHook = std::function<bool(const QString &)>;
  using WorkingLayerStateHook =
      std::function<WorkingLayerState(const QString &)>;

  struct Hooks {
    ReadyHook ready;
    HorizonHook horizon;
    VersionForLayerHook versionForLayer;
    RegisterVersionHook registerVersion;
    SyncWellAttributesHook syncWellAttributes;
    CommittedWorkingRevisionHook committedWorkingRevision;
    PendingExplanationHook hasPendingExplanationAdoption;
    WorkingLayerStateHook workingLayerState;
  };

  explicit MappingEditingVersionService(QObject *parent = nullptr);

  void setHooks(const Hooks &hooks);
  // 绑定当前工程上下文。保存路径是同步 owner-thread 编排，无后台 worker；
  // 重绑不要求取消作业，但后续保存/查询一律使用新目录与只读 catalog 句柄。
  void bind(CatalogQuery catalog, const QString &projectDir);

  // EditSaveJournal 单写者入口。reserve 返回 true 且 newToken 非空表示本次
  // 提交创建了新的版本登记预约；空 token 表示沿用崩溃/重试留下的既有预约。
  bool reserveEditSave(const QString &draftId, QString *newToken) const;
  void discardEditSaveReservation(const QString &draftId, const QString &token) const;
  EditSaveStage pendingEditSave(const QString &draftId) const;

  // 保存编辑版本：先登记不可变成果版本，再把测井属性投影到维护表。任何
  // 一步失败都保留 journal token，重进按 token 续跑；公共语义与既有
  // MappingWorkbench::saveEditingVersion 完全一致。
  bool saveEditingVersion(const QString &draftId, QString *error);

  // 未发布状态聚合。查询没有能力 hook 时按保守 true 处理——导出/删除等
  // 调用侧不得因接线缺陷静默放行的确可能存在的未保存修改。
  bool hasUnpublishedEdits(const QString &draftId) const;
  bool hasUnpublishedChanges(const QString &draftId) const;

signals:
  void displayChanged(const QString &layerId);

private:
  bool hooksBound() const;
  WorkingLayerState layerState(const QString &draftId) const;

  Hooks m_hooks;
  CatalogQuery m_catalog;
  QString m_projectDir;
  QSet<QString> m_savingDrafts;
};
