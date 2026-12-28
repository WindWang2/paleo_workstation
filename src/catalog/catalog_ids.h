// 层：数据
#pragma once

// Catalog 轻量 ID 别名与前置声明头（PR-1.1）：
// 仅依赖 <QString>，供只需标识类型或指针/引用声明的头文件引入，
// 避免拉齐 datacatalog_types.h / datacatalog.h 的重型依赖。

#include <QString>

class DataCatalog;
class CatalogIndex;
class CatalogStore;
class DataCatalogRead;
class CatalogQuery;

struct CatalogEntity;
struct EntityAssetLink;
struct CatalogAsset;
struct CatalogVersion;
struct CatalogOp;

namespace paleo::catalog
{

using AssetId = QString;
using EntityId = QString;
using VersionId = QString;
using ProjectId = QString;
using RoleId = QString;

class ICatalogReader;
class ICatalogWriter;

} // namespace paleo::catalog
