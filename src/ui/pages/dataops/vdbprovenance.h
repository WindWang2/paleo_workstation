// 层：视图
// dataops/vdbprovenance — 工程目录 version.extra["vdb"] 的只读解读。
// 系统侧 DataList 用来显示来源徽标/tooltip；不依赖 VDB 上传/下载页。
#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

namespace paleo::dataops
{

// VDB 下载导入写入的 provenance（见 vdbexchangeworkflow_import.cpp）。
struct VdbProvenance
{
  bool present = false;
  QString typeCode;
  QString resourceId;
  QString sha256;
  QString uploadLogId;
  QString wellboreName;
};

inline VdbProvenance vdbProvenanceFromExtra(const QVariantMap &extra)
{
  VdbProvenance out;
  const QVariant raw = extra.value(QStringLiteral("vdb"));
  if (!raw.isValid())
    return out;
  const QVariantMap m = raw.toMap();
  if (m.isEmpty() && !raw.canConvert<QVariantMap>())
    return out;
  out.present = true;
  out.typeCode = m.value(QStringLiteral("typeCode")).toString();
  out.resourceId = m.value(QStringLiteral("resourceId")).toString();
  out.sha256 = m.value(QStringLiteral("sha256")).toString();
  out.uploadLogId = m.value(QStringLiteral("uploadLogId")).toString();
  out.wellboreName = m.value(QStringLiteral("wellboreName")).toString();
  // 空 map 也算「有 vdb 键」——仍标来源，细节可空。
  if (out.typeCode.isEmpty() && out.resourceId.isEmpty() && out.sha256.isEmpty() &&
      out.uploadLogId.isEmpty() && out.wellboreName.isEmpty() && m.isEmpty())
  {
    // 键存在但值为非 map：仍视为来自 VDB。
    out.present = raw.isValid();
  }
  return out;
}

// 列表次列/名称旁短徽标。
inline QString vdbBadgeText()
{
  return QStringLiteral("VDB");
}

// 拼进名称 tooltip 的多行说明（调用方负责 tr 外壳时也可直接用本串）。
inline QString vdbTooltipLines(const VdbProvenance &p)
{
  if (!p.present)
    return {};
  QStringList lines;
  lines << QObject::tr("来源：VDB");
  if (!p.typeCode.isEmpty())
    lines << QObject::tr("类型：%1").arg(p.typeCode);
  if (!p.resourceId.isEmpty())
    lines << QObject::tr("资源号：%1").arg(p.resourceId);
  if (!p.wellboreName.isEmpty())
    lines << QObject::tr("井筒：%1").arg(p.wellboreName);
  if (!p.uploadLogId.isEmpty())
    lines << QObject::tr("上传日志：%1").arg(p.uploadLogId);
  if (!p.sha256.isEmpty())
    lines << QObject::tr("sha256：%1").arg(p.sha256);
  return lines.join(QLatin1Char('\n'));
}

// 把徽标并入次列文案（已有内容则加「 · VDB」）。
inline QString withVdbBadge(const QString &text1, bool fromVdb)
{
  if (!fromVdb)
    return text1;
  const QString badge = vdbBadgeText();
  if (text1.isEmpty())
    return badge;
  if (text1.contains(badge))
    return text1;
  return text1 + QStringLiteral(" · ") + badge;
}

} // namespace paleo::dataops
