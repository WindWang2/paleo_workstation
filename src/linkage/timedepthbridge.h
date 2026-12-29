// 层：功能
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QHash>
#include <QString>
#include <QVector>

namespace paleo::workspace {

struct TimeDepthSample {
  double mdMeters = 0.0;
  double tvdMeters = 0.0;
  double twtMs = 0.0;
};

struct TimeDepthConversion {
  bool ok = false;
  double value = 0.0;
  bool approximate = false;
  QString sourceLabel;
};

// Pure-value MD <-> TWT bridge for cross-view depth/time synchronization.
// Uses per-well checkshot/TDR tables first; optional explicit fallback velocity marks results approximate.
class PALEO_DOMAIN_SERVICES_EXPORT TimeDepthBridge {
public:
  void setWellTable(const QString &wellId, QVector<TimeDepthSample> samples);
  void removeWellTable(const QString &wellId);
  void clear();

  void setFallbackVelocityMps(double velocityMps);
  double fallbackVelocityMps() const { return m_fallbackVelocityMps; }

  TimeDepthConversion mdToTwtMs(const QString &wellId, double mdMeters) const;
  TimeDepthConversion twtMsToMd(const QString &wellId, double twtMs) const;
  bool enrichEvent(ViewLinkageEvent &event) const;

private:
  QHash<QString, QVector<TimeDepthSample>> m_tablesByMd;
  QHash<QString, QVector<TimeDepthSample>> m_tablesByTwt;
  double m_fallbackVelocityMps = 0.0;
};

} // namespace paleo::workspace
