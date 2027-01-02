// 层：功能
#include "vdbexchangeworkflow.h"

#include "../io/lasparser.h"
#include "../io/vdbgeologyrecords.h"
#include "../io/vdbpropertyrecords.h"
#include "../io/vdbwellrecords.h"
#include "../services/paleotask.h"
#include "../services/projectdata.h"
#include "../services/vdbgateway.h"
#include "../services/vdbtransferstore.h"
#include "../workflow/folderimport.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QTemporaryDir>
#include <QVariantMap>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace paleo::vdb {
namespace {
using namespace paleo::io::vdbrecords;

// 匿名命名空间里的自由函数拿不到类的 tr()：这里经编排的 tr() 翻译。调用处用 QT_TRANSLATE_NOOP 标出
// 同一个 context（就是 VdbExchangeWorkflow 的类名），lupdate 才看得见这些串；类改名时两处一起改。
QString text(const char *source) { return VdbExchangeWorkflow::tr(source); }
constexpr qint64 kMaxVdbJsonBytes = 256LL * 1024 * 1024; // 入站 JSON 整读解析上限，防 OOM

QString importType(const QString &code) {
  if (code == "VDB_1") return "well_head";
  if (code == "VDB_3") return "well_stratification";
  if (code == "VDB_4") return "well_deviation";
  if (code == "VDB_16") return "time_depth";
  if (code == "VDB_5") return "well_log";
  if (paleo::io::vdbprops::isVdbWellPropertyCode(code)) return "vdb_table";
  if (paleo::io::vdbgeo::isVdbHorizonCode(code) || paleo::io::vdbgeo::isVdbHorizonGridCode(code))
    return "horizon";
  if (paleo::io::vdbgeo::isVdbFaultCode(code)) return "fault";
  if (paleo::io::vdbgeo::isVdbFaultPolygonCode(code)) return "geojson";
  if (paleo::io::vdbgeo::isVdbSeismicCode(code)) return "seismic";
  if (paleo::io::vdbgeo::isVdbWaveletCode(code)) return "wavelet";
  return {};
}

// “沿用来源”时整张井头表的来源坐标系，取法与换算时逐行的取法一致：行自己的声明 → 经纬度行按 EPSG:4326
// → 资源行的坐标系。各行定不到同一个时为空：不替导入器编一个，按它自己的规矩处理。
QString commonSourceCrs(const QVector<WellHeadRow> &rows, const QString &fallback) {
  QString crs;
  bool known = false;
  for (const auto &row : rows) {
    QString source = row.coordinateSystem;
    if (source.isEmpty() && row.geographic) source = QStringLiteral("EPSG:4326");
    if (source.isEmpty()) source = fallback;
    if (!known) {
      crs = source;
      known = true;
    } else if (source != crs) {
      return {};
    }
  }
  return crs;
}

// tableCrs（可以为空）：写出的表里坐标所在的坐标系，给导入器随表带上。
bool convertRecords(const QString &code, const QVector<VdbWireRecord> &records,
                    const QString &source, const QString &destination,
                    QByteArray *table, QString *error, QString *tableCrs = nullptr) {
  QStringList rejected;
  // 选了目标坐标系就换算；resource.crs 先归一（支持纯数字/EPSG:/WKT1）。
  const QString targetCrs = normalizeVdbCrs(destination);
  if (code == "VDB_1") {
    QVector<WellHeadRow> rows; wellHeadRows(records, &rows, &rejected);
    if (targetCrs.isEmpty()) {
      *table = wellHeadTable(rows);
      if (tableCrs) *tableCrs = commonSourceCrs(rows, normalizeVdbCrs(source));
    } else {
      const paleo::VoidResult converted = wellHeadTable(rows, normalizeVdbCrs(source), targetCrs, table);
      if (!converted) {
        if (error) *error = converted.message();
        return false;
      }
      if (tableCrs) *tableCrs = targetCrs; // 换算过了：表里的坐标是目标坐标系的
    }
  } else if (code == "VDB_3") {
    QVector<StratigraphyRow> rows; stratigraphyRows(records, &rows, &rejected); *table = stratigraphyTable(rows);
  } else if (code == "VDB_4") {
    QVector<SurveyStation> rows; surveyRows(records, &rows, &rejected);
    *table = surveyTable(recordText(records.first(), "Well_Name"), rows);
  } else if (code == "VDB_16") {
    QVector<TimeDepthRow> rows; timeDepthRows(records, &rows, &rejected);
    *table = timeDepthTable(recordText(records.first(), "Well_Name"), rows);
  } else return false;
  if (table->isEmpty()) {
    if (error) *error = rejected.isEmpty() ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可转换的记录")) : rejected.first();
    return false;
  }
  return true;
}

bool writeFile(const QString &path, const QByteArray &bytes, QString *error) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
    if (error) *error = file.errorString();
    return false;
  }
  return true;
}

