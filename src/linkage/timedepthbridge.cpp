// 层：功能
#include "linkage/timedepthbridge.h"

#include <algorithm>
#include <cmath>

namespace paleo::workspace {

namespace {

double interpolateLinear(double x, double x0, double y0, double x1, double y1) {
  const double dx = x1 - x0;
  if (std::abs(dx) <= 1e-12) return y0;
  return y0 + (x - x0) * (y1 - y0) / dx;
}

template <typename KeyFn, typename ValFn>
double evalPiecewise(const QVector<TimeDepthSample> &table,
                     double query,
                     KeyFn keyOf,
                     ValFn valOf) {
  if (table.size() == 1) return valOf(table.front());
  if (query <= keyOf(table.front())) {
    return interpolateLinear(query, keyOf(table[0]), valOf(table[0]),
                             keyOf(table[1]), valOf(table[1]));
  }
  if (query >= keyOf(table.back())) {
    const int n = table.size();
    return interpolateLinear(query, keyOf(table[n - 2]), valOf(table[n - 2]),
                             keyOf(table[n - 1]), valOf(table[n - 1]));
  }
  auto it = std::lower_bound(
      table.cbegin(), table.cend(), query,
      [&](const TimeDepthSample &s, double q) { return keyOf(s) < q; });
  if (it == table.cbegin()) return valOf(*it);
  const TimeDepthSample &hi = *it;
  const TimeDepthSample &lo = *(it - 1);
  return interpolateLinear(query, keyOf(lo), valOf(lo), keyOf(hi), valOf(hi));
}

} // namespace

void TimeDepthBridge::setWellTable(const QString &wellId, QVector<TimeDepthSample> samples) {
  const QString key = wellId.trimmed();
  if (key.isEmpty()) return;
  QVector<TimeDepthSample> valid;
  valid.reserve(samples.size());
  for (const TimeDepthSample &s : samples) {
    if (std::isfinite(s.mdMeters) && std::isfinite(s.twtMs)) {
      valid.append(s);
    }
  }
  if (valid.isEmpty()) {
    removeWellTable(key);
    return;
  }
  QVector<TimeDepthSample> byMd = valid;
  std::sort(byMd.begin(), byMd.end(), [](const TimeDepthSample &a, const TimeDepthSample &b) {
    return a.mdMeters < b.mdMeters;
  });
  QVector<TimeDepthSample> byTwt = valid;
  std::sort(byTwt.begin(), byTwt.end(), [](const TimeDepthSample &a, const TimeDepthSample &b) {
    return a.twtMs < b.twtMs;
  });
  m_tablesByMd.insert(key, std::move(byMd));
  m_tablesByTwt.insert(key, std::move(byTwt));
}

void TimeDepthBridge::removeWellTable(const QString &wellId) {
  const QString key = wellId.trimmed();
  m_tablesByMd.remove(key);
  m_tablesByTwt.remove(key);
}

void TimeDepthBridge::clear() {
  m_tablesByMd.clear();
  m_tablesByTwt.clear();
}

void TimeDepthBridge::setFallbackVelocityMps(double velocityMps) {
  m_fallbackVelocityMps = (std::isfinite(velocityMps) && velocityMps > 0.0) ? velocityMps : 0.0;
}

TimeDepthConversion TimeDepthBridge::mdToTwtMs(const QString &wellId, double mdMeters) const {
  if (!std::isfinite(mdMeters)) return {};
  const auto it = m_tablesByMd.constFind(wellId.trimmed());
  if (it != m_tablesByMd.cend() && !it.value().isEmpty()) {
    const double val = evalPiecewise(
        it.value(), mdMeters,
        [](const TimeDepthSample &s) { return s.mdMeters; },
        [](const TimeDepthSample &s) { return s.twtMs; });
    return {std::isfinite(val), val, false, QStringLiteral("TDR:%1").arg(wellId.trimmed())};
  }
  if (m_fallbackVelocityMps > 0.0) {
    return {true, 2000.0 * mdMeters / m_fallbackVelocityMps, true, QStringLiteral("AVG_VEL")};
  }
  return {};
}

TimeDepthConversion TimeDepthBridge::twtMsToMd(const QString &wellId, double twtMs) const {
  if (!std::isfinite(twtMs)) return {};
  const auto it = m_tablesByTwt.constFind(wellId.trimmed());
  if (it != m_tablesByTwt.cend() && !it.value().isEmpty()) {
    const double val = evalPiecewise(
        it.value(), twtMs,
        [](const TimeDepthSample &s) { return s.twtMs; },
        [](const TimeDepthSample &s) { return s.mdMeters; });
    return {std::isfinite(val), val, false, QStringLiteral("TDR:%1").arg(wellId.trimmed())};
  }
  if (m_fallbackVelocityMps > 0.0) {
    return {true, twtMs * m_fallbackVelocityMps / 2000.0, true, QStringLiteral("AVG_VEL")};
  }
  return {};
}

bool TimeDepthBridge::enrichEvent(ViewLinkageEvent &event) const {
  if (event.hasMdMeters && !event.hasTwtMs && std::isfinite(event.mdMeters)) {
    const auto conv = mdToTwtMs(event.wellId, event.mdMeters);
    if (conv.ok) {
      event.twtMs = conv.value;
      event.hasTwtMs = true;
      return true;
    }
  } else if (event.hasTwtMs && !event.hasMdMeters && std::isfinite(event.twtMs)) {
    const auto conv = twtMsToMd(event.wellId, event.twtMs);
    if (conv.ok) {
      event.mdMeters = conv.value;
      event.hasMdMeters = true;
      return true;
    }
  }
  return false;
}

} // namespace paleo::workspace
