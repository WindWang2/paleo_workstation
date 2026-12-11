// 层：数据
#pragma once

#include "domain/vdbtypes.h"

class QSettings;

namespace paleo::vdb {

// 读写的键在 QSettings 的 vdb/ 组下。store 为空时才打开应用设置 QSettings("paleo","paleo")；
// 测试传一个临时 INI 文件，不碰注册表。
VdbConnectionSettings loadVdbConnectionSettings(QSettings *store = nullptr);
void saveVdbConnectionSettings(const VdbConnectionSettings &settings, QSettings *store = nullptr);

// 能否拿去建连接。失败时 error 是英文原文，界面把它作为配置错误（VdbErrorKind::Configuration）的补充信息。
bool validateVdbConnectionSettings(const VdbConnectionSettings &settings, QString *error);

} // namespace paleo::vdb