// 兼容平台重投影后的 VDB_1 JSON：
// 1) 将超出 6 位小数的坐标字段按 6 位归整，避免触发编解码器 VdbFieldPrecision 误拒；
// 2) 当平台把投影米值写进 Latitude/Longitude（|Lat|>90 或 |Lon|>180）且 X/Y 有效时置空经纬度，
//    让后续解析稳妥走 X/Y + Horizontal_coordinate_system（X/Y 缺失则保留并由范围校验报错）。
QString sanitizeInboundWellHeadJson(const QString &rawPath, const QString &fallbackSourceCrs) {
  QFile in(rawPath);
  if (!in.open(QIODevice::ReadOnly)) return rawPath;
  if (in.size() > kMaxVdbJsonBytes) return rawPath;
  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(in.readAll(), &parseError);
  if (parseError.error != QJsonParseError::NoError || !doc.isArray()) return rawPath;

  const auto readNum = [](const QJsonValue &val, double *out) {
    if (val.isDouble()) { *out = val.toDouble(); return std::isfinite(*out); }
    if (val.isString()) {
      bool ok = false;
      const double v = val.toString().trimmed().toDouble(&ok);
      if (ok && std::isfinite(v)) { *out = v; return true; }
    }
    return false;
  };
  const auto hasMoreThanSixDecimals = [](const QJsonValue &val) {
    QString text;
    if (val.isDouble()) text = QString::number(val.toDouble(), 'g', 17);
    else if (val.isString()) text = val.toString().trimmed();
    else return false;
    if (text.contains(QLatin1Char('e'), Qt::CaseInsensitive)) return false;
    const int dot = text.indexOf(QLatin1Char('.'));
    return dot >= 0 && (text.size() - dot - 1) > 6;
  };
  const auto round6 = [](double v) {
    if (std::abs(v) <= 9.0e9) return double(qRound64(v * 1.0e6)) / 1.0e6;
    return std::round(v);
  };

  QJsonArray records = doc.array();
  bool changed = false;
  for (int i = 0; i < records.size(); ++i) {
    if (!records.at(i).isObject()) continue;
    QJsonObject obj = records.at(i).toObject();
    double x = 0, y = 0, lon = 0, lat = 0;
    const bool hasX = obj.contains(QLatin1String("X")) && readNum(obj.value(QLatin1String("X")), &x);
    const bool hasY = obj.contains(QLatin1String("Y")) && readNum(obj.value(QLatin1String("Y")), &y);
    const bool hasLon = obj.contains(QLatin1String("Longitude")) && readNum(obj.value(QLatin1String("Longitude")), &lon);
    const bool hasLat = obj.contains(QLatin1String("Latitude")) && readNum(obj.value(QLatin1String("Latitude")), &lat);
    bool rowChanged = false;
    if (hasLon && hasLat && (std::abs(lat) > 90.0 || std::abs(lon) > 180.0)) {
      bool repairedGeo = false;
      if (hasX && hasY) {
        const QString rowCrs = normalizeVdbCrs(
            obj.value(QLatin1String("Horizontal_coordinate_system")).toString().trimmed().isEmpty()
                ? fallbackSourceCrs
                : obj.value(QLatin1String("Horizontal_coordinate_system")).toString());
        if (!rowCrs.isEmpty()) {
          WellHeadRow projRow;
          projRow.name = obj.value(QLatin1String("Well_Name")).toString(QStringLiteral("W"));
          projRow.x = x;
          projRow.y = y;
          projRow.geographic = false;
          QByteArray geoTable;
          if (wellHeadTable({projRow}, rowCrs, QStringLiteral("EPSG:4326"), &geoTable)) {
            const QStringList cols = QString::fromUtf8(geoTable.split('\n').first()).split(QLatin1Char('\t'));
            bool okLon = false, okLat = false;
            const double glon = cols.value(1).toDouble(&okLon);
            const double glat = cols.value(2).toDouble(&okLat);
            if (okLon && okLat && std::abs(glon) <= 180.0 && std::abs(glat) <= 90.0) {
              obj.insert(QStringLiteral("Longitude"), QJsonValue(round6(glon)));
              obj.insert(QStringLiteral("Latitude"), QJsonValue(round6(glat)));
              repairedGeo = true;
              rowChanged = true;
            }
          }
        }
      }
      if (!repairedGeo) {
        for (const QLatin1String key : {QLatin1String("Longitude"), QLatin1String("Latitude")}) {
          double v = 0;
          if (obj.contains(key) && readNum(obj.value(key), &v) && hasMoreThanSixDecimals(obj.value(key))) {
            obj.insert(key, QJsonValue(round6(v)));
            rowChanged = true;
          }
        }
      }
    } else {
      for (const QLatin1String key : {QLatin1String("Longitude"), QLatin1String("Latitude")}) {
        double v = 0;
        if (obj.contains(key) && readNum(obj.value(key), &v) && hasMoreThanSixDecimals(obj.value(key))) {
          obj.insert(key, QJsonValue(round6(v)));
          rowChanged = true;
        }
      }
    }
    for (const QLatin1String key : {QLatin1String("X"), QLatin1String("Y")}) {
      double v = 0;
      if (obj.contains(key) && readNum(obj.value(key), &v) && hasMoreThanSixDecimals(obj.value(key))) {
        obj.insert(key, QJsonValue(round6(v)));
        rowChanged = true;
      }
    }
    if (rowChanged) {
      records[i] = obj;
      changed = true;
    }
  }
  if (!changed) return rawPath;
  const QString sanitizedPath = rawPath + QStringLiteral(".sanitized.json");
  if (!writeFile(sanitizedPath, QJsonDocument(records).toJson(QJsonDocument::Compact), nullptr))
    return rawPath;
  return sanitizedPath;
}

