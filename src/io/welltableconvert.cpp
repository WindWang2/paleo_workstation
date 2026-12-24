// 层：数据
// io 角色：解析
#include "welltableconvert.h"

#include "outsourceworkbook.h"
#include "wellfileparsers.h"
#include "welltabletypes.h"
#include "../domain/wellnumeric.h"

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QTextStream>
#include <QtGlobal>

#include <cmath>

namespace paleo::io {
namespace {
bool wellNumber(const QString &text, double *value)
{
  return paleo::wellnumeric::parse(text, value) == paleo::wellnumeric::NumberKind::Value;
}
int column(const QStringList &headers, const QStringList &aliases, const QString &explicitName = {},
           bool *ambiguous = nullptr)
{
  if (ambiguous) *ambiguous = false;
  if (!explicitName.isEmpty()) return headers.indexOf(explicitName);
  // 同一别名命中多列时不猜。别名仍按表中的顺序优先（井号先于井名）。
  for (const auto &alias : aliases)
  {
    int found = -1;
    int count = 0;
    for (int i = 0; i < headers.size(); ++i)
    {
      const QString header = headers[i].trimmed();
      const bool hit = header.compare(alias, Qt::CaseInsensitive) == 0 ||
                       (alias.size() > 1 && ::wellHeaderMatchesAlias(header, alias));
      if (!hit) continue;
      ++count;
      if (found < 0) found = i;
    }
    if (count > 1)
    {
      if (ambiguous) *ambiguous = true;
      return -1;
    }
    if (count == 1) return found;
  }
  return -1;
}
int coordinateColumn(const QStringList &headers, bool horizontal, const QString &explicitName,
                     bool *ambiguous = nullptr)
{
  if (ambiguous) *ambiguous = false;
  if (!explicitName.isEmpty()) return headers.indexOf(explicitName);
  // Survey X = northing, Y = easting; GIS x = easting, y = northing.
  // Explicit semantic labels take precedence over the leading X/Y letters.
  const QStringList semantic = horizontal
      ? QStringList{QStringLiteral("横坐标"), QStringLiteral("东坐标"), QStringLiteral("经度"), "EASTING", "LONGITUDE"}
      : QStringList{QStringLiteral("纵坐标"), QStringLiteral("北坐标"), QStringLiteral("纬度"), "NORTHING", "LATITUDE"};
  bool semanticAmbiguous = false;
  const int labelled = column(headers, semantic, {}, &semanticAmbiguous);
  if (semanticAmbiguous)
  {
    if (ambiguous) *ambiguous = true;
    return -1;
  }
  return labelled >= 0 ? labelled : column(headers, horizontal ? QStringList{"__geometry_x", "X"} : QStringList{"__geometry_y", "Y"}, {}, ambiguous);
}
QString inferredCrs(const QString &text)
{
  QRegularExpression epsg(QStringLiteral("EPSG\\s*[:=]?\\s*(\\d{4,6})"), QRegularExpression::CaseInsensitiveOption);
  auto match = epsg.match(text);
  if (match.hasMatch()) return QStringLiteral("EPSG:") + match.captured(1);
  QRegularExpression utm(QStringLiteral("UTM\\s*(?:ZONE\\s*)?(\\d{1,2})\\s*([NS])"), QRegularExpression::CaseInsensitiveOption);
  match = utm.match(text);
  if (match.hasMatch()) {
    const int zone = match.captured(1).toInt();
    if (zone >= 1 && zone <= 60)
      return QStringLiteral("EPSG:%1").arg((match.captured(2).compare("N", Qt::CaseInsensitive) == 0 ? 32600 : 32700) + zone);
  }
  return {};
}
}

void parseWellTableSheet(WellTable &out, const WorkbookSheet &sheet, const QVariantMap &m,
                         QVector<WellTopRecord> *basesOut)
{
  const auto &h = sheet.headers;
  bool nameAmbiguous = false, xAmbiguous = false, yAmbiguous = false;
  bool topAmbiguous = false, mdAmbiguous = false, tvdAmbiguous = false;
  bool mdBaseAmbiguous = false, tvdBaseAmbiguous = false;
  const int name = column(h, {QStringLiteral("井号"), QStringLiteral("井名"), "WELL", "WELLNAME", "NAME"}, m.value("well").toString(), &nameAmbiguous);
  const int x = coordinateColumn(h, true, m.value("x").toString(), &xAmbiguous);
  const int y = coordinateColumn(h, false, m.value("y").toString(), &yAmbiguous);
  const int kb = column(h, {"KB", QStringLiteral("补心海拔")}, m.value("kb").toString());
  const int td = column(h, {"TD", QStringLiteral("完钻井深"), QStringLiteral("总井深")}, m.value("td").toString());
  const int top = column(h, {QStringLiteral("层位"), QStringLiteral("层名"), "HORIZON", "TOP"}, {}, &topAmbiguous);
  const int md = column(h, {"MD", QStringLiteral("顶界测深"), QStringLiteral("顶界深度"), QStringLiteral("顶深")}, {}, &mdAmbiguous);
  const int tvd = column(h, {"TVD", QStringLiteral("顶界垂深"), QStringLiteral("顶垂深")}, {}, &tvdAmbiguous);
  // issue-796：底界列与顶界列在同一趟行解析里解出——此前分层表先整表解析
  // 一遍取 tops、再整表解析一遍取 bases（两次全表扫描 + 两次列匹配）。
  const int mdBase = basesOut ? column(h, {"BOTTOM_MD", "BASE_MD", QStringLiteral("底界测深"),
                                           QStringLiteral("底测深"), QStringLiteral("底界深度"),
                                           QStringLiteral("底深"), QStringLiteral("底界")}, {},
                                       &mdBaseAmbiguous) : -1;
  const int tvdBase = basesOut ? column(h, {"BOTTOM_TVD", "BASE_TVD", QStringLiteral("底界垂深"),
                                            QStringLiteral("底垂深")}, {},
                                        &tvdBaseAmbiguous) : -1;
  if (nameAmbiguous || xAmbiguous || yAmbiguous || topAmbiguous || mdAmbiguous ||
      tvdAmbiguous || mdBaseAmbiguous || tvdBaseAmbiguous)
  {
    out.error = QStringLiteral("井表有多列匹配同一井名、坐标或深度，无法确定用哪一列");
    out.report.issues.append(out.error);
    return;
  }
  const bool heads = name >= 0 && x >= 0 && y >= 0;
  const bool tops = top >= 0 && (md >= 0 || tvd >= 0);
  if (!heads && !tops) return;
  if (tops && name < 0 && QRegularExpression(QStringLiteral("^(Sheet\\d*|说明|总表|分层)$"), QRegularExpression::CaseInsensitiveOption).match(sheet.name).hasMatch()) return;
  // 层位+深度优先：分层表即使重复了井口坐标，也不能被当成井口把层丢掉。
  const QString type = tops ? QStringLiteral("well_stratification") : QStringLiteral("well_head");
  // 已判定分层后，后续纯井口页仍并入 heads——否则井口坐标被静默整表丢弃
  // （与 tableFromWorkbook 里 well_head 后遇分层仍保留层的 probe 逻辑对称）。
  // 只是不再把 type 翻回井口；映射/CRS 只由定型页登记，避免重新导入时
  // mapping 指向井口页而丢层。
  const bool definesTable = out.type.isEmpty() || out.type == type;
  if (!out.type.isEmpty() && out.type != type && !tops && out.type != QLatin1String("well_stratification"))
    return;
  if (out.type.isEmpty() || tops) out.type = type;
  if (heads) {
    if (definesTable) {
      out.columns = h;
      out.mapping = {{"sheet", sheet.name}, {"well", h.value(name)}, {"x", h.value(x)}, {"y", h.value(y)}, {"kb", h.value(kb)}, {"td", h.value(td)}};
      if (out.crs.isEmpty()) out.crs = inferredCrs(sheet.name + " " + h.value(x) + " " + h.value(y));
      if (out.crs.isEmpty() && (h.value(x).contains(QStringLiteral("经度")) || h.value(x).compare("LONGITUDE", Qt::CaseInsensitive) == 0)) out.crs = "EPSG:4326";
    }
  }
  for (int i = 0; i < sheet.rows.size(); ++i) {
    const QStringList &r = sheet.rows.at(i);
    const int line = sheet.rowNumbers.value(i, sheet.headerRowNumber + i + 1);
    if (r.join(QString()).trimmed().isEmpty()) continue;
    QString well = name >= 0 ? r.value(name).trimmed() : sheet.name.trimmed();
    double xVal = 0, yVal = 0, measuredDepth = 0, tvdVal = 0;
    const bool hasMd = md >= 0 && wellNumber(r.value(md), &measuredDepth);
    const bool hasTvd = tvd >= 0 && wellNumber(r.value(tvd), &tvdVal);
    const bool validHead = heads && !well.isEmpty() && wellNumber(r.value(x), &xVal) && wellNumber(r.value(y), &yVal);
    const bool validTop = tops && !well.isEmpty() && !r.value(top).trimmed().isEmpty() && (hasMd || hasTvd);
    if (!validHead && !validTop) {
      ++out.report.rejectedRows;
      out.report.issues << QStringLiteral("%1 第 %2 行：井名、坐标或层位深度无效，已跳过").arg(sheet.name).arg(line);
      continue;
    }
    if (validHead) {
      WellHeadRecord record;
      record.name = well; record.x = xVal; record.y = yVal;
      // Optional values remain unknown, never invent elevation/depth zero.
      record.kb = record.td = qQNaN();
      double optionalValue = 0;
      if (kb >= 0 && wellNumber(r.value(kb), &optionalValue)) record.kb = optionalValue;
      if (td >= 0 && wellNumber(r.value(td), &optionalValue)) record.td = optionalValue;
      out.heads << record;
      // 预览行上限只影响向导识别预览表的行数（异常大表防卡）；井数以
      // 确认页统计与导入结果为准，不受此限。
      if (out.preview.size() < 200) out.preview << QStringList{well, QString::number(xVal, 'g', 12), QString::number(yVal, 'g', 12)};
    }
    if (validTop) {
      WellTopRecord record;
      record.wellName = well; record.topName = r.value(top).trimmed();
      record.hasMd = hasMd; record.md = measuredDepth;
      record.hasTvd = hasTvd; record.tvd = tvdVal;
      out.tops << record;
    }
    // 底界记录（同一趟行解析产出）：层名与顶界同键，深度取底界列。
    if (basesOut && top >= 0 && !well.isEmpty() && !r.value(top).trimmed().isEmpty()) {
      double baseMd = 0, baseTvd = 0;
      const bool hasBaseMd = mdBase >= 0 && wellNumber(r.value(mdBase), &baseMd);
      const bool hasBaseTvd = tvdBase >= 0 && wellNumber(r.value(tvdBase), &baseTvd);
      if (hasBaseMd || hasBaseTvd) {
        WellTopRecord base;
        base.wellName = well; base.topName = r.value(top).trimmed();
        base.hasMd = hasBaseMd; base.md = baseMd;
        base.hasTvd = hasBaseTvd; base.tvd = baseTvd;
        *basesOut << base;
      }
    }
    ++out.report.acceptedRows;
  }
}

QVector<WellTopRecord> parseWellLayerIntervalsText(const QByteArray &bytes)
{
  const auto tops = parseWellTopsText(bytes);
  // issue-796：井名+层名 → 顶界记录的哈希索引（首条命中，与 find_if 一致）
  // ——逐行 find_if 是 O(行×顶界)，大表直接把分类/导入卡死。
  QHash<QString, const WellTopRecord *> topIndex;
  topIndex.reserve(tops.size());
  for (const auto &t : tops) {
    const QString key = t.wellName + QLatin1Char('\x1f') + t.topName;
    if (!topIndex.contains(key)) topIndex.insert(key, &t);
  }
  const auto numeric = [](const QJsonObject &row, const char *key, bool *has, double *value) {
    const QJsonValue v = row.value(QLatin1String(key));
    *has = v.isDouble() && std::isfinite(v.toDouble());
    if (*has) *value = v.toDouble();
  };
  QVector<WellTopRecord> out;
  for (const auto &line : bytes.split('\n')) {
    const QByteArray prefix("# PaleoLayerInterval: "); if (!line.startsWith(prefix)) continue;
    const auto row = QJsonDocument::fromJson(line.mid(prefix.size())).object();
    const auto found = topIndex.constFind(row.value("well").toString() + QLatin1Char('\x1f') + row.value("layer").toString());
    if (found == topIndex.constEnd()) continue;
    const WellTopRecord *current = found.value();
    bool topHasMd = false, topHasTvd = false;
    double topMd = 0, topTvd = 0;
    numeric(row, "topMd", &topHasMd, &topMd);
    numeric(row, "topTvd", &topHasTvd, &topTvd);
    if (current->hasMd != topHasMd || current->hasTvd != topHasTvd) continue;
    if ((current->hasMd && std::abs(current->md - topMd) >= .001) ||
        (current->hasTvd && std::abs(current->tvd - topTvd) >= .001)) continue;
    WellTopRecord base; base.wellName = current->wellName; base.topName = current->topName;
    numeric(row, "baseMd", &base.hasMd, &base.md);
    numeric(row, "baseTvd", &base.hasTvd, &base.tvd);
    if (base.hasMd || base.hasTvd) out << base;
  }
  return out;
}

QByteArray writeWellHeadTable(const QVector<WellHeadRecord> &heads)
{
  QByteArray out;
  {
    // QTextStream 析构才保证写缓冲落入 QByteArray；返回拷贝前必须先结束流作用域。
    QTextStream stream(&out);
    stream.setRealNumberPrecision(17);
    for (const auto &h : heads)
      stream << h.name << '\t' << h.x << '\t' << h.y << '\t'
             << (std::isfinite(h.kb) ? QString::number(h.kb, 'g', 17) : "-99999") << '\t'
             << (std::isfinite(h.td) ? QString::number(h.td, 'g', 17) : "-99999") << '\n';
  }
  return out;
}

QByteArray writeWellLayerTable(const QVector<WellTopRecord> &tops, const QVector<WellTopRecord> &bases)
{
  auto bytes = writeWellTopsText(tops);
  // issue-796：井名+层名 → 顶界记录哈希索引（首条命中，与 find_if 一致）
  // ——逐条 find_if 是 O(底界×顶界)，大表导入直接卡死。
  QHash<QString, const WellTopRecord *> topIndex;
  topIndex.reserve(tops.size());
  for (const auto &t : tops) {
    const QString key = t.wellName + QLatin1Char('\x1f') + t.topName;
    if (!topIndex.contains(key)) topIndex.insert(key, &t);
  }
  for (const auto &base : bases) {
    const auto found = topIndex.constFind(base.wellName + QLatin1Char('\x1f') + base.topName);
    if (found == topIndex.constEnd()) continue;
    const WellTopRecord *top = found.value();
    QJsonObject row{{"well", base.wellName}, {"layer", base.topName}};
    if (top->hasMd) row.insert("topMd", top->md);
    if (top->hasTvd) row.insert("topTvd", top->tvd);
    if (base.hasMd && (!top->hasMd || base.md > top->md)) row.insert("baseMd", base.md);
    if (base.hasTvd && (!top->hasTvd || base.tvd > top->tvd)) row.insert("baseTvd", base.tvd);
    bytes += "# PaleoLayerInterval: " + QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
  }
  return bytes;
}

QString wellSourceCrsHint(const QString &text) { return inferredCrs(text); }
}
