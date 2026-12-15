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

namespace paleo::jobs {

inline QString futureExceptionText(const std::exception &e)
{
  const QString text = QString::fromUtf8(e.what());
  return text.isEmpty() ? QObject::tr("任务异常") : text;
}

template <typename T>
bool takeFutureResult(const QFuture<T> &future, T *out, QString *error)
{
  try {
    if (out)
      *out = future.result();
    return true;
  } catch (const QUnhandledException &wrapped) {
    if (error) {
      const std::exception_ptr inner = wrapped.exception();
      if (inner) {
        try {
          std::rethrow_exception(inner);
        } catch (const std::exception &ex) {
          *error = futureExceptionText(ex);
        } catch (...) {
          *error = QObject::tr("未命名异常");
        }
      } else {
        *error = futureExceptionText(wrapped);
      }
    }
  } catch (const std::exception &ex) {
    if (error)
      *error = futureExceptionText(ex);
  } catch (...) {
    if (error)
      *error = QObject::tr("未命名异常");
  }
  return false;
}

using CancelFn = std::function<bool()>;
using ProgressFn = std::function<void(double, const QString &)>;

enum class DropReason {
  Cancelled,
  Stale,
  PrepareFailed,
};

} // namespace paleo::jobs
