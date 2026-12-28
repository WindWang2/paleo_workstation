// 层：数据
#pragma once

// Catalog 资产与不可变版本值类型（PR-1.1：自 datacatalog_types.h 拆分）。
// 供仅需 CatalogAsset / CatalogVersion（如受管副本、SEG-Y 外链、SHA-256 校验与血统）
// 的调用方直接包含。

#include "catalog_ids.h"

#include <QString>
#include <QStringList>
#include <QVariantMap>

struct CatalogAsset
{
  QString id;
  QString type;         // 分类器类型（well_log / horizon / seismic / ...）
  QString format;       // 小写扩展名
  QString displayName;  // 导入时 = 源文件 basename；renameAsset 可改写（版本物理 fileName 不动）
};

struct CatalogVersion
{
  QString id;
  QString assetId;
  QString stage;        // "RAW" | "DERIVED" | "INTERMEDIATE" | "OUTPUT"
  // #476：0/1 档 = 「未编号/首版」——同资产允许重复（存量调用面广）；
  // >1 的显式编号族（assetops 的 current+1 单调面）按 (asset_id,version_number)
  // 唯一口径约束（addVersion 内存闸 + catalogstore 宽容唯一索引）。
  int versionNumber = 1;
  bool managed = true;  // false = 外部链接（SEG-Y 966MB 走这条）
  QString path;         // 受管：工程相对 {stage}/{asset_id}/{version_id}/{filename}；外链：绝对路径
  QString sourceUri;    // 导入源
  QString sha256;       // 受管副本校验和；外链 = 入库时源文件的 SHA-256（§3：打开时校验）
  QString fileName;
  QStringList parentVersionIds; // DERIVED → 源 RAW 版本
  QVariantMap extra;    // 如装箱栅格的碰撞计数
};
