// 层：数据
#include "vdbtransferstore.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>

#include <array>

namespace paleo::vdb {
namespace {

constexpr std::array<const char *, 15> kStageNames{
    "queued", "converting", "downloading", "importing", "imported", "already_in_project",
    "failed", "cancelled", "pending_upload", "uploading", "uploaded_awaiting_submit",
    "submitting", "converting_upload", "upload_succeeded", "needs_review"};
constexpr std::array<const char *, 2> kDirectionNames{"download", "upload"};
constexpr std::array<const char *, 2> kObjectTypeNames{"well", "wellbore"};

QString stageName(VdbTransferStage stage)
{
  const auto index = static_cast<std::size_t>(stage);
  if (index >= kStageNames.size()) {
    qWarning() << "vdb transfers invalid stage enum:" << static_cast<int>(stage);
    return QStringLiteral("queued");
  }
  return QString::fromLatin1(kStageNames[index]);
}

bool stageFromName(const QString &name, VdbTransferStage *out)
{
  for (std::size_t i = 0; i < kStageNames.size(); ++i) {
    if (name == QLatin1String(kStageNames[i])) {
      *out = static_cast<VdbTransferStage>(i);
      return true;
    }
  }
  return false;
}

QString directionName(VdbDirection direction)
{
  const auto index = static_cast<std::size_t>(direction);
  if (index >= kDirectionNames.size()) {
    qWarning() << "vdb transfers invalid direction enum:" << static_cast<int>(direction);
    return QStringLiteral("download");
  }
  return QString::fromLatin1(kDirectionNames[index]);
}

bool directionFromName(const QString &name, VdbDirection *out)
{
  for (std::size_t i = 0; i < kDirectionNames.size(); ++i) {
    if (name == QLatin1String(kDirectionNames[i])) {
      *out = static_cast<VdbDirection>(i);
      return true;
    }
  }
  return false;
}

QString objectTypeName(VdbObjectType type)
{
  const auto index = static_cast<std::size_t>(type);
  if (index >= kObjectTypeNames.size()) {
    qWarning() << "vdb transfers invalid object type enum:" << static_cast<int>(type);
    return QStringLiteral("well");
  }
  return QString::fromLatin1(kObjectTypeNames[index]);
}

bool objectTypeFromName(const QString &name, VdbObjectType *out)
{
  for (std::size_t i = 0; i < kObjectTypeNames.size(); ++i) {
    if (name == QLatin1String(kObjectTypeNames[i])) {
      *out = static_cast<VdbObjectType>(i);
      return true;
    }
  }
  return false;
}

QString dateTimeText(const QDateTime &value)
{
  return value.isValid() ? value.toString(Qt::ISODateWithMs) : QString();
}

QDateTime dateTimeFromText(const QString &text)
{
  return QDateTime::fromString(text, Qt::ISODateWithMs);
}

} // namespace

QJsonObject vdbTransferToJson(const VdbTransferRecord &record)
{
  QJsonObject json;
  json.insert(QStringLiteral("id"), record.id);
  json.insert(QStringLiteral("direction"), directionName(record.direction));
  json.insert(QStringLiteral("typeCode"), record.typeCode);
  json.insert(QStringLiteral("typeId"), record.typeId);
  json.insert(QStringLiteral("resourceName"), record.resourceName);
  json.insert(QStringLiteral("objectType"), objectTypeName(record.objectType));
  json.insert(QStringLiteral("objectName"), record.objectName);
  json.insert(QStringLiteral("wellbore"), record.wellbore);
  json.insert(QStringLiteral("workArea"), record.workArea);
  json.insert(QStringLiteral("crs"), record.crs);
  json.insert(QStringLiteral("uploadLogId"), record.uploadLogId);
  json.insert(QStringLiteral("conversionLogId"), record.conversionLogId);
  // 可选字段：PR-D 之前的记录文件里没有它。
  if (!record.submitLogIds.isEmpty()) {
    QJsonArray logs;
    for (const QString &log : record.submitLogIds) logs.append(log);
    json.insert(QStringLiteral("submitLogIds"), logs);
  }
  json.insert(QStringLiteral("resourceId"), record.resourceId);
  json.insert(QStringLiteral("fileId"), record.fileId);
  if (!record.multipartFileId.isEmpty())
    json.insert(QStringLiteral("multipartFileId"), record.multipartFileId);
  json.insert(QStringLiteral("sha256"), record.sha256);
  json.insert(QStringLiteral("bytes"), record.bytes);
  json.insert(QStringLiteral("stagingPath"), record.stagingPath);
  json.insert(QStringLiteral("assetId"), record.assetId);
  json.insert(QStringLiteral("versionId"), record.versionId);
  json.insert(QStringLiteral("wellId"), record.wellId);
  if (!record.description.isEmpty()) json.insert(QStringLiteral("description"), record.description);
  if (!record.uploadObjectType.isEmpty())
    json.insert(QStringLiteral("uploadObjectType"), record.uploadObjectType);
  if (!record.strataLevel.isEmpty()) json.insert(QStringLiteral("strataLevel"), record.strataLevel);
  if (record.hasBottomMd) {
    json.insert(QStringLiteral("hasBottomMd"), true);
    json.insert(QStringLiteral("bottomMd"), record.bottomMd);
  }
  json.insert(QStringLiteral("stage"), stageName(record.stage));
  json.insert(QStringLiteral("errorType"), record.errorType);
  json.insert(QStringLiteral("errorText"), record.errorText);
  json.insert(QStringLiteral("unitAssumed"), record.unitAssumed);
  json.insert(QStringLiteral("created"), dateTimeText(record.created));
  json.insert(QStringLiteral("updated"), dateTimeText(record.updated));
  return json;
}

VdbTransferRecord vdbTransferFromJson(const QJsonObject &json, bool *ok)
{
  if (ok) *ok = true;
  VdbTransferRecord record;
  record.id = json.value(QStringLiteral("id")).toString();
  if (json.contains(QStringLiteral("direction"))) {
    const QJsonValue value = json.value(QStringLiteral("direction"));
    if (!value.isString() || value.toString().isEmpty() || !directionFromName(value.toString(), &record.direction)) {
      if (ok) *ok = false;
      return {};
    }
  }
  if (json.contains(QStringLiteral("objectType"))) {
    const QJsonValue value = json.value(QStringLiteral("objectType"));
    if (!value.isString() || value.toString().isEmpty() || !objectTypeFromName(value.toString(), &record.objectType)) {
      if (ok) *ok = false;
      return {};
    }
  }
  if (json.contains(QStringLiteral("stage"))) {
    const QJsonValue value = json.value(QStringLiteral("stage"));
    if (!value.isString() || value.toString().isEmpty() || !stageFromName(value.toString(), &record.stage)) {
      if (ok) *ok = false;
      return {};
    }
  }
  record.typeCode = json.value(QStringLiteral("typeCode")).toString();
  record.typeId = json.value(QStringLiteral("typeId")).toString();
  record.resourceName = json.value(QStringLiteral("resourceName")).toString();
  record.objectName = json.value(QStringLiteral("objectName")).toString();
  record.wellbore = json.value(QStringLiteral("wellbore")).toString();
  record.workArea = json.value(QStringLiteral("workArea")).toString();
  record.crs = json.value(QStringLiteral("crs")).toString();
  record.uploadLogId = json.value(QStringLiteral("uploadLogId")).toString();
  record.conversionLogId = json.value(QStringLiteral("conversionLogId")).toString();
  record.submitLogIds.clear();
  if (json.contains(QStringLiteral("submitLogIds"))) {
    const QJsonValue value = json.value(QStringLiteral("submitLogIds"));
    if (!value.isArray()) {
      if (ok) *ok = false;
      return {};
    }
    for (const QJsonValue &log : value.toArray()) {
      if (!log.isString() || log.toString().isEmpty()) {
        if (ok) *ok = false;
        return {};
      }
      record.submitLogIds.append(log.toString());
    }
  }
  record.resourceId = json.value(QStringLiteral("resourceId")).toString();
  record.fileId = json.value(QStringLiteral("fileId")).toString();
  record.multipartFileId = json.value(QStringLiteral("multipartFileId")).toString();
  record.sha256 = json.value(QStringLiteral("sha256")).toString();
  record.bytes = json.value(QStringLiteral("bytes")).toVariant().toLongLong();
  record.stagingPath = json.value(QStringLiteral("stagingPath")).toString();
  record.assetId = json.value(QStringLiteral("assetId")).toString();
  record.versionId = json.value(QStringLiteral("versionId")).toString();
  record.wellId = json.value(QStringLiteral("wellId")).toString();
  record.description = json.value(QStringLiteral("description")).toString();
  record.uploadObjectType = json.value(QStringLiteral("uploadObjectType")).toString();
  record.strataLevel = json.value(QStringLiteral("strataLevel")).toString();
  record.hasBottomMd = json.value(QStringLiteral("hasBottomMd")).toBool(false);
  record.bottomMd = json.value(QStringLiteral("bottomMd")).toDouble(0.0);
  record.errorType = json.value(QStringLiteral("errorType")).toString();
  record.errorText = json.value(QStringLiteral("errorText")).toString();
  record.unitAssumed = json.value(QStringLiteral("unitAssumed")).toBool(true);
  record.created = dateTimeFromText(json.value(QStringLiteral("created")).toString());
  record.updated = dateTimeFromText(json.value(QStringLiteral("updated")).toString());
  return record;
}

} // namespace paleo::vdb
