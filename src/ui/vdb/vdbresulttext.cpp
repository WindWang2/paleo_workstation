// 层：视图
#include "vdbresulttext.h"
#include <QCoreApplication>
#include <QStringList>

namespace paleo::vdb {
namespace {
QString text(const char *source) { return QCoreApplication::translate("VdbResultText", source); }
} // namespace

VdbResultNotice vdbResultNotice(const QVector<VdbDownloadResult> &results,
                                const std::function<QString(const QString &resourceId)> &nameOf) {
  int imported = 0, existing = 0, failed = 0;
  QStringList failures;
  for (const VdbDownloadResult &result : results) {
    switch (result.outcome) {
    case VdbDownloadOutcome::Imported: ++imported; break;
    case VdbDownloadOutcome::AlreadyInProject: ++existing; break;
    case VdbDownloadOutcome::Cancelled: break; // 行内已经写明，不进通知
    case VdbDownloadOutcome::Failed: {
      ++failed;
      QString name = nameOf ? nameOf(result.resourceId) : QString();
      if (name.isEmpty()) name = result.resourceId;
      QString reason = result.message.trimmed();
      if (reason.isEmpty()) reason = result.errorType.isEmpty() ? text(QT_TRANSLATE_NOOP("VdbResultText", "失败")) : result.errorType;
      failures.append(text(QT_TRANSLATE_NOOP("VdbResultText", "%1：%2")).arg(name, reason));
      break;
    }
    }
  }
  VdbResultNotice notice;
  QStringList lines;
  if (imported && existing) lines << text(QT_TRANSLATE_NOOP("VdbResultText", "已导入 %1 项，工程中已存在 %2 项。")).arg(imported).arg(existing);
  else if (imported) lines << text(QT_TRANSLATE_NOOP("VdbResultText", "已导入 %1 项。")).arg(imported);
  else if (existing) lines << text(QT_TRANSLATE_NOOP("VdbResultText", "工程中已存在 %1 项，没有重复导入。")).arg(existing);
  if (failed) {
    notice.level = 2;
    notice.title = text(QT_TRANSLATE_NOOP("VdbResultText", "VDB 下载完成：%1 项失败")).arg(failed);
    lines += failures;
  } else if (imported || existing) {
    notice.level = 1;
    notice.title = text(QT_TRANSLATE_NOOP("VdbResultText", "VDB 下载完成"));
  }
  notice.text = lines.join(QLatin1Char('\n'));
  return notice;
}
} // namespace paleo::vdb
