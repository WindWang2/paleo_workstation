// 层：测试壳
// tests/k2_well_display_outcome.h — K2：驱动编排器并观察终态的共享夹具。
//
// 回调只捕获共享状态（不捕获栈上对象、不在回调里用 QVERIFY）：迟到或重复的回调
// 写进仍存活的状态，由测试断言 deliveries() == 1，而不是未定义行为。
#pragma once
#include "catalog/datacatalog.h"
#include "workflow/agentwelldisplay.h"

#include <QJsonObject>
#include <QTest>

#include <memory>

namespace k2_fixture
{

struct OutcomeState
{
  bool delivered = false;
  bool ok = false;
  int deliveries = 0; // 回调次数；终态恰一次 ⇒ 测试断言 == 1
  QJsonObject payload;
};

struct Outcome
{
  std::shared_ptr<OutcomeState> state = std::make_shared<OutcomeState>();
  bool delivered() const { return state->delivered; }
  bool ok() const { return state->ok; }
  int deliveries() const { return state->deliveries; }
  const QJsonObject &payload() const { return state->payload; }
  QString code() const { return state->payload.value(QStringLiteral("code")).toString(); }
  QString status() const { return state->payload.value(QStringLiteral("status")).toString(); }
};

// 驱动编排器发起一次调用；终态经事件循环等待（同步完成也走同一语义）。
inline void request(paleo::agent::welldisplay::AgentWellDisplay &display, const QString &name,
                    const QJsonObject &args, DataCatalog *catalog, const Outcome &outcome)
{
  paleo::agent::welldisplay::AgentWellDisplay::Environment env;
  env.catalog = catalog;
  const std::shared_ptr<OutcomeState> state = outcome.state;
  display.run(name, args, env, [state](bool ok, const QJsonObject &payload) {
    ++state->deliveries;
    state->delivered = true;
    state->ok = ok;
    state->payload = payload;
  });
}

// 直接驱动视图访问层（不经编排器）观察一次打开：用于页面侧事实本身。
inline void requestAccess(paleo::agent::welldisplay::Access &access, const QString &assetId,
                          const QString &versionId, const QString &wellId, const Outcome &outcome)
{
  const std::shared_ptr<OutcomeState> state = outcome.state;
  access.open(assetId, versionId, wellId, [state](const QJsonObject &payload) {
    ++state->deliveries;
    state->delivered = true;
    state->ok = payload.value(QStringLiteral("ok")).toBool();
    state->payload = payload;
  });
}

// QTRY 宏内含 return，不能落在非 void 函数里——手动泵事件循环等待终态。
inline bool waitDelivered(const Outcome &outcome, int timeoutMs)
{
  for (int elapsed = 0; elapsed < timeoutMs && !outcome.delivered(); elapsed += 10)
    QTest::qWait(10);
  return outcome.delivered();
}

inline Outcome runDisplay(paleo::agent::welldisplay::AgentWellDisplay &display, const QString &name,
                          const QJsonObject &args, DataCatalog *catalog, int timeoutMs = 6000)
{
  Outcome outcome;
  request(display, name, args, catalog, outcome);
  waitDelivered(outcome, timeoutMs);
  return outcome;
}

} // namespace k2_fixture
