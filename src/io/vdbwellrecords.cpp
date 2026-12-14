// 层：数据
#include "vdbwellrecords.h"

#include "../domain/wellnumeric.h"
#include "welltable.h"
#include "welltableconvert.h"

#include <QHash>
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
  if (!value || value->kind != VdbWireValue::Kind::Number || !std::isfinite(value->number)) return false;
  if (out) *out = value->number;
  return true;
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

bool wellHeadRows(const QVector<VdbWireRecord> &records, QVector<WellHeadRow> *rows, QStringList *rejected) {
  if (!rows) return false;
  reset(rows, rejected);
  const auto coordinate = [](const VdbWireRecord &record, const char *wireCode, double *out) {
    return recordNumber(record, QString::fromLatin1(wireCode), out) && !readsAsNull(*out, kCoordinateDecimals);
  };
  for (int i = 0; i < records.size(); ++i) {
    const VdbWireRecord &record = records.at(i);
    WellHeadRow row;
    row.name = recordText(record, QLatin1String("Well_Name"));
    // 坐标成对取：X/Y 是项目坐标，Longitude/Latitude 是经纬度，不能各取一半凑成一个点。
    const bool projected = coordinate(record, "X", &row.x) && coordinate(record, "Y", &row.y);
    double longitude = 0, latitude = 0;
    const bool geographic = coordinate(record, "Longitude", &longitude) &&
                            coordinate(record, "Latitude", &latitude);
    QString reason;
    if (row.name.isEmpty()) reason = QStringLiteral("缺 Well_Name");
    else if (!projected && !geographic) reason = QStringLiteral("缺可用的 X/Y 或 Longitude/Latitude");
    else reason = wellNameProblem(row.name, false, true);
    if (!reason.isEmpty()) {
      reject(rejected, i + 1, reason);
      continue;
    }
    row.wellType = recordText(record, QLatin1String("Well_type"));
    const QString typeProblem = row.wellType.isEmpty() ? QString() : nameProblem(row.wellType, false, true, false);
    if (!typeProblem.isEmpty()) {
      reject(rejected, i + 1, QStringLiteral("Well_type ") + typeProblem);
      continue;
    }
    row.hasWellType = !row.wellType.isEmpty();
    if (!projected) { row.x = longitude; row.y = latitude; }
    row.geographic = !projected;
    row.coordinateSystem = recordText(record, QLatin1String("Horizontal_coordinate_system"));
    row.hasKb = optionalNumber(record, "KB", &row.kb, kDepthDecimals);
    row.hasTd = optionalNumber(record, "Drilled_MD", &row.td, kDepthDecimals);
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
    *stations << station;
  }
  return !stations->isEmpty();
}

bool timeDepthRows(const QVector<VdbWireRecord> &records, QVector<TimeDepthRow> *rows, QStringList *rejected) {
  if (!rows) return false;
  reset(rows, rejected);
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
    row.hasTvd = optionalNumber(record, "TVD", &row.tvd, kDepthDecimals);
    row.hasMd = optionalNumber(record, "MD", &row.md, kDepthDecimals);
    *rows << row;
  }
  return !rows->isEmpty();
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

bool wellHeadTable(const QVector<WellHeadRow> &rows, const QString &source, const QString &destination,
                   QByteArray *out, QString *error) {
  if (error) error->clear();
  if (!out) {
    if (error) *error = QStringLiteral("缺少井位表输出");
    return false;
  }
  // 没选目标坐标系（“沿用来源”）才保持原重载的逐字节输出；选了就逐行换算，来源依次取：行自己的
  // 声明 → 经纬度行按 EPSG:4326 → 资源行给的坐标系（设计 §6.4）。三处都没有时明确失败：悄悄按原
  // 坐标放行，传输记录里写的却是工程坐标系。
  if (destination.isEmpty()) {
    *out = wellHeadTable(rows);
    return true;
  }
  QVector<WellHeadRow> converted = rows;
  for (int i = 0; i < converted.size(); ++i) {
    WellHeadRow &row = converted[i];
    QString rowSource = row.coordinateSystem;
    if (rowSource.isEmpty() && row.geographic) rowSource = QStringLiteral("EPSG:4326");
    if (rowSource.isEmpty()) rowSource = source;
    if (rowSource.isEmpty()) {
      if (error)
        *error = QStringLiteral("井 %1 没有声明坐标系，无法换算到工程坐标系；可以改选“沿用来源”")
                     .arg(row.name);
      return false;
    }
    WellHeadRecord head;
    head.name = row.name;
    head.x = row.x;
    head.y = row.y;
    QString projectionError;
    QVector<WellHeadRecord> heads{head};
    if (!projectWellCoordinates(&heads, rowSource, destination, &projectionError)) {
      if (error) *error = projectionError;
      return false;
    }
    row.x = heads.front().x;
    row.y = heads.front().y;
    if (row.hasBottom) {
      // 井底坐标与井口必须一起进入工程网格；helper 只处理 x/y，因此单独变换这一对。
      WellHeadRecord bottom;
      bottom.name = row.name;
      bottom.x = row.bottomX;
      bottom.y = row.bottomY;
      QVector<WellHeadRecord> bottoms{bottom};
      if (!projectWellCoordinates(&bottoms, rowSource, destination, &projectionError)) {
        if (error) *error = projectionError;
        return false;
      }
      row.bottomX = bottoms.front().x;
      row.bottomY = bottoms.front().y;
    }
  }
  *out = wellHeadTable(converted);
  return true;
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
  QString out = wellLine(well);
  for (const SurveyStation &station : stations)
    out += formatNumber(station.md, kDepthDecimals) + QLatin1Char('\t') +
           formatNumber(station.incl, kAngleDecimals) + QLatin1Char('\t') +
           formatNumber(station.azim, kAngleDecimals) + QLatin1Char('\n');
  return out.toUtf8();
}

QByteArray timeDepthTable(const QString &well, const QVector<TimeDepthRow> &rows) {
  const QString null = missingToken();
  QString out = wellLine(well);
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