QString formatPreviewPayload(const QString &typeCode, const QString &path, QString *error) {
  const QFileInfo fi(path);
  if (paleo::io::vdbgeo::isVdbSeismicCode(typeCode) ||
      fi.suffix().compare(QLatin1String("sgy"), Qt::CaseInsensitive) == 0 ||
      fi.suffix().compare(QLatin1String("segy"), Qt::CaseInsensitive) == 0) {
    return QStringLiteral("[SEG-Y 二进制地震数据体]\n文件：%1\n大小：%2 字节\n数据集：%3\n提示：二进制体文件已跳过文本格式化预览，下载导入后可在地震剖面/三维视口查看。")
        .arg(fi.fileName())
        .arg(fi.size())
        .arg(typeCode);
  }
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    if (error) *error = file.errorString();
    return {};
  }
  const QByteArray raw = file.read(256 * 1024);
  const bool truncated = !file.atEnd();
  if (typeCode != QLatin1String("VDB_5") && !paleo::io::vdbgeo::isVdbHorizonGridCode(typeCode) && !truncated) {
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error == QJsonParseError::NoError && !doc.isNull())
      return QString::fromUtf8(doc.toJson(QJsonDocument::Indented));
  }
  QString textOut = QString::fromUtf8(raw);
  if (truncated)
    textOut += QStringLiteral("\n\n... (preview truncated to 256 KiB)");
  return textOut;
}

QString safeStem(const QString &name) {
  QString out;
  for (const QChar c : name) {
    if (c.isLetterOrNumber() || c == '_' || c == '-') out += c;
    else if (out.isEmpty() || !out.endsWith('_')) out += '_';
  }
  return out.left(80);
}

struct FetchOps {
  std::function<VdbError(const QString &, const QString &, VdbDownloadReceipt *)> download;
  std::function<VdbError(VdbGateway &, const QString &, const QString &, VdbDownloadReceipt *)> downloadWith;
  std::function<void(int, int, const std::function<void(int, VdbGateway &)> &)> parallelDownload;
  std::function<bool(const QString &, const QString &, QVector<VdbWireRecord> *, QString *)> decode;
  std::function<VdbError(const QStringList &, QVector<VdbExchangeStatus> *)> statuses;
  std::function<void(const QString &, VdbTransferStage, const QString &, const QString &)> publish;
  std::function<void(const QString &, VdbBatchPhase, const QString &)> batchPhase;
  std::function<void(const QString &, qint64, qint64)> batchBytes;
};

// 入站暂存文件在整读解析前先过字节闸：超限按 Conversion 失败并删掉暂存文件，避免整读 + DOM 放大。
bool rejectOversizedInbound(const QString &path, QString *errorType, QString *errorText) {
  const QFileInfo info(path);
  const qint64 size = info.size();
  if (size <= kMaxVdbJsonBytes) return false;
  QFile::remove(path);
  *errorType = "Conversion";
  *errorText = QStringLiteral("VDB 文件过大（%1 字节，上限 %2 字节）：%3")
                   .arg(size).arg(kMaxVdbJsonBytes).arg(info.fileName());
  return true;
}

