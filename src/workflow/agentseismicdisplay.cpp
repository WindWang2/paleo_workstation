// 层：功能
#include "agentseismicdisplay.h"
#include "../ai/chat/seismicdisplaytools.h"

#include <QJsonArray>
#include <QPointer>

// workflow/agentseismicdisplay.cpp — L2：地震剖面导航与显示原子编排实现。
//
// 本层只编排：工具合同走 ai/chat/seismicdisplaytools 的严格档，动作经宿主访问
// 接口委托；select_slice 的有限截止与请求号结案在视图侧（主剖面 dock 的请求号
// 钩子），本层只保证回执恰一次与迟到回执按请求代次丢弃。回执统一带
// contract=paleo.seismic-display.v1；错误用稳定 code，不把模型文本当可执行内容。

namespace paleo::agent::seismicdisplay {

QJsonObject seismicDisplayResult(bool ok, const QString &code, const QJsonObject &facts) {
  QJsonObject payload;
  payload.insert(QStringLiteral("ok"), ok);
  payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
  if (!code.isEmpty())
    payload.insert(QStringLiteral("code"), code);
  for (auto it = facts.constBegin(); it != facts.constEnd(); ++it)
    payload.insert(it.key(), it.value());
  return payload;
}

AgentSeismicDisplay::AgentSeismicDisplay(QObject *parent) : QObject(parent) {}

void AgentSeismicDisplay::setAccess(Access *access, QObject *owner) {
  if (access && !owner)
    access = nullptr; // 无 owner 无法守卫寿命：诚实缺位优于悬垂可用性
  if (m_access && (m_access != access || m_accessOwner != owner))
    cancel(); // 旧供给的在途 select 作废（不回调）
  m_access = access;
  m_accessOwner = owner;
  // owner 先于在途 select 的晚回执消失（主窗关闭等）：只作废本编排器的在途回执登记，
  // 不回调——owner 的 destroyed 触发时其派生类成员已析构，回调 done 反而悬垂。
  if (m_accessOwner)
    connect(m_accessOwner, &QObject::destroyed, this, &AgentSeismicDisplay::ownerGone,
            Qt::UniqueConnection);
}

void AgentSeismicDisplay::ownerGone() {
  ++m_generation;
  m_activeSerial = 0;
  m_activeDone = {};
}

QString AgentSeismicDisplay::unavailabilityReason(const QString &name) const {
  if (!isSeismicDisplayTool(name))
    return QStringLiteral("tool_not_found");
  if (!m_access || m_accessOwner.isNull())
    return QStringLiteral("seismic_display_provider_unavailable");
  return m_access->unavailabilityReason(name);
}

void AgentSeismicDisplay::cancel() {
  ++m_generation;
  m_activeSerial = 0;
  m_activeDone = {};
  // 视图侧的在途取片回执一并作废：只关闭回执，不取消 dock 任务、不回滚已发生的显示事实。
  if (m_access && !m_accessOwner.isNull())
    m_access->cancelPending();
}

void AgentSeismicDisplay::finishSelect(quint64 serial, const QJsonObject &payload) {
  if (serial != m_activeSerial || !m_activeDone)
    return; // 已超时/被作废/被顶替：迟到或重复回执不产生第二终态
  const Completion done = m_activeDone;
  m_activeSerial = 0;
  m_activeDone = {};
  done(payload.value(QStringLiteral("ok")).toBool(false), payload);
}

void AgentSeismicDisplay::run(const QString &name, const QJsonObject &args,
                              const Completion &done) {
  if (!isSeismicDisplayTool(name) || !done) {
    if (done)
      done(false, seismicDisplayResult(false, QStringLiteral("tool_not_found")));
    return;
  }
  {
    QString field;
    const QString code = validateSeismicDisplayArguments(name, args, &field);
    if (!code.isEmpty()) {
      QJsonObject facts;
      if (!field.isEmpty())
        facts.insert(QStringLiteral("field"), field);
      done(false, seismicDisplayResult(false, code, facts));
      return;
    }
  }
  if (!m_access || m_accessOwner.isNull()) {
    done(false, seismicDisplayResult(false, QStringLiteral("seismic_display_provider_unavailable")));
    return;
  }
  if (const QString reason = m_access->unavailabilityReason(name); !reason.isEmpty()) {
    done(false, seismicDisplayResult(false, reason));
    return;
  }

  const QString viewRef = args.value(QStringLiteral("view_ref")).toString();
  const QString contentRef = args.value(QStringLiteral("content_ref")).toString();
  const QString stateToken = args.value(QStringLiteral("state_token")).toString();
  if (name == QLatin1String(kViewListTool) || name == QLatin1String(kViewGetTool) ||
      name == QLatin1String(kSetRenderTool) || name == QLatin1String(kSetGainTool) ||
      name == QLatin1String(kSetViewportTool) || name == QLatin1String(kClearOverridesTool)) {
    // 同步工具：Access 的回执即终态（runner 的 finishActive 统一异步投递）。
    QJsonObject payload;
    if (name == QLatin1String(kViewListTool))
      payload = m_access->list(args);
    else if (name == QLatin1String(kViewGetTool)) {
      QJsonObject axisPage;
      for (const char *key : {"axis", "axis_cursor", "axis_page_size"})
        if (args.contains(QLatin1String(key)))
          axisPage.insert(QLatin1String(key), args.value(QLatin1String(key)));
      payload = m_access->get(viewRef, axisPage);
    } else if (name == QLatin1String(kSetRenderTool))
      payload = m_access->setRender(viewRef, contentRef, stateToken, args);
    else if (name == QLatin1String(kSetGainTool))
      payload = m_access->setGain(viewRef, contentRef, stateToken, args);
    else if (name == QLatin1String(kSetViewportTool))
      payload = m_access->setViewport(viewRef, contentRef, stateToken, args);
    else
      payload = m_access->clearOverrides(viewRef, contentRef, stateToken);
    if (!payload.contains(QStringLiteral("contract")))
      payload.insert(QStringLiteral("contract"), QLatin1String(kContract));
    done(payload.value(QStringLiteral("ok")).toBool(false), payload);
    return;
  }

  // ---- select_slice：沿主剖面原生取片通道异步导航（有限截止在视图侧）----
  ++m_requestSerial; // 同刻单在途：新请求顶替旧请求（旧 done 不再触发）
  const quint64 serial = m_requestSerial;
  m_activeSerial = serial;
  m_activeDone = done;
  const int generation = m_generation;
  // 回执闭包会被视图侧挂起表持有到晚回执——QPointer 守卫编排器寿命，防止其
  // 先于主窗析构时晚回执触达悬垂 this。
  const QPointer<AgentSeismicDisplay> guard(this);
  QJsonObject sync = m_access->selectSlice(
      viewRef, stateToken, args.value(QStringLiteral("axis")).toString(),
      args.value(QStringLiteral("line_number")).toInt(),
      [this, guard, serial, generation](const QJsonObject &payload) {
        if (!guard || generation != m_generation)
          return; // 编排器已销毁 / 已被 cancel 作废
        finishSelect(serial, payload);
      });
  if (sync.isEmpty())
    return; // 已受理异步（终态经回调恰一次）
  m_activeSerial = 0; // 同步拒绝/幂等：无异步在途，立即终态
  m_activeDone = {};
  if (!sync.contains(QStringLiteral("contract")))
    sync.insert(QStringLiteral("contract"), QLatin1String(kContract));
  done(sync.value(QStringLiteral("ok")).toBool(false), sync);
}

} // namespace paleo::agent::seismicdisplay
