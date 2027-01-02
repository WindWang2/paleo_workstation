// 层：功能
// workflow/versionedassetsession.h — 版本化资产会话与 GPKG 工作副本存储（PR-2.1）。
//
// 沉淀 src/workflow/ 多条流程反复实现的生命周期：
//   打开工作副本 → 编辑脏态跟踪 → 保存版本 → 发布正式成果并签发 PublicationReceipt
//   → 回滚 / 丢弃清理。
//
// 工程文件布局兼容（不新增、不改名任何既有目录约定）：
//   · source_sink / source_sink_system：
//       artifacts/working/source_sink/{draftId}/source_sink.gpkg（SourceSinkStore 约定）
//   · edited_facies / mapping_draft，或 assetId 以 "draft." 开头：
//       artifacts/working/{draftId}/features.gpkg（MappingWorkbench 草稿约定）
//   · 其它角色：artifacts/working/{assetRole}/{assetId}/working.gpkg
//   · 提交版本落 catalog 受管路径 {stage}/{asset}/{version}/{file}（与
//     SourceSinkStore::saveVersion / FrameworkStore::save 同一 managedPath 口径）。
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "catalog/publicationreceipt.h"
#include "derivedassets.h"

#include <QFileInfo>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <utility>

class DataCatalog;

namespace paleo::workflow
{

struct WorkingCopyDescriptor
{
  QString assetId;
  QString assetRole;
  QString frameworkUnitId;
  QString workingPath;   // GPKG / JSON 工作副本绝对路径
  int baseVersion = 0;   // 打开时 catalog 中该资产的当前版本号（无版本为 0；-1 = 既有工作副本基线标记缺失/损坏，提交按冲突拒绝）
  bool dirty = false;
  // 绑定信息：openOrCreate 记录工程根与调用方 catalog（不拥有）。静态骨架接口
  // 不额外传 catalog，提交/发布经此绑定落到调用方已打开的同一实例，避免第二个
  // DataCatalog 实例交错重写 catalog。
  QString projectRoot;
  DataCatalog *catalog = nullptr;
  QString catalogAssetId; // 解析到的 catalog 资产 id（assetId 本身是资产 id 时相同）
  bool created = false;   // 本次 openOrCreate 时工作副本文件尚不存在
};

class PALEO_DOMAIN_WORKFLOW_EXPORT GpkgWorkingCopyStore
{
public:
  // 工作副本相对路径（按既有角色约定；非法路径段返回空串）。
  static QString workingCopyRelativePath(const QString &assetRole, const QString &assetId);

  // 打开既有工作副本，或为新草稿准备工作副本目录。catalog 可空（仅路径/文件面）。
  // assetId 可以是 catalog 资产 id，也可以是草稿键（如格架单元 id）。
  static paleo::Result<WorkingCopyDescriptor> openOrCreate(
      const QString &projectRoot, const QString &assetRole, const QString &assetId);
  static paleo::Result<WorkingCopyDescriptor> openOrCreate(
      DataCatalog *catalog, const QString &projectRoot, const QString &assetRole,
      const QString &assetId);

  // 把工作副本登记为该资产的新版本（复制到受管路径 + addVersion，原子批次）。
  // 返回新版本号。
  static paleo::Result<int> commitVersion(const WorkingCopyDescriptor &wc, const QString &note);

  // 发布正式成果：提交工作副本为 OUTPUT 版本，并在同一批次签发 PublicationReceipt。
  static paleo::Result<PublicationReceipt> publishArtifact(
      const WorkingCopyDescriptor &wc, const QString &outputRole, const QString &title);

  // 丢弃工作副本（只删工作副本文件及其空目录，不动已提交版本）。
  static void discard(const WorkingCopyDescriptor &wc);

  // 回滚工作副本：有基线版本时用基线版本字节覆盖工作副本；否则等同 discard。
  static paleo::VoidResult rollback(const WorkingCopyDescriptor &wc);

  // 工作副本与基线版本字节不同（或无基线但工作副本存在）→ 脏。
  static bool isDirty(const WorkingCopyDescriptor &wc);

  // WF-13 口径：回收未提交的 artifacts/derived 暂存文件，并移除因此变空的版本目录。
  // 已 commit 的版本文件不动（调用方只在写盘/commit 失败路径调用）。
  static void discardDerivedStaging(const DerivedStaging &staging);
};

// 版本化资产会话：持有文档 T，统一 open → dirty → save/commit → publish →
// rollback/discard。持久化细节由 GpkgWorkingCopyStore 承担；文档与文件之间的
// 读写由调用方注入（不同资产的 GPKG/JSON 编码各不相同）。
template <typename T>
class VersionedAssetSession
{
public:
  using Reader = std::function<paleo::Result<T>(const QString &path)>;
  using Writer = std::function<paleo::VoidResult(const QString &path, const T &value)>;

