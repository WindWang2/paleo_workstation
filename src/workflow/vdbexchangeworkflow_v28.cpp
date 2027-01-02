// 层：功能
#include "vdbexchangeworkflow.h"

#include "../domain/wellnumeric.h"
#include "../io/vdbgeologyrecords.h"
#include "../metadata/paleoprojectfile.h"
#include "../services/vdbgateway.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <cmath>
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
    err = gateway.uploadPart(state.fileId, partNo, localPath, off, len, totalBytes);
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

namespace {

constexpr qint64 kMaxOutboundJsonBytes = 256LL * 1024 * 1024; // 出站 JSON 资产整读上限，防 OOM

unsigned char ebcdicCp500ToAscii(unsigned char b) {
  static constexpr unsigned char kTable[256] = {
      0x00,0x01,0x02,0x03,0x9C,0x09,0x86,0x7F,0x97,0x8D,0x8E,0x0B,0x0C,0x0D,0x0E,0x0F,
      0x10,0x11,0x12,0x13,0x9D,0x85,0x08,0x87,0x18,0x19,0x92,0x8F,0x1C,0x1D,0x1E,0x1F,
      0x80,0x81,0x82,0x83,0x84,0x0A,0x17,0x1B,0x88,0x89,0x8A,0x8B,0x8C,0x05,0x06,0x07,
      0x90,0x91,0x16,0x93,0x94,0x95,0x96,0x04,0x98,0x99,0x9A,0x9B,0x14,0x15,0x9E,0x1A,
      0x20,0xA0,0xE2,0xE4,0xE0,0xE1,0xE3,0xE5,0xE7,0xF1,0x5B,0x2E,0x3C,0x28,0x2B,0x21,
      0x26,0xE9,0xEA,0xEB,0xE8,0xED,0xEE,0xEF,0xEC,0xDF,0x5D,0x24,0x2A,0x29,0x3B,0x5E,
      0x2D,0x2F,0xC2,0xC4,0xC0,0xC1,0xC3,0xC5,0xC7,0xD1,0xA6,0x2C,0x25,0x5F,0x3E,0x3F,
      0xF8,0xC9,0xCA,0xCB,0xC8,0xCD,0xCE,0xCF,0xCC,0x60,0x3A,0x23,0x40,0x27,0x3D,0x22,
      0xD8,0x61,0x62,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0xAB,0xBB,0xF0,0xFD,0xFE,0xB1,
      0xB0,0x6A,0x6B,0x6C,0x6D,0x6E,0x6F,0x70,0x71,0x72,0xAA,0xBA,0xE6,0xB8,0xC6,0xA4,
      0xB5,0x7E,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0xA1,0xBF,0xD0,0xDD,0xDE,0xAE,
      0xA2,0xA3,0xA5,0xB7,0xA9,0xA7,0xB6,0xBC,0xBD,0xBE,0xAC,0x7C,0xAF,0xA8,0xB4,0xD7,
      0x7B,0x41,0x42,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0xAD,0xF4,0xF6,0xF2,0xF3,0xF5,
      0x7D,0x4A,0x4B,0x4C,0x4D,0x4E,0x4F,0x50,0x51,0x52,0xB9,0xFB,0xFC,0xF9,0xFA,0xFF,
      0x5C,0xF7,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0xB2,0xD4,0xD6,0xD2,0xD3,0xD5,
      0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38,0x39,0xB3,0xDB,0xDC,0xD9,0xDA,0x9F};
  return kTable[b];
}

double roundDec(double v, int decimals) {
  const double s = std::pow(10.0, decimals);
  const double r = std::round(v * s) / s;
  return r == 0.0 ? 0.0 : r;
}

bool projectXy(const VdbExchangeWorkflow::OutboundSource &source,
               double x, double y, double *lon, double *lat) {
  return source.georef && source.georef->isComplete() &&
         applyGeoreference(*source.georef, x, y, lon, lat) &&
         std::isfinite(*lon) && std::isfinite(*lat);
}

bool writeBytesAtomic(const QString &path, const QByteArray &bytes, QString *error) {
  QSaveFile out(path);
  if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()) {
    if (error) *error = out.errorString();
    out.cancelWriting();
    return false;
  }
  if (!out.commit()) {
    if (error) *error = out.errorString();
    return false;
  }
  return true;
}

