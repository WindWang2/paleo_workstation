// 层：数据
#pragma once

// DataCatalog 公开值类型聚合头（向后兼容）：
// 分域值类型已拆至 catalog_ids.h / well_catalog_types.h /
// seismic_catalog_types.h / mapping_catalog_types.h；本头全部 re-export，
// 并保留 staging journal 值类型 CatalogOp。
// 新代码按需包含最小子头；只读查询接口见 icatalogreader.h / catalogquery.h。

#include "catalog_ids.h"
#include "mapping_catalog_types.h"
#include "seismic_catalog_types.h"
#include "well_catalog_types.h"

#include <QVariant>

// 审计 02 M-8 produce-then-commit：catalog 变更日志项。staging 副本（见
// DataCatalog::createStagingCopy）上每个成功的 mutator 记一条；owner 线程
// applyJournal 按原序用同一批 mutator 重放（同一基线 mutationSeq ⇒ 同一结果）。
// 纯值类型——跨线程交接安全。
struct CatalogOp
{
  enum class Kind
  {
    AddEntity,
    AddAsset,
    AddVersion,
    AddLink,
    UpdateLink,
    AttachLink,
    SetLinkUnresolved,
    SetLinkPrimary,
    MarkDownstreamStale,
    UpdateVersionExtra, // 方向 79：版本 extra 就地更新（锚深后补编辑）
    UpdateEntity, // 就地更新既有实体（F5 坐标回填）：追加在末尾——
                  // 中间插入会挪动既有枚举值，陈旧 .obj 与新鲜 obj 混链即错位
    ClearLinkPrimary, // 撤销第一次设主。
    SetProjectionCheckpoint // appended: durable projection and facts share one transaction
  };
  Kind kind = Kind::AddAsset;
  CatalogEntity entity;
  CatalogAsset asset;
  CatalogVersion version;
  EntityAssetLink link;
  int index = -1;   // Attach/SetLink*：links() 序号（基线 mutationSeq 下有效）
  QString id;       // AttachLink 实体 id；MarkDownstreamStale/UpdateVersionExtra 版本 id
  QString reason;   // MarkDownstreamStale
  QString extraKey; // UpdateVersionExtra：extra 键
  QVariant extraValue; // UpdateVersionExtra：新值（无效 QVariant = 删键）
};