bool fetchAndStage(const VdbResource &resource, const QString &fileId, const QString &rawPath,
                   const QString &tablePath, const QString &sourceCrs, const QString &targetCrs,
                   const VdbJobContext &context, const FetchOps &ops,
                   VdbStagedFile *staged, QString *errorType, QString *errorText) {
  staged->resource = resource;
  ops.publish(resource.resourceId, VdbTransferStage::Downloading, {}, {});
  if (ops.batchPhase) ops.batchPhase(resource.resourceId, VdbBatchPhase::Transferring, {});
  staged->receipt = {};
  VdbError error = ops.download(fileId, rawPath, &staged->receipt);
  if (error.has()) { *errorType = vdbErrorTypeName(error.kind); *errorText = error.message; return false; }
  if (ops.batchBytes) ops.batchBytes(resource.resourceId, staged->receipt.bytes, staged->receipt.bytes);
  context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "下载 %1")).arg(resource.resourceName), staged->receipt.bytes, staged->receipt.bytes);
  if (context.cancelled && context.cancelled()) {
    *errorType = "Cancelled"; *errorText = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "已取消")); return false;
  }
  if (resource.typeCode == "VDB_5") {
    staged->path = rawPath; staged->importType = "well_log";
    // 井身份取 LAS 头 ~W 的 WELL，与导入器同一条绑定规则（LasParser::readWellInfo）。平台上的资源名是曲线集
    // 的名字（如“SYN-01 standard gamma”），不保证是井名；头里没写才退回资源名。
    QString headerError;
    if (!LasParser::readWellInfo(rawPath, staged->wellName, &headerError)) {
      *errorType = "Conversion"; *errorText = headerError; return false;
    }
    if (staged->wellName.isEmpty()) staged->wellName = resource.resourceName;
    return true;
  }
  if (paleo::io::vdbgeo::isVdbSeismicCode(resource.typeCode)) {
    staged->path = rawPath; staged->importType = "seismic";
    return true;
  }
  if (rejectOversizedInbound(rawPath, errorType, errorText)) return false;
  if (paleo::io::vdbprops::isVdbWellPropertyCode(resource.typeCode)) {
    const auto parsed = paleo::io::vdbprops::readPropertyTableFile(rawPath, resource.typeCode);
    if (!parsed) { *errorType = "Conversion"; *errorText = parsed.message(); return false; }
    staged->wellName = parsed.value().wellName;
    staged->path = rawPath; staged->importType = "vdb_table";
    return true;
  }
  if (paleo::io::vdbgeo::isVdbFaultCode(resource.typeCode)) {
    if (resource.typeCode == QLatin1String("VDB_302") || resource.typeCode == QLatin1String("VDB_304")) {
      QVector<VdbWireRecord> wireRecords;
      QString decodeError;
      if (!ops.decode(resource.typeCode, rawPath, &wireRecords, &decodeError)) {
        *errorType = "Conversion"; *errorText = decodeError; return false;
      }
    }
    QFile rf(rawPath);
    if (!rf.open(QIODevice::ReadOnly)) { *errorType = "LocalFile"; *errorText = rf.errorString(); return false; }
    const auto parsed = paleo::io::vdbgeo::parseVdbFaultJson(resource.typeCode, rf.readAll());
    if (!parsed) { *errorType = "Conversion"; *errorText = parsed.message(); return false; }
    staged->path = rawPath; staged->importType = "fault";
    return true;
  }
  if (paleo::io::vdbgeo::isVdbFaultPolygonCode(resource.typeCode)) {
    QFile rf(rawPath);
    if (!rf.open(QIODevice::ReadOnly)) { *errorType = "LocalFile"; *errorText = rf.errorString(); return false; }
    const auto parsed = paleo::io::vdbgeo::parseVdbFaultPolygonJson(resource.typeCode, rf.readAll());
    if (!parsed) { *errorType = "Conversion"; *errorText = parsed.message(); return false; }
    const auto gj = paleo::io::vdbgeo::faultPolygonsToGeoJson(parsed.value(), true);
    if (!gj) { *errorType = "Conversion"; *errorText = gj.message(); return false; }
    const QString gjPath = tablePath + QStringLiteral(".geojson");
    QString werr;
    if (!writeFile(gjPath, gj.value(), &werr)) { *errorType = "LocalFile"; *errorText = werr; return false; }
    staged->path = gjPath; staged->importType = "geojson";
    return true;
  }
  if (paleo::io::vdbgeo::isVdbHorizonCode(resource.typeCode)) {
    if (resource.typeCode == QLatin1String("VDB_316")) {
      QVector<VdbWireRecord> wireRecords;
      QString decodeError;
      if (!ops.decode(resource.typeCode, rawPath, &wireRecords, &decodeError)) {
        *errorType = "Conversion"; *errorText = decodeError; return false;
      }
    }
    QFile rf(rawPath);
    if (!rf.open(QIODevice::ReadOnly)) { *errorType = "LocalFile"; *errorText = rf.errorString(); return false; }
    const auto parsed = paleo::io::vdbgeo::parseVdbHorizonJson(resource.typeCode, rf.readAll());
    if (!parsed) { *errorType = "Conversion"; *errorText = parsed.message(); return false; }
    QString werr;
    if (!writeFile(tablePath, paleo::io::vdbgeo::horizonToScatterText(parsed.value()), &werr)) {
      *errorType = "LocalFile"; *errorText = werr; return false;
    }
    staged->path = tablePath; staged->importType = "horizon";
    return true;
  }
  if (paleo::io::vdbgeo::isVdbHorizonGridCode(resource.typeCode)) {
    QFile rf(rawPath);
    if (!rf.open(QIODevice::ReadOnly)) { *errorType = "LocalFile"; *errorText = rf.errorString(); return false; }
    const QByteArray raw = rf.readAll();
    rf.close();
    QByteArray csvBytes;
    if (paleo::io::vdbgeo::looksLikeZmapGrid(raw, rawPath)) {
      const auto zmap = VdbGateway::decodeZmapGrid(resource.typeCode, rawPath);
      if (!zmap) { *errorType = "Conversion"; *errorText = zmap.message(); return false; }
      csvBytes = paleo::io::vdbgeo::zmapGridToCsv(zmap.value());
    } else {
      // 仅兼容旧版 JSON 测试夹具；V2 标准交付格式为 zmap+grid。
      const auto parsed = paleo::io::vdbgeo::parseVdbHorizonGridJson(resource.typeCode, raw);
      if (!parsed) { *errorType = "Conversion"; *errorText = parsed.message(); return false; }
      csvBytes = paleo::io::vdbgeo::horizonGridToCsv(parsed.value());
    }
    if (csvBytes.isEmpty()) {
      *errorType = "Conversion";
      *errorText = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "层位网格不含有效节点"));
      return false;
    }
    const QString csvPath = tablePath + QStringLiteral(".csv");
    QString werr;
    if (!writeFile(csvPath, csvBytes, &werr)) { *errorType = "LocalFile"; *errorText = werr; return false; }
    staged->path = csvPath; staged->importType = "horizon";
    return true;
  }
  if (paleo::io::vdbgeo::isVdbWaveletCode(resource.typeCode)) {
    if (resource.typeCode == QLatin1String("VDB_2268")) {
      QVector<VdbWireRecord> wireRecords;
      QString decodeError;
      if (!ops.decode(resource.typeCode, rawPath, &wireRecords, &decodeError)) {
        *errorType = "Conversion"; *errorText = decodeError; return false;
      }
      QFile rf(rawPath);
      if (!rf.open(QIODevice::ReadOnly)) { *errorType = "LocalFile"; *errorText = rf.errorString(); return false; }
      const auto parsed = paleo::io::vdbgeo::parseVdbWaveletJson(resource.typeCode, rf.readAll());
      if (!parsed) { *errorType = "Conversion"; *errorText = parsed.message(); return false; }
    }
    staged->path = rawPath; staged->importType = "wavelet";
    return true;
  }
  QVector<VdbWireRecord> records; QString decodeError;
  const QString decodePath = resource.typeCode == QLatin1String("VDB_1")
      ? sanitizeInboundWellHeadJson(rawPath, sourceCrs) : rawPath;
  const bool decoded = ops.decode(resource.typeCode, decodePath, &records, &decodeError);
  if (decodePath != rawPath) QFile::remove(decodePath);
  if (!decoded || records.isEmpty()) {
    *errorType = "Conversion";
    *errorText = decodeError.isEmpty() ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有可转换的记录")) : decodeError;
    return false;
  }
  staged->wellName = recordText(records.first(), "Well_Name");
  staged->wellboreName = recordText(records.first(), "Wellbore_Name");
  QByteArray table;
  if (!convertRecords(resource.typeCode, records, sourceCrs, targetCrs, &table, &decodeError, &staged->crs)) {
    *errorType = "Conversion"; *errorText = decodeError; return false;
  }
  if (!writeFile(tablePath, table, &decodeError)) {
    *errorType = "LocalFile"; *errorText = decodeError; return false;
  }
  staged->path = tablePath; staged->importType = importType(resource.typeCode);
  return true;
}

