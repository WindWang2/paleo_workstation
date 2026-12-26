// 层：数据
#pragma once

#include <QDir>
#include <QString>

namespace paleo::catalog {

inline constexpr const char *kAreaModelStoreId = "area-model";
inline constexpr const char *kAreaModelRelativePath = "artifacts/metadata/area-model";

inline QString areaModelStoreId()
{
  return QString::fromLatin1(kAreaModelStoreId);
}

inline QString areaModelPath(const QString &projectDir)
{
  return QDir(projectDir).filePath(QString::fromLatin1(kAreaModelRelativePath));
}

inline QString areaModelAbsolutePath(const QString &projectDir)
{
  return QDir(projectDir).absoluteFilePath(QString::fromLatin1(kAreaModelRelativePath));
}

} // namespace paleo::catalog
