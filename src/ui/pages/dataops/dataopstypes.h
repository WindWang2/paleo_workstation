// 层：视图
// ui/pages/dataops/dataopstypes — 资产类型中文展示名、标准改型词表与导航分类判定。
// 单一事实源：表格、虚拟表、分组树、导航树与「改类型…」对话框统一消费本文件，
// 避免各处硬编码不一致（如历史误把关联角色 "tops" 当类型名）。
#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace paleo::dataops
{

// 返回紧凑中文类型名；空串或 "unknown" 返回「未分类」，未知类型码原样返回。
inline QString assetTypeShortLabel(const QString &type)
{
  const QString t = type.trimmed();
  if (t.isEmpty() || t == QLatin1String("unknown"))
    return QObject::tr("未分类");
  if (t == QLatin1String("well_log"))
    return QObject::tr("测井曲线");
  if (t == QLatin1String("well_head"))
    return QObject::tr("井位/井身");
  if (t == QLatin1String("well_stratification") || t == QLatin1String("tops"))
    return QObject::tr("井分层");
  if (t == QLatin1String("well_deviation"))
    return QObject::tr("井斜轨迹");
  if (t == QLatin1String("time_depth"))
    return QObject::tr("时深关系");
  if (t == QLatin1String("seismic"))
    return QObject::tr("地震数据");
  if (t == QLatin1String("seismic_volume"))
    return QObject::tr("三维地震体");
  if (t == QLatin1String("horizon"))
    return QObject::tr("层位解释");
  if (t == QLatin1String("horizon_grid"))
    return QObject::tr("层位网格");
  if (t == QLatin1String("fault"))
    return QObject::tr("断层");
  if (t == QLatin1String("fault_set"))
    return QObject::tr("断层集");
  if (t == QLatin1String("fault_polygons"))
    return QObject::tr("断层多边形");
  if (t == QLatin1String("wavelet") || t == QLatin1String("seismic_wavelet"))
    return QObject::tr("地震子波");
  if (t == QLatin1String("vdb_table"))
    return QObject::tr("VDB 业务表");
  if (t == QLatin1String("tabular"))
    return QObject::tr("数据表格");
  if (t == QLatin1String("outsource_workbook"))
    return QObject::tr("外协工作簿");
  if (t == QLatin1String("single_factor_package"))
    return QObject::tr("单因素数据包");
  if (t == QLatin1String("boundary"))
    return QObject::tr("边界/相图");
  if (t == QLatin1String("auxiliary"))
    return QObject::tr("辅助资料");
  if (t == QLatin1String("document"))
    return QObject::tr("参考文档");
  if (t == QLatin1String("reference"))
    return QObject::tr("参考资料");
  if (t == QLatin1String("image_reference"))
    return QObject::tr("图像附件");
  if (t == QLatin1String("paleogeographic_map") || t == QLatin1String("existing_paleomap"))
    return QObject::tr("古地理图");
  if (t == QLatin1String("source_sink_system"))
    return QObject::tr("源汇系统");
  if (t == QLatin1String("seismic_prediction"))
    return QObject::tr("地震相预测");
  if (t == QLatin1String("wells_prediction"))
    return QObject::tr("测井相预测");
  if (t == QLatin1String("composed_facies"))
    return QObject::tr("综合相图");
  if (t == QLatin1String("facies_polygons"))
    return QObject::tr("相面矢量");
  if (t == QLatin1String("edited_facies"))
    return QObject::tr("编辑相图");
  if (t == QLatin1String("single_factor_raster"))
    return QObject::tr("单因素栅格");
  if (t == QLatin1String("contour_lines"))
    return QObject::tr("等值线");
  if (t == QLatin1String("single_factor_cartographic_work"))
    return QObject::tr("单因素成图");
  if (t == QLatin1String("single_factor_cartographic_contour"))
    return QObject::tr("单因素等值线");
  if (t == QLatin1String("facies_fusion_raster"))
    return QObject::tr("相融合栅格");
  if (t == QLatin1String("realization_set"))
    return QObject::tr("不确定性集合");
  return t;
}

// 已知类型返回「中文名 (type)」，未知类型返回空串（调用方可回退 folderTypeLabel）。
inline QString assetTypeDisplayLabel(const QString &type)
{
  const QString t = type.trimmed();
  if (t.isEmpty())
    return QString();
  const QString shortLabel = assetTypeShortLabel(t);
  if (shortLabel == t)
    return QString();
  return QStringLiteral("%1 (%2)").arg(shortLabel, t);
}

// 「改类型…」对话框的标准候选类型词表（使用真实类型名，不含关联角色 "tops"）。
inline QStringList standardChangeTypeVocabulary()
{
  return {
      QStringLiteral("well_log"),
      QStringLiteral("well_head"),
      QStringLiteral("well_stratification"),
      QStringLiteral("well_deviation"),
      QStringLiteral("time_depth"),
      QStringLiteral("seismic"),
      QStringLiteral("horizon"),
      QStringLiteral("horizon_grid"),
      QStringLiteral("fault"),
      QStringLiteral("fault_set"),
      QStringLiteral("fault_polygons"),
      QStringLiteral("wavelet"),
      QStringLiteral("vdb_table"),
      QStringLiteral("tabular"),
      QStringLiteral("boundary"),
      QStringLiteral("auxiliary"),
      QStringLiteral("document"),
      QStringLiteral("image_reference"),
  };
}

// 识别仅用于追溯/计算内部的快照资产，不在导航树「待整理」中暴露给用户。
inline bool isInternalProcessAssetType(const QString &type, const QVariantMap &versionExtra = {})
{
  if (versionExtra.value(QStringLiteral("internal_only")).toBool())
    return true;
  if (type == QLatin1String("input_snapshot") ||
      type == QLatin1String("realization_member") ||
      type == QLatin1String("realization_stat") ||
      type == QLatin1String("realization_diff") ||
      type == QLatin1String("mapping_draft_snapshot"))
    return true;
  return type.startsWith(QLatin1String("constraint_"));
}

inline bool isSeismicFaultType(const QString &t)
{
  return t == QLatin1String("fault") ||
         t == QLatin1String("fault_set") ||
         t == QLatin1String("fault_polygons");
}

inline bool isSeismicGridType(const QString &t)
{
  return t == QLatin1String("horizon_grid");
}

inline bool isSeismicWaveletType(const QString &t)
{
  return t == QLatin1String("wavelet") ||
         t == QLatin1String("seismic_wavelet");
}

inline bool isStandaloneWellAssetType(const QString &t)
{
  return t == QLatin1String("well_deviation") ||
         t == QLatin1String("well_stratification") ||
         t == QLatin1String("time_depth") ||
         t == QLatin1String("well_head") ||
         t == QLatin1String("image_reference");
}

} // namespace paleo::dataops
