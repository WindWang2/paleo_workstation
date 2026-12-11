// 层：数据
// io 角色：解析
#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace paleo::io
{

// 解析/序列化侧的大对象分配审计记录。该类型只属于「解析支撑」，
// 不依赖缓存预算管理器；CacheBudgetManager 把它作为自己的对外审计视图。
struct LargeAllocationRecord
{
  QString where;
  qint64 bytes = 0;
  qint64 whenMs = 0;
};

constexpr qint64 kLargeAllocationThreshold = 10 * 1024 * 1024;
constexpr int kLargeAllocationLimit = 256;

// 单次 ≥10 MiB 的缓冲分配登记处（环形保留最近 256 条）。线程安全；
// 只记录审计事实，不注册/触发任何缓存逐出语义。
void noteLargeAllocation(const QString &where, qint64 bytes);
QVector<LargeAllocationRecord> largeAllocations(int maxCount = kLargeAllocationLimit);
void clearLargeAllocations();

} // namespace paleo::io
