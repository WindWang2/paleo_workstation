// 层：功能
#include "versionedassetsession.h"

#include "../catalog/datacatalog.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace paleo::workflow
{
namespace
{

paleo::VoidResult failVoid(const QString &code, const QString &message)
{
  return paleo::VoidResult::error(code, message);
}

bool safeSegment(const QString &segment)
{
  return !segment.isEmpty() && DataCatalog::isSafePathSegment(segment);
}

bool isSourceSinkRole(const QString &role)
{
  return role == QLatin1String("source_sink") || role == QLatin1String("source_sink_system");
}

bool isMappingDraftRole(const QString &role, const QString &assetId)
{
  return role == QLatin1String("edited_facies") || role == QLatin1String("mapping_draft") ||
         assetId.startsWith(QLatin1String("draft."));
}

QString sha256Hex(const QByteArray &bytes)
{
  return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString fileSha256(const QString &path)
{
  if (!QFileInfo::exists(path))
    return {};
  return DataCatalog::sha256FileHex(path);
}

// 解析描述符绑定的 catalog 资产：优先 catalogAssetId，其次 assetId 本身是资产 id，
// 再次按 source_sink 的格架单元绑定（extra.unitId / frameworkUnitId）查找。
QString assetTypeForRole(const QString &role)
{
  if (role == QLatin1String("source_sink"))
    return QStringLiteral("source_sink_system");
  return role;
}

QString baseVersionSidecarPath(const QString &workingPath)
{
  return workingPath.isEmpty() ? QString() : (workingPath + QStringLiteral(".basever"));
}

bool writeBaseVersionSidecar(const QString &workingPath, int versionNumber)
{
  const QString sp = baseVersionSidecarPath(workingPath);
  if (sp.isEmpty() || versionNumber <= 0) return false;
  QSaveFile f(sp);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
  {
    qWarning("versionedassetsession: basever sidecar open failed: %s", qPrintable(f.errorString()));
    return false;
  }
  const QByteArray bytes = QByteArray::number(versionNumber);
  if (f.write(bytes) != bytes.size() || !f.commit())
  {
    qWarning("versionedassetsession: basever sidecar write failed: %s", qPrintable(f.errorString()));
    return false;
  }
  return true;
}

int readBaseVersionSidecar(const QString &workingPath)
{
  const QString sp = baseVersionSidecarPath(workingPath);
  if (sp.isEmpty() || !QFileInfo::exists(sp)) return 0;
  QFile f(sp);
  if (!f.open(QIODevice::ReadOnly)) return 0;
  bool ok = false;
  const int v = f.readAll().trimmed().toInt(&ok);
  return (ok && v > 0) ? v : 0;
}

QString resolveCatalogAsset(const WorkingCopyDescriptor &wc)
{
  DataCatalog *catalog = wc.catalog;
  if (catalog == nullptr || !catalog->isOpen())
    return {};
  if (!wc.catalogAssetId.isEmpty() && !catalog->assetById(wc.catalogAssetId).id.isEmpty())
    return wc.catalogAssetId;
  if (!wc.assetId.isEmpty() && !catalog->assetById(wc.assetId).id.isEmpty())
    return wc.assetId;
  // 草稿键首次提交时新建的资产：按版本 extra 记录的工作副本键回查，重开工程后仍可复用。
  if (!wc.assetId.isEmpty())
  {
    for (const CatalogAsset &a : catalog->assets())
    {
      if (a.type != assetTypeForRole(wc.assetRole))
        continue;
      for (const CatalogVersion &v : catalog->versionsForAsset(a.id))
        if (v.extra.value(QStringLiteral("working_copy_id")).toString() == wc.assetId)
          return a.id;
    }
  }
  return {};
}

struct CommittedVersion
{
  QString assetId;
  QString versionId;
  QString relativePath;
  QString absolutePath;
  QString sha256;
  int versionNumber = 0;
};

// 把工作副本复制为受管版本并登记。receiptOut 非空时在同一批次签发 PublicationReceipt。
paleo::Result<CommittedVersion> commitWorkingCopy(WorkingCopyDescriptor &wc, const QString &stage,
                                                  const QString &note, const QString &title,
                                                  PublicationReceipt *receiptOut)
{
  using R = paleo::Result<CommittedVersion>;
  DataCatalog *catalog = wc.catalog;
  if (catalog == nullptr || !catalog->isOpen())
    return R::error(QStringLiteral("working_copy.catalog_unbound"),
                    QStringLiteral("工作副本提交未绑定已打开的 catalog"));
  if (catalog->refusesWrites())
    return R::error(QStringLiteral("working_copy.read_only"), QStringLiteral("catalog 处于只读态，工作副本未提交"));
  if (catalog->hasActiveBatch())
    return R::error(QStringLiteral("working_copy.batch_in_progress"),
                    QStringLiteral("工作副本提交需要独立事务"));
  if (wc.workingPath.isEmpty() || !QFileInfo::exists(wc.workingPath))
    return R::error(QStringLiteral("working_copy.missing"),
                    QStringLiteral("工作副本不存在：%1").arg(wc.workingPath));

  DataCatalog::BatchSave batch(catalog);

  QString assetId = resolveCatalogAsset(wc);
  bool assetAdded = false;
  if (assetId.isEmpty())
  {
    CatalogAsset asset;
    asset.id = catalog->nextAssetId();
    asset.type = assetTypeForRole(wc.assetRole);
    asset.format = QFileInfo(wc.workingPath).suffix().toLower();
    asset.displayName = title.isEmpty() ? wc.assetId : title;
    QString err;
    if (!catalog->addAsset(asset, &err))
    {
      batch.abort();
      return R::error(QStringLiteral("working_copy.asset_failed"), err);
    }
    assetId = asset.id;
    assetAdded = true;
  }

  const CatalogVersion prev = catalog->currentVersion(assetId);
  if (!prev.id.isEmpty() && wc.baseVersion != 0 && wc.baseVersion != prev.versionNumber)
  {
    batch.abort();
    const QString message =
        wc.baseVersion > 0
            ? QStringLiteral("版本冲突：工作副本基线为 v%1，但 catalog 当前已更新至 v%2")
                  .arg(wc.baseVersion)
                  .arg(prev.versionNumber)
            : QStringLiteral("版本冲突：工作副本基线标记缺失或损坏（基线未知），但 catalog 当前已更新至 v%1")
                  .arg(prev.versionNumber);
    return R::error(
        QStringLiteral("working_copy.version_conflict"),
        message,
        {{QStringLiteral("baseVersion"), wc.baseVersion},
         {QStringLiteral("currentVersion"), prev.versionNumber}});
  }
  const QString versionId = catalog->nextVersionId();
  const QString fileName = QFileInfo(wc.workingPath).fileName();
  const QString rel = DataCatalog::managedPath(stage, assetId, versionId, fileName);
  if (rel.isEmpty())
  {
    batch.abort();
    return R::error(QStringLiteral("working_copy.bad_path"), QStringLiteral("受管版本路径不合法"));
  }
  const QString abs = QDir(wc.projectRoot).absoluteFilePath(rel);
  if (!QDir().mkpath(QFileInfo(abs).absolutePath()))
  {
    batch.abort();
    return R::error(QStringLiteral("working_copy.mkdir_failed"),
                    QStringLiteral("版本目录创建失败：%1").arg(QFileInfo(abs).absolutePath()));
  }
  QFile::remove(abs);
  if (!QFile::copy(wc.workingPath, abs))
  {
    batch.abort();
    return R::error(QStringLiteral("working_copy.copy_failed"),
                    QStringLiteral("工作副本复制失败：%1 → %2").arg(wc.workingPath, abs));
  }
  QFile::setPermissions(abs, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser |
                                 QFileDevice::ReadGroup | QFileDevice::ReadOther);
  const QString sha = fileSha256(abs);
  if (sha.isEmpty())
  {
    batch.abort();
    QFile::remove(abs);
    return R::error(QStringLiteral("working_copy.sha_failed"), QStringLiteral("版本文件校验和计算失败"));
  }

  CatalogVersion ver;
  ver.id = versionId;
  ver.assetId = assetId;
  ver.stage = stage.toUpper();
  ver.versionNumber = prev.id.isEmpty() ? 1 : prev.versionNumber + 1;
  ver.managed = true;
  ver.path = rel;
  ver.fileName = fileName;
  ver.sha256 = sha;
  ver.sourceUri = QStringLiteral("paleo://working-copy/%1").arg(wc.assetRole);
  ver.parentVersionIds = prev.id.isEmpty() ? QStringList() : QStringList{prev.id};
  if (!note.isEmpty())
    ver.extra.insert(QStringLiteral("note"), note);
  if (!wc.frameworkUnitId.isEmpty())
    ver.extra.insert(QStringLiteral("frameworkUnitId"), wc.frameworkUnitId);
  ver.extra.insert(QStringLiteral("working_copy_role"), wc.assetRole);
  ver.extra.insert(QStringLiteral("working_copy_id"), wc.assetId);

  PublicationReceipt receipt;
  if (receiptOut != nullptr)
  {
    const QString documentId = wc.projectRoot.isEmpty() ? assetId : QDir(wc.projectRoot).dirName();
    const QString operationId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonArray members;
    members.append(QJsonObject{{"portId", QStringLiteral("OUTPUT")},
                               {"assetId", assetId},
                               {"versionId", versionId},
                               {"path", rel},
                               {"sha256", sha},
                               {"expectedHead", prev.id}});
    receipt.value = QJsonObject{{"schema", 2},
                                {"ready", true},
                                {"code", "committed"},
                                {"documentId", documentId.isEmpty() ? assetId : documentId},
                                {"operationId", operationId},
                                {"outputSetId", versionId},
                                {"algorithmId", QStringLiteral("working_copy.publish")},
                                {"requestHash", sha256Hex((assetId + versionId + sha).toUtf8())},
                                {"planHash", sha256Hex((rel + title).toUtf8())},
                                {"members", members}};
    receipt.value.insert(QStringLiteral("manifestHash"), PublicationReceipt::hash(receipt.value));
    ver.extra.insert(QStringLiteral("outputSet"), receipt.value.toVariantMap());
    if (!title.isEmpty())
      ver.extra.insert(QStringLiteral("title"), title);
  }

  QString verr;
  if (!catalog->addVersion(ver, &verr))
  {
    batch.abort();
    QFile::remove(abs);
    return R::error(QStringLiteral("working_copy.version_failed"), verr);
  }
  if (receiptOut != nullptr)
  {
    QString perr;
    if (!catalog->stagePublication(receipt, &perr))
    {
      batch.abort();
      QFile::remove(abs);
      return R::error(QStringLiteral("working_copy.receipt_failed"), perr);
    }
  }
  QString ferr;
  if (!batch.flush(&ferr))
  {
    QFile::remove(abs);
    return R::error(QStringLiteral("working_copy.flush_failed"), ferr);
  }
  Q_UNUSED(assetAdded);

  wc.catalogAssetId = assetId;
  wc.baseVersion = ver.versionNumber;
  if (!writeBaseVersionSidecar(wc.workingPath, wc.baseVersion))
    qWarning("versionedassetsession: 工作副本基线 sidecar 写入失败，下次打开将按基线未知处理：%s",
             qPrintable(wc.workingPath));
  wc.dirty = false;
  if (receiptOut != nullptr)
    *receiptOut = receipt;

  CommittedVersion out;
  out.assetId = assetId;
  out.versionId = versionId;
  out.relativePath = rel;
  out.absolutePath = abs;
  out.sha256 = sha;
  out.versionNumber = ver.versionNumber;
  return R::ok(out);
}

QString baselinePath(const WorkingCopyDescriptor &wc)
{
  const QString assetId = resolveCatalogAsset(wc);
  if (assetId.isEmpty())
    return {};
  const CatalogVersion cur = wc.catalog->currentVersion(assetId);
  if (cur.id.isEmpty())
    return {};
  return DataCatalog::resolvedVersionPath(wc.projectRoot, cur);
}

} // namespace

QString GpkgWorkingCopyStore::workingCopyRelativePath(const QString &assetRole, const QString &assetId)
{
  if (!safeSegment(assetId))
    return {};
  if (isSourceSinkRole(assetRole))
    return QStringLiteral("artifacts/working/source_sink/%1/source_sink.gpkg").arg(assetId);
  if (isMappingDraftRole(assetRole, assetId))
    return QStringLiteral("artifacts/working/%1/features.gpkg").arg(assetId);
  if (!safeSegment(assetRole))
    return {};
  return QStringLiteral("artifacts/working/%1/%2/working.gpkg").arg(assetRole, assetId);
}

paleo::Result<WorkingCopyDescriptor> GpkgWorkingCopyStore::openOrCreate(
    const QString &projectRoot, const QString &assetRole, const QString &assetId)
{
  return openOrCreate(nullptr, projectRoot, assetRole, assetId);
}

paleo::Result<WorkingCopyDescriptor> GpkgWorkingCopyStore::openOrCreate(
    DataCatalog *catalog, const QString &projectRoot, const QString &assetRole, const QString &assetId)
{
  using R = paleo::Result<WorkingCopyDescriptor>;
  if (projectRoot.isEmpty() || !QFileInfo(projectRoot).isDir())
    return R::error(QStringLiteral("working_copy.no_project"), QStringLiteral("工程目录不存在：%1").arg(projectRoot));
  if (assetRole.isEmpty())
    return R::error(QStringLiteral("working_copy.bad_role"), QStringLiteral("资产角色为空"));
  const QString rel = workingCopyRelativePath(assetRole, assetId);
  if (rel.isEmpty())
    return R::error(QStringLiteral("working_copy.bad_id"),
                    QStringLiteral("资产角色或标识不是合法路径段：%1/%2").arg(assetRole, assetId));

  WorkingCopyDescriptor wc;
  wc.assetId = assetId;
  wc.assetRole = assetRole;
  wc.projectRoot = QDir::cleanPath(QFileInfo(projectRoot).absoluteFilePath());
  wc.catalog = catalog;
  wc.workingPath = QDir(wc.projectRoot).absoluteFilePath(rel);
  if (isSourceSinkRole(assetRole))
    wc.frameworkUnitId = assetId;

  const bool existed = QFileInfo::exists(wc.workingPath);
  wc.created = !existed;
  if (!QDir().mkpath(QFileInfo(wc.workingPath).absolutePath()))
    return R::error(QStringLiteral("working_copy.mkdir_failed"),
                    QStringLiteral("工作副本目录创建失败：%1").arg(QFileInfo(wc.workingPath).absolutePath()));

  // 旧工程兼容：工作副本缺失而已有提交版本时，从当前版本恢复工作副本
  //（与 SourceSinkWorkflow 打开已提交系统时重建草稿的口径一致）。
  if (!existed)
  {
    const QString base = baselinePath(wc);
    if (!base.isEmpty() && QFileInfo::exists(base))
    {
      if (!QFile::copy(base, wc.workingPath))
        return R::error(QStringLiteral("working_copy.restore_failed"),
                        QStringLiteral("无法从已提交版本恢复工作副本：%1").arg(base));
      QFile::setPermissions(wc.workingPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                QFileDevice::ReadUser | QFileDevice::WriteUser);
    }
  }

  const QString asset = resolveCatalogAsset(wc);
  if (!asset.isEmpty())
  {
    wc.catalogAssetId = asset;
    const CatalogVersion cur = catalog->currentVersion(asset);
    const int savedBase = existed ? readBaseVersionSidecar(wc.workingPath) : 0;
    if (savedBase > 0)
      wc.baseVersion = savedBase;
    else if (!existed)
      wc.baseVersion = cur.id.isEmpty() ? 0 : cur.versionNumber;
    else
      // 既有工作副本但 sidecar 缺失/损坏：基线未知，不得回落为 catalog 当前版本（否则冲突检查 fail-open）。
      wc.baseVersion = cur.id.isEmpty() ? 0 : -1;
    if (!existed && wc.baseVersion > 0 &&
        !writeBaseVersionSidecar(wc.workingPath, wc.baseVersion))
      qWarning("versionedassetsession: 工作副本基线 sidecar 写入失败，下次打开将按基线未知处理：%s",
               qPrintable(wc.workingPath));
  }
  else if (existed)
  {
    wc.baseVersion = readBaseVersionSidecar(wc.workingPath);
  }
  wc.dirty = isDirty(wc);
  return R::ok(wc);
}

paleo::Result<int> GpkgWorkingCopyStore::commitVersion(const WorkingCopyDescriptor &wc, const QString &note)
{
  WorkingCopyDescriptor copy = wc;
  const auto committed = commitWorkingCopy(copy, QStringLiteral("derived"), note, QString(), nullptr);
  if (!committed)
    return paleo::Result<int>::error(committed.code(), committed.message(), committed.context());
  return paleo::Result<int>::ok(committed.value().versionNumber);
}

paleo::Result<PublicationReceipt> GpkgWorkingCopyStore::publishArtifact(
    const WorkingCopyDescriptor &wc, const QString &outputRole, const QString &title)
{
  using R = paleo::Result<PublicationReceipt>;
  WorkingCopyDescriptor copy = wc;
  const QString stage = outputRole.isEmpty() ? QStringLiteral("output") : outputRole.toLower();
  if (!safeSegment(stage))
    return R::error(QStringLiteral("working_copy.bad_role"), QStringLiteral("发布角色不是合法路径段：%1").arg(outputRole));
  PublicationReceipt receipt;
  const auto committed = commitWorkingCopy(copy, stage, QString(), title, &receipt);
  if (!committed)
    return R::error(committed.code(), committed.message(), committed.context());
  return R::ok(receipt);
}

void GpkgWorkingCopyStore::discard(const WorkingCopyDescriptor &wc)
{
  if (wc.workingPath.isEmpty())
    return;
  if (QFileInfo::exists(wc.workingPath))
  {
    QFile::setPermissions(wc.workingPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QFile::remove(wc.workingPath);
  }
  QFile::remove(baseVersionSidecarPath(wc.workingPath));
  const QDir parent = QFileInfo(wc.workingPath).dir();
  const QString workingRoot = QDir::cleanPath(QDir(wc.projectRoot).absoluteFilePath(QStringLiteral("artifacts/working")));
  const QString parentPath = QDir::cleanPath(parent.absolutePath());
  if (parentPath.startsWith(workingRoot + QLatin1Char('/')) && parent.exists() &&
      parent.entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden).isEmpty())
    QDir().rmdir(parentPath);
}

paleo::VoidResult GpkgWorkingCopyStore::rollback(const WorkingCopyDescriptor &wc)
{
  const QString assetId = resolveCatalogAsset(wc);
  const QString base = baselinePath(wc);
  if (base.isEmpty() || !QFileInfo::exists(base))
  {
    // 只有从未提交的新草稿才允许通过丢弃文件完成回滚；已有版本或基线丢失时保留工作副本并报错。
    if (!assetId.isEmpty() || wc.baseVersion > 0 || !wc.catalogAssetId.isEmpty())
      return failVoid(QStringLiteral("working_copy.baseline_unavailable"),
                      QStringLiteral("基线版本不可用，已保留工作副本：%1").arg(wc.workingPath));
    if (!wc.workingPath.isEmpty() && QFileInfo::exists(wc.workingPath))
    {
      QFile::setPermissions(wc.workingPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
      if (!QFile::remove(wc.workingPath))
        return failVoid(QStringLiteral("working_copy.discard_failed"),
                        QStringLiteral("无法删除草稿工作副本：%1").arg(wc.workingPath));
    }
    QFile::remove(baseVersionSidecarPath(wc.workingPath));
    return paleo::VoidResult::ok({});
  }
  if (QDir::cleanPath(base) == QDir::cleanPath(wc.workingPath))
    return paleo::VoidResult::ok({});
  if (!QDir().mkpath(QFileInfo(wc.workingPath).absolutePath()))
    return failVoid(QStringLiteral("working_copy.rollback_failed"),
                    QStringLiteral("无法创建工作副本目录：%1").arg(QFileInfo(wc.workingPath).absolutePath()));
  const QString tmp = wc.workingPath + QStringLiteral(".rollback-tmp-%1").arg(QCoreApplication::applicationPid());
  QFile::remove(tmp);
  if (!QFile::copy(base, tmp))
    return failVoid(QStringLiteral("working_copy.rollback_failed"),
                    QStringLiteral("无法用基线版本恢复工作副本：%1").arg(base));
  QFile::setPermissions(tmp, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                 QFileDevice::ReadUser | QFileDevice::WriteUser);
  QString bak;
  if (QFileInfo::exists(wc.workingPath))
  {
    bak = wc.workingPath + QStringLiteral(".rollback-bak-%1").arg(QCoreApplication::applicationPid());
    QFile::remove(bak);
    if (!QFile::rename(wc.workingPath, bak))
    {
      QFile::remove(tmp);
      return failVoid(QStringLiteral("working_copy.rollback_failed"),
                      QStringLiteral("无法替换当前工作副本：%1").arg(wc.workingPath));
    }
  }
  if (!QFile::rename(tmp, wc.workingPath))
  {
    if (!bak.isEmpty()) QFile::rename(bak, wc.workingPath);
    QFile::remove(tmp);
    return failVoid(QStringLiteral("working_copy.rollback_failed"),
                    QStringLiteral("无法提交回滚后的工作副本：%1").arg(wc.workingPath));
  }
  if (!bak.isEmpty()) QFile::remove(bak);
  const CatalogVersion cur = wc.catalog && !assetId.isEmpty() ? wc.catalog->currentVersion(assetId) : CatalogVersion{};
  if (!cur.id.isEmpty())
    if (!writeBaseVersionSidecar(wc.workingPath, cur.versionNumber))
      // 清掉可能残留的旧基线标记：读侧缺 sidecar 按基线未知 fail-closed，避免旧值错判。
      QFile::remove(baseVersionSidecarPath(wc.workingPath));
  return paleo::VoidResult::ok({});
}

bool GpkgWorkingCopyStore::isDirty(const WorkingCopyDescriptor &wc)
{
  const bool hasWorking = !wc.workingPath.isEmpty() && QFileInfo::exists(wc.workingPath);
  const QString base = baselinePath(wc);
  if (base.isEmpty() || !QFileInfo::exists(base))
    return hasWorking;
  if (!hasWorking)
    return false;
  if (QDir::cleanPath(base) == QDir::cleanPath(wc.workingPath))
    return false;
  return fileSha256(base) != fileSha256(wc.workingPath);
}

void GpkgWorkingCopyStore::discardDerivedStaging(const DerivedStaging &staging)
{
  if (staging.absolutePath.isEmpty())
    return;
  QFile::setPermissions(staging.absolutePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  QFile::remove(staging.absolutePath);
  const QDir parent = QFileInfo(staging.absolutePath).dir();
  if (parent.dirName() != QLatin1String(".") && parent.exists() &&
      parent.entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty())
    QDir().rmdir(parent.absolutePath());
}

} // namespace paleo::workflow
