// 层：数据
#include "vdbwellrecords.h"

#include "../domain/wellnumeric.h"
#include "welltable.h"
#include "welltableconvert.h"

#include <QHash>
#include <QStringList>
#include <ogr_spatialref.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
// 下载方向：线格式记录 → Paleo 表格文本。列序、缺值和分层格式都以导入链的 .dat 解析器读得回为准；
// 读不回来的记录不进表，原因交给调用方。字段编码与精度钉自 Data_service 的字段目录，目录变了这里要跟着改。
namespace paleo::io::vdbrecords {
namespace {
using paleo::vdb::VdbWireValue;
constexpr int kDepthDecimals = 2;      // KB / Drilled_MD / Bottom_X / Bottom_Y / MD / TVD / TVDSS
constexpr int kAngleDecimals = 6;      // INCL / AZIM
constexpr int kTimeDecimals = 4;       // TWT
constexpr int kCoordinateDecimals = 6; // Longitude / Latitude（投影 X/Y 见 wellHeadTable）
QString missingToken() { return QString::number(paleo::wellnumeric::kSmiNull, 'f', 0); }

paleo::VoidResult tableError(const QString &code, const QString &message, const QString &well = QString())
{
  QVariantMap context{{QStringLiteral("operation"), QStringLiteral("wellHeadTable")}};
  if (!well.isEmpty()) context.insert(QStringLiteral("well"), well);
  return paleo::VoidResult::error(code, message, context);
}

template <class Row>
void reset(QVector<Row> *rows, QStringList *rejected) {
  if (rows) rows->clear();
  if (rejected) rejected->clear();
}
void reject(QStringList *rejected, int index, const QString &reason) {
  if (rejected) *rejected << QStringLiteral("第 %1 条：%2").arg(index).arg(reason);
}

// 按写出精度取整后，读表会不会把它判成缺值哨兵。
bool readsAsNull(double value, int decimals) {
  double parsed = 0;
  return paleo::wellnumeric::parse(formatNumber(value, decimals), &parsed) ==
         paleo::wellnumeric::NumberKind::NullSentinel;
}

// 必填项：没有值，或按实际输出精度处理后正好是 Paleo 井文本的缺值哨兵（-99999、-999.25、-9999、-999）。
// 海拔垂深 -999、局部网格坐标 -9999 都可能是真值：拒收并写明，不悄悄少一列。
struct Required {
  const char *wireCode;
  bool present;
  double value = 0;
  int decimals = -2; // -2 不查哨兵（文本字段）；-1 按最短精确表示查；>=0 按定位位数查
};

QString firstUnusable(std::initializer_list<Required> required) {
  for (const Required &item : required) {
    const QString code = QString::fromLatin1(item.wireCode);
    if (!item.present) return QStringLiteral("缺 ") + code;
    if (item.decimals >= -1 && readsAsNull(item.value, item.decimals))
      return code + QStringLiteral(" = ") + formatNumber(item.value, item.decimals) + QStringLiteral(" 是缺值约定");
  }
  return {};
}
// 名字带分隔符会串列或整行丢；'#' 开头的行是注释。分层表按空白对齐，空白和逗号都是分隔符。
// quoted 表示字段按 splitQuoted 解析，起始引号会吞掉后续分隔符；lineStart 表示名字在行首。
QString nameProblem(const QString &name, bool aligned, bool quoted = false, bool lineStart = true) {
  if (lineStart && name.startsWith(QLatin1Char('#'))) return QStringLiteral("以 # 开头");
  if (quoted && name.startsWith(QLatin1Char('"'))) return QStringLiteral("以引号开头");
  for (const QChar c : name) {
    if (c == QLatin1Char('\r') || c == QLatin1Char('\n')) return QStringLiteral("含换行");
    if (c == QLatin1Char('\t')) return QStringLiteral("含制表符");
    if (c.category() == QChar::Other_Control) return QStringLiteral("含控制字符");
    if (aligned && (c.isSpace() || c == QLatin1Char(','))) return QStringLiteral("含空白或逗号");
  }
  return {};
}
QString wellNameProblem(const QString &name, bool aligned, bool quoted = false, bool lineStart = true) {
  const QString problem = nameProblem(name, aligned, quoted, lineStart);
  return problem.isEmpty() ? QString() : QStringLiteral("Well_Name ") + problem;
}

QString wellLine(const QString &well) { return QStringLiteral("# Well : ") + well + QLatin1Char('\n'); }
} // namespace
QString recordText(const VdbWireRecord &record, const QString &wireCode) {
  const VdbWireValue *value = record.value(wireCode);
  // 类型不符当缺失；两头空白读表时也会去掉，这里先去掉，只剩空白的名字算“缺”。
  return value && value->kind == VdbWireValue::Kind::String ? value->text.trimmed() : QString();
}
bool recordNumber(const VdbWireRecord &record, const QString &wireCode, double *out) {
  const VdbWireValue *value = record.value(wireCode);
  // 没有、JSON null、类型不符、NaN/inf 一律当缺失，不拿 0 顶替。
  if (!value) return false;
  if (value->kind == VdbWireValue::Kind::Number) {
    if (!std::isfinite(value->number)) return false;
    if (out) *out = value->number;
    return true;
  }
  // 实测 VDB V2.8 可能将数值字段以十进制字符串回传（如 "303512.5"）：
  // 仅接受可完整解析的有限数字串，拒绝空白/非数字/NaN/Inf。
  if (value->kind == VdbWireValue::Kind::String) {
    const QString text = value->text.trimmed();
    if (text.isEmpty()) return false;
    bool ok = false;
    const double parsed = text.toDouble(&ok);
    if (!ok || !std::isfinite(parsed)) return false;
    if (out) *out = parsed;
    return true;
  }
  return false;
}

// 可选数值：写出后会被读成缺值哨兵的，明确当缺失，不留下 has*=true 的假值。
bool optionalNumber(const VdbWireRecord &record, const char *wireCode, double *out, int decimals) {
  return recordNumber(record, QString::fromLatin1(wireCode), out) && !readsAsNull(*out, decimals);
}

QString formatNumber(double value, int decimals) {
  if (!std::isfinite(value)) return missingToken();
  if (decimals < 0) return VdbWireValue::fromNumber(value).toJson();
  QString text = QString::number(value, 'f', decimals);
  if (decimals > 0) {
    while (text.endsWith(QLatin1Char('0'))) text.chop(1);
    if (text.endsWith(QLatin1Char('.'))) text.chop(1);
  }
  return text == QLatin1String("-0") ? QStringLiteral("0") : text;
}

// 经纬度行（数值是度）只接受地理坐标系的声明；投影/无法解析的声明不得沿用，
// 否则度值会被当作该投影 CRS 的米值放行或错误变换（IO-02-F03）。
bool declaredGeographicCrs(const QString &crs) {
  QString text = crs.trimmed();
  if (text.isEmpty()) return false;
  bool digits = true;
  for (const QChar c : text)
    if (!c.isDigit()) { digits = false; break; }
  if (digits) text = QStringLiteral("EPSG:") + text;
  OGRSpatialReference srs;
  if (srs.SetFromUserInput(text.toUtf8().constData(),
                           OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE)
    return false;
  return srs.IsGeographic();
}

bool wellHeadRows(const QVector<VdbWireRecord> &records, QVector<WellHeadRow> *rows, QStringList *rejected) {
  if (!rows) return false;
  reset(rows, rejected);
  const auto coordinate = [](const VdbWireRecord &record, const char *wireCode, double *out) {
    return optionalNumber(record, wireCode, out, kCoordinateDecimals);
  };
  for (int i = 0; i < records.size(); ++i) {
    const VdbWireRecord &record = records.at(i);
    WellHeadRow row;
    row.name = recordText(record, QLatin1String("Well_Name"));
    // 坐标成对取：X/Y 是项目坐标，Longitude/Latitude 是经纬度，不能各取一半凑成一个点。
    const bool projected = coordinate(record, "X", &row.x) && coordinate(record, "Y", &row.y);
    double longitude = 0, latitude = 0;
    const bool geographicRaw = coordinate(record, "Longitude", &longitude) &&
                               coordinate(record, "Latitude", &latitude);
    const bool geographic = geographicRaw && std::abs(longitude) <= 180.0 && std::abs(latitude) <= 90.0;
    QString reason;
    if (row.name.isEmpty()) reason = QStringLiteral("缺 Well_Name");
    else if (!projected && geographicRaw && !geographic)
      reason = QStringLiteral("Longitude/Latitude 超出经纬度范围（疑似投影米值）");
    else if (!projected && !geographic) reason = QStringLiteral("缺可用的 X/Y 或 Longitude/Latitude");
    else reason = wellNameProblem(row.name, false, true);
    if (!reason.isEmpty()) {
      reject(rejected, i + 1, reason);
      continue;
    }
    row.wellType = recordText(record, QLatin1String("Well_Path_Type"));
    const QString typeProblem = row.wellType.isEmpty() ? QString() : nameProblem(row.wellType, false, true, false);
    if (!typeProblem.isEmpty()) {
      reject(rejected, i + 1, QStringLiteral("Well_Path_Type ") + typeProblem);
      continue;
    }
    row.hasWellType = !row.wellType.isEmpty();
    if (!projected) { row.x = longitude; row.y = latitude; }
    row.geographic = !projected;
    row.coordinateSystem = recordText(record, QLatin1String("Horizontal_coordinate_system"));
    if (row.geographic && !row.coordinateSystem.isEmpty() &&
        !declaredGeographicCrs(row.coordinateSystem))
      row.coordinateSystem.clear();
    row.hasKb = optionalNumber(record, "KB", &row.kb, kDepthDecimals);
    row.hasSurfaceElevation = optionalNumber(record, "Surface_Elevation", &row.surfaceElevation, kDepthDecimals);
    row.hasTd = optionalNumber(record, "Drilled_MD", &row.td, kDepthDecimals);
    // Bottom_X/Y 的哨兵判定精度必须与写出精度一致（kDepthDecimals=2，见 wellHeadTable /
    // 上传线）：按坐标精度（6 位）判定会把 -999.004 这样的值放行，写出时按 2 位截成
    // "-999"，读回被井表解析器归空——底坐标静默丢失。按写出精度判定时这类值当缺失，
    // 不留下 hasBottom=true 的假值。
    row.hasBottom = optionalNumber(record, "Bottom_X", &row.bottomX, kDepthDecimals) &&
                    optionalNumber(record, "Bottom_Y", &row.bottomY, kDepthDecimals);
    *rows << row;
  }
  return !rows->isEmpty();
}

bool stratigraphyRows(const QVector<VdbWireRecord> &records, QVector<StratigraphyRow> *rows,
                      QStringList *rejected) {
  if (!rows) return false;
  reset(rows, rejected);
  QHash<QString, int> firstSeen; // 井名 + 层名 → 首条序号
  for (int i = 0; i < records.size(); ++i) {
    const VdbWireRecord &record = records.at(i);
    StratigraphyRow row;
    row.well = recordText(record, QLatin1String("Well_Name"));
    row.horizon = recordText(record, QLatin1String("Strata_Name"));
    const bool hasTop = recordNumber(record, QLatin1String("MD"), &row.topMd);
    const bool hasBottom = recordNumber(record, QLatin1String("Bottom_MD"), &row.bottomMd);
    const QString unusable = firstUnusable({
        {"Well_Name", !row.well.isEmpty()}, {"Strata_Name", !row.horizon.isEmpty()},
        {"MD", hasTop, row.topMd, -1}, {"Bottom_MD", hasBottom, row.bottomMd, -1}});
    const QString badWell = wellNameProblem(row.well, true), badLayer = nameProblem(row.horizon, true);
    // 分层表按“井名 + 层名”配对顶底；同名层留首条，后面的拒收。
    const QString key = row.well + QLatin1Char('\x1f') + row.horizon;
    const auto first = firstSeen.constFind(key);
    const auto drop = [&](const QString &why) { reject(rejected, i + 1, why); };
    if (!unusable.isEmpty()) drop(unusable);
    else if (!badWell.isEmpty()) drop(badWell);
    else if (!badLayer.isEmpty()) drop(QStringLiteral("Strata_Name ") + badLayer);
    else if (row.bottomMd < row.topMd) drop(QStringLiteral("Bottom_MD 小于 MD"));
    else if (first != firstSeen.constEnd()) drop(QStringLiteral("与第 %1 条是同一口井的同名层").arg(first.value()));
    else {
      firstSeen.insert(key, i + 1);
      row.wellbore = recordText(record, QLatin1String("Wellbore_Name"));
      row.level = recordText(record, QLatin1String("STRATA_LEVEL"));
      row.hasTvd = optionalNumber(record, "TOP_TVD", &row.tvd, -1) ||
                   optionalNumber(record, "True_Vertical_Depth", &row.tvd, -1);
      row.hasTime = optionalNumber(record, "Reflex_Duration", &row.timeMs, -1);
      *rows << row;
    }
  }
  return !rows->isEmpty();
}

bool surveyRows(const QVector<VdbWireRecord> &records, QVector<SurveyStation> *stations, QStringList *rejected) {
  if (!stations) return false;
  reset(stations, rejected);
  QString firstWell;
  for (int i = 0; i < records.size(); ++i) {
    const VdbWireRecord &record = records.at(i);
    SurveyStation station;
    const QString well = recordText(record, QLatin1String("Well_Name"));
    const bool hasMd = recordNumber(record, QLatin1String("MD"), &station.md);
    const bool hasIncl = recordNumber(record, QLatin1String("INCL"), &station.incl);
    const bool hasAzim = recordNumber(record, QLatin1String("AZIM"), &station.azim);
    const QString unusable = firstUnusable({
        {"Well_Name", !well.isEmpty()}, {"MD", hasMd, station.md, kDepthDecimals},
        {"INCL", hasIncl, station.incl, kAngleDecimals}, {"AZIM", hasAzim, station.azim, kAngleDecimals}});
    const QString reason = !unusable.isEmpty() ? unusable : wellNameProblem(well, false);
    if (!reason.isEmpty()) {
      reject(rejected, i + 1, reason);
      continue;
    }
    if (firstWell.isEmpty()) firstWell = well;
    else if (well != firstWell) {
      reject(rejected, i + 1, QStringLiteral("Well_Name 与首个有效记录不同（一份文件只能有一口井）"));
      continue;
    }
    station.wellName = well;
    *stations << station;
  }
  return !stations->isEmpty();
}

bool timeDepthRows(const QVector<VdbWireRecord> &records, QVector<TimeDepthRow> *rows, QStringList *rejected) {
  if (!rows) return false;
  reset(rows, rejected);
  QString firstWell;
  for (int i = 0; i < records.size(); ++i) {
    const VdbWireRecord &record = records.at(i);
    TimeDepthRow row;
    const QString well = recordText(record, QLatin1String("Well_Name"));
    const bool hasTwt = recordNumber(record, QLatin1String("TWT"), &row.twtMs);
    const bool hasTvdss = recordNumber(record, QLatin1String("TVDSS"), &row.tvdss);
    const QString unusable = firstUnusable({
        {"Well_Name", !well.isEmpty()}, {"TWT", hasTwt, row.twtMs, kTimeDecimals},
        {"TVDSS", hasTvdss, row.tvdss, kDepthDecimals}});
    const QString reason = !unusable.isEmpty() ? unusable : wellNameProblem(well, false);
    if (!reason.isEmpty()) {
      reject(rejected, i + 1, reason);
      continue;
    }
    if (firstWell.isEmpty()) firstWell = well;
    else if (well != firstWell) {
      reject(rejected, i + 1, QStringLiteral("Well_Name 与首个有效记录不同（一份文件只能有一口井）"));
      continue;
    }
    row.wellName = well;
    row.hasTvd = optionalNumber(record, "TVD", &row.tvd, kDepthDecimals);
    row.hasMd = optionalNumber(record, "MD", &row.md, kDepthDecimals);
    *rows << row;
  }
  return !rows->isEmpty();
}

// ---- 上传方向：Paleo 行 → 线格式记录 ----
// 与下载方向同一张映射表反过来走（设计 §6.1）。字段编码与精度同上，钉自 Data_service 的字段目录。
namespace {
constexpr int kProjectedDecimals = 4; // X / Y（井头的投影坐标）
using LonLat = QPair<double, double>;
const LonLat kNoPosition(qQNaN(), qQNaN());

bool has(double value) { return std::isfinite(value); }
bool has(const LonLat &position) { return has(position.first) && has(position.second); }

// 按字段目录的精度取整：编解码器按小数位拒收（VdbFieldPrecision），超出位数的值不能原样交给它。
VdbWireValue wireNumber(double value, int decimals) {
  return VdbWireValue::fromNumber(formatNumber(value, decimals).toDouble());
}
VdbWireValue wireText(const QString &value) { return VdbWireValue::fromString(value); }

QString missingAt(int index, const QString &unit, const QString &reason) {
  return QStringLiteral("第 %1 %2：%3").arg(index).arg(unit, reason);
}

// 编解码器只接受这六个级别（VdbFieldEnum），别的值写出被拒。
bool validStrataLevel(const QString &level) {
  static const QStringList allowed{QStringLiteral("界"), QStringLiteral("系"), QStringLiteral("统"),
                                   QStringLiteral("组"), QStringLiteral("段"), QStringLiteral("亚段")};
  return allowed.contains(level);
}

void putPosition(VdbWireRecord &record, const LonLat &position) {
  record.set(QStringLiteral("Longitude"), wireNumber(position.first, kCoordinateDecimals));
  record.set(QStringLiteral("Latitude"), wireNumber(position.second, kCoordinateDecimals));
}
} // namespace

QVector<VdbWireRecord> wellHeadRecords(const QVector<WellHeadRow> &rows, const QString &projectCrs,
                                       const QVector<QPair<double, double>> &lonLat, QStringList *missing) {
  if (missing) missing->clear();
  QVector<VdbWireRecord> out;
  for (int i = 0; i < rows.size(); ++i) {
    const WellHeadRow &row = rows.at(i);
    // 经纬度与行一一对应；给少了、给了 NaN 都算没有。
    const LonLat position = i < lonLat.size() ? LonLat(lonLat.at(i)) : kNoPosition;
    const QString name = row.name.trimmed();
    QString reason;
    if (name.isEmpty()) reason = QStringLiteral("缺井名");
    else if (!row.geographic && (!has(row.x) || !has(row.y))) reason = QStringLiteral("缺井位坐标");
    else if (!has(position)) reason = QStringLiteral("缺经纬度");
    // 投影坐标必须带坐标系：行自己声明的优先，否则是工程坐标系；两处都没有，X/Y 写出去没有基准。
    else if (!row.geographic && row.coordinateSystem.isEmpty() && projectCrs.isEmpty())
      reason = QStringLiteral("缺 Horizontal_coordinate_system");
    if (!reason.isEmpty()) {
      if (missing) *missing << missingAt(i + 1, QStringLiteral("口井"), reason);
      continue;
    }
    VdbWireRecord record;
    record.set(QStringLiteral("Well_Name"), wireText(name));
    putPosition(record, position);
    // geographic 行的 X/Y 是度，不是投影坐标：只写经纬度，不写 X/Y、井底和坐标系。
    if (!row.geographic) {
      record.set(QStringLiteral("X"), wireNumber(row.x, kProjectedDecimals));
      record.set(QStringLiteral("Y"), wireNumber(row.y, kProjectedDecimals));
      record.set(QStringLiteral("Horizontal_coordinate_system"),
                 wireText(row.coordinateSystem.isEmpty() ? projectCrs : row.coordinateSystem));
      record.set(QStringLiteral("Coord_Units"), wireText(QStringLiteral("m")));
      if (row.hasBottom && has(row.bottomX) && has(row.bottomY)) {
        record.set(QStringLiteral("Bottom_X"), wireNumber(row.bottomX, kDepthDecimals));
        record.set(QStringLiteral("Bottom_Y"), wireNumber(row.bottomY, kDepthDecimals));
      }
    }
    if (row.hasKb && has(row.kb)) record.set(QStringLiteral("KB"), wireNumber(row.kb, kDepthDecimals));
    if (row.hasSurfaceElevation && has(row.surfaceElevation))
      record.set(QStringLiteral("Surface_Elevation"), wireNumber(row.surfaceElevation, kDepthDecimals));
    if (row.hasTd && has(row.td)) record.set(QStringLiteral("Drilled_MD"), wireNumber(row.td, kDepthDecimals));
    const QString wellType = row.wellType.trimmed();
    if (row.hasWellType && !wellType.isEmpty())
      record.set(QStringLiteral("Well_Path_Type"), wireText(wellType));
    out << record;
  }
  return out;
}

QVector<VdbWireRecord> stratigraphyRecords(const QVector<StratigraphyRow> &rows,
                                           const QHash<QString, QPair<double, double>> &lonLatByWell,
                                           QStringList *missing) {
  if (missing) missing->clear();
  QVector<VdbWireRecord> out;
  for (int i = 0; i < rows.size(); ++i) {
    const StratigraphyRow &row = rows.at(i);
    const QString well = row.well.trimmed();
    const QString horizon = row.horizon.trimmed();
    const QString wellbore = row.wellbore.trimmed();
    // 级别没给时预填“组”（设计 §15：编解码器不收“层”，用户 2026-12-10 确认用“组”）。
    const QString level = row.level.trimmed().isEmpty() ? QStringLiteral("组") : row.level.trimmed();
    const LonLat position = lonLatByWell.contains(well) ? LonLat(lonLatByWell.value(well)) : kNoPosition;
    QString reason;
    if (well.isEmpty()) reason = QStringLiteral("缺井名");
    else if (horizon.isEmpty()) reason = QStringLiteral("缺层名");
    else if (!has(row.topMd)) reason = QStringLiteral("缺层顶 MD");
    else if (!has(row.bottomMd)) reason = QStringLiteral("缺层底 MD");
    else if (row.bottomMd < row.topMd) reason = QStringLiteral("层底 MD 小于层顶 MD");
    else if (!validStrataLevel(level)) reason = QStringLiteral("STRATA_LEVEL 只能是 界、系、统、组、段、亚段");
    // VDB_3 的 Wellbore_Name 是必填（A01 第 25 行），编解码器不会替它补。
    else if (wellbore.isEmpty()) reason = QStringLiteral("缺井筒名");
    else if (!has(position)) reason = QStringLiteral("缺经纬度");
    if (!reason.isEmpty()) {
      if (missing) *missing << missingAt(i + 1, QStringLiteral("层"), reason);
      continue;
    }
    VdbWireRecord record;
    record.set(QStringLiteral("Well_Name"), wireText(well));
    record.set(QStringLiteral("Wellbore_Name"), wireText(wellbore));
    record.set(QStringLiteral("Strata_Name"), wireText(horizon));
    record.set(QStringLiteral("STRATA_LEVEL"), wireText(level));
    // 层顶的键是 MD：Top_MD 只在读入时是别名，写出带它报 VdbFieldBinding。
    record.set(QStringLiteral("MD"), wireNumber(row.topMd, kDepthDecimals));
    record.set(QStringLiteral("Bottom_MD"), wireNumber(row.bottomMd, kDepthDecimals));
    if (row.hasTvd && has(row.tvd)) record.set(QStringLiteral("TOP_TVD"), wireNumber(row.tvd, kDepthDecimals));
    if (row.hasTime && has(row.timeMs))
      record.set(QStringLiteral("Reflex_Duration"), wireNumber(row.timeMs, kDepthDecimals));
    putPosition(record, position);
    out << record;
  }
  return out;
}

QVector<VdbWireRecord> surveyRecords(const QString &well, const QString &wellbore,
                                     const QVector<SurveyStation> &stations, QStringList *missing) {
  if (missing) missing->clear();
  const QString name = well.trimmed();
  const QString bore = wellbore.trimmed();
  QVector<VdbWireRecord> out;
  for (int i = 0; i < stations.size(); ++i) {
    const SurveyStation &station = stations.at(i);
    QString reason;
    if (name.isEmpty()) reason = QStringLiteral("缺井名");
    // VDB_4 的 Wellbore_Name 是必填（A01 第 37 行），编解码器不会替它补。
    else if (bore.isEmpty()) reason = QStringLiteral("缺井筒名");
    else if (!has(station.md)) reason = QStringLiteral("缺 MD");
    else if (!has(station.incl)) reason = QStringLiteral("缺 INCL");
    else if (!has(station.azim)) reason = QStringLiteral("缺 AZIM");
    if (!reason.isEmpty()) {
      if (missing) *missing << missingAt(i + 1, QStringLiteral("站"), reason);
      continue;
    }
    VdbWireRecord record;
    record.set(QStringLiteral("Well_Name"), wireText(name));
    record.set(QStringLiteral("Wellbore_Name"), wireText(bore));
    record.set(QStringLiteral("MD"), wireNumber(station.md, kDepthDecimals));
    record.set(QStringLiteral("INCL"), wireNumber(station.incl, kAngleDecimals));
    record.set(QStringLiteral("AZIM"), wireNumber(station.azim, kAngleDecimals));
    out << record;
  }
  return out;
}

QVector<VdbWireRecord> timeDepthRecords(const QString &well, const QString &wellbore,
                                        const QVector<TimeDepthRow> &rows, QStringList *missing) {
  if (missing) missing->clear();
  const QString name = well.trimmed();
  const QString bore = wellbore.trimmed();
  QVector<VdbWireRecord> out;
  for (int i = 0; i < rows.size(); ++i) {
    const TimeDepthRow &row = rows.at(i);
    QString reason;
    if (name.isEmpty()) reason = QStringLiteral("缺井名");
    else if (!has(row.twtMs)) reason = QStringLiteral("缺 TWT");
    else if (!has(row.tvdss)) reason = QStringLiteral("缺 TVDSS");
    // VDB_16 的 MD 也是必填（A01 第 83 行）。
    else if (!row.hasMd || !has(row.md)) reason = QStringLiteral("缺 MD");
    if (!reason.isEmpty()) {
      if (missing) *missing << missingAt(i + 1, QStringLiteral("行"), reason);
      continue;
    }
    VdbWireRecord record;
    record.set(QStringLiteral("Well_Name"), wireText(name));
    if (!bore.isEmpty()) record.set(QStringLiteral("Wellbore_Name"), wireText(bore));
    record.set(QStringLiteral("TWT"), wireNumber(row.twtMs, kTimeDecimals));
    record.set(QStringLiteral("TVDSS"), wireNumber(row.tvdss, kDepthDecimals));
    if (row.hasTvd && has(row.tvd)) record.set(QStringLiteral("TVD"), wireNumber(row.tvd, kDepthDecimals));
    record.set(QStringLiteral("MD"), wireNumber(row.md, kDepthDecimals));
    out << record;
  }
  return out;
}

bool prefillBottomMd(QVector<StratigraphyRow> *rows) {
  if (!rows) return false;
  // 按井分组，组内按层顶深度升序；层顶没给的行不参与（适配器会拒它）。
  QHash<QString, QVector<int>> byWell;
  for (int i = 0; i < rows->size(); ++i)
    if (has(rows->at(i).topMd)) byWell[rows->at(i).well] << i;
  for (auto it = byWell.begin(); it != byWell.end(); ++it) {
    QVector<int> &order = it.value();
    std::sort(order.begin(), order.end(), [rows](int a, int b) { return rows->at(a).topMd < rows->at(b).topMd; });
    for (int j = 0; j < order.size(); ++j) {
      StratigraphyRow &row = (*rows)[order.at(j)];
      if (has(row.bottomMd)) continue; // 显式层底
      for (int k = j + 1; k < order.size(); ++k) {
        const double deeper = rows->at(order.at(k)).topMd;
        // 同一深度的另一个层不算“其下”。
        if (deeper > row.topMd) {
          row.bottomMd = deeper;
          break;
        }
      }
    }
  }
  for (const StratigraphyRow &row : *rows)
    if (!has(row.bottomMd)) return false;
  return true;
}

QByteArray wellHeadTable(const QVector<WellHeadRow> &rows) {
  // 列序 井名 X Y KB TD BottomX BottomY 井型；制表符分列，井名里的空格不会串列。
  const QString null = missingToken();
  QString out;
  out.reserve(rows.size() * 64);
  for (const WellHeadRow &row : rows) {
    const QStringList cells = {
        row.name, formatNumber(row.x, kCoordinateDecimals), formatNumber(row.y, kCoordinateDecimals),
        row.hasKb ? formatNumber(row.kb, kDepthDecimals) : null,
        row.hasTd ? formatNumber(row.td, kDepthDecimals) : null,
        row.hasBottom ? formatNumber(row.bottomX, kDepthDecimals) : null,
        row.hasBottom ? formatNumber(row.bottomY, kDepthDecimals) : null,
        row.hasWellType ? row.wellType : QString()};
    QString line = cells.join(QLatin1Char('\t'));
    while (line.endsWith(QLatin1Char('\t'))) line.chop(1); // 井型缺了不留悬空制表符
    out += line + QLatin1Char('\n');
  }
  return out.toUtf8();
}

paleo::VoidResult wellHeadTable(const QVector<WellHeadRow> &rows, const QString &source,
                                const QString &destination, QByteArray *out) {
  if (!out)
    return tableError(QStringLiteral("vdb_invalid_argument"), QStringLiteral("缺少井位表输出"));
  // 没选目标坐标系（“沿用来源”）才保持原重载的逐字节输出；选了就逐行换算，来源依次取：行自己的
  // 声明 → 经纬度行按 EPSG:4326 → 资源行给的坐标系（设计 §6.4）。三处都没有时明确失败：悄悄按原
  // 坐标放行，传输记录里写的却是工程坐标系。
  if (destination.isEmpty()) {
    *out = wellHeadTable(rows);
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  QVector<WellHeadRow> converted = rows;
  const auto normalizeCrs = [](const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) return QString();
    bool digits = true;
    for (const QChar c : trimmed)
      if (!c.isDigit()) { digits = false; break; }
    return digits ? QStringLiteral("EPSG:") + trimmed : trimmed;
  };
  const QString normSource = normalizeCrs(source);
  const QString normDest = normalizeCrs(destination);
  for (int i = 0; i < converted.size(); ++i) {
    WellHeadRow &row = converted[i];
    QString rowSource = normalizeCrs(row.coordinateSystem);
    if (rowSource.isEmpty() && row.geographic) rowSource = QStringLiteral("EPSG:4326");
    if (rowSource.isEmpty()) rowSource = normSource;
    if (rowSource.isEmpty())
      return tableError(QStringLiteral("vdb_transform_failed"),
                        QStringLiteral("井 %1 没有声明坐标系，无法换算到工程坐标系；可以改选“沿用来源”")
                            .arg(row.name),
                        row.name);
    WellHeadRecord head;
    head.name = row.name;
    head.x = row.x;
    head.y = row.y;
    QString projectionError;
    QVector<WellHeadRecord> heads{head};
    if (!projectWellCoordinates(&heads, rowSource, normDest, &projectionError))
      return tableError(QStringLiteral("vdb_transform_failed"), projectionError, row.name);
    row.x = heads.front().x;
    row.y = heads.front().y;
    if (row.hasBottom) {
      // 井底坐标与井口必须一起进入工程网格；若平台重投影仅更新 X/Y 而把 Bottom_X/Y 留在来源投影系
      // （rowSource 为经纬度但井底超出 ±180/±90），回退按资源声明的来源 CRS 变换。
      QString bottomSource = rowSource;
      if ((rowSource.compare(QLatin1String("EPSG:4326"), Qt::CaseInsensitive) == 0 || row.geographic) &&
          (std::abs(row.bottomX) > 180.0 || std::abs(row.bottomY) > 90.0) &&
          !normSource.isEmpty() && normSource.compare(rowSource, Qt::CaseInsensitive) != 0) {
        bottomSource = normSource;
      }
      WellHeadRecord bottom;
      bottom.name = row.name;
      bottom.x = row.bottomX;
      bottom.y = row.bottomY;
      QVector<WellHeadRecord> bottoms{bottom};
      if (!projectWellCoordinates(&bottoms, bottomSource, normDest, &projectionError))
        return tableError(QStringLiteral("vdb_transform_failed"), projectionError, row.name);
      row.bottomX = bottoms.front().x;
      row.bottomY = bottoms.front().y;
    }
  }
  *out = wellHeadTable(converted);
  return paleo::VoidResult::ok(paleo::Unit{});
}

QByteArray stratigraphyTable(const QVector<StratigraphyRow> &rows) {
  // 格式只由 writeWellLayerTable 定；进来的井名、层名已由 stratigraphyRows 查过，按空白对齐不会串列。
  QVector<WellTopRecord> tops, bases;
  tops.reserve(rows.size());
  bases.reserve(rows.size());
  for (const StratigraphyRow &row : rows) {
    WellTopRecord top;
    top.wellName = row.well;
    top.topName = row.horizon;
    top.hasMd = true;
    top.md = row.topMd;
    top.hasTvd = row.hasTvd;
    top.tvd = row.tvd;
    top.hasTime = row.hasTime;
    top.timeMs = row.timeMs;
    tops << top;
    WellTopRecord base;
    base.wellName = row.well;
    base.topName = row.horizon;
    base.hasMd = true;
    base.md = row.bottomMd;
    bases << base;
  }
  return writeWellLayerTable(tops, bases);
}

QByteArray surveyTable(const QString &well, const QVector<SurveyStation> &stations) {
  const QString name = !stations.isEmpty() && !stations.first().wellName.isEmpty()
                           ? stations.first().wellName : well;
  QString out = wellLine(name);
  for (const SurveyStation &station : stations)
    out += formatNumber(station.md, kDepthDecimals) + QLatin1Char('\t') +
           formatNumber(station.incl, kAngleDecimals) + QLatin1Char('\t') +
           formatNumber(station.azim, kAngleDecimals) + QLatin1Char('\n');
  return out.toUtf8();
}

QByteArray timeDepthTable(const QString &well, const QVector<TimeDepthRow> &rows) {
  const QString null = missingToken();
  const QString name = !rows.isEmpty() && !rows.first().wellName.isEmpty() ? rows.first().wellName : well;
  QString out = wellLine(name);
  for (const TimeDepthRow &row : rows) {
    const QStringList cells = {
        formatNumber(row.twtMs, kTimeDecimals), formatNumber(row.tvdss, kDepthDecimals),
        row.hasTvd ? formatNumber(row.tvd, kDepthDecimals) : null,
        row.hasMd ? formatNumber(row.md, kDepthDecimals) : null};
    out += cells.join(QLatin1Char('\t')) + QLatin1Char('\n');
  }
  return out.toUtf8();
}

} // namespace paleo::io::vdbrecords