template <class Job> struct DownloadState {
  std::shared_ptr<Job> job;
  QHash<QString, VdbResource> resources;
  QHash<QString, int> positions;
  QMap<QPair<QString, QString>, QStringList> groups;
  QHash<QString, QString> logs;
  QHash<QString, QString> resourceLogs;
  int succeeded = 0;
  int failed = 0;
  std::function<void(const QString &, VdbTransferStage, const QString &, const QString &)> publish;
  std::function<void(const QString &, std::function<void(VdbTransferRecord &)>)> update;
  std::function<void(int, int, int, int, const QString &)> emitProgress;
  std::function<void()> emitBatch;
};

template <class Job> void failDownload(DownloadState<Job> &state, const VdbResource &resource,
                                       const QString &type, const QString &text) {
  VdbDownloadResult row;
  row.resourceId = resource.resourceId; row.transferId = state.job->transferIds.value(resource.resourceId);
  row.outcome = VdbDownloadOutcome::Failed; row.message = text; row.errorType = type; state.job->results.append(row);
  ++state.failed;
  state.job->batch.setPhase(resource.resourceId, VdbBatchPhase::Failed, text);
  state.publish(resource.resourceId, VdbTransferStage::Failed, type, text);
  if (state.emitBatch) state.emitBatch();
}

template <class Job> VdbError cancelRemaining(DownloadState<Job> &state) {
  QSet<QString> done;
  for (const auto &row : state.job->results) done.insert(row.resourceId);
  for (const auto &file : state.job->staged) done.insert(file.resource.resourceId);
  for (const auto &resource : state.job->request.resources) {
    if (done.contains(resource.resourceId)) continue;
    VdbDownloadResult row;
    row.resourceId = resource.resourceId; row.transferId = state.job->transferIds.value(resource.resourceId);
    row.outcome = VdbDownloadOutcome::Cancelled; state.job->results.append(row);
    state.job->batch.setPhase(resource.resourceId, VdbBatchPhase::Cancelled, {});
    state.publish(resource.resourceId, VdbTransferStage::Cancelled, {}, {});
  }
  if (state.emitBatch) state.emitBatch();
  return {VdbErrorKind::Cancelled, text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "已取消"))};
}

template <class Job> void requestConversions(DownloadState<Job> &state,
    const std::function<VdbError(const QString &, const QString &, const QVector<VdbResource> &, QVector<VdbDownloadLog> *)> &request,
    const VdbJobContext &context) {
  for (auto it = state.groups.cbegin(); it != state.groups.cend(); ++it) {
    if (context.cancelled && context.cancelled()) return;
    context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换")), 0, state.job->request.resources.size());
    QVector<VdbResource> groupResources;
    groupResources.reserve(it.value().size());
    for (const auto &id : it.value()) {
      groupResources.append(state.resources.value(id));
      state.job->batch.setPhase(id, VdbBatchPhase::Submitting, {});
    }
    if (state.emitBatch) state.emitBatch();
    QVector<VdbDownloadLog> requested;
    const auto error = request(it.key().second, it.key().first, groupResources, &requested);
    if (error.has()) {
      for (const auto &id : it.value()) failDownload(state, state.resources.value(id), vdbErrorTypeName(error.kind), error.message);
      continue;
    }
    for (const auto &log : requested) {
      state.logs.insert(log.logId, log.resourceId);
      state.resourceLogs.insert(log.resourceId, log.logId);
      state.job->batch.setPhase(log.resourceId, VdbBatchPhase::Converting, {});
      state.update(log.resourceId, [log](VdbTransferRecord &record) {
        record.uploadLogId = log.logId; record.conversionLogId = log.logId;
        record.stage = VdbTransferStage::Converting;
      });
    }
    if (state.emitBatch) state.emitBatch();
  }
}

