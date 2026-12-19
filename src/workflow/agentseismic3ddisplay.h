// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>

#include "../services/agentseismic3ddisplayaccess.h"

class QTimer;

// workflow/agentseismic3ddisplay.h — M5：三维显示与缓存检查原子的纯编排器。
// 本层不触达 QWidget/QGIS：严格合同先于 provider，同步只读直接转发；修改按单实例
// 单在途受理，显式 busy、有限截止、回执恰一次，并用代次抵御 cancel、owner 销毁、
// rebind 与迟到/重复回调。超时/取消只终结工具等待，不把已应用显示伪装成已撤销。

namespace paleo::agent::seismic3ddisplay {

QJsonObject seismic3DDisplayResult(bool ok, const QString &code,
                                   const QJsonObject &facts = {});

class PALEO_DOMAIN_WORKFLOW_EXPORT AgentSeismic3DDisplay : public QObject
{
    Q_OBJECT
public:
    explicit AgentSeismic3DDisplay(QObject *parent = nullptr);
    ~AgentSeismic3DDisplay() override;

    // access 与存活 owner 必须成对供给；更换供给会作废旧在途回执。
    void setAccess(Access *access, QObject *owner);
    QString unavailabilityReason(const QString &name) const;

    using Completion = std::function<void(bool ok, const QJsonObject &payload)>;
    void run(const QString &name, const QJsonObject &args, const Completion &done);

    // 会话/宿主失效：不回调查看已取消调用，由 Runner 自己报告 stale/cancelled。
    void cancel();
    // 测试注入短截止；非正数恢复默认，正值最大不超过 kMutationDeadlineMs。
    void setMutationDeadlineMs(int ms);

private:
    QJsonObject dispatchMutation(const QString &name, const QString &viewRef,
                                 const QString &contentRef, const QString &stateToken,
                                 const QJsonObject &patch, const Completion &done);
    void finishMutation(quint64 serial, quint64 generation, const QJsonObject &payload);
    void clearActive();
    void ownerGone();

    Access *m_access = nullptr;
    QPointer<QObject> m_accessOwner;
    quint64 m_requestSerial = 0;
    quint64 m_activeSerial = 0;
    quint64 m_activeGeneration = 0;
    quint64 m_generation = 0;
    Completion m_activeDone;
    QString m_activeTool;
    QTimer *m_deadline = nullptr;
    int m_mutationDeadlineMs = kMutationDeadlineMs;
};

} // namespace paleo::agent::seismic3ddisplay
