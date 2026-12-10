// 层：数据
// io 角色：解析
#include "largeallocationaudit.h"

#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>

namespace paleo::io
{
namespace
{
// 与 CacheBudgetManager 单例同一理由：缓存/解析器静态对象可能在 main 返回后
// 才析构，审计存储刻意泄漏，避免静态析构序悬垂。
QMutex &auditMutex()
{
  static QMutex *mutex = new QMutex();
  return *mutex;
}
QVector<LargeAllocationRecord> &auditEntries()
{
  static auto *entries = new QVector<LargeAllocationRecord>();
  return *entries;
}
} // namespace

void noteLargeAllocation(const QString &where, qint64 bytes)
{
  if (bytes < kLargeAllocationThreshold)
    return;
  QMutexLocker lock(&auditMutex());
  LargeAllocationRecord entry;
  entry.where = where;
  entry.bytes = bytes;
  entry.whenMs = QDateTime::currentMSecsSinceEpoch();
  auditEntries().prepend(entry);
  while (auditEntries().size() > kLargeAllocationLimit)
    auditEntries().removeLast();
}

QVector<LargeAllocationRecord> largeAllocations(int maxCount)
{
  QMutexLocker lock(&auditMutex());
  return auditEntries().mid(0, qMax(0, maxCount));
}

void clearLargeAllocations()
{
  QMutexLocker lock(&auditMutex());
  auditEntries().clear();
}

} // namespace paleo::io
