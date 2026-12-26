// 层：QGIS 封装
#include "nativelayertools.h"
#include "qgsclipboard.h"
#include <QCoreApplication>

QgsClipboard *paleoSharedClipboard()
{
  static QPointer<QgsClipboard> shared;
  if (!shared) shared = new QgsClipboard();
  if (!shared->parent()) shared->setParent(qApp);
  return shared;
}
