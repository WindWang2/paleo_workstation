// 层：功能
#include "wellsectionexport.h"

#include "services/exportjobpipeline.h" // PR-2.4：导出落盘统一经 ExportJobPipeline

namespace wellsection {

bool exportTopsCsv(const QString &path, const QString &csvText, QString *error)
{
  // 旧实现是 ui 层 QFile + Truncate 原地覆写：写中途失败/磁盘满会把目标
  // 截断，而同名的上一份完整 CSV 已被抹掉——导出失败反而破坏旧文件。
  paleo::exporting::ExportJobOptions options;
  options.createParentDirectories = false; // 沿用 writeFileAtomic 默认口径：不补建父目录
  const paleo::exporting::ExportJobResult result =
      paleo::exporting::ExportJobPipeline::writeBytes(path, csvText.toUtf8(), options);
  if (!result.ok && error)
    *error = result.message;
  return result.ok;
}

} // namespace wellsection