char firstNonSpaceByte(const QByteArray &head) {
  for (unsigned char c : head) {
    if (c == 0xEF || c == 0xBB || c == 0xBF) continue;
    if (!std::isspace(c)) return char(c);
  }
  return '\0';
}

paleo::VoidResult convertFaultGeoJsonToVdb(const VdbExchangeWorkflow::OutboundSource &source,
                                           const QByteArray &bytes, const QString &path) {
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isObject())
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), pe.errorString(), {});
  const QJsonArray features = doc.object().value(QStringLiteral("features")).toArray();
  const bool isDepth = source.typeCode == QLatin1String("VDB_302") || source.typeCode == QLatin1String("VDB_304");
  const int dim = (source.typeCode == QLatin1String("VDB_303") || source.typeCode == QLatin1String("VDB_304")) ? 2 : 3;
  QVector<paleo::io::vdbgeo::VdbFaultData> faults;
  int stickCounter = 0;
  for (const auto &fv : features) {
    const QJsonObject f = fv.toObject();
    const QJsonObject props = f.value(QStringLiteral("properties")).toObject();
    const QJsonObject geom = f.value(QStringLiteral("geometry")).toObject();
    const QString gtype = geom.value(QStringLiteral("type")).toString();
    QJsonArray lines;
    if (gtype == QLatin1String("LineString")) lines.append(geom.value(QStringLiteral("coordinates")));
    else if (gtype == QLatin1String("MultiLineString")) lines = geom.value(QStringLiteral("coordinates")).toArray();
    else continue;
    paleo::io::vdbgeo::VdbFaultData fd;
    fd.typeCode = source.typeCode;
    fd.faultName = props.value(QStringLiteral("faultName")).toString(
        props.value(QStringLiteral("name")).toString(source.well));
    fd.surveyOrLine = props.value(QStringLiteral("surveyOrLine")).toString(QStringLiteral("023_XJ30"));
    fd.verticalDomain = isDepth ? paleo::fault::VerticalDomain::Depth : paleo::fault::VerticalDomain::TwtMs;
    fd.dimension = dim;
    fd.zUnit = isDepth ? QStringLiteral("m") : QStringLiteral("ms");
    for (const auto &lv : lines) {
      paleo::io::vdbgeo::VdbFaultStick stick;
      stick.stickId = QString::number(++stickCounter);
      stick.surveyOrLine = fd.surveyOrLine;
      for (const auto &cv : lv.toArray()) {
        const QJsonArray c = cv.toArray();
        if (c.size() < 3) continue;
        paleo::io::vdbgeo::VdbFaultPoint pt;
        const double x = c[0].toDouble(), y = c[1].toDouble(), z = c[2].toDouble();
        pt.z = z;
        if (std::abs(x) <= 180.0 && std::abs(y) <= 90.0) { pt.hasLonLat = true; pt.lon = x; pt.lat = y; }
        else {
          pt.hasXY = true; pt.x = x; pt.y = y;
          pt.hasLonLat = projectXy(source, x, y, &pt.lon, &pt.lat);
        }
        stick.points.append(pt);
        ++fd.pointCount;
      }
      if (!stick.points.isEmpty()) fd.sticks.append(stick);
    }
    if (!fd.sticks.isEmpty()) faults.append(fd);
  }
  const auto encoded = paleo::io::vdbgeo::encodeVdbFaultJson(faults);
  if (!encoded) return paleo::VoidResult::error(encoded.code(), encoded.message(), encoded.context());
  QString err;
  if (!writeBytesAtomic(path, encoded.value(), &err))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), err, {});
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult convertAsciiHorizonToVdbJson(const VdbExchangeWorkflow::OutboundSource &source,
                                               const QString &path) {
  QFile in(source.assetPath);
  if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), in.errorString(), {});
  QSaveFile out(path);
  if (!out.open(QIODevice::WriteOnly))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), out.errorString(), {});
  const auto ioError = [&out, &path] {
    const QString detail = out.errorString();
    out.cancelWriting(); // 写盘失败不留半截 JSON：临时件丢弃，目标也不留残件
    QFile::remove(path);
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), detail, {});
  };
  const bool is2d = source.typeCode == QLatin1String("VDB_315") || source.typeCode == QLatin1String("VDB_316");
  const QString strata = source.well.trimmed().isEmpty()
                             ? QFileInfo(source.assetPath).completeBaseName()
                             : source.well.trimmed();
  const QString surveyOrLine = is2d ? QStringLiteral("LINE_023_XJ30") : QStringLiteral("023_XJ30");
  const QString num = QStringLiteral(R"(([+-]?\d+(?:\.\d*)?(?:[eE][+-]?\d+)?))");
  const QRegularExpression charismaRe(
      QStringLiteral(R"(^\s*INLINE\s*:\s*([+-]?\d+)\s+XLINE\s*:\s*([+-]?\d+)\s+)") +
          num + QStringLiteral(R"(\s+)") + num + QStringLiteral(R"(\s+)") + num,
      QRegularExpression::CaseInsensitiveOption);
  const QRegularExpression wsRe(QStringLiteral(R"(\s+)"));

  if (out.write("[") != 1) return ioError();
  int writtenCount = 0;
  while (!in.atEnd()) {
    const QString line = QString::fromUtf8(in.readLine()).trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char('!'))) continue;
    QString ilText, xlText;
    double x = 0.0, y = 0.0, z = 0.0;
    const auto m = charismaRe.match(line);
    if (m.hasMatch()) {
      ilText = m.captured(1); xlText = m.captured(2);
      x = m.captured(3).toDouble(); y = m.captured(4).toDouble(); z = m.captured(5).toDouble();
    } else {
      const QStringList toks = line.split(wsRe, Qt::SkipEmptyParts);
      if (toks.size() < 3) continue;
      bool ok0 = false, ok1 = false, ok2 = false;
      x = toks[0].toDouble(&ok0); y = toks[1].toDouble(&ok1); z = toks[2].toDouble(&ok2);
      if (!ok0 || !ok1 || !ok2) continue;
    }
    if (!paleo::wellnumeric::isUsable(x) || !paleo::wellnumeric::isUsable(y) || !paleo::wellnumeric::isUsable(z))
      continue;
    double lon = 0.0, lat = 0.0;
    const bool hasLL = projectXy(source, x, y, &lon, &lat);
    if (!hasLL) continue;
    QJsonObject obj;
    obj.insert(QStringLiteral("Strata_Name"), strata);
    obj.insert(QStringLiteral("Longitude"), roundDec(lon, 6));
    obj.insert(QStringLiteral("Latitude"), roundDec(lat, 6));
    obj.insert(QStringLiteral("X"), x);
    obj.insert(QStringLiteral("Y"), y);
    obj.insert(QStringLiteral("Z"), roundDec(z, 2));
    if (is2d) {
      obj.insert(QStringLiteral("Line_Name"), surveyOrLine);
      if (!xlText.isEmpty()) obj.insert(QStringLiteral("Trace"), xlText);
      if (!ilText.isEmpty()) obj.insert(QStringLiteral("Inline"), ilText.toDouble());
      if (!xlText.isEmpty()) obj.insert(QStringLiteral("Xline"), xlText.toDouble());
    } else {
      obj.insert(QStringLiteral("Survey_Name"), surveyOrLine);
      if (!ilText.isEmpty()) obj.insert(QStringLiteral("Inline"), ilText);
      if (!xlText.isEmpty()) obj.insert(QStringLiteral("Crossline"), xlText);
    }
    const QByteArray row = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (writtenCount > 0 && out.write(",") != 1) return ioError();
    if (out.write(row) != row.size()) return ioError();
    ++writtenCount;
  }
  if (writtenCount == 0) {
    out.cancelWriting();
    QFile::remove(path);
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"),
                                    QStringLiteral("层位文件无可用坐标点（需已设置工程大地参考）"), {});
  }
  if (out.write("]\n") != 2) return ioError();
  if (!out.commit()) return ioError();
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace

