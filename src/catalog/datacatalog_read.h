// 层：数据
#pragma once

// DataCatalog 读侧窄入口（模块化 P1）：
// - 值类型：datacatalog_types.h
// - 只读句柄：catalogquery.h（前向声明 DataCatalog，不拉完整类定义）
//
// 需要调用 DataCatalog 的 const 查询方法时，TU 仍须包含 datacatalog.h
// （方法声明与类体尚未拆到独立基类头；完整虚基类拆分留待可编译验证的后续 PR）。
// 本头用于「只持有/传递只读能力 + 值类型」的边界，避免无必要的重 include。

#include "datacatalog_types.h"
#include "catalogquery.h"