  VersionedAssetSession() = default;
  VersionedAssetSession(Reader reader, Writer writer)
    : m_reader(std::move(reader)), m_writer(std::move(writer))
  {
  }

  void setCodec(Reader reader, Writer writer)
  {
    m_reader = std::move(reader);
    m_writer = std::move(writer);
  }

  bool isOpen() const { return m_open; }
  const WorkingCopyDescriptor &descriptor() const { return m_wc; }
  WorkingCopyDescriptor &descriptor() { return m_wc; }

  const T &document() const { return m_doc; }
  T &document() { return m_doc; }

  // 打开会话。工作副本存在且 reader 已注入时读入文档；否则文档保持 fallback。
  paleo::VoidResult open(DataCatalog *catalog, const QString &projectRoot, const QString &assetRole,
                         const QString &assetId, T fallback = T())
  {
    const auto opened = GpkgWorkingCopyStore::openOrCreate(catalog, projectRoot, assetRole, assetId);
    if (!opened)
      return paleo::VoidResult::error(opened.code(), opened.message(), opened.context());
    m_wc = opened.value();
    m_doc = std::move(fallback);
    m_baseline = m_doc;
    if (m_reader && QFileInfo::exists(m_wc.workingPath))
    {
      auto loaded = m_reader(m_wc.workingPath);
      if (!loaded)
        return paleo::VoidResult::error(loaded.code(), loaded.message(), loaded.context());
      m_doc = std::move(loaded.value());
      m_baseline = m_doc;
    }
    m_open = true;
    m_wc.dirty = GpkgWorkingCopyStore::isDirty(m_wc);
    return paleo::VoidResult::ok({});
  }

  // 编辑：修改文档并标脏。
  template <typename Fn>
  void edit(Fn &&fn)
  {
    std::forward<Fn>(fn)(m_doc);
    markDirty();
  }
  void markDirty() { m_wc.dirty = true; }
  bool isDirty() const { return m_wc.dirty; }

  // 把当前文档写入工作副本（writer 未注入时跳过写盘）。
  paleo::VoidResult saveWorkingCopy()
  {
    if (!m_open)
      return paleo::VoidResult::error(QStringLiteral("versioned_session.not_open"),
                                      QStringLiteral("版本化资产会话未打开"));
    if (!m_writer)
      return paleo::VoidResult::ok({});
    return m_writer(m_wc.workingPath, m_doc);
  }

  paleo::Result<int> commit(const QString &note)
  {
    const paleo::VoidResult saved = saveWorkingCopy();
    if (!saved)
      return paleo::Result<int>::error(saved.code(), saved.message(), saved.context());
    const auto committed = GpkgWorkingCopyStore::commitVersion(m_wc, note);
    if (committed)
    {
      m_wc.dirty = false;
      m_wc.baseVersion = committed.value();
      m_baseline = m_doc;
    }
    return committed;
  }

  paleo::Result<PublicationReceipt> publish(const QString &outputRole, const QString &title)
  {
    const paleo::VoidResult saved = saveWorkingCopy();
    if (!saved)
      return paleo::Result<PublicationReceipt>::error(saved.code(), saved.message(), saved.context());
    auto published = GpkgWorkingCopyStore::publishArtifact(m_wc, outputRole, title);
    if (published)
    {
      m_wc.dirty = false;
      m_baseline = m_doc;
      // 发布登记了新版本：基线版本号随之推进（publishArtifact 不改写入参描述符）。
      const auto refreshed = GpkgWorkingCopyStore::openOrCreate(m_wc.catalog, m_wc.projectRoot,
                                                               m_wc.assetRole, m_wc.assetId);
      if (refreshed)
        m_wc.baseVersion = refreshed.value().baseVersion;
    }
    return published;
  }

  // 回滚：工作副本恢复到基线版本，文档恢复到上次打开/提交时的内容，清除脏态。
  paleo::VoidResult rollback()
  {
    if (!m_open)
      return paleo::VoidResult::error(QStringLiteral("versioned_session.not_open"),
                                      QStringLiteral("版本化资产会话未打开"));
    const paleo::VoidResult r = GpkgWorkingCopyStore::rollback(m_wc);
    if (!r)
      return r;
    m_doc = m_baseline;
    m_wc.dirty = false;
    return r;
  }

  // 丢弃：删除工作副本并关闭会话。
  void discard()
  {
    if (m_open)
      GpkgWorkingCopyStore::discard(m_wc);
    m_doc = T();
    m_baseline = T();
    m_wc = WorkingCopyDescriptor();
    m_open = false;
  }

private:
  WorkingCopyDescriptor m_wc;
  T m_doc{};
  T m_baseline{};
  Reader m_reader;
  Writer m_writer;
  bool m_open = false;
};

} // namespace paleo::workflow