QString VdbExchangeWorkflow::outboundFileSuffix(const OutboundSource &source) {
  if (!source.logPath.isEmpty()) {
    if (!source.logIsLas) return QStringLiteral(".las");
    const QString suffix = QFileInfo(source.logName).suffix().trimmed();
    return suffix.isEmpty() ? QStringLiteral(".las") : QLatin1Char('.') + suffix;
  }
  if (paleo::io::vdbgeo::isVdbSeismicCode(source.typeCode)) return QStringLiteral(".sgy");
  if (paleo::io::vdbgeo::isVdbHorizonGridCode(source.typeCode)) return QStringLiteral(".grid");
  return QStringLiteral(".json");
}

paleo::Result<QString> VdbExchangeWorkflow::previewSeismicAsset(const QString &path) {
  const QFileInfo info(path);
  QFile f(path);
  if (!info.exists() || !f.open(QIODevice::ReadOnly))
    return paleo::Result<QString>::error(QStringLiteral("vdb_io_failed"),
                                         f.errorString().isEmpty() ? tr("无法读取地震体文件") : f.errorString(), {});
  const QByteArray textHdr = f.read(3200);
  const QByteArray binHdr = f.read(400);
  if (textHdr.size() < 3200 || binHdr.size() < 400)
    return paleo::Result<QString>::error(QStringLiteral("vdb_io_failed"), tr("SEG-Y 文件头不完整"), {});
  int ebcdicHits = 0;
  for (int i = 0; i < 40; ++i)
    if (static_cast<unsigned char>(textHdr.at(i * 80)) == 0xC3) ++ebcdicHits;
  const bool isEbcdic = ebcdicHits >= 5;
  QString out;
  const auto *bh = reinterpret_cast<const uchar *>(binHdr.constData());
  const quint16 dtUs = qFromBigEndian<quint16>(bh + 16);
  const quint16 ns = qFromBigEndian<quint16>(bh + 20);
  const quint16 fmt = qFromBigEndian<quint16>(bh + 24);
  out += QStringLiteral("SEG-Y: %1\nSize: %2 bytes | dt: %3 us | samples/trace: %4 | format: %5 | encoding: %6\n\n")
             .arg(info.fileName())
             .arg(info.size())
             .arg(dtUs)
             .arg(ns)
             .arg(fmt)
             .arg(isEbcdic ? QStringLiteral("EBCDIC") : QStringLiteral("ASCII"));
  for (int i = 0; i < 40; ++i) {
    QByteArray card;
    card.reserve(80);
    for (int j = 0; j < 80; ++j) {
      const unsigned char b = static_cast<unsigned char>(textHdr.at(i * 80 + j));
      const unsigned char ch = isEbcdic ? ebcdicCp500ToAscii(b) : b;
      card.append((ch >= 0x20 && ch <= 0x7E) ? char(ch) : ' ');
    }
    const QString line = QString::fromLatin1(card).trimmed();
    if (!line.isEmpty()) out += line + QLatin1Char('\n');
  }
  return paleo::Result<QString>::ok(out);
}

