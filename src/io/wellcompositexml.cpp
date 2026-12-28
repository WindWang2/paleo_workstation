// 层：数据
// io 角色：解析
#include "boundedread.h" // PW-076
#include "wellcompositexml.h"
#include "outsourceworkbook.h"
#include "xmlstreamsafety.h" // P1-W3：井斜/时深收集器的 DTD/解析错误策略
#include <QFile>
#include <QBuffer>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QXmlStreamReader>
#include <cmath>
#include <limits>

namespace WellComposite
{

// Legacy standalone deviation reader budgets; comprehensive documents use the
// shared bounded streaming reader below.
constexpr int kMaxSpreadsheetColumns = 16384;
constexpr qint64 kMaxSheetCells = 4'000'000;
constexpr qint64 kMaxWorkbookXmlBytes = 512LL * 1024 * 1024;
// 单表装配块的数据行数（issue-800）：曲线与非曲线表同口径分块，块与块之间
// 只通过 outData 的解析结果累积，不再把整表字符串驻留在内存里。
constexpr int kSheetChunkRows = 4097;

static bool parseComprehensiveWellDevice(QIODevice *device, const QString &path, ComprehensiveWellData &outData, QString *errorMsg);

static void appendCurveChunk(QVector<CurveData> &target, const CurveData &source)
{
  for (auto &curve : target) {
    if (curve.name != source.name) continue;
    curve.depths += source.depths;
    curve.values += source.values;
    return;
  }
  target.append(source);
}

// 同一工作表内的重复表头名（如两列 GR）不能合并进同一条曲线：按出现次序加后缀。
static QString uniqueCurveName(const QVector<CurveData> &curves, const QString &base)
{
  QString name = base;
  for (int n = 2;; ++n) {
    bool taken = false;
    for (const CurveData &c : curves) if (c.name == name) { taken = true; break; }
    if (!taken) return name;
    name = base + QStringLiteral(" (%1)").arg(n);
  }
}
// 值列同款哨兵过滤：>-900 且有限。深度/TWT 列必须过同一道闸——-9999 深度
// 样本和 "nan"/"inf"（Qt toFloat/toDouble 对 nan/inf 置 ok=true）会静默进入
// 曲线数据污染深度轴，与同循环里值列滤 -900 的口径不对称。
static bool usableWellDepth(float v)
{
  return std::isfinite(v) && v > -900.0f;
}

static void updateCurveScales(QVector<CurveData> &curves, bool continuous)
{
  for (auto &curve : curves) {
    float minV = std::numeric_limits<float>::max(), maxV = std::numeric_limits<float>::lowest();
    for (float value : curve.values) if (std::isfinite(value) && value > -900.0f) {
      minV = std::min(minV, value); maxV = std::max(maxV, value);
    }
    if (minV > maxV) continue;
    curve.minScale = continuous ? std::floor(minV) : minV;
    curve.maxScale = continuous ? std::ceil(maxV) : maxV;
    if (std::abs(curve.maxScale - curve.minScale) < 1e-3f) curve.maxScale = curve.minScale + 10.0f;
  }
}

static QColor pickWellCurveColor(const QString &mnemonic, int index)
{
  const QString upper = mnemonic.toUpper();
  if (upper.contains(QStringLiteral("GR")))
    return QColor(QStringLiteral("#2E7D32")); // 绿色
  if (upper.contains(QStringLiteral("AC")) || upper.contains(QStringLiteral("DT")) || upper.contains(QStringLiteral("RACELM")))
    return QColor(QStringLiteral("#0288D1")); // 蓝色
  if (upper.contains(QStringLiteral("DEN")) || upper.contains(QStringLiteral("ZDEN")) || upper.contains(QStringLiteral("RHOB")))
    return QColor(QStringLiteral("#D32F2F")); // 红色
  if (upper.contains(QStringLiteral("CN")) || upper.contains(QStringLiteral("NPHI")))
    return QColor(QStringLiteral("#E65100")); // 橙色
  if (upper.contains(QStringLiteral("RT")) || upper.contains(QStringLiteral("RD")) || upper.contains(QStringLiteral("RPC")))
    return QColor(QStringLiteral("#7B1FA2")); // 紫色
  if (upper.contains(QStringLiteral("CAL")))
    return QColor(QStringLiteral("#455A64")); // 石板灰
  if (upper.contains(QStringLiteral("SP")))
    return QColor(QStringLiteral("#C2185B")); // 品红
  if (upper.contains(QStringLiteral("POR")))
    return QColor(QStringLiteral("#00897B")); // 蓝绿
  if (upper.contains(QStringLiteral("PERM")) || upper.contains(QStringLiteral("KAR")))
    return QColor(QStringLiteral("#FB8C00")); // 琥珀
  if (upper.contains(QStringLiteral("TOC")))
    return QColor(QStringLiteral("#5D4037")); // 棕褐

  static const QVector<QColor> fallbackColors = {
      QColor(QStringLiteral("#1B73D0")), QColor(QStringLiteral("#D96B27")),
      QColor(QStringLiteral("#0E8A6E")), QColor(QStringLiteral("#8E44AD")),
      QColor(QStringLiteral("#C0392B")), QColor(QStringLiteral("#16A085"))};
  return fallbackColors.at(index % fallbackColors.size());
}

static QString pickUnitForMnemonic(const QString &mnemonic)
{
  const QString upper = mnemonic.toUpper();
  if (upper.contains(QStringLiteral("GR"))) return QStringLiteral("API");
  if (upper.contains(QStringLiteral("AC")) || upper.contains(QStringLiteral("DT"))) return QStringLiteral("μs/ft");
  if (upper.contains(QStringLiteral("DEN")) || upper.contains(QStringLiteral("ZDEN"))) return QStringLiteral("g/cm³");
  if (upper.contains(QStringLiteral("CNCF")) || upper.contains(QStringLiteral("NPHI")) || upper.contains(QStringLiteral("POR"))) return QStringLiteral("%");
  if (upper.contains(QStringLiteral("RPC")) || upper.contains(QStringLiteral("RAC")) || upper.contains(QStringLiteral("RT")) || upper.contains(QStringLiteral("RD"))) return QStringLiteral("Ω·m");
  if (upper.contains(QStringLiteral("CAL"))) return QStringLiteral("in");
  if (upper.contains(QStringLiteral("KAR")) || upper.contains(QStringLiteral("PERM"))) return QStringLiteral("mD");
  return QString();
}

// 文本道三级相区间的一行（顶/底 + 名称）。
struct FaciesRow
{
  float top = 0.0f;
  float bot = 0.0f;
  QString name;
};

// 以最细一级区间为骨架，按中点包含向上补齐 相/亚相。三级行跨分块累积后
// 统一在这里归并——分块装配（见 kSheetChunkRows）时块边界上的微相行仍要
// 找得到别块里的沉积相行，逐块各自归并会静默丢层级。
static void appendFaciesIntervals(ComprehensiveWellData &outData,
                                  const QVector<FaciesRow> &majorRows,
                                  const QVector<FaciesRow> &subRows,
                                  const QVector<FaciesRow> &microRows)
{
  const QVector<FaciesRow> *base =
      !microRows.isEmpty() ? &microRows : (!subRows.isEmpty() ? &subRows : &majorRows);
  const int baseLevel = !microRows.isEmpty() ? 2 : (!subRows.isEmpty() ? 1 : 0);
  const auto containing = [](const QVector<FaciesRow> &cands, float mid) -> const FaciesRow * {
    const FaciesRow *best = nullptr;
    for (const auto &c : cands)
    {
      if (mid >= c.top && mid <= c.bot &&
          (!best || (c.bot - c.top) < (best->bot - best->top)))
        best = &c;
    }
    return best;
  };
  // 同一相名映射到稳定淡色；层级越深明度略降
  const auto faciesColor = [](const QString &name, int level) {
    if (name.isEmpty()) return QColor(QStringLiteral("#ECEFF1"));
    const int hue = static_cast<int>(qHash(name) % 360);
    return QColor::fromHsl(hue, 96, 218 - level * 10);
  };

  for (const auto &br : *base)
  {
    const float mid = (br.top + br.bot) * 0.5f;
    FaciesInterval fi;
    fi.topDepth = br.top;
    fi.bottomDepth = br.bot;
    if (baseLevel == 0) fi.majorFacies = br.name;
    if (baseLevel == 1) fi.subFacies = br.name;
    if (baseLevel == 2) fi.microFacies = br.name;
    if (fi.majorFacies.isEmpty())
      if (const FaciesRow *m = containing(majorRows, mid)) fi.majorFacies = m->name;
    if (fi.subFacies.isEmpty())
      if (const FaciesRow *m = containing(subRows, mid)) fi.subFacies = m->name;
    if (fi.microFacies.isEmpty())
      if (const FaciesRow *m = containing(microRows, mid)) fi.microFacies = m->name;
    fi.majorColor = faciesColor(fi.majorFacies, 0);
    fi.subColor = faciesColor(fi.subFacies, 1);
    fi.microColor = faciesColor(fi.microFacies, 2);
    outData.faciesIntervals.append(fi);
  }
}

bool parseComprehensiveWellXml(const QString &filePath, ComprehensiveWellData &outData, QString *errorMsg)
{
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly))
  {
    if (errorMsg) *errorMsg = QStringLiteral("无法打开文件: %1").arg(filePath);
    return false;
  }
  ComprehensiveWellData parsed;
  if (!parseComprehensiveWellDevice(&file, filePath, parsed, errorMsg)) return false;
  outData = std::move(parsed);
  return true;
}
bool parseComprehensiveWellXmlData(const QByteArray &content, ComprehensiveWellData &outData, QString *errorMsg)
{
  QBuffer buffer;
  buffer.setData(content);
  buffer.open(QIODevice::ReadOnly);
  ComprehensiveWellData parsed;
  if (!parseComprehensiveWellDevice(&buffer, QString(), parsed, errorMsg)) return false;
  outData = std::move(parsed);
  return true;
}
static bool parseComprehensiveWellDevice(QIODevice *device, const QString &path, ComprehensiveWellData &outData, QString *errorMsg)
{
  if (errorMsg) errorMsg->clear();
  QString currentSheetName;
  QVector<QStringList> sheetRows;
  sheetRows.reserve(512);
  // 文本道三级相区间跨分块累积（流式结束后统一归并，见 appendFaciesIntervals）。
  QVector<FaciesRow> faciesMajorRows, faciesSubRows, faciesMicroRows;

  // 解析并分流单个工作表
  const auto processSheet = [&](const QString &sheetName, const QVector<QStringList> &rows) {
    if (rows.isEmpty()) return;

    if (sheetName.startsWith(QStringLiteral("测井曲线")))
    {
      // 测井曲线表
      const QStringList &header = rows.first();
      int depthCol = 1;
      for (int c = 0; c < header.size(); ++c)
      {
        if (header.at(c).trimmed() == QStringLiteral("深度") || header.at(c).trimmed().toUpper() == QStringLiteral("DEPT") || header.at(c).trimmed().toUpper() == QStringLiteral("DEPTH"))
        {
          depthCol = c;
          break;
        }
      }

      QVector<CurveData> curves;
      for (int c = 0; c < header.size(); ++c)
      {
        if (c == 0 || c == depthCol || header.at(c).trimmed() == QStringLiteral("TVD") || header.at(c).trimmed() == QStringLiteral("TVDSS"))
          continue;

        CurveData cd;
        cd.name = uniqueCurveName(curves, header.at(c).trimmed());
        cd.unit = pickUnitForMnemonic(cd.name);
        cd.color = pickWellCurveColor(cd.name, curves.size());
        cd.mode = CurveDisplayMode::Continuous;
        curves.append(cd);
      }

      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() <= depthCol) continue;

        bool ok = false;
        const float d = row.at(depthCol).trimmed().toFloat(&ok);
        if (!ok || !usableWellDepth(d)) continue;

        if (outData.wellName.isEmpty() && !row.isEmpty() && !row.first().isEmpty())
          outData.wellName = row.first().trimmed();

        int cIdx = 0;
        for (int c = 0; c < header.size(); ++c)
        {
          if (c == 0 || c == depthCol || header.at(c).trimmed() == QStringLiteral("TVD") || header.at(c).trimmed() == QStringLiteral("TVDSS"))
            continue;

          float val = std::numeric_limits<float>::quiet_NaN();
          if (c < row.size())
          {
            const QString &cell = row.at(c).trimmed();
            if (!cell.isEmpty())
            {
              bool vok = false;
              const float v = cell.toFloat(&vok);
              if (vok && v > -900.0f)
                val = v;
            }
          }

          if (cIdx < curves.size())
          {
            curves[cIdx].depths.append(d);
            curves[cIdx].values.append(val);
          }
          ++cIdx;
        }
      }

      // 计算各曲线的 minScale / maxScale (过滤 -9999 等无效值)
      for (auto &cd : curves)
      {
        float minV = std::numeric_limits<float>::max();
        float maxV = std::numeric_limits<float>::lowest();
        for (float v : cd.values)
        {
          if (std::isfinite(v) && v > -900.0f)
          {
            if (v < minV) minV = v;
            if (v > maxV) maxV = v;
          }
        }
        if (minV <= maxV)
        {
          cd.minScale = std::floor(minV);
          cd.maxScale = std::ceil(maxV);
          if (std::abs(cd.maxScale - cd.minScale) < 1e-3f)
            cd.maxScale = cd.minScale + 10.0f;
        }
        appendCurveChunk(outData.continuousCurves, cd);
      }
    }
    else if (sheetName.startsWith(QStringLiteral("离散曲线")))
    {
      const QStringList &header = rows.first();
      int depthCol = 1;
      for (int c = 0; c < header.size(); ++c)
      {
        if (header.at(c).trimmed() == QStringLiteral("深度"))
        {
          depthCol = c;
          break;
        }
      }

      QVector<CurveData> curves;
      for (int c = 0; c < header.size(); ++c)
      {
        if (c == 0 || c == depthCol || header.at(c).trimmed() == QStringLiteral("TVD") || header.at(c).trimmed() == QStringLiteral("TVDSS"))
          continue;

        CurveData cd;
        cd.name = uniqueCurveName(curves, header.at(c).trimmed());
        cd.unit = pickUnitForMnemonic(cd.name);
        cd.color = pickWellCurveColor(cd.name, curves.size() + 4);
        cd.mode = CurveDisplayMode::Discrete;
        curves.append(cd);
      }

      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() <= depthCol) continue;
        bool ok = false;
        const float d = row.at(depthCol).trimmed().toFloat(&ok);
        if (!ok || !usableWellDepth(d)) continue;

        int cIdx = 0;
        for (int c = 0; c < header.size(); ++c)
        {
          if (c == 0 || c == depthCol || header.at(c).trimmed() == QStringLiteral("TVD") || header.at(c).trimmed() == QStringLiteral("TVDSS"))
            continue;

          float val = std::numeric_limits<float>::quiet_NaN();
          if (c < row.size())
          {
            const QString &cell = row.at(c).trimmed();
            if (!cell.isEmpty())
            {
              bool vok = false;
              float v = cell.toFloat(&vok);
              if (vok && v > -900.0f)
                val = v;
            }
          }
          if (cIdx < curves.size() && std::isfinite(val))
          {
            curves[cIdx].depths.append(d);
            curves[cIdx].values.append(val);
          }
          ++cIdx;
        }
      }

      for (auto &cd : curves)
      {
        if (cd.depths.isEmpty()) continue;
        float minV = std::numeric_limits<float>::max();
        float maxV = std::numeric_limits<float>::lowest();
        for (float v : cd.values)
        {
          if (std::isfinite(v) && v > -900.0f)
          {
            if (v < minV) minV = v;
            if (v > maxV) maxV = v;
          }
        }
        if (minV <= maxV)
        {
          cd.minScale = minV;
          cd.maxScale = maxV;
          if (std::abs(cd.maxScale - cd.minScale) < 1e-3f)
            cd.maxScale = cd.minScale + 10.0f;
        }
        appendCurveChunk(outData.discreteCurves, cd);
      }
    }
    else if (sheetName.contains(QStringLiteral("岩性道")))
    {
      // ['井号', '道名', '顶深', '顶TVD', '顶TVDSS', '底深', '底TVD', '底TVDSS', '岩性']
      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 9) continue;

        LithologyInterval li;
        li.topDepth = row.at(2).trimmed().toFloat();
        li.bottomDepth = row.at(5).trimmed().toFloat();
        li.lithoName = row.at(8).trimmed();
        if (outData.wellName.isEmpty() && !row.first().isEmpty())
          outData.wellName = row.first().trimmed();

        if (li.bottomDepth > li.topDepth && !li.lithoName.isEmpty())
          outData.lithologyIntervals.append(li);
      }
    }
    else if (sheetName.contains(QStringLiteral("地层单位道")))
    {
      // ['井号', '道名', '层号', '顶深', '顶TVD', '顶TVDSS', '底深', '底TVD', '底TVDSS', '相类型']
      static const QVector<QColor> formColors = {
          QColor(QStringLiteral("#FFF59D")), QColor(QStringLiteral("#FFE082")),
          QColor(QStringLiteral("#FFCC80")), QColor(QStringLiteral("#FFAB91")),
          QColor(QStringLiteral("#C5E1A5")), QColor(QStringLiteral("#80CBC4")),
          QColor(QStringLiteral("#90CAF9")), QColor(QStringLiteral("#B39DDB"))};

      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 7) continue;

        FormationInterval fi;
        fi.name = row.at(2).trimmed();
        fi.unitType = row.at(1).trimmed();
        fi.topDepth = row.at(3).trimmed().toFloat();
        fi.bottomDepth = row.at(6).trimmed().toFloat();
        fi.color = formColors.at(outData.formationIntervals.size() % formColors.size());
        if (outData.wellName.isEmpty() && !row.first().isEmpty())
          outData.wellName = row.first().trimmed();

        // 道名含「层序」的行是层序单元，不混入地层单位
        if (fi.bottomDepth > fi.topDepth && !fi.name.isEmpty())
        {
          if (fi.unitType.contains(QStringLiteral("层序")))
            outData.sequenceIntervals.append(fi);
          else
            outData.formationIntervals.append(fi);
        }
      }
    }
    else if (sheetName.contains(QStringLiteral("层序道")))
    {
      // 与砂层组道同列布局：['井号','道名','层号','顶深',…,'底深',…]
      static const QVector<QColor> seqColors = {
          QColor(QStringLiteral("#D1C4E9")), QColor(QStringLiteral("#B3E5FC")),
          QColor(QStringLiteral("#C8E6C9")), QColor(QStringLiteral("#FFE0B2"))};
      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 7) continue;
        FormationInterval fi;
        fi.name = row.at(2).trimmed();
        fi.unitType = row.at(1).trimmed();
        fi.topDepth = row.at(3).trimmed().toFloat();
        fi.bottomDepth = row.at(6).trimmed().toFloat();
        fi.color = seqColors.at(outData.sequenceIntervals.size() % seqColors.size());
        if (fi.bottomDepth > fi.topDepth && !fi.name.isEmpty())
          outData.sequenceIntervals.append(fi);
      }
    }
    else if (sheetName.contains(QStringLiteral("砂层组道")))
    {
      static const QVector<QColor> sandColors = {
          QColor(QStringLiteral("#FFE082")), QColor(QStringLiteral("#FFD54F")),
          QColor(QStringLiteral("#FFCA28")), QColor(QStringLiteral("#FFC107"))};

      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 7) continue;

        FormationInterval fi;
        fi.name = row.at(2).trimmed();
        fi.topDepth = row.at(3).trimmed().toFloat();
        fi.bottomDepth = row.at(6).trimmed().toFloat();
        fi.color = sandColors.at(outData.sandIntervals.size() % sandColors.size());

        if (fi.bottomDepth > fi.topDepth && !fi.name.isEmpty())
          outData.sandIntervals.append(fi);
      }
    }
    else if (sheetName.contains(QStringLiteral("文本道")))
    {
      // ['井号', '道名', '层号', '顶深', '顶TVD', '顶TVDSS', '底深', '底TVD', '底TVDSS', '文本']
      // 道名 = 沉积相/沉积亚相/沉积微相 的行是三级相区间，接入 faciesIntervals
      // （不再混入文本道）；其余行（取样结论等）保持原样。
      // 三级行累积到函数级状态，流式结束后统一归并（见 appendFaciesIntervals）。
      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 10) continue;

        const QString category = row.at(1).trimmed();
        const float top = row.at(3).trimmed().toFloat();
        const float bot = row.at(6).trimmed().toFloat();
        const QString text = row.at(9).trimmed();
        if (text.isEmpty()) continue;

        if (category == QStringLiteral("沉积相"))
        {
          if (bot > top) faciesMajorRows.append({top, bot, text});
          continue;
        }
        if (category == QStringLiteral("沉积亚相"))
        {
          if (bot > top) faciesSubRows.append({top, bot, text});
          continue;
        }
        if (category == QStringLiteral("沉积微相"))
        {
          if (bot > top) faciesMicroRows.append({top, bot, text});
          continue;
        }

        TextInterval ti;
        ti.category = category;
        ti.topDepth = top;
        ti.bottomDepth = bot;
        ti.text = text;
        outData.textIntervals.append(ti);
      }
    }
    else if (sheetName.contains(QStringLiteral("取心数据道")))
    {
      // ['井号', '道名', '顶深', '顶TVD', '顶TVDSS', '底深', '底TVD', '底TVDSS', '筒次', '心长']
      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 10) continue;

        CoreBarrel cb;
        cb.topDepth = row.at(2).trimmed().toFloat();
        cb.bottomDepth = row.at(5).trimmed().toFloat();
        cb.barrelNo = row.at(8).trimmed();
        cb.recoveredLength = row.at(9).trimmed().toFloat();
        cb.cutLength = qMax(0.1f, cb.bottomDepth - cb.topDepth);
        cb.recoveryRate = qBound(0.0f, (cb.recoveredLength / cb.cutLength) * 100.0f, 100.0f);

        if (cb.bottomDepth > cb.topDepth)
          outData.coreBarrels.append(cb);
      }
    }
    else if (sheetName.contains(QStringLiteral("符号道")))
    {
      // ['井号', '道名', '层号', '顶深', '顶TVD', '顶TVDSS', '底深', '底TVD', '底TVDSS', '符号']
      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 10) continue;

        SymbolItem si;
        si.topDepth = row.at(3).trimmed().toFloat();
        si.bottomDepth = row.at(6).trimmed().toFloat();
        si.label = row.at(9).trimmed();

        if (si.label.contains(QStringLiteral("正旋回"))) si.kind = SymbolKind::PositiveCycle;
        else if (si.label.contains(QStringLiteral("反旋回"))) si.kind = SymbolKind::NegativeCycle;
        else if (si.label.contains(QStringLiteral("射孔"))) si.kind = SymbolKind::Perforation;
        else if (si.label.contains(QStringLiteral("油水"))) si.kind = SymbolKind::OilWater;
        else if (si.label.contains(QStringLiteral("干层")) || si.label == QStringLiteral("干")) si.kind = SymbolKind::Dry;
        else if (si.label.contains(QStringLiteral("油"))) si.kind = SymbolKind::OilShow;
        else if (si.label.contains(QStringLiteral("气"))) si.kind = SymbolKind::GasShow;
        else if (si.label.contains(QStringLiteral("水"))) si.kind = SymbolKind::WaterShow;

        if (si.bottomDepth >= si.topDepth && !si.label.isEmpty())
          outData.symbolItems.append(si);
      }
    }
    else if (sheetName.contains(QStringLiteral("标准层道")))
    {
      // ['井号', '道名', '层名', '深度', 'TVD', 'TVDSS', '文本']
      for (int r = 1; r < rows.size(); ++r)
      {
        const QStringList &row = rows.at(r);
        if (row.size() < 7) continue;

        const double d = row.at(3).trimmed().toDouble();
        const QString txt = row.at(6).trimmed();
        if (d > 0.0 && !txt.isEmpty())
          outData.standardHorizons.append({d, txt});
        if (outData.wellName.isEmpty() && !row.first().isEmpty())
          outData.wellName = row.first().trimmed();
      }
    }
    else if (sheetName == QStringLiteral("坐标"))
    {
      for (const auto &row : rows)
      {
        if (row.size() >= 2)
        {
          if (row.at(0).trimmed().compare(QStringLiteral("X"), Qt::CaseInsensitive) == 0)
            outData.x = row.at(1).trimmed().toDouble();
          else if (row.at(0).trimmed().compare(QStringLiteral("Y"), Qt::CaseInsensitive) == 0)
            outData.y = row.at(1).trimmed().toDouble();
        }
      }
    }
  };

  const auto flushRows = [&]() {
    if (!sheetRows.isEmpty()) processSheet(currentSheetName, sheetRows);
    sheetRows.clear();
  };
  const auto workbook = paleo::io::streamSpreadsheetMlWorkbook(device, path,
      [&](const QString &sheet, const QStringList &headers, const QStringList &row, int, bool isHeader) {
        if (isHeader) {
          flushRows();
          currentSheetName = sheet;
        }
        sheetRows.append(row);
        // issue-800：所有工作表都按块装配（此前只有曲线表分块，其余表把
        // 整个工作表驻留在 sheetRows 里——病态宽/长表的字符串开销可达数
        // 百 MB）。每块自带表头（processSheet 一律跳过第 0 行）。
        if (sheetRows.size() >= kSheetChunkRows) {
          flushRows();
          sheetRows.append(headers);
        }
        return true;
      });
  // 行/单元格级坏数据走 issues（outsourceworkbook.h 诚实面：照常返回其余
  // 行）——此前任何非致命 issue 都把整份综合柱状图判失败，与底层契约冲突。
  // 文件级失败（!ok）才拒收。
  if (!workbook.ok) {
    if (errorMsg) *errorMsg = workbook.error + workbook.issues.join(QLatin1Char('\n'));
    return false;
  }
  flushRows();
  // 文本道三级相区间归并（跨分块累积的行统一解析）。
  appendFaciesIntervals(outData, faciesMajorRows, faciesSubRows, faciesMicroRows);
  updateCurveScales(outData.continuousCurves, true);
  updateCurveScales(outData.discreteCurves, false);

  // 计算综合柱状图的总深度跨度 (过滤掉无效/负值深度)
  double minD = std::numeric_limits<double>::max();
  double maxD = 0.0;

  auto updateSpan = [&](double d) {
    if (d >= 0.0 && d < 20000.0)
    {
      if (d < minD) minD = d;
      if (d > maxD) maxD = d;
    }
  };

  for (const auto &c : outData.continuousCurves)
  {
    if (!c.depths.isEmpty())
    {
      updateSpan(c.depths.first());
      updateSpan(c.depths.last());
    }
  }
  for (const auto &c : outData.discreteCurves)
  {
    if (!c.depths.isEmpty())
    {
      updateSpan(c.depths.first());
      updateSpan(c.depths.last());
    }
  }
  for (const auto &fi : outData.formationIntervals)
  {
    updateSpan(fi.topDepth);
    updateSpan(fi.bottomDepth);
  }
  for (const auto &li : outData.lithologyIntervals)
  {
    updateSpan(li.topDepth);
    updateSpan(li.bottomDepth);
  }
  for (const auto &si : outData.symbolItems)
  {
    updateSpan(si.topDepth);
    updateSpan(si.bottomDepth);
  }
  for (const auto &cb : outData.coreBarrels)
  {
    updateSpan(cb.topDepth);
    updateSpan(cb.bottomDepth);
  }

  if (minD <= maxD && minD != std::numeric_limits<double>::max())
  {
    outData.minDepth = minD;
    outData.maxDepth = maxD;
  }
  else
  {
    outData.minDepth = 0.0;
    outData.maxDepth = 3000.0;
  }

  if (outData.isEmpty())
  {
    // #477：无可识别工作表/无数据时如实报因——此前静默失败（errorMsg 未赋值）
    if (errorMsg && errorMsg->isEmpty())
      *errorMsg = QStringLiteral("SpreadsheetML 中没有可识别的工作表内容");
    return false;
  }
  return true;
}


