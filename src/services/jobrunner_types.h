// 层：数据
#pragma once

// JobRunner 轻量类型/工具（模块化 P1）：与 JobRunner 类模板拆开。
// 完整 JobRunner / JobRunnerBase 仍在 jobrunner.h。

#include <QException>
#include <QFuture>
#include <QObject>
#include <QString>

#include <exception>
#include <functional>
#include <type_traits>
#include <utility>

#include "../domain/result.h"

namespace paleo::jobs {

inline QString futureExceptionText(const std::exception &e)
{
  const QString text = QString::fromUtf8(e.what());
  return text.isEmpty() ? QObject::tr("任务异常") : text;
}

inline QString unhandledFutureExceptionText(const QUnhandledException &wrapped)
{
  const std::exception_ptr inner = wrapped.exception();
  if (!inner)
    return futureExceptionText(wrapped);
  try {
    std::rethrow_exception(inner);
  } catch (const std::exception &ex) {
    return futureExceptionText(ex);
  } catch (...) {
    return QObject::tr("未命名异常");
  }
  return QObject::tr("未命名异常");
}

template <typename T>
paleo::Result<T> takeFutureResult(const QFuture<T> &future)
{
  try {
    return paleo::Result<T>::ok(future.result());
  } catch (const QUnhandledException &wrapped) {
    return paleo::Result<T>::error(QStringLiteral("job_future_exception"),
                                   unhandledFutureExceptionText(wrapped));
  } catch (const std::exception &ex) {
    return paleo::Result<T>::error(QStringLiteral("job_future_exception"),
                                   futureExceptionText(ex));
  } catch (...) {
    return paleo::Result<T>::error(QStringLiteral("job_future_exception"),
                                   QObject::tr("未命名异常"));
  }
}

using CancelFn = std::function<bool()>;
using ProgressFn = std::function<void(double, const QString &)>;

enum class DropReason {
  Cancelled,
  Stale,
  PrepareFailed,
};

} // namespace paleo::jobs
