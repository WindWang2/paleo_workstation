// 层：视图
#include "uipanelfactory.h"

#include <QHash>
#include <QMutex>

namespace paleo::ui {
namespace {
QMutex &mutex()
{
  static QMutex m;
  return m;
}
QHash<QString, PanelFactory> &table()
{
  static QHash<QString, PanelFactory> t;
  return t;
}
} // namespace

void registerPanelFactory(const QString &id, PanelFactory factory)
{
  QMutexLocker lock(&mutex());
  table().insert(id, std::move(factory));
}

PanelFactory panelFactory(const QString &id)
{
  QMutexLocker lock(&mutex());
  return table().value(id);
}

bool hasPanelFactory(const QString &id)
{
  QMutexLocker lock(&mutex());
  return table().contains(id);
}

} // namespace paleo::ui