template <class Job> void pollConversions(DownloadState<Job> &state,
    const VdbJobContext &context, const FetchOps &ops) {
  QStringList pending;
  for (const auto &resource : state.job->request.resources) {
    const QString log = state.resourceLogs.value(resource.resourceId);
    if (!log.isEmpty()) pending.append(log);
  }
  const int total = state.job->request.resources.size();
  QElapsedTimer clock; clock.start(); int delayMs = 1000; int completed = state.failed;
  if (state.emitProgress) state.emitProgress(completed, total, state.succeeded, state.failed, {});
  while (!pending.isEmpty()) {
    if (context.cancelled && context.cancelled()) return;
    if (!vdbWaitFor(context.cancelled, delayMs)) return;
    if (clock.elapsed() > 30 * 60 * 1000) {
      for (const auto &log : pending) failDownload(state, state.resources.value(state.logs.value(log)),
                                                   "Limit", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换超时")));
      if (state.emitProgress) state.emitProgress(total, total, state.succeeded, state.failed, {});
      return;
    }
    QVector<VdbExchangeStatus> statuses;
    const auto error = ops.statuses(pending, &statuses);
    if (error.has()) {
      for (const auto &log : pending) failDownload(state, state.resources.value(state.logs.value(log)),
                                                   vdbErrorTypeName(error.kind), error.message);
      if (state.emitProgress) state.emitProgress(total, total, state.succeeded, state.failed, {});
      return;
    }
    QHash<QString, VdbExchangeStatus> byLog;
    for (const auto &status : statuses) byLog.insert(status.logId, status);
    QStringList waiting;
    QVector<VdbExchangeStatus> readyBatch;
    for (const auto &log : pending) {
      if (!byLog.contains(log)) { waiting.append(log); continue; }
      const auto status = byLog.value(log); const auto resource = state.resources.value(status.resourceId);
      if (status.state == VdbExchangeState::Fail) {
        failDownload(state, resource, status.errorType, status.errorMessage); ++completed;
        if (state.emitProgress) state.emitProgress(completed, total, state.succeeded, state.failed, resource.resourceName);
        continue;
      }
      if (status.state != VdbExchangeState::Success) { waiting.append(log); continue; }
      readyBatch.append(status);
    }
    if (!readyBatch.isEmpty()) {
      QMutex batchMutex;
      std::atomic_bool wasCancelled{false};
      const auto downloadOne = [&](const VdbExchangeStatus &status, const FetchOps &itemOps) {
        const auto resource = state.resources.value(status.resourceId);
        const QString stem = QString::number(state.positions.value(resource.resourceId)) + "-" + safeStem(resource.resourceName);
        const QString suffix = resource.typeCode == "VDB_5"
            ? (QFileInfo(resource.resourceName).suffix().isEmpty() ? "las" : QFileInfo(resource.resourceName).suffix())
            : (paleo::io::vdbgeo::isVdbHorizonGridCode(resource.typeCode) ? "grid" : "json");
        const QString rawPath = state.job->staging->filePath(stem + "." + suffix);
        const QString tablePath = state.job->staging->filePath(stem + ".dat");
        VdbStagedFile staged; QString errorType, errorText;
        if (!fetchAndStage(resource, status.fileId, rawPath, tablePath, resource.crs,
                           state.job->request.crs, context, itemOps, &staged, &errorType, &errorText)) {
          if (errorType == "Cancelled") { wasCancelled.store(true); return; }
          QMutexLocker lock(&batchMutex);
          failDownload(state, resource, errorType, errorText); ++completed;
          if (state.emitProgress) state.emitProgress(completed, total, state.succeeded, state.failed, resource.resourceName);
          return;
        }
        staged.transferId = state.job->transferIds.value(resource.resourceId);
        int curCompleted = 0, curSucceeded = 0, curFailed = 0;
        {
          QMutexLocker lock(&batchMutex);
          state.job->staged.append(staged);
          ++state.succeeded; ++completed;
          curCompleted = completed; curSucceeded = state.succeeded; curFailed = state.failed;
        }
        state.job->batch.setPhase(resource.resourceId, VdbBatchPhase::Importing,
                                  text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "等待导入")));
        state.update(resource.resourceId, [status, staged](VdbTransferRecord &record) {
          record.fileId = status.fileId; record.sha256 = staged.receipt.sha256;
          record.bytes = staged.receipt.bytes; record.stagingPath = staged.path;
        });
        if (state.emitProgress) state.emitProgress(curCompleted, total, curSucceeded, curFailed, resource.resourceName);
        if (state.emitBatch) state.emitBatch();
      };
      const int workers = qMax(1, state.job->concurrency);
      if (readyBatch.size() > 1 && workers > 1 && ops.parallelDownload) {
        ops.parallelDownload(readyBatch.size(), workers, [&](int idx, VdbGateway &workerGateway) {
          FetchOps itemOps = ops;
          itemOps.download = [ops, &workerGateway](const QString &file, const QString &path, VdbDownloadReceipt *receipt) {
            return ops.downloadWith(workerGateway, file, path, receipt);
          };
          downloadOne(readyBatch.at(idx), itemOps);
        });
      } else {
        for (const auto &status : readyBatch) {
          if (context.cancelled && context.cancelled()) { wasCancelled.store(true); break; }
          downloadOne(status, ops);
          if (wasCancelled.load()) break;
        }
      }
      if (wasCancelled.load()) return;
    }
    context.progress(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "转换")), completed, total);
    pending = waiting; delayMs = qMin(delayMs * 2, 30000);
  }
}

template <class Job> void finishMissing(DownloadState<Job> &state) {
  QSet<QString> handled;
  for (const auto &row : state.job->results) handled.insert(row.resourceId);
  for (const auto &file : state.job->staged) handled.insert(file.resource.resourceId);
  for (const auto &resource : state.job->request.resources)
    if (!handled.contains(resource.resourceId)) failDownload(state, resource, "Conversion", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "平台未返回转换日志")));
}
} // namespace

