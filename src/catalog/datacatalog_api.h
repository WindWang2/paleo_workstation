// 层：数据
#pragma once

// DataCatalog 聚合入口（模块化 P1 过渡）：既有调用签名仍大量接收具体
// DataCatalog，本头临时提供完整类型以保证兼容；只读调用方优先改用
// datacatalog_read.h，写操作请改走 datacatalog_write.h。

#include "datacatalog.h"
#include "datacatalog_read.h"
#include "catalogquery.h"