paleo::VoidResult VdbExchangeWorkflow::writeOutboundAsset(const OutboundSource &source, const QString &path) {
  QFile in(source.assetPath);
  if (!in.open(QIODevice::ReadOnly))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), in.errorString(), {});
  const QByteArray head = in.peek(256);
  const char lead = firstNonSpaceByte(head);
  const auto rejectOversizedAsset = [&source] {
    return paleo::VoidResult::error(
        QStringLiteral("vdb_io_failed"),
        QStringLiteral("出站资产文件过大：%1").arg(QFileInfo(source.assetPath).fileName()), {});
  };
  if (paleo::io::vdbgeo::isVdbFaultPolygonCode(source.typeCode) &&
      source.assetPath.endsWith(QLatin1String(".geojson"), Qt::CaseInsensitive)) {
    if (in.size() > kMaxOutboundJsonBytes) return rejectOversizedAsset();
    auto parsed = paleo::io::vdbgeo::faultPolygonsFromGeoJson(in.readAll(), source.typeCode);
    if (!parsed) return paleo::VoidResult::error(parsed.code(), parsed.message(), parsed.context());
    auto polys = parsed.value();
    for (auto &poly : polys)
      for (auto &v : poly.vertices)
        if (!v.hasLonLat && v.hasXY) v.hasLonLat = projectXy(source, v.x, v.y, &v.lon, &v.lat);
    const auto encoded = paleo::io::vdbgeo::encodeVdbFaultPolygonJson(polys);
    if (!encoded) return paleo::VoidResult::error(encoded.code(), encoded.message(), encoded.context());
    QString err;
    if (!writeBytesAtomic(path, encoded.value(), &err))
      return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), err, {});
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  if (paleo::io::vdbgeo::isVdbFaultCode(source.typeCode)) {
    if (in.size() > kMaxOutboundJsonBytes) return rejectOversizedAsset();
    const QByteArray bytes = in.readAll();
    if (lead == '{' && bytes.contains("FeatureCollection"))
      return convertFaultGeoJsonToVdb(source, bytes, path);
    if (lead == '[') {
      auto parsed = paleo::io::vdbgeo::parseVdbFaultJson(source.typeCode, bytes);
      if (!parsed) return paleo::VoidResult::error(parsed.code(), parsed.message(), parsed.context());
      auto faults = parsed.value();
      for (auto &f : faults)
        for (auto &st : f.sticks)
          for (auto &pt : st.points)
            if (!pt.hasLonLat && pt.hasXY) pt.hasLonLat = projectXy(source, pt.x, pt.y, &pt.lon, &pt.lat);
      const auto encoded = paleo::io::vdbgeo::encodeVdbFaultJson(faults);
      if (!encoded) return paleo::VoidResult::error(encoded.code(), encoded.message(), encoded.context());
      QString err;
      if (!writeBytesAtomic(path, encoded.value(), &err))
        return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), err, {});
      return paleo::VoidResult::ok(paleo::Unit{});
    }
  }
  if (paleo::io::vdbgeo::isVdbHorizonCode(source.typeCode)) {
    if (lead == '[') {
      if (in.size() > kMaxOutboundJsonBytes) return rejectOversizedAsset();
      auto parsed = paleo::io::vdbgeo::parseVdbHorizonJson(source.typeCode, in.readAll());
      if (!parsed) return paleo::VoidResult::error(parsed.code(), parsed.message(), parsed.context());
      auto hz = parsed.value();
      for (auto &pt : hz.points)
        if (!pt.hasLonLat && pt.hasXY) pt.hasLonLat = projectXy(source, pt.x, pt.y, &pt.lon, &pt.lat);
      const auto encoded = paleo::io::vdbgeo::encodeVdbHorizonJson(hz);
      if (!encoded) return paleo::VoidResult::error(encoded.code(), encoded.message(), encoded.context());
      QString err;
      if (!writeBytesAtomic(path, encoded.value(), &err))
        return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), err, {});
      return paleo::VoidResult::ok(paleo::Unit{});
    }
    in.close();
    return convertAsciiHorizonToVdbJson(source, path);
  }
  if (paleo::io::vdbgeo::isVdbHorizonGridCode(source.typeCode) && lead == '[') {
    if (in.size() > kMaxOutboundJsonBytes) return rejectOversizedAsset();
    const auto grid = paleo::io::vdbgeo::parseVdbHorizonGridJson(source.typeCode, in.readAll());
    if (!grid) return paleo::VoidResult::error(grid.code(), grid.message(), grid.context());
    const auto zmap = paleo::io::vdbgeo::horizonGridToZmapGrid(grid.value());
    if (!zmap) return paleo::VoidResult::error(zmap.code(), zmap.message(), zmap.context());
    return VdbGateway::encodeZmapGrid(source.typeCode, zmap.value(), path);
  }
  in.close();
  if (!QFile::copy(source.assetPath, path))
    return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), tr("无法复制出站资产文件"), {});
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::vdb
