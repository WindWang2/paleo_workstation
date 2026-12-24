// 层：数据
#pragma once

#include "domain/result.h"
#include "domain/vdbtypes.h"

class QSettings;

namespace paleo::vdb {

// 读写的键在 QSettings 的 vdb/ 组下。store 为空时才打开应用设置 QSettings("paleo","paleo")；
// 测试传一个临时 INI 文件，不碰注册表。
VdbConnectionSettings loadVdbConnectionSettings(QSettings *store = nullptr);
void saveVdbConnectionSettings(const VdbConnectionSettings &settings, QSettings *store = nullptr);

// 下载页上次选择的筛选值：来源软件存代码，上传记录和工区存标识，对象存对象名称（资源的 bo），
// 另存目标坐标系与勾选的数据集；不存显示名或平台凭据。
struct VdbLastSelection {
  QString source;
  QString package;
  QString workArea;
  QString object;
  QString targetCrs;
  QStringList datasetIds;
};
VdbLastSelection loadVdbLastSelection(QSettings *store = nullptr);
void saveVdbLastSelection(const VdbLastSelection &selection, QSettings *store = nullptr);

// 能否拿去建连接。失败返回 `vdb_invalid_configuration`；message 是英文原文，界面把它作为配置错误（VdbErrorKind::Configuration）的补充信息。
paleo::VoidResult validateVdbConnectionSettings(const VdbConnectionSettings &settings);

// 校验和网关建连接共用同一份证书路径：去掉首尾空白，全是空白的下级 CA 当作没给（intermediate 为空）。
// 两边口径一致，“校验放行、建连接却按有下级 CA 处理”的事不会出现。
struct VdbCertificatePaths {
  QString anchor;
  QString intermediate;
};
VdbCertificatePaths vdbCertificatePaths(const VdbConnectionSettings &settings);

} // namespace paleo::vdb
