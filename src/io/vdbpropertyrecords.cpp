// 层：数据
// io 角色：解析
#include "vdbpropertyrecords.h"

#include "../domain/wellnumeric.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>
#include <QSet>

#include <cmath>

namespace paleo::io::vdbprops {
namespace {

constexpr qint64 kMaxPropertyTableJsonBytes = 256LL * 1024 * 1024; // JSON 整读上限，防 OOM

QString jsonValueToText(const QJsonValue &val) {
  if (val.isNull() || val.isUndefined()) return {};
  if (val.isString()) return val.toString();
  if (val.isBool()) return val.toBool() ? QStringLiteral("true") : QStringLiteral("false");
  if (val.isDouble()) {
    const double d = val.toDouble();
    if (!std::isfinite(d)) return {};
    if (std::floor(d) == d && std::abs(d) < 1e15)
      return QString::number(static_cast<qint64>(std::llround(d)));
    return QString::number(d, 'g', 15);
  }
  return QString::fromUtf8(QJsonDocument(val.isObject() ? QJsonDocument(val.toObject()).object()
                                                        : QJsonObject{{QStringLiteral("v"), val}})
                               .toJson(QJsonDocument::Compact));
}

int findFirstColumn(const QStringList &cols, const QStringList &candidates) {
  for (const QString &cand : candidates) {
    for (int i = 0; i < cols.size(); ++i) {
      if (cols.at(i).compare(cand, Qt::CaseInsensitive) == 0) return i;
    }
  }
  for (const QString &cand : candidates) {
    for (int i = 0; i < cols.size(); ++i) {
      if (cols.at(i).contains(cand, Qt::CaseInsensitive)) return i;
    }
  }
  return -1;
}

bool readDoubleStrict(const QJsonValue &v, double *out) {
  double d = 0.0;
  if (v.isDouble()) d = v.toDouble();
  else if (v.isString()) {
    bool ok = false;
    d = v.toString().trimmed().toDouble(&ok);
    if (!ok) return false;
  } else return false;
  if (!std::isfinite(d) || paleo::wellnumeric::isNull(d)) return false;
  if (out) *out = d;
  return true;
}

struct SchemaSpec {
  const char *code;
  const char *title;
  bool official;
  bool requiresInterval; // Top_MD + Bottom_MD
  bool requiresMd;       // MD or Sample_Depth
};

constexpr SchemaSpec kSpecs[] = {
    {"VDB_6", "井壁取心", true, false, true},
    {"VDB_7", "取心信息", true, true, false},
    {"VDB_8", "测井解释", true, true, false},
    {"VDB_10", "录井解释", true, true, false},
    {"VDB_11", "岩心物性分析", true, false, true},
    {"VDB_15", "岩性剖面", true, true, false},
    {"VDB_17", "单井相", true, true, false},
    {"VDB_18", "岩屑录井", true, true, false},
    {"VDB_2034", "压汞毛管压力实验", true, false, true},
    {"VDB_2205", "岩性", false, false, false},
    {"VDB_2206", "油水解释", false, false, false},
    {"VDB_2216", "原油性质", false, false, false},
};

const SchemaSpec *findSpec(const QString &code) {
  for (const auto &s : kSpecs) {
    if (code == QLatin1String(s.code)) return &s;
  }
  return nullptr;
}

QJsonValue textToJsonValue(const QString &text, const QString &col) {
  const QString trimmed = text.trimmed();
  if (trimmed.isEmpty()) return QJsonValue::Null;
  const bool forceText = col.compare(QLatin1String("Well_Name"), Qt::CaseInsensitive) == 0 ||
                         col.compare(QLatin1String("Wellbore_Name"), Qt::CaseInsensitive) == 0 ||
                         col.compare(QLatin1String("Sample_No"), Qt::CaseInsensitive) == 0 ||
                         col.compare(QLatin1String("Code"), Qt::CaseInsensitive) == 0 ||
                         col.compare(QLatin1String("Lith_Code"), Qt::CaseInsensitive) == 0 ||
                         col.compare(QLatin1String("Color_Code"), Qt::CaseInsensitive) == 0 ||
                         col.compare(QLatin1String("Facies_Code"), Qt::CaseInsensitive) == 0;
  if (!forceText) {
    bool ok = false;
    const double d = trimmed.toDouble(&ok);
    if (ok && std::isfinite(d)) return d;
    if (trimmed == QLatin1String("true")) return true;
    if (trimmed == QLatin1String("false")) return false;
  }
  return text;
}

} // namespace

bool isVdbWellPropertyCode(const QString &typeCode) {
  return findSpec(typeCode) != nullptr;
}

bool isOfficialSchemaPropertyCode(const QString &typeCode) {
  const auto *spec = findSpec(typeCode);
  return spec && spec->official;
}

QString propertyDatasetTitle(const QString &typeCode) {
  const auto *spec = findSpec(typeCode);
  return spec ? QString::fromUtf8(spec->title) : QString();
}

paleo::Result<PropertyTable> parsePropertyTableJson(const QString &typeCode, const QByteArray &jsonBytes) {
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
  if (pe.error != QJsonParseError::NoError) {
    return paleo::Result<PropertyTable>::error(
        QStringLiteral("vdbprops.parse_error"),
        QStringLiteral("JSON 解析失败：%1").arg(pe.errorString()));
  }
  QJsonArray arr;
  QString effectiveCode = typeCode;
  if (doc.isArray()) {
    arr = doc.array();
  } else if (doc.isObject()) {
    const QJsonObject root = doc.object();
    if (effectiveCode.isEmpty()) effectiveCode = root.value(QLatin1String("typeCode")).toString();
    const QJsonValue recs = root.value(QLatin1String("records"));
    if (recs.isArray()) arr = recs.toArray();
  }
  if (arr.isEmpty()) {
    return paleo::Result<PropertyTable>::error(
        QStringLiteral("vdbprops.empty"),
        QStringLiteral("属性表记录为空（要求非空 JSON 对象数组）"));
  }

  const auto *spec = findSpec(effectiveCode);
  PropertyTable tbl;
  tbl.typeCode = effectiveCode;
  tbl.title = spec ? QString::fromUtf8(spec->title) : effectiveCode;
  tbl.schemaSource = (spec && spec->official) ? QStringLiteral("A01/A02")
                                              : QStringLiteral("GeoScope V2.8 通用结构");

  QSet<QString> seenCols;
  for (int i = 0; i < arr.size(); ++i) {
    if (!arr[i].isObject()) {
      return paleo::Result<PropertyTable>::error(
          QStringLiteral("vdbprops.invalid_row"),
          QStringLiteral("第 %1 条记录不是 JSON 对象").arg(i + 1));
    }
    const QJsonObject obj = arr[i].toObject();
    if (spec && spec->official) {
      const QString well = obj.value(QLatin1String("Well_Name")).toString().trimmed();
      if (well.isEmpty()) {
        return paleo::Result<PropertyTable>::error(
            QStringLiteral("vdbprops.missing_well"),
            QStringLiteral("第 %1 条记录缺少 Well_Name").arg(i + 1));
      }
      if (spec->requiresInterval) {
        double top = 0.0, bot = 0.0;
        if (!readDoubleStrict(obj.value(QLatin1String("Top_MD")), &top) ||
            !readDoubleStrict(obj.value(QLatin1String("Bottom_MD")), &bot)) {
          return paleo::Result<PropertyTable>::error(
              QStringLiteral("vdbprops.missing_interval"),
              QStringLiteral("第 %1 条记录缺少合法的 Top_MD / Bottom_MD 深度区间").arg(i + 1));
        }
        if (bot < top) {
          return paleo::Result<PropertyTable>::error(
              QStringLiteral("vdbprops.bad_interval"),
              QStringLiteral("第 %1 条记录 Bottom_MD (%2) 小于 Top_MD (%3)").arg(i + 1).arg(bot).arg(top));
        }
      }
      if (spec->requiresMd) {
        double md = 0.0;
        const bool okMd = readDoubleStrict(obj.value(QLatin1String("MD")), &md) ||
                          readDoubleStrict(obj.value(QLatin1String("Sample_Depth")), &md);
        if (!okMd) {
          return paleo::Result<PropertyTable>::error(
              QStringLiteral("vdbprops.missing_depth"),
              QStringLiteral("第 %1 条记录缺少合法的深度（MD / Sample_Depth）").arg(i + 1));
        }
      }
    }
    for (auto it = obj.begin(); it != obj.end(); ++it) {
      if (!seenCols.contains(it.key())) {
        seenCols.insert(it.key());
        tbl.columns.append(it.key());
      }
    }
  }

  tbl.rows.reserve(arr.size());
  for (const auto &v : arr) {
    const QJsonObject obj = v.toObject();
    QStringList row;
    row.reserve(tbl.columns.size());
    for (const QString &col : tbl.columns) row.append(jsonValueToText(obj.value(col)));
    tbl.rows.append(std::move(row));
  }

  tbl.wellCol = findFirstColumn(tbl.columns, {QStringLiteral("Well_Name"), QStringLiteral("Well"), QStringLiteral("井名"), QStringLiteral("井号")});
  tbl.categoryCol = findFirstColumn(tbl.columns, {QStringLiteral("Lithology"), QStringLiteral("Conclusion"),
                                                  QStringLiteral("Facies_Name"), QStringLiteral("Oil_bearing"),
                                                  QStringLiteral("Oil-bearing"), QStringLiteral("岩性"),
                                                  QStringLiteral("解释结论"), QStringLiteral("结论"), QStringLiteral("类别")});
  tbl.topDepthCol = findFirstColumn(tbl.columns, {QStringLiteral("Top_MD"), QStringLiteral("Sample_Depth"),
                                                  QStringLiteral("MD"), QStringLiteral("顶深")});
  tbl.bottomDepthCol = findFirstColumn(tbl.columns, {QStringLiteral("Bottom_MD"), QStringLiteral("底深")});

  if (tbl.wellCol >= 0) {
    for (const auto &row : tbl.rows) {
      if (!row.at(tbl.wellCol).trimmed().isEmpty()) {
        tbl.wellName = row.at(tbl.wellCol).trimmed();
        break;
      }
    }
  }
  return paleo::Result<PropertyTable>::ok(std::move(tbl));
}

paleo::Result<QByteArray> encodePropertyTableJson(const PropertyTable &table) {
  if (table.columns.isEmpty() || table.rows.isEmpty()) {
    return paleo::Result<QByteArray>::error(QStringLiteral("vdbprops.empty"), QStringLiteral("无可导出的属性表记录"));
  }
  QJsonArray out;
  for (const auto &row : table.rows) {
    QJsonObject obj;
    const int n = qMin(table.columns.size(), row.size());
    for (int c = 0; c < n; ++c) {
      const QJsonValue val = textToJsonValue(row.at(c), table.columns.at(c));
      if (!val.isNull()) obj.insert(table.columns.at(c), val);
    }
    out.append(obj);
  }
  return paleo::Result<QByteArray>::ok(QJsonDocument(out).toJson(QJsonDocument::Compact) + '\n');
}

paleo::Result<PropertyTable> readPropertyTableFile(const QString &path, const QString &fallbackTypeCode) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return paleo::Result<PropertyTable>::error(QStringLiteral("vdbprops.io"), f.errorString());
  }
  if (f.size() > kMaxPropertyTableJsonBytes) {
    return paleo::Result<PropertyTable>::error(QStringLiteral("vdbprops.too_large"),
                                               QStringLiteral("属性表文件过大"));
  }
  return parsePropertyTableJson(fallbackTypeCode, f.readAll());
}

paleo::VoidResult writePropertyTableFile(const PropertyTable &table, const QString &path) {
  const auto encoded = encodePropertyTableJson(table);
  if (!encoded) return paleo::VoidResult::error(encoded.code(), encoded.message(), encoded.context());
  QSaveFile f(path);
  f.setDirectWriteFallback(false);
  if (!f.open(QIODevice::WriteOnly) || f.write(encoded.value()) != encoded.value().size() || !f.commit()) {
    return paleo::VoidResult::error(QStringLiteral("vdbprops.write"), f.errorString());
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::io::vdbprops
