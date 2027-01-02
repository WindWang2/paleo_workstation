// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QList>
#include <QObject>
#include <QString>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <memory>

#include "layereditrollback.h"

class QgsProject;
class QgsVectorLayer;
class QgsGeometry;
class PaleoProjectStore;
class QgisConstraintEditSession;

// qgis/ — QgisEditingService wraps QgsVectorLayer edit sessions.
// Rules: an edit session marks the layer busy in PaleoProjectStore (tool
// gating shows "editing in progress"); commit goes through store.enqueueWrite
// (single-writer discipline); rollback frees the layer.
class PALEO_DATA_GIS_EXPORT QgisEditingService : public QObject, public LayerEditRollback
{
  Q_OBJECT
  public:
    explicit QgisEditingService(PaleoProjectStore *store, QObject *parent = nullptr);
    ~QgisEditingService() override;
    void setUndoDepth(int depth);
    int undoDepth() const { return m_undoDepth; }
    QString availabilityError(const QgsVectorLayer *layer) const;
    static bool isConstraintLayer(const QgsVectorLayer *layer);
    static bool isExclusiveLayer(const QgsVectorLayer *layer);
    static QString pendingEditSummary(const QgsVectorLayer *layer);

    bool beginEdit(QgsVectorLayer *layer, QString *error = nullptr);   // startEditing + markBusy("edit")
    bool commitEdit(QgsVectorLayer *layer, QString *error = nullptr);  // commitChanges via store queue
    bool rollbackEdit(QgsVectorLayer *layer) override;                 // rollBack + markFree
    // 编辑缓冲已由调用方提交（如显式事务 commitChanges(false)+事务提交）：只收尾
    // 编辑会话、释放 busy 并发出 editCommitted，不再触发 provider 写；仍有脏缓冲/
    // 约束会话时返回 false，交由正常 commitEdit/rollbackEdit 路径。
    bool releaseCommittedEdit(QgsVectorLayer *layer);
    // Multi-layer session tracking (plan §2.3): layers started by beginEdit()
    // so PaleoEditingToolbar can adopt them while still refusing foreign sessions.
    bool isServiceSession(const QgsVectorLayer *layer) const;
    QList<QgsVectorLayer *> activeServiceSessions() const;
    // 按 id 回滚（关窗检查链 #1389 用）：图层查找/qobject_cast 收在封装内，
    // 视图侧只传 id 不出现 Qgs 符号（qgis_spread 闸）。图层失踪/非矢量/未编辑
    // 视为已回滚成功（幂等——重复落锤不报错）。
    bool rollbackEditById(const QString &layerId);
    // 无服务实例兜底（测试壳/ bare 面板旧语义）：直接 rollBack，无 markFree 簿记。
    static bool rollbackUnmanagedById(const QString &layerId);
    bool isEditing(QgsVectorLayer *layer) const;

    // 拓扑提交门（docs/QGIS_NATIVE_ADOPTION.md）：几何经原生验证才允许入
    // edit buffer——QgsGeometryValidator（QgisInternal 引擎）出错文本如实
    // 返回，合法/几何为空时回空串。不静默 makeValid：自动修形的结果必须
    // 由人看见再入库，否则编辑结果与用户笔画脱节。
    static QString geometryCommitError(const QgsGeometry &geometry, const QString &what);

    // 避免重叠裁切门：按工程 AvoidIntersectionsMode 调用原生 avoidIntersectionsV2；
    // 允许重叠/非面几何/无交集时返回空串；裁切失败或完全覆盖时返回中文提示。
    static QString applyAvoidIntersections(QgsProject *project, QgsVectorLayer *targetLayer,
                                           QgsGeometry *geometry,
                                           const QSet<qint64> &ignoreFeatureIds = {});

  signals:
    void editStarted(const QString &layerId);
    void editCommitted(const QString &layerId);
    void editRolledBack(const QString &layerId);
    void availabilityChanged();
    void editFailed(const QString &reason);
    // G05：约束编辑保存成功（转发自 QgisConstraintEditSession）。
    void constraintsSaved(const QString &horizon, const QStringList &changedIds,
                          const QStringList &removedIds);

  private:
    void pruneSessions() const;
    void trackServiceSession(QgsVectorLayer *layer);

    QPointer<PaleoProjectStore> m_store;
    int m_undoDepth = 100;
    mutable QSet<QgsVectorLayer *> m_serviceSessions;
    QSet<QgsVectorLayer *> m_watchedSessionLayers;
    QHash<QgsVectorLayer *, std::shared_ptr<QgisConstraintEditSession>> m_constraintSessions;
    QHash<QgsVectorLayer *, QMetaObject::Connection> m_constraintLifetimeConnections;
};