// ============================================================================
// wave/wellcomposite-deep：D3.3 派生版本写回 + D3.11 审计表 + D6.1/D6.5 表解析
// ============================================================================
static QString xmlEscape(const QString &s)
{
  QString out = s;
  out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
  out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
  out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
  return out;
}

static void writeCell(QString &xml, int col, const QString &value)
{
  xml += QStringLiteral("<Cell><Data ss:Type=\"String\">%1</Data></Cell>")
             .arg(xmlEscape(value));
  Q_UNUSED(col);
}

static void writeCellF(QString &xml, double value)
{
  // #477：数值格必须 ss:Type="Number"（此前全 String——Excel 把深度当文本，
  // 无法参与数值运算/排序）；精度取 15 位有效数字（double 往返无损），
  // 不再固定 2 位小数截断深层深度。
  xml += QStringLiteral("<Cell><Data ss:Type=\"Number\">%1</Data></Cell>")
             .arg(QString::number(value, 'g', 15));
}

QByteArray writeComprehensiveWellXml(const ComprehensiveWellData &data, const QStringList &auditLines)
{
  QString xml;
  xml += QStringLiteral(
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<?mso-application progid=\"Excel.Sheet\"?>\n"
      "<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\" "
      "xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\">\n");

  // 坐标表
  xml += QStringLiteral("<Worksheet ss:Name=\"坐标\"><Table>\n<Row>");
  writeCell(xml, 0, QStringLiteral("X"));
  writeCellF(xml, data.x);
  xml += QStringLiteral("</Row>\n<Row>");
  writeCell(xml, 0, QStringLiteral("Y"));
  writeCellF(xml, data.y);
  xml += QStringLiteral("</Row>\n</Table></Worksheet>\n");

  // 地层单位道（组段分层）
  if (!data.formationIntervals.isEmpty())
  {
    xml += QStringLiteral("<Worksheet ss:Name=\"地层单位道\"><Table>\n");
    xml += QStringLiteral("<Row>");
    writeCell(xml, 0, QStringLiteral("井号"));
    writeCell(xml, 1, QStringLiteral("道名"));
    writeCell(xml, 2, QStringLiteral("层号"));
    writeCell(xml, 3, QStringLiteral("顶深"));
    writeCell(xml, 4, QStringLiteral("顶TVD"));
    writeCell(xml, 5, QStringLiteral("顶TVDSS"));
    writeCell(xml, 6, QStringLiteral("底深"));
    writeCell(xml, 7, QStringLiteral("底TVD"));
    writeCell(xml, 8, QStringLiteral("底TVDSS"));
    writeCell(xml, 9, QStringLiteral("相类型"));
    xml += QStringLiteral("</Row>\n");
    for (const auto &fi : data.formationIntervals)
    {
      xml += QStringLiteral("<Row>");
      writeCell(xml, 0, data.wellName);
      writeCell(xml, 1, fi.unitType.isEmpty() ? QStringLiteral("地层单位") : fi.unitType);
      writeCell(xml, 2, fi.name);
      writeCellF(xml, fi.topDepth);
      writeCell(xml, 3, QString());
      writeCell(xml, 4, QString());
      writeCellF(xml, fi.bottomDepth);
      writeCell(xml, 5, QString());
      writeCell(xml, 6, QString());
      writeCell(xml, 7, fi.code);
      xml += QStringLiteral("</Row>\n");
    }
    xml += QStringLiteral("</Table></Worksheet>\n");
  }

  // 岩性道
  if (!data.lithologyIntervals.isEmpty())
  {
    xml += QStringLiteral("<Worksheet ss:Name=\"岩性道\"><Table>\n");
    xml += QStringLiteral("<Row>");
    writeCell(xml, 0, QStringLiteral("井号"));
    writeCell(xml, 1, QStringLiteral("道名"));
    writeCell(xml, 2, QStringLiteral("顶深"));
    writeCell(xml, 3, QString());
    writeCell(xml, 4, QString());
    writeCell(xml, 5, QStringLiteral("底深"));
    writeCell(xml, 6, QString());
    writeCell(xml, 7, QString());
    writeCell(xml, 8, QStringLiteral("岩性"));
    xml += QStringLiteral("</Row>\n");
    for (const auto &li : data.lithologyIntervals)
    {
      xml += QStringLiteral("<Row>");
      writeCell(xml, 0, data.wellName);
      writeCell(xml, 1, QStringLiteral("岩性"));
      writeCellF(xml, li.topDepth);
      writeCell(xml, 3, QString());
      writeCell(xml, 4, QString());
      writeCellF(xml, li.bottomDepth);
      writeCell(xml, 6, QString());
      writeCell(xml, 7, QString());
      writeCell(xml, 8, li.lithoName);
      xml += QStringLiteral("</Row>\n");
    }
    xml += QStringLiteral("</Table></Worksheet>\n");
  }

  // 标准层道（标志层/TOPs——D3.1/D3.2 编辑的主要写回对象）
  if (!data.standardHorizons.isEmpty())
  {
    xml += QStringLiteral("<Worksheet ss:Name=\"标准层道\"><Table>\n");
    xml += QStringLiteral("<Row>");
    writeCell(xml, 0, QStringLiteral("井号"));
    writeCell(xml, 1, QStringLiteral("道名"));
    writeCell(xml, 2, QStringLiteral("层名"));
    writeCell(xml, 3, QStringLiteral("深度"));
    writeCell(xml, 4, QStringLiteral("TVD"));
    writeCell(xml, 5, QStringLiteral("TVDSS"));
    writeCell(xml, 6, QStringLiteral("文本"));
    xml += QStringLiteral("</Row>\n");
    for (const auto &m : data.standardHorizons)
    {
      xml += QStringLiteral("<Row>");
      writeCell(xml, 0, data.wellName);
      writeCell(xml, 1, QStringLiteral("标志层"));
      writeCell(xml, 2, m.second);
      writeCellF(xml, m.first);
      writeCell(xml, 4, QString());
      writeCell(xml, 5, QString());
      writeCell(xml, 6, m.second);
      xml += QStringLiteral("</Row>\n");
    }
    xml += QStringLiteral("</Table></Worksheet>\n");
  }

  // 文本道（含沉积相三级行，读回时可再分流）。道名逐行自带：读面按 row.at(1)
  // 分派 majorRows/subRows/microRows（见 parseComprehensiveWellXml 文本道分支），
  // 写死单一 category 会把相/亚相行全部读回成微相，区间数 ×3。
  const auto writeTextSheet = [&xml](const QString &sheetName, const auto &rows) {
    xml += QStringLiteral("<Worksheet ss:Name=\"%1\"><Table>\n").arg(sheetName);
    xml += QStringLiteral("<Row>");
    writeCell(xml, 0, QStringLiteral("井号"));
    writeCell(xml, 1, QStringLiteral("道名"));
    writeCell(xml, 2, QStringLiteral("层号"));
    writeCell(xml, 3, QStringLiteral("顶深"));
    writeCell(xml, 4, QString());
    writeCell(xml, 5, QString());
    writeCell(xml, 6, QStringLiteral("底深"));
    writeCell(xml, 7, QString());
    writeCell(xml, 8, QString());
    writeCell(xml, 9, QStringLiteral("文本"));
    xml += QStringLiteral("</Row>\n");
    for (const auto &r : rows)
    {
      xml += QStringLiteral("<Row>");
      writeCell(xml, 0, r.well);
      writeCell(xml, 1, r.category);
      writeCell(xml, 2, QString());
      writeCellF(xml, r.top);
      writeCell(xml, 4, QString());
      writeCell(xml, 5, QString());
      writeCellF(xml, r.bottom);
      writeCell(xml, 7, QString());
      writeCell(xml, 8, QString());
      writeCell(xml, 9, r.text);
      xml += QStringLiteral("</Row>\n");
    }
    xml += QStringLiteral("</Table></Worksheet>\n");
  };

  if (!data.textIntervals.isEmpty())
  {
    struct Row
    {
      QString well;
      QString category;
      double top = 0, bottom = 0;
      QString text;
    };
    QVector<Row> rows;
    for (const auto &ti : data.textIntervals)
      rows << Row{data.wellName,
                  ti.category.isEmpty() ? QStringLiteral("取样结论") : ti.category,
                  ti.topDepth, ti.bottomDepth, ti.text};
    writeTextSheet(QStringLiteral("文本道"), rows);
  }

  if (!data.faciesIntervals.isEmpty())
  {
    struct Row
    {
      QString well;
      QString category;
      double top = 0, bottom = 0;
      QString text;
    };
    QVector<Row> rows;
    for (const auto &fi : data.faciesIntervals)
    {
      // 三级行各带自己的 category：相/亚相/微相分别写「沉积相」「沉积亚相」
      // 「沉积微相」，读回才能按 tier 分流回去。
      if (!fi.majorFacies.isEmpty())
        rows << Row{data.wellName, QStringLiteral("沉积相"), fi.topDepth, fi.bottomDepth,
                    fi.majorFacies};
      if (!fi.subFacies.isEmpty())
        rows << Row{data.wellName, QStringLiteral("沉积亚相"), fi.topDepth, fi.bottomDepth,
                    fi.subFacies};
      if (!fi.microFacies.isEmpty())
        rows << Row{data.wellName, QStringLiteral("沉积微相"), fi.topDepth, fi.bottomDepth,
                    fi.microFacies};
    }
    writeTextSheet(QStringLiteral("文本道-相"), rows);
  }

  // D3.11 编辑审计工作表（manifest 风格操作历史）
  if (!auditLines.isEmpty())
  {
    xml += QStringLiteral("<Worksheet ss:Name=\"编辑审计\"><Table>\n");
    xml += QStringLiteral("<Row>");
    writeCell(xml, 0, QStringLiteral("时间"));
    writeCell(xml, 1, QStringLiteral("操作"));
    writeCell(xml, 2, QStringLiteral("细节"));
    xml += QStringLiteral("</Row>\n");
    for (const QString &line : auditLines)
    {
      const QStringList parts = line.split(QStringLiteral(" | "));
      xml += QStringLiteral("<Row>");
      writeCell(xml, 0, parts.value(0));
      writeCell(xml, 1, parts.value(1));
      writeCell(xml, 2, parts.value(2));
      xml += QStringLiteral("</Row>\n");
    }
    xml += QStringLiteral("</Table></Worksheet>\n");
  }

  xml += QStringLiteral("</Workbook>\n");
  return xml.toUtf8();
}
bool writeComprehensiveWellXmlFile(const ComprehensiveWellData &data, const QString &filePath,
                                   const QStringList &auditLines, QString *errorMsg)
{
  const QByteArray xml = writeComprehensiveWellXml(data, auditLines);
  // #588：QSaveFile 原子写 + 校验 write()——QFile+Truncate 直接覆写会在磁盘满/
  // IO 错时于目标路径留下截断 XML，同时返回 true 宣称成功。
  QSaveFile f(filePath);
  if (!f.open(QIODevice::WriteOnly))
  {
    if (errorMsg)
      *errorMsg = QStringLiteral("无法写入文件: %1").arg(filePath);
    return false;
  }
  if (f.write(xml) != xml.size() || !f.commit())
  {
    if (errorMsg)
      *errorMsg = QStringLiteral("写入不完整: %1").arg(filePath);
    return false;
  }
  return true;
}
// D6.1/D6.5：从 XML 抽取指定工作表的行（复用流式行收集器）
namespace {
bool collectSheetRows(const QString &filePath, const QString &sheetNamePrefix,
                      QVector<QStringList> &rowsOut, QString *errorMsg)
{
  // FA-002：.xml 直读大小闸（与 parseComprehensiveWellXml 同口径）。
  if (QFileInfo(filePath).size() > kMaxWorkbookXmlBytes)
  {
    if (errorMsg)
      *errorMsg = QStringLiteral("工作簿 XML 超大小上限（512MB）: %1").arg(filePath);
    return false;
  }
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly))
  {
    if (errorMsg)
      *errorMsg = QStringLiteral("无法打开文件: %1").arg(filePath);
    return false;
  }
  file.close();
  QByteArray xmlBytes;
  if (!paleo::io::readBoundedFile(filePath, paleo::io::kDefaultBoundedReadLimit, &xmlBytes, errorMsg))
    return false;
  QXmlStreamReader xml(xmlBytes);
  QString currentSheetName;
  QVector<QStringList> sheetRows;
  qint64 cellBudget = kMaxSheetCells; // FA-001：累计格数预算（列填充放大闸）
  bool found = false;
  while (!xml.atEnd())
  {
    const auto token = xml.readNext();
    // P1-W3（#1023）：井斜/时深入口与 SpreadsheetML 主循环同一 DTD 策略。
    if (paleo::io::xmlsafe::rejectDtdToken(token, filePath, errorMsg))
      return false;
    if (xml.isStartElement())
    {
      const QString tag = xml.name().toString();
      if (tag == QLatin1String("Worksheet"))
      {
        currentSheetName.clear();
        for (const auto &attr : xml.attributes())
          if (attr.name() == QLatin1String("Name"))
            currentSheetName = attr.value().toString();
        sheetRows.clear();
      }
      else if (tag == QLatin1String("Row") && currentSheetName.startsWith(sheetNamePrefix))
      {
        QStringList rowCells;
        int colIndex = 0;
        while (!(xml.isEndElement() && xml.name() == QLatin1String("Row")) && !xml.atEnd())
        {
          xml.readNext();
          if (xml.isStartElement() && xml.name() == QLatin1String("Cell"))
          {
            bool skipCell = false;
            for (const auto &attr : xml.attributes())
            {
              if (attr.name() == QLatin1String("Index"))
              {
                const int explicitIndex = attr.value().toInt() - 1;
                if (explicitIndex < 0 || explicitIndex >= kMaxSpreadsheetColumns)
                {
                  skipCell = true; // 畸形列号：跳过该格，不补空列到越界位置
                  continue;
                }
                while (colIndex < explicitIndex)
                {
                  rowCells.append(QString());
                  ++colIndex;
                }
              }
            }
            QString cellText;
            while (!(xml.isEndElement() && xml.name() == QLatin1String("Cell")) && !xml.atEnd())
            {
              xml.readNext();
              if (xml.isStartElement() && xml.name() == QLatin1String("Data"))
                cellText = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            }
            if (colIndex >= kMaxSpreadsheetColumns) skipCell = true;
            if (!skipCell && rowCells.size() >= cellBudget)
            {
              if (errorMsg) *errorMsg = QStringLiteral("工作表「%1」累计单元格超预算（%2）——文件疑似畸形，整簿拒收").arg(currentSheetName).arg(kMaxSheetCells);
              return false;
            }
            if (!skipCell) { rowCells.append(cellText); ++colIndex; }
          }
        }
        cellBudget -= rowCells.size();
        if (cellBudget < 0)
        {
          if (errorMsg) *errorMsg = QStringLiteral("工作表「%1」累计单元格超预算（%2）——文件疑似畸形，整簿拒收").arg(currentSheetName).arg(kMaxSheetCells);
          return false;
        }
        sheetRows.append(rowCells);
      }
    }
    else if (xml.isEndElement() && xml.name() == QLatin1String("Worksheet"))
    {
      if (currentSheetName.startsWith(sheetNamePrefix))
      {
        rowsOut = sheetRows;
        found = true;
      }
      sheetRows.clear();
    }
  }
  // P1-W4：解析错误此前被吞——坏 XML 中途截断时，已收到的部分行会以
  // found=true 的完整结果交回（井斜/时深表静默缺尾部数据）。
  if (xml.hasError())
  {
    if (errorMsg)
      *errorMsg = paleo::io::xmlsafe::parseErrorMessage(xml, filePath);
    rowsOut.clear();
    return false;
  }
  return found;
}
} // namespace
bool parseDeviationSurvey(const QString &filePath, QVector<XmlDeviationStation> &out, QString *errorMsg)
{
  out.clear();
  QVector<QStringList> rows;
  if (!collectSheetRows(filePath, QStringLiteral("井斜"), rows, errorMsg))
    return false;
  // 列：测深/MD | 井斜角 | 方位角（表头行自动跳过）
  for (const auto &row : rows)
  {
    if (row.size() < 3)
      continue;
    bool ok1 = false, ok2 = false, ok3 = false;
    const double md = row.at(0).trimmed().toDouble(&ok1);
    const double inc = row.at(1).trimmed().toDouble(&ok2);
    const double azi = row.at(2).trimmed().toDouble(&ok3);
    if (!ok1 || !ok2 || !ok3)
      continue; // 表头/坏行
    if (md < 0.0)
      continue;
    out.append({md, inc, azi});
  }
  return !out.isEmpty();
}
bool parseTimeDepthTable(const QString &filePath, QVector<XmlTimeDepthPair> &out, QString *errorMsg)
{
  out.clear();
  QVector<QStringList> rows;
  if (!collectSheetRows(filePath, QStringLiteral("时深"), rows, errorMsg))
    return false;
  for (const auto &row : rows)
  {
    if (row.size() < 2)
      continue;
    bool ok1 = false, ok2 = false;
    const double tvd = row.at(0).trimmed().toDouble(&ok1);
    const double twt = row.at(1).trimmed().toDouble(&ok2);
    // 深度与 TWT 两列都过哨兵闸：-9999 与 "nan"/"inf"（Qt toDouble 对
    // nan/inf 置 ok=true）会静默进时深表，与曲线值列滤 -900 同口径。
    if (!ok1 || !ok2 || !std::isfinite(tvd) || !std::isfinite(twt) || tvd < 0.0 ||
        !(twt > -900.0))
      continue;
    out.append({tvd, twt});
  }
  return !out.isEmpty();
}
} // namespace WellComposite