VdbError VdbExchangeWorkflow::runDownload(const std::shared_ptr<DownloadJob> &job,
                                          VdbGateway &gateway, const VdbJobContext &context) {
  DownloadState<DownloadJob> state; state.job = job;
  for (int i = 0; i < job->request.resources.size(); ++i) {
    const auto &resource = job->request.resources[i];
    state.resources.insert(resource.resourceId, resource); state.positions.insert(resource.resourceId, i);
    state.groups[{resource.typeId, resource.bot}].append(resource.resourceId);
  }
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const quint64 generation = job->generation;
  state.publish = [alive, job, generation](const QString &resourceId, VdbTransferStage stage,
                              const QString &errorType, const QString &errorText) {
    if (!alive) return;
    const QString transferId = job->transferIds.value(resourceId);
    QMetaObject::invokeMethod(alive.data(), [self = alive, generation, transferId, stage, errorType, errorText] {
      if (self && self->m_projectGeneration == generation)
        self->settleTransfer(transferId, stage, errorType, errorText);
    }, Qt::QueuedConnection);
  };
  state.update = [alive, job, generation](const QString &resourceId, std::function<void(VdbTransferRecord &)> change) {
    if (!alive) return;
    const QString transferId = job->transferIds.value(resourceId);
    QMetaObject::invokeMethod(alive.data(), [self = alive, generation, transferId, change] {
      if (self && self->m_projectGeneration == generation && self->m_store && self->m_store->isOpen())
        self->m_store->update(transferId, change);
    }, Qt::QueuedConnection);
  };
  state.emitProgress = [alive, job, generation](int completed, int total, int succeeded, int failed,
                                              const QString &detail) {
    if (!alive) return;
    QMetaObject::invokeMethod(alive.data(), [self = alive, job, generation, completed, total, succeeded, failed, detail] {
      if (!self || self->m_projectGeneration != generation || self->m_destroying) return;
      const qint64 jobId = self->m_jobs.key(job, 0);
      emit self->downloadProgress(jobId, completed, total, succeeded, failed, detail);
    }, Qt::QueuedConnection);
  };
  state.emitBatch = [alive, job, generation] {
    if (!alive) return;
    const VdbBatchProgressSnapshot snap = job->batch.snapshot();
    QMetaObject::invokeMethod(alive.data(), [self = alive, generation, snap] {
      if (self && self->m_projectGeneration == generation && !self->m_destroying)
        emit self->downloadBatchProgress(snap);
    }, Qt::QueuedConnection);
  };
  const QString requestedCrs = normalizeVdbCrs(job->request.crs);
  QHash<QString, QString> crsCache;
  auto request = [alive, &gateway, requestedCrs, &crsCache](const QString &bot, const QString &type,
                                                           const QVector<VdbResource> &groupResources,
                                                           QVector<VdbDownloadLog> *out) {
    if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
    QString effectiveCrs;
    const QString firstCode = groupResources.isEmpty() ? QString() : groupResources.first().typeCode;
    const QString reqEpsg = extractVdbEpsgCode(requestedCrs);
    bool allMatchRequested = !requestedCrs.isEmpty() && !groupResources.isEmpty();
    for (const auto &res : groupResources) {
      const QString resCrs = normalizeVdbCrs(res.crs);
      const QString resEpsg = extractVdbEpsgCode(resCrs);
      const bool same = (!reqEpsg.isEmpty() && !resEpsg.isEmpty())
                            ? (reqEpsg == resEpsg)
                            : (!resCrs.isEmpty() && resCrs == requestedCrs);
      if (!same) { allMatchRequested = false; break; }
    }
    if (!requestedCrs.isEmpty() && !allMatchRequested &&
        (firstCode == QLatin1String("VDB_1") || firstCode == QLatin1String("VDB_302") ||
         firstCode == QLatin1String("VDB_304") || firstCode == QLatin1String("VDB_316")))
      // 目标 CRS 与来源一致时不要求平台重投影，避免精度损毁或 Bottom_X/Y 未同步投影；
      // 跨 CRS 转换时对 VDB_1/302/304/316 统一请求 WGS84 经纬度，再由本地 PROJ/GDAL 转换到工程坐标系。
      effectiveCrs = alive->resolveWireCrs(gateway, QStringLiteral("EPSG:4326"), &crsCache);
    return alive->requestDownloadWithCrs(gateway, bot, type, groupResources, effectiveCrs, out);
  };
  FetchOps ops{[alive, &gateway](const QString &file, const QString &path, VdbDownloadReceipt *receipt) {
                 if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
                 return alive->download(gateway, file, path, receipt); },
               [alive](VdbGateway &workerGateway, const QString &file, const QString &path, VdbDownloadReceipt *receipt) {
                 if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
                 return alive->download(workerGateway, file, path, receipt); },
               [job, context](int count, int workers, const std::function<void(int, VdbGateway &)> &fn) {
                 runVdbParallelWorkers(count, workers, job->settings, context.cancelled, fn); },
               [alive](const QString &code, const QString &path, QVector<VdbWireRecord> *records, QString *error) {
                 if (!alive) return false;
                 const paleo::VoidResult decoded = alive->decodeRecords(code, path, records);
                 if (!decoded && error) *error = decoded.message();
                 return decoded.hasValue(); },
               [alive, &gateway](const QStringList &ids, QVector<VdbExchangeStatus> *out) {
                 if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
                 return alive->statuses(gateway, ids, out); },
               state.publish,
               [job, &state](const QString &key, VdbBatchPhase phase, const QString &detail) {
                 job->batch.setPhase(key, phase, detail);
                 if (state.emitBatch) state.emitBatch();
               },
               [job](const QString &key, qint64 done, qint64 total) {
                 job->batch.setTransferBytes(key, done, total);
               }};
  if (context.cancelled && context.cancelled()) return cancelRemaining(state);
  requestConversions(state, request, context);
  if (context.cancelled && context.cancelled()) return cancelRemaining(state);
  pollConversions(state, context, ops);
  if (context.cancelled && context.cancelled()) return cancelRemaining(state);
  finishMissing(state);
  return {};
}

