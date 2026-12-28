// 层：数据
#pragma once

// Catalog 实体-资产显式关联值类型（PR-1.1：自 datacatalog_types.h 拆分）。
// 供仅需 EntityAssetLink（角色槽、主关联、未决挂接）的调用方直接包含。

#include "catalog_ids.h"

#include <QString>

struct EntityAssetLink
{
  QString entityType;
  QString entityId;     // unresolved 链接允许为空（§3：资产保留、实体留空、不新建不合并）
  QString assetId;
  QString role;         // 链接角色——分组/树排序序/显示名的唯一权威是
                        // catalogroles.h 的 catalogRoles()（方向 92 单源：
                        // 树角色序与 AI 工具描述共用，新增角色先入表）
  bool isPrimary = true;
  bool unresolved = false;
  int ordinal = 0;      // B 包：同 (entity,role) 成员内业务序（如多 LAS 加载顺序）
  QString note;         // 未决备注：双候选记两个规范化井名；零匹配记未匹配名
};
