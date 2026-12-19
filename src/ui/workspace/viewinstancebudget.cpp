// 层：视图
#include "ui/workspace/viewinstancebudget.h"

#include <algorithm>

namespace paleo::workspace {

QStringList ViewInstanceBudget::activateInstance(const QString &viewTypeId,
                                                 const QString &viewInstanceId,
                                                 int maxActiveInstances) {
  QStringList evicted;
  if (viewTypeId.isEmpty() || viewInstanceId.isEmpty()) {
    return evicted;
  }
  QStringList &mru = m_mruByType[viewTypeId];
  mru.removeAll(viewInstanceId);
  mru.prepend(viewInstanceId);

  if (maxActiveInstances > 0) {
    while (mru.size() > maxActiveInstances) {
      evicted.append(mru.takeLast());
    }
  }
  return evicted;
}

void ViewInstanceBudget::removeInstance(const QString &viewTypeId,
                                        const QString &viewInstanceId) {
  auto it = m_mruByType.find(viewTypeId);
  if (it == m_mruByType.end()) {
    return;
  }
  it->removeAll(viewInstanceId);
  if (it->isEmpty()) {
    m_mruByType.erase(it);
  }
}

bool ViewInstanceBudget::isActive(const QString &viewTypeId,
                                  const QString &viewInstanceId) const {
  return m_mruByType.value(viewTypeId).contains(viewInstanceId);
}

int ViewInstanceBudget::activeCount(const QString &viewTypeId) const {
  return static_cast<int>(m_mruByType.value(viewTypeId).size());
}

QString ViewInstanceBudget::assignMapThemeKey(const QString &viewInstanceId) {
  if (viewInstanceId.trimmed().isEmpty()) {
    return {};
  }
  auto it = m_mapThemes.constFind(viewInstanceId);
  if (it != m_mapThemes.cend()) {
    return it.value();
  }
  const QString key = QStringLiteral("paleo.view.") + viewInstanceId;
  m_mapThemes.insert(viewInstanceId, key);
  return key;
}

void ViewInstanceBudget::releaseMapThemeKey(const QString &viewInstanceId) {
  m_mapThemes.remove(viewInstanceId);
}

QStringList ViewInstanceBudget::activeMapThemeKeys() const {
  QStringList keys = m_mapThemes.values();
  std::sort(keys.begin(), keys.end());
  return keys;
}

} // namespace paleo::workspace
