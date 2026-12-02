// 层：视图
#include "aitoolselectionstatus.h"
#include "../../workflow/chattoolselection.h"

#include <QObject>

namespace {

QString formatKiB(qsizetype bytes) {
  const double kib = static_cast<double>(qMax<qsizetype>(0, bytes)) / 1024.0;
  return QString::number(kib, 'f', 1);
}

} // namespace

QString AiToolSelectionStatus::formatSummary(const paleo::chat::ToolSelectionStatus &status) {
  if (status.revision == 0 && status.activeCount == 0 && !status.switching &&
      (status.lastCode.isEmpty() || status.lastCode == QLatin1String("ok")))
    return {};
  const QString declText = status.declarationLimit > 0
      ? QStringLiteral("%1/%2 KiB").arg(formatKiB(status.declarationBytes), formatKiB(status.declarationLimit))
      : QStringLiteral("%1 KiB").arg(formatKiB(status.declarationBytes));
  QString line = QObject::tr("工具声明 r%1：%2/%3 项（%4）")
                     .arg(QString::number(status.revision),
                          QString::number(status.activeCount),
                          QString::number(status.availableCount),
                          declText);
  if (status.switching) {
    line += QObject::tr(" · 回合边界切换中");
  } else if (!status.lastCode.isEmpty() && status.lastCode != QLatin1String("ok") &&
             status.lastCode != QLatin1String("no_op")) {
    line += QObject::tr(" · 最近拒绝：%1").arg(status.lastCode);
  }
  return line;
}
