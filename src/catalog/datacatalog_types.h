// 层：数据
#pragma once

// DataCatalog 公开值类型（模块化 P1）：与 DataCatalog 类声明拆开，
// 只读/传值调用方可以只包含本头，不必拉齐 datacatalog.h 的
// CatalogIndex / RoleRegistry / Result 等重依赖。
// 完整可变 API 仍在 datacatalog.h；只读句柄见 catalogquery.h。

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <cmath>
#include <optional>

struct CatalogEntity
{
  QString id;
  QString entityType;   // "well" | "seismic_survey" | "sequence_boundary" | "auxiliary" | "planned"
  QString name;

  // §3 井坐标：surface_x/y 是原始坐标（本工区=局部测网米），在真投影参数出现前
  // 地图一直读它；project_x/y 仅 coordinate_status=="ok" 时才写。
  double surfaceX = 0.0, surfaceY = 0.0;
  bool hasSurface = false;
  // #890：kb/td 的唯一合规读法是 kbValue()/tdValue()（缺失 → nullopt）。
  // 内存约定：缺失 = NaN。盘上 sqlite 列 NOT NULL，缺失落为伪 0 +
  // extra '#kbMissing'/'#tdMissing' 标记（无 schema 变更）；装载侧经
  // catalog_detail::storedDepth() 还原为 NaN。不要直接读 kb/td 做显示或
  // 计算——0 可能是伪值（旧数据）也可能是真 0，NaN 也不能直接参与运算。
  double kb = 0.0, td = 0.0;
  std::optional<double> kbValue() const { return std::isfinite(kb) ? std::optional<double>(kb) : std::nullopt; }
  std::optional<double> tdValue() const { return std::isfinite(td) ? std::optional<double>(td) : std::nullopt; }
  QString coordinateStatus; // "ok" | "untransformed" | "invalid" | "missing"

  // seismic_survey 几何（打开时冻结）。
  double inlineMin = 0, inlineMax = 0, xlineMin = 0, xlineMax = 0;
  double sampleIntervalUs = 0.0, startTimeMs = 0.0;
  QVector<QPair<double, double>> corners; // survey 角点 (x,y)

  QVariantMap extra;    // 前向扩展（如图例字典等）按原样 round-trip
};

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

