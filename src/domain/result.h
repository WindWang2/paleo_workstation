// 层：数据
#pragma once

#include <QVariantMap>
#include <QString>
#include <optional>
#include <utility>

namespace paleo {

// 统一错误值类型：稳定 code + 用户可读 message + 结构化 context。
// 不替代既有 QString* 出参；用于新边界和逐步迁移，避免把展示文案当错误码。
// canonical 位置在 domain（最叶数据层）：catalog/services/workflow 都可消费，
// 避免 catalog→services 反向 include 造成模块环。services/result.h 是兼容转发头。
template <typename T>
class Result
{
  public:
    static Result ok(T value) { Result r; r.m_value = std::move(value); return r; }
    static Result error(QString code, QString message, QVariantMap context = {})
    {
      Result r;
      r.m_code = std::move(code);
      r.m_message = std::move(message);
      r.m_context = std::move(context);
      return r;
    }

    bool hasValue() const { return m_value.has_value(); }
    explicit operator bool() const { return hasValue(); }
    const T &value() const { return *m_value; }
    T valueOr(T fallback) const { return m_value ? *m_value : std::move(fallback); }

    const QString &code() const { return m_code; }
    const QString &message() const { return m_message; }
    const QVariantMap &context() const { return m_context; }

  private:
    Result() = default;
    std::optional<T> m_value;
    QString m_code;
    QString m_message;
    QVariantMap m_context;
};

struct Unit
{
  bool operator==(const Unit &) const { return true; }
};

using VoidResult = Result<Unit>;

} // namespace paleo
