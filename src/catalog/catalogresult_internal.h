// 层：数据
#pragma once

#include "../domain/result.h"

#include <QString>
#include <QVariantMap>

#include <utility>

// DataCatalog 写链 Result 化的内部构造/翻译出口（#982 批2）。
// 只服务 catalog 实现 TU：错误码在此集中拼装，旧 bool+QString* API 经
// legacyBool() 薄 shim 翻译。对外契约见 datacatalog.h 与 docs/ERROR_CODES.md。
namespace paleo::catalog_detail
{

inline VoidResult catalogOk()
{
  return VoidResult::ok(Unit{});
}

inline QVariantMap catalogContext(const char *operation)
{
  return {{QStringLiteral("operation"), QString::fromLatin1(operation)}};
}

inline VoidResult catalogError(const QString &code, const QString &message,
                               QVariantMap context)
{
  return VoidResult::error(code, message, std::move(context));
}

inline VoidResult catalogWriteRejected(const QString &message,
                                       const QString &rejection,
                                       QVariantMap context)
{
  context.insert(QStringLiteral("rejection"), rejection);
  return catalogError(QStringLiteral("catalog_write_rejected"), message,
                      std::move(context));
}

inline VoidResult catalogSaveFailed(QString message, QVariantMap context)
{
  // message 原样随行：旧 shim 的兼容语义优先于「替他造诊断文案」；
  // 分类恢复策略本来就必须走 code/context，不得解析或依赖 message 非空。
  return catalogError(QStringLiteral("catalog_save_failed"), message,
                      std::move(context));
}

inline bool legacyBool(const VoidResult &result, QString *error)
{
  if (!result && error)
    *error = result.message();
  return result.hasValue();
}

} // namespace paleo::catalog_detail
