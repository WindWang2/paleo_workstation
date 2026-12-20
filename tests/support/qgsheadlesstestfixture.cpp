// 层：测试壳
#include "qgsheadlesstestfixture.h"

#include "qgis/qgisruntime.h"

#include <qgsproject.h>

QgsHeadlessTestFixture::QgsHeadlessTestFixture(const QString &prefixPath) {
  if (!QgisRuntime::isInitialized()) {
    QgisRuntime::initialize(prefixPath);
  }
  m_ready = QgisRuntime::isInitialized();
  if (m_ready) {
    resetProject();
  }
}

QgsHeadlessTestFixture::~QgsHeadlessTestFixture() {
  if (m_ready) {
    resetProject();
  }
}

QgsProject *QgsHeadlessTestFixture::project() const {
  return m_ready ? QgsProject::instance() : nullptr;
}

void QgsHeadlessTestFixture::resetProject() {
  if (!m_ready) {
    return;
  }
  if (QgsProject *proj = QgsProject::instance()) {
    proj->clear();
  }
}
