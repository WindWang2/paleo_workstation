// 层：数据
#pragma once
#include "agentseismic3ddisplaycontract.h"

#include <QJsonObject>
#include <QString>
#include <functional>

// services/agentseismic3ddisplayaccess.h — M5：主三维地震场景的宿主访问接口
//（纯 Qt、header-only）。生产实现位于视图 typed adapter，由组装根与 owner 一起注入
// workflow；本接口不提供查找/创建/打开面板、加载体或任意 QObject 属性调用。
//
// list/get/inspect 只同步读取现有元数据或当前缓存中的有限点。五个修改方法先收到
// 已完整校验的窄 patch（patch 不含 view_ref/content_ref/state_token）：返回空对象表示
// 已受理异步，done 必须在 GUI 线程恰好交付一次完整终态；返回非空对象则是同步终态，
// 不得再调用 done。cancelPending 只作废旧回执/等待，不回滚已经发生的可见事实。

namespace paleo::agent::seismic3ddisplay {

class Access
{
public:
    virtual ~Access() = default;

    // 空串=当前可调用；非空为稳定机器原因。精确工具名由编排器先行分类。
    virtual QString unavailabilityReason(const QString &name) const = 0;

    using Completion = std::function<void(QJsonObject)>;

    virtual QJsonObject list(const QJsonObject &request) = 0;
    // pageRequest 仅含 sections/cursor/limit；viewRef 已单独解码。
    virtual QJsonObject get(const QString &viewRef, const QJsonObject &pageRequest) = 0;
    // request 含 view/content/plane 引用、1..64 个 row/column 点及可选 cursor。
    virtual QJsonObject inspect(const QJsonObject &request) = 0;

    virtual QJsonObject setCamera(const QString &viewRef, const QString &contentRef,
                                  const QString &stateToken, const QJsonObject &patch,
                                  const Completion &done) = 0;
    virtual QJsonObject setRender(const QString &viewRef, const QString &contentRef,
                                  const QString &stateToken, const QJsonObject &patch,
                                  const Completion &done) = 0;
    virtual QJsonObject setTransfer(const QString &viewRef, const QString &contentRef,
                                    const QString &stateToken, const QJsonObject &patch,
                                    const Completion &done) = 0;
    virtual QJsonObject setOverlays(const QString &viewRef, const QString &contentRef,
                                    const QString &stateToken, const QJsonObject &patch,
                                    const Completion &done) = 0;
    virtual QJsonObject clearOverrides(const QString &viewRef, const QString &contentRef,
                                       const QString &stateToken, const Completion &done) = 0;

    virtual void cancelPending() {}
};

} // namespace paleo::agent::seismic3ddisplay
