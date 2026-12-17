// 层：功能
#include "capabilitygateway.h"

namespace paleo::capability {

QVariantMap effectiveScalarParams(const QString &algorithmId, int contractVersion, const QVariantMap &user,
                                  QString *code) {
  const ValidatedParams validated = validateAndFillParams(algorithmId, contractVersion, user);
  if (code)
    *code = validated.code;
  return validated.ok ? validated.effective : QVariantMap();
}

} // namespace paleo::capability