qint64 VdbExchangeWorkflow::previewDownloads(
    const VdbDownloadRequest &request,
    const std::function<void(const QVector<VdbPreviewFile> &, const VdbError &)> &done) {
  if (request.resources.isEmpty()) {
    if (done) {
      QMetaObject::invokeMethod(this, [done] {
        done({}, VdbError{VdbErrorKind::InvalidInput, tr("请先选择要预览的数据")});
      }, Qt::QueuedConnection);
    }
    return 0;
  }
  const auto files = std::make_shared<QVector<VdbPreviewFile>>();
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const auto settings = m_settings;
  QString reqCrs = normalizeVdbCrs(request.crs);
  if (reqCrs.isEmpty() && m_hasGeoreference && !m_projectCrs.trimmed().isEmpty())
    reqCrs = normalizeVdbCrs(m_projectCrs);
  return postTrackedJob(VdbLane::Interactive,
      [alive, settings, request, reqCrs, files](VdbGateway &gateway, const VdbJobContext &context) {
        if (!alive) return VdbError{VdbErrorKind::Cancelled, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        QTemporaryDir tempDir;
        if (!tempDir.isValid())
          return VdbError{VdbErrorKind::LocalFile, tempDir.errorString()};

        QHash<QString, VdbResource> byId;
        QMap<QPair<QString, QString>, QVector<VdbResource>> groups;
        for (const auto &res : request.resources) {
          byId.insert(res.resourceId, res);
          groups[{res.typeId, res.bot}].append(res);
        }
        QHash<QString, VdbPreviewFile> results;
        QHash<QString, QString> logToRes;
        QHash<QString, QString> crsCache;
        QStringList pending;
        for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
          if (context.cancelled && context.cancelled())
            return VdbError{VdbErrorKind::Cancelled, tr("已取消")};
          QVector<VdbDownloadLog> logs;
          const QString groupCrs = (!it.value().isEmpty() && it.value().first().typeCode == QLatin1String("VDB_1") &&
                                    !reqCrs.isEmpty())
                                       ? alive->resolveWireCrs(gateway, QStringLiteral("EPSG:4326"), &crsCache) : QString();
          const VdbError err = alive->requestDownloadWithCrs(
              gateway, it.key().second, it.key().first, it.value(), groupCrs, &logs);
          if (err.has()) {
            for (const auto &res : it.value())
              results.insert(res.resourceId, VdbPreviewFile{res.resourceId, res.resourceName, res.resourceName, {}, err.message, false});
            continue;
          }
          for (const auto &log : logs) {
            logToRes.insert(log.logId, log.resourceId);
            pending.append(log.logId);
          }
        }
        QElapsedTimer clock; clock.start();
        int delayMs = 500;
        while (!pending.isEmpty()) {
          if (context.cancelled && context.cancelled())
            return VdbError{VdbErrorKind::Cancelled, tr("已取消")};
          if (clock.elapsed() > 5 * 60 * 1000) {
            for (const auto &logId : pending) {
              const auto res = byId.value(logToRes.value(logId));
              results.insert(res.resourceId, VdbPreviewFile{res.resourceId, res.resourceName, res.resourceName, {}, tr("预览转换超时"), false});
            }
            break;
          }
          QVector<VdbExchangeStatus> stList;
          const VdbError err = alive->statuses(gateway, pending, &stList);
          if (err.has()) {
            for (const auto &logId : pending) {
              const auto res = byId.value(logToRes.value(logId));
              results.insert(res.resourceId, VdbPreviewFile{res.resourceId, res.resourceName, res.resourceName, {}, err.message, false});
            }
            break;
          }
          QHash<QString, VdbExchangeStatus> byLog;
          for (const auto &st : stList) byLog.insert(st.logId, st);
          QStringList nextPending;
          for (const auto &logId : pending) {
            if (!byLog.contains(logId)) { nextPending.append(logId); continue; }
            const auto st = byLog.value(logId);
            const auto res = byId.value(st.resourceId.isEmpty() ? logToRes.value(logId) : st.resourceId);
            if (st.state == VdbExchangeState::Fail) {
              results.insert(res.resourceId, VdbPreviewFile{res.resourceId, res.resourceName, res.resourceName, {}, st.errorMessage, false});
              continue;
            }
            if (st.state != VdbExchangeState::Success) {
              nextPending.append(logId);
              continue;
            }
            const QString ext = res.typeCode == QLatin1String("VDB_5")
                ? (QFileInfo(res.resourceName).suffix().isEmpty() ? QStringLiteral("las") : QFileInfo(res.resourceName).suffix())
                : QStringLiteral("json");
            const QString fileName = safeStem(res.resourceName) + QLatin1Char('.') + ext;
            const QString rawPath = tempDir.filePath(QString::number(results.size()) + QLatin1Char('-') + fileName);
            VdbDownloadReceipt receipt;
            const VdbError dlErr = alive->download(gateway, st.fileId, rawPath, &receipt);
            if (dlErr.has()) {
              results.insert(res.resourceId, VdbPreviewFile{res.resourceId, res.resourceName, fileName, {}, dlErr.message, false});
              continue;
            }
            QString readErr;
            const QString content = formatPreviewPayload(res.typeCode, rawPath, &readErr);
            results.insert(res.resourceId, VdbPreviewFile{res.resourceId, res.resourceName, fileName, content, readErr, readErr.isEmpty()});
          }
          pending = nextPending;
          if (!pending.isEmpty() && !vdbWaitFor(context.cancelled, delayMs))
            return VdbError{VdbErrorKind::Cancelled, tr("已取消")};
          delayMs = qMin(delayMs * 2, 5000);
        }
        files->reserve(request.resources.size());
        for (const auto &res : request.resources) {
          if (results.contains(res.resourceId)) files->append(results.value(res.resourceId));
          else files->append(VdbPreviewFile{res.resourceId, res.resourceName, res.resourceName, {}, tr("平台未返回预览文件"), false});
        }
        return VdbError{};
      },
      [this, alive, files, done](const VdbError &error) {
        if (!alive || !done) return;
        QMetaObject::invokeMethod(this, [files, error, done] { done(*files, error); }, Qt::QueuedConnection);
      });
}

} // namespace paleo::vdb
