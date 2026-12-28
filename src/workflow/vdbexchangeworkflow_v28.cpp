// 层：功能
#include "vdbexchangeworkflow.h"

#include "../io/vdbgeologyrecords.h"
#include "../services/vdbgateway.h"

#include <QFile>
#include <QFileInfo>
#include <QPointer>

#include <algorithm>
#include <memory>

namespace paleo::vdb {

qint64 VdbExchangeWorkflow::loadAllPackages(int current, int size, const QString &software, const QString &creator,
    const std::function<void(const QVector<VdbPackage> &, qint64, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbPackage>>();
  auto total = std::make_shared<qint64>(0);
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, current, size, software, creator, rows, total](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.allPackages(current, size, software, creator, rows.get(), total.get());
      },
      [alive, done, rows, total](const VdbError &error) {
        if (alive && done) done(*rows, *total, error);
      });
  if (id <= 0 && done) done(*rows, 0, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadSynergisticResources(const QString &packageId, int current, int size,
    const QString &source, const QString &creator,
    const std::function<void(const QVector<VdbResource> &, qint64, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbResource>>();
  auto total = std::make_shared<qint64>(0);
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, packageId, current, size, source, creator, rows, total](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.synergisticResources(packageId, current, size, source, creator, rows.get(), total.get());
      },
      [alive, done, rows, total](const VdbError &error) {
        if (alive && done) done(*rows, *total, error);
      });
  if (id <= 0 && done) done(*rows, 0, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadDatasetMappings(const QString &scenarioId, const QString &software,
    const QString &version,
    const std::function<void(const QVector<VdbDatasetMapping> &, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbDatasetMapping>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, scenarioId, software, version, rows](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.datasetMappings(scenarioId, software, version, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadDataItemMappings(const QStringList &mappingIds,
    const std::function<void(const QVector<VdbDataItemMapping> &, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbDataItemMapping>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, mappingIds, rows](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.dataItemMappings(mappingIds, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::pushToSoftware(const VdbPushToSoftwareRequest &request,
    const std::function<void(bool, const VdbError &)> &done) {
  auto accepted = std::make_shared<bool>(false);
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Transfer,
      [settings, request, accepted](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.pushResourcesToSoftware(request, accepted.get());
      },
      [alive, done, accepted](const VdbError &error) {
        if (alive && done) done(*accepted, error);
      });
  if (id <= 0 && done) done(false, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadPushStatuses(const QString &pushDataBatchId,
    const std::function<void(const QVector<VdbPushResourceStatus> &, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbPushResourceStatus>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, pushDataBatchId, rows](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.pushResourceStatuses(pushDataBatchId, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::generateVdbTicket(const QString &bearerToken, const QString &software,
    const QString &softwareVersion, const std::function<void(const QString &, const VdbError &)> &done) {
  auto ticket = std::make_shared<QString>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, bearerToken, software, softwareVersion, ticket](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.generateVdbTicket(bearerToken, software, softwareVersion, ticket.get());
      },
      [alive, done, ticket](const VdbError &error) {
        if (alive && done) done(*ticket, error);
      });
  if (id <= 0 && done) done({}, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::decryptLocalTicket(const QString &ticket,
    const std::function<void(const VdbTicketUser &, const VdbError &)> &done) {
  auto user = std::make_shared<VdbTicketUser>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [settings, ticket, user](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(settings);
        return gateway.decryptTicket(ticket, user.get());
      },
      [alive, done, user](const VdbError &error) {
        if (alive && done) done(*user, error);
      });
  if (id <= 0 && done) done(*user, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

VdbError VdbExchangeWorkflow::uploadLargeFileWithGateway(VdbGateway &gateway, const QString &localPath,
    const QString &fileName, qint64 partBytes, const QString &existingFileId,
    const VdbJobContext &ctx, QString *outFileId) {
  const QFileInfo info(localPath);
  if (!info.exists() || !info.isFile() || info.size() <= 0)
    return {VdbErrorKind::LocalFile, QStringLiteral("Local file missing or empty")};
  const qint64 totalBytes = info.size();
  const qint64 chunkSize = partBytes > 0 ? partBytes : (20LL * 1024 * 1024);
  const QString uploadName = fileName.trimmed().isEmpty() ? info.fileName() : fileName.trimmed();
  VdbMultipartState state;
  VdbError err = gateway.multipartState(uploadName, totalBytes, chunkSize, existingFileId, &state);
  if (err.has()) return err;
  if (outFileId) *outFileId = state.fileId;
  if (state.isMerge) return {};
  const qint64 partCount = (totalBytes + chunkSize - 1) / chunkSize;
  qint64 uploadedBytes = 0;
  for (const VdbMultipartPart &part : state.parts) {
    if (part.uploaded && part.partNumber >= 1 && part.partNumber <= partCount) {
      const qint64 off = qint64(part.partNumber - 1) * chunkSize;
      uploadedBytes += std::min(chunkSize, totalBytes - off);
    }
  }
  auto isDone = [&](int num) {
    return std::any_of(state.parts.cbegin(), state.parts.cend(),
                       [num](const VdbMultipartPart &p) { return p.partNumber == num && p.uploaded; });
  };
  for (int partNo = 1; partNo <= int(partCount); ++partNo) {
    if (ctx.cancelled && ctx.cancelled())
      return {VdbErrorKind::Cancelled, QStringLiteral("Multipart upload cancelled")};
    if (isDone(partNo)) continue;
    const qint64 off = qint64(partNo - 1) * chunkSize;
    const qint64 len = std::min(chunkSize, totalBytes - off);
    if (ctx.progress)
      ctx.progress(tr("分片 %1/%2").arg(partNo).arg(partCount), uploadedBytes, totalBytes);
    err = gateway.uploadPart(state.fileId, partNo, localPath, off, len);
    if (err.has()) return err;
    uploadedBytes += len;
  }
  if (ctx.cancelled && ctx.cancelled())
    return {VdbErrorKind::Cancelled, QStringLiteral("Multipart upload cancelled")};
  if (ctx.progress) ctx.progress(tr("合并分片"), uploadedBytes, totalBytes);
  return gateway.mergeChunks(state.fileId);
}

qint64 VdbExchangeWorkflow::uploadLargeFile(const QString &localPath, const QString &fileName, qint64 partBytes,
    const QString &existingFileId, const std::function<void(const QString &, const VdbError &)> &done) {
  auto outFileId = std::make_shared<QString>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Transfer,
      [settings, localPath, fileName, partBytes, existingFileId, outFileId](
          VdbGateway &gateway, const VdbJobContext &ctx) -> VdbError {
        gateway.applySettings(settings);
        return uploadLargeFileWithGateway(gateway, localPath, fileName, partBytes, existingFileId, ctx, outFileId.get());
      },
      [alive, done, outFileId](const VdbError &error) {
        if (alive && done) done(*outFileId, error);
      });
  if (id <= 0 && done) done({}, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

paleo::VoidResult VdbExchangeWorkflow::writeOutboundAsset(const OutboundSource &source, const QString &path) {
  QFile in(source.assetPath);
  if (!in.open(QIODevice::ReadOnly))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), in.errorString(), {});
  if (paleo::io::vdbgeo::isVdbFaultPolygonCode(source.typeCode) &&
      source.assetPath.endsWith(QLatin1String(".geojson"), Qt::CaseInsensitive)) {
    const auto parsed = paleo::io::vdbgeo::faultPolygonsFromGeoJson(in.readAll(), source.typeCode);
    if (!parsed) return paleo::VoidResult::error(parsed.code(), parsed.message(), parsed.context());
    const auto encoded = paleo::io::vdbgeo::encodeVdbFaultPolygonJson(parsed.value());
    if (!encoded) return paleo::VoidResult::error(encoded.code(), encoded.message(), encoded.context());
    QFile outFile(path);
    if (!outFile.open(QIODevice::WriteOnly) || outFile.write(encoded.value()) != encoded.value().size())
      return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), outFile.errorString(), {});
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  in.close();
  if (!QFile::copy(source.assetPath, path))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), tr("无法复制出站资产文件"), {});
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::vdb
