// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QString>

class QgsProject;

// RAII headless QGIS fixture for core/GIS/plugin tests.
// Ensures QgisRuntime is initialized once per process and resets QgsProject state
// on entry and destruction without shutting down process-lifetime provider registries.
class PALEO_DATA_GIS_EXPORT QgsHeadlessTestFixture {
public:
  explicit QgsHeadlessTestFixture(const QString &prefixPath = QString());
  ~QgsHeadlessTestFixture();

  QgsHeadlessTestFixture(const QgsHeadlessTestFixture &) = delete;
  QgsHeadlessTestFixture &operator=(const QgsHeadlessTestFixture &) = delete;

  bool isReady() const { return m_ready; }
  QgsProject *project() const;
  void resetProject();

private:
  bool m_ready = false;
};
