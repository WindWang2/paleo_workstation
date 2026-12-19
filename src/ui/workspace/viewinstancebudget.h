// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

namespace paleo::workspace {

// Tracks MRU active view instances (e.g. max 2 live OpenGL 3D contexts) and assigns
// isolated QgsMapTheme keys for secondary 2D map tabs sharing QgsProject::instance().
class PALEO_DOMAIN_UI_WELLS_EXPORT ViewInstanceBudget {
public:
  static constexpr int kDefaultMax3DActiveContexts = 2;

  QStringList activateInstance(const QString &viewTypeId,
                               const QString &viewInstanceId,
                               int maxActiveInstances);
  void removeInstance(const QString &viewTypeId, const QString &viewInstanceId);
  bool isActive(const QString &viewTypeId, const QString &viewInstanceId) const;
  int activeCount(const QString &viewTypeId) const;

  QString assignMapThemeKey(const QString &viewInstanceId);
  void releaseMapThemeKey(const QString &viewInstanceId);
  QStringList activeMapThemeKeys() const;

private:
  QHash<QString, QStringList> m_mruByType; // index 0 = most recently used
  QHash<QString, QString> m_mapThemes;
};

} // namespace paleo::workspace
