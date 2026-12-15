// 层：数据
#pragma once

// DataCatalog 写侧入口（模块化 P1）。
// 写路径仍需要完整 DataCatalog 类（QObject / 信号 / 可变 API）；本头是
// 唯一推荐的写侧包含点，便于审计与后续再拆写代理。
// 只读代码请改用 datacatalog_api.h / datacatalog_read.h。

#include "datacatalog.h"
