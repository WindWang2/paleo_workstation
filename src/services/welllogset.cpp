// 层：数据
#include "welllogset.h"

#include <QDebug>

#include "catalog/datacatalog.h"
#include "domain/timedeptool.h"     // 方向44：TIME 基准逆插值
#include "io/projectwelllogread.h"     // 方向44：LAS/DLIS/LIS 统一分派（无感格式差异）

#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QHash>
#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QDateTime>

#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#pragma push_macro("small")
#include <qt_windows.h>
#pragma pop_macro("small")
#elif defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

// 已决 well_log 的只读并集。目录优先使用受管版本元数据，缺失时由
// ProjectWellLogRead 读取格式表头；旧 XML/文本回退可能读取数据体，但不写 catalog。
// readCurveTvd 显式读取采样，并通过轨迹逐点 MD→TVD。
// wellLogFiles 与 wellCurveIndex 各扫一次，告警来自同一套判定。

namespace
{
  struct ChangeStamp
  {
    qint64 value = 0, fraction = 0;
    bool valid = false;
    bool operator==(const ChangeStamp &) const = default;
  };
  ChangeStamp sourceChangeStamp(const QFileInfo &info)
  {
#ifdef Q_OS_WIN
    // QFileInfo's Windows change time aliases mtime in Qt 6.11. Use the
    // filesystem's actual 100 ns ChangeTime so restoring mtime cannot hide edits.
    const auto path = QDir::toNativeSeparators(info.absoluteFilePath());
    const HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    FILE_BASIC_INFO basic{};
    const bool ok = GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic));
    CloseHandle(file);
    return ok && basic.ChangeTime.QuadPart > 0 ? ChangeStamp{basic.ChangeTime.QuadPart, 0, true} : ChangeStamp{};
#elif defined(Q_OS_UNIX)
    struct stat value;
    const auto path = QFile::encodeName(info.absoluteFilePath());
    if (::stat(path.constData(), &value) != 0) return {};
#ifdef Q_OS_DARWIN
    return {value.st_ctimespec.tv_sec, value.st_ctimespec.tv_nsec, true};
#else
    return {value.st_ctim.tv_sec, value.st_ctim.tv_nsec, true};
#endif
#else
    const auto changed = info.metadataChangeTime();
    return changed.isValid() ? ChangeStamp{changed.toMSecsSinceEpoch(), 0, true} : ChangeStamp{};
#endif
  }
  // 外链文件（managed=false、无 logCurveNames）每次 wellCurveIndex 都要走
  // ProjectWellLogRead::parseHeader——SpreadsheetML 需整本流式解析，几十个文件即
  // 分钟级。此缓存按路径、长度及修改/变更/创建时间记住头和格式；
  // warmHeaderCache 允许调用方在后台线程先行填满。
  struct CachedHeader
  {
    qint64 size = -1;
    qint64 mtimeMs = -1;
    ChangeStamp changed;
    qint64 birthTimeMs = -1;
    bool ok = false;
    LasHeaderInfo header;
    QString format;
    QString error;
  };
  QMutex &headerCacheMutex()
  {
    static QMutex mutex;
    return mutex;
  }
  QHash<QString, CachedHeader> &headerCache()
  {
    static QHash<QString, CachedHeader> cache;
    return cache;
  }

  bool parseHeaderCached(const QFileInfo &info, LasHeaderInfo &header, QString *error,
                         QString *format = nullptr)
  {
    const auto path = info.filePath();
    const qint64 size = info.exists() ? info.size() : -1;
    const qint64 mtimeMs = info.exists() ? info.lastModified().toMSecsSinceEpoch() : -1;
    const auto changed = sourceChangeStamp(info);
    const qint64 birthTimeMs = info.exists() ? info.birthTime().toMSecsSinceEpoch() : -1;
    {
      QMutexLocker lock(&headerCacheMutex());
      const auto found = headerCache().constFind(path);
      if (changed.valid && found != headerCache().constEnd() && found->size == size && found->mtimeMs == mtimeMs
          && found->changed == changed && found->birthTimeMs == birthTimeMs)
      {
        header = found->header;
        if (format)
          *format = found->format;
        if (error)
          *error = found->error;
        return found->ok;
      }
    }
    CachedHeader entry;
    entry.size = size;
    entry.mtimeMs = mtimeMs;
    entry.changed = changed;
    entry.birthTimeMs = birthTimeMs;
    const auto detected = ProjectWellLogRead::detect(path);
    entry.format = ProjectWellLogRead::formatTag(detected);
    entry.ok = ProjectWellLogRead::parseHeader(path, detected, entry.header, &entry.error);
    if (changed.valid)
    {
      QMutexLocker lock(&headerCacheMutex());
      if (headerCache().size() >= 4096)
        headerCache().clear();
      headerCache().insert(path, entry);
    }
    header = entry.header;
    if (format)
      *format = entry.format;
    if (error)
      *error = entry.error;
    return entry.ok;
  }

  struct CurveItem
  {
    QString mnemonic;
    QString baseName;
    QString versionId;
    QString path;
    QString indexBasis;
    QString format;
    int column = -1;
    bool primary = false;
    bool aliased = false;
  };

  void resetWarnings(WellLogWarnings *warnings)
  {
    if (!warnings)
      return;
    warnings->count = 0;
    warnings->messages.clear();
  }

  void addWarning(WellLogWarnings *warnings, const QString &message)
  {
    if (!warnings)
      return;
    warnings->messages.append(message);
    warnings->count = warnings->messages.size();
  }

  QVector<CurveItem> itemsFromFiles(const QVector<WellLogFile> &files,
                                   WellLogWarnings *warnings)
  {
    QVector<CurveItem> items;
    for (const WellLogFile &file : files)
    {
      const QString base = QFileInfo(file.path).completeBaseName();
      QHash<QString, int> seen;
      for (int col = 1; col < file.curveNames.size(); ++col)
      {
        const QString raw = file.curveNames.at(col);
        const int n = seen.value(raw, 0);
        seen.insert(raw, n + 1);
        CurveItem item;
        item.baseName = base;
        item.versionId = file.versionId;
        item.path = file.path;
        item.indexBasis = file.indexBasis;
        item.format = file.format;
        item.column = col;
        item.primary = file.isPrimary;
        if (n == 0)
        {
          item.mnemonic = raw;
        }
        else
        {
          item.mnemonic = raw + QLatin1Char('#') + QString::number(col);
          addWarning(warnings,
                     QStringLiteral("%1: 同名曲线 %2 列 %3")
                         .arg(file.path, raw, QString::number(col)));
        }
        items.append(item);
      }
    }
    return items;
  }

  // 跨文件重名才加 @basename。无主文件（或主文件没有这一列）时重名列全部加，不挑主。
  // 别名仍撞车再追加 #versionId。
  void disambiguateAcrossFiles(QVector<CurveItem> &items)
  {
    QHash<QString, QVector<int>> groups;
    for (int i = 0; i < items.size(); ++i)
      groups[items.at(i).mnemonic].append(i);

    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
    {
      const QString &name = it.key();
      const QVector<int> &idxs = it.value();
      bool multiFile = false;
      bool anyPrimary = false;
      const QString &firstPath = items.at(idxs.at(0)).path;
      for (int i : idxs)
      {
        if (items.at(i).path != firstPath)
          multiFile = true;
        if (items.at(i).primary)
          anyPrimary = true;
      }
      if (!multiFile)
        continue;
      for (int i : idxs)
      {
        if (anyPrimary && items.at(i).primary)
          continue;
        items[i].mnemonic = name + QLatin1Char('@') + items.at(i).baseName;
        items[i].aliased = true;
      }
    }

    QHash<QString, int> counts;
    for (const CurveItem &item : items)
      counts[item.mnemonic] = counts.value(item.mnemonic, 0) + 1;
    for (CurveItem &item : items)
    {
      if (item.aliased && counts.value(item.mnemonic) > 1)
        item.mnemonic += QLatin1Char('#') + item.versionId;
    }
  }

  struct Prepared
  {
    QVector<WellLogFile> files;
    QVector<CurveItem> items;
  };

  // A-W3：快照 → 已决文件集的共享流水线（catalog 版 wellLogFiles 与
  // 后台 curveIndexFromLinks 同一条代码路径，语义零分叉）。cancelled 在
  // 每个文件开始前检查（单文件 parseHeader 本身不可中断）；取消返回空。
  QVector<WellLogFile> filesFromLinks(const QVector<WellLogSet::WellLogLinkSnapshot> &links,
                                      WellLogWarnings *warnings,
                                      const std::function<bool()> &cancelled,
                                      const std::function<void(int, int)> &progress,
                                      QStringList *failedPaths)
  {
    struct Row
    {
      WellLogFile file;
      int versionNumber = 0;
    };
    QVector<Row> rows;
    const int total = links.size();
    for (int index = 0; index < total; ++index)
    {
      const WellLogSet::WellLogLinkSnapshot &link = links.at(index);
      if (cancelled && cancelled())
        return {};
      if (progress && index > 0)
        progress(index, total);
      const QFileInfo source(link.path);
      const bool missing = link.versionId.isEmpty() || link.path.isEmpty() ||
                           !source.isFile();
      if (missing)
      {
        const QString shown = !link.path.isEmpty() ? link.path
                              : !link.versionId.isEmpty() ? link.versionId
                                                          : link.assetId;
        addWarning(warnings, QStringLiteral("%1: 文件不存在").arg(shown));
        if (failedPaths)
          failedPaths->append(shown);
        continue;
      }
      LasHeaderInfo header;
      QString error, format;
      if (link.hasStoredHeader)
      {
        // storedHeader 同口径（受管 + 已登记 ≥2 列）：字段在快照期取自
        // catalog，格式标签消费侧按文件分派（detect 是文件读）。
        header.curveNames = link.storedCurveNames;
        header.wellName = link.storedWellName;
        header.indexBasis = link.storedIndexBasis;
        header.sawAscii = true;
        format = ProjectWellLogRead::formatTag(ProjectWellLogRead::detect(link.path));
      }
      else if (!parseHeaderCached(source, header, &error, &format))
      {
        addWarning(warnings, QStringLiteral("%1: %2").arg(link.path, error));
        if (failedPaths)
          failedPaths->append(link.path);
        continue;
      }
      Row row;
      row.file.assetId = link.assetId;
      row.file.versionId = link.versionId;
      row.file.path = link.path;
      row.file.isPrimary = link.isPrimary;
      row.file.ordinal = link.ordinal;
      row.file.curveNames = header.curveNames;
      row.file.indexBasis = header.indexBasis;
      row.file.format = format;
      row.versionNumber = link.versionNumber;
      rows.append(row);
    }
    if (progress)
      progress(total, total);

    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
      if (a.file.ordinal != b.file.ordinal)
        return a.file.ordinal < b.file.ordinal;
      if (a.versionNumber != b.versionNumber)
        return a.versionNumber < b.versionNumber;
      return a.file.versionId < b.file.versionId;
    });

    QVector<WellLogFile> files;
    files.reserve(rows.size());
    for (const Row &row : rows)
      files.append(row.file);

    // 方向44：基准不一致的事实告警（对齐动作在并集消费侧——petrophys 合并
    // 会用井的时深表做 TIME→深度；这里只陈述口径，不冒充已对齐）。
    QString refBasis;
    for (const WellLogFile &file : files)
    {
      if (file.isPrimary && !file.indexBasis.isEmpty())
      {
        refBasis = file.indexBasis;
        break;
      }
    }
    if (refBasis.isEmpty() && !files.isEmpty())
      refBasis = files.first().indexBasis;
    if (!refBasis.isEmpty())
    {
      for (const WellLogFile &file : files)
      {
        if (!file.indexBasis.isEmpty() && file.indexBasis != refBasis)
          addWarning(warnings,
                     QStringLiteral("%1: 深度基准 %2 与主基准 %3 不一致——"
                                    "并集按线性重采样（可对齐时消费侧用时深表）")
                         .arg(file.path, file.indexBasis, refBasis));
      }
    }
    return files;
  }

  Prepared prepare(const DataCatalog *catalog, const QString &projectDir,
                   const QString &wellId, WellLogWarnings *warnings)
  {
    Prepared out;
    resetWarnings(warnings);
    // 未打开优先于空 wellId，调用方能区分「没打开」和「没有这口井」。
    if (!catalog || !catalog->isOpen())
    {
      addWarning(warnings, QStringLiteral("catalog 未打开"));
      return out;
    }
    if (wellId.isEmpty())
      return out;
    out.files = filesFromLinks(WellLogSet::snapshotWellLogLinks(catalog, projectDir, wellId),
                               warnings, {}, {}, nullptr);
    out.items = itemsFromFiles(out.files, warnings);
    return out;
  }

  QVector<WellCurveRef> refsFromItems(const QVector<CurveItem> &items)
  {
    QVector<WellCurveRef> refs;
    refs.reserve(items.size());
    for (const CurveItem &item : items)
    {
      WellCurveRef ref;
      ref.mnemonic = item.mnemonic;
      ref.sourceVersionId = item.versionId;
      ref.path = item.path;
      ref.indexBasis = item.indexBasis;
      ref.format = item.format;
      ref.column = item.column;
      ref.canonical = item.primary && !item.aliased;
      refs.append(ref);
    }
    return refs;
  }
} // namespace

void WellLogSet::warmHeaderCache(const QStringList &paths)
{
  // 只做工程读面解析（ProjectWellLogRead 自由函数，可跨线程），不触碰 catalog。
  for (const QString &path : paths)
  {
    LasHeaderInfo header;
    QString error;
    parseHeaderCached(QFileInfo(path), header, &error);
  }
}

QVector<WellLogSet::WellLogLinkSnapshot>
WellLogSet::snapshotWellLogLinks(const DataCatalog *catalog, const QString &projectDir,
                                 const QString &wellId)
{
  QVector<WellLogLinkSnapshot> out;
  if (!catalog || !catalog->isOpen() || wellId.isEmpty())
    return out;
  for (const EntityAssetLink &link : catalog->linksForEntity(wellId))
  {
    if (link.role != QLatin1String("well_log") || link.unresolved)
      continue;
    const CatalogVersion version = catalog->currentVersion(link.assetId);
    WellLogLinkSnapshot snap;
    snap.assetId = link.assetId;
    snap.versionId = version.id;
    snap.path = DataCatalog::resolvedVersionPath(projectDir, version);
    snap.sha256 = version.sha256;
    snap.isPrimary = link.isPrimary;
    snap.ordinal = link.ordinal;
    snap.versionNumber = version.versionNumber;
    snap.managed = version.managed;
    // storedHeader 同口径的字段面（受管 + 已登记 ≥2 列才算已存表头）。
    const QStringList names =
        version.extra.value(QStringLiteral("logCurveNames")).toStringList();
    snap.hasStoredHeader = version.managed && names.size() >= 2;
    snap.storedCurveNames = names;
    snap.storedWellName = version.extra.value(QStringLiteral("logWellName")).toString();
    snap.storedIndexBasis = version.extra.value(QStringLiteral("logIndexBasis")).toString();
    out.append(snap);
  }
  return out;
}

QVector<WellCurveRef> WellLogSet::curveIndexFromLinks(
    const QVector<WellLogLinkSnapshot> &links, WellLogWarnings *warnings,
    const std::function<bool()> &cancelled, const std::function<void(int, int)> &progress,
    QStringList *failedPaths)
{
  resetWarnings(warnings);
  const QVector<WellLogFile> files = filesFromLinks(links, warnings, cancelled, progress, failedPaths);
  if (cancelled && cancelled())
    return {}; // 取消批次不产出部分清单（消费侧按取消终态处理）
  QVector<CurveItem> items = itemsFromFiles(files, warnings);
  disambiguateAcrossFiles(items);
  return refsFromItems(items);
}

QVector<WellLogFile> WellLogSet::wellLogFiles(const DataCatalog *catalog,
                                             const QString &projectDir,
                                             const QString &wellId,
                                             WellLogWarnings *warnings)
{
  return prepare(catalog, projectDir, wellId, warnings).files;
}

QVector<WellCurveRef> WellLogSet::wellCurveIndex(const DataCatalog *catalog,
                                                const QString &projectDir,
                                                const QString &wellId,
                                                WellLogWarnings *warnings)
{
  Prepared scanned = prepare(catalog, projectDir, wellId, warnings);
  disambiguateAcrossFiles(scanned.items);
  return refsFromItems(scanned.items);
}

bool WellLogSet::storedHeader(const CatalogVersion &version, LasHeaderInfo *out)
{
  if (!out || !version.managed) return false;
  const QStringList names = version.extra.value(QStringLiteral("logCurveNames")).toStringList();
  if (names.size() < 2) return false;
  *out = {};
  out->curveNames = names;
  out->wellName = version.extra.value(QStringLiteral("logWellName")).toString();
  out->indexBasis = version.extra.value(QStringLiteral("logIndexBasis")).toString();
  out->sawAscii = true;
  return true;
}

bool WellLogSet::mdAxisInMetres(const WellCurveRef &ref, const QList<LasCurve> &curves,
                              QVector<double> *axis, QString *error)
{
  if (error) error->clear();
  if (!axis || curves.isEmpty()) return false;
  axis->clear();
  const bool legacy = ref.format.isEmpty() || ref.format == QLatin1String("las") ||
      ref.format == QLatin1String("dlis") || ref.format == QLatin1String("lis");
  const QString unit = curves.first().unit.trimmed();
  const auto scale = paleo::wellnumeric::depthScaleToMetres(unit);
  // legacy（LAS/DLIS/LIS）空单位沿用「按米」惯例；未知非空单位与 readCurveTvd
  // 同口径拒收——原样数值冒充米轴会把 DM 井画成 10 倍错位。
  if ((!ref.indexBasis.isEmpty() && ref.indexBasis != QLatin1String("MD")) ||
      (!legacy && (ref.indexBasis.isEmpty() || !scale)) ||
      (legacy && !unit.isEmpty() && !scale))
  {
    if (error) *error = QCoreApplication::translate("WellLogSet",
        "%1：综合井图需要明确的 MD 测深和米/英尺单位，当前为 %2 [%3]；原始数据保留，请补充元数据或完成转换。")
        .arg(QFileInfo(ref.path).fileName(), ref.indexBasis, curves.first().unit);
    return false;
  }
  *axis = curves.first().values;
  if (scale && *scale != 1.0) for (double &value : *axis) value *= *scale;
  return true;
}

bool WellLogSet::readCurveTvd(const WellCurveRef &ref,
                              const paleo::WellDeviationSurvey *survey,
                              WellCurveTvdSamples *out, QString *error)
{
  if (error)
    error->clear();
  if (!out)
  {
    if (error)
      *error = QStringLiteral("输出参数为空");
    return false;
  }
  *out = WellCurveTvdSamples{};
  if (ref.path.isEmpty() || ref.column < 1)
  {
    if (error)
      *error = QStringLiteral("曲线引用无效（列 %1）").arg(ref.column);
    return false;
  }

  QStringList names;
  QList<LasCurve> curves;
  LasHeaderInfo header;
  QString perr;
  if (!ProjectWellLogRead::parse(ref.path, header, curves, &perr))
  {
    if (error)
      *error = QStringLiteral("%1: %2").arg(ref.path, perr);
    return false;
  }
  if (ref.column >= curves.size())
  {
    if (error)
      *error = QStringLiteral("%1: 列 %2 越界（共 %3 列）")
                   .arg(ref.path, QString::number(ref.column),
                        QString::number(curves.size()));
    return false;
  }

  const LasCurve &depths = curves.at(0);
  const LasCurve &values = curves.at(ref.column);
  const auto format = ProjectWellLogRead::detect(ref.path);
  const bool strictAxis = format == WellLogFormat::Text || format == WellLogFormat::SpreadsheetXml;
  if (strictAxis && (header.indexBasis != QLatin1String("MD") ||
                    !paleo::wellnumeric::depthScaleToMetres(depths.unit)))
  {
    if (error) *error = QCoreApplication::translate("WellLogSet",
        "%1：需要明确的 MD 基准和米/英尺单位，当前为 %2 [%3]；请补充源文件元数据后重试。")
        .arg(ref.path, header.indexBasis, depths.unit);
    return false;
  }
  double scale = 1.0;
  if (strictAxis) scale = *paleo::wellnumeric::depthScaleToMetres(depths.unit);
  // legacy（LAS/DLIS/LIS）接受面与 mdAxisInMetres 同词表（wellnumeric）：
  // 别名 METERS/FOOT/FEET 等同样可折算，未知非空单位如实拒收（R2-S3）。
  const QString unit = depths.unit.trimmed();
  const auto legacyScale = paleo::wellnumeric::depthScaleToMetres(unit);
  if (!strictAxis)
  {
    if (unit.isEmpty())
      scale = 1.0; // legacy 空单位沿用按米惯例
    else if (legacyScale)
      scale = *legacyScale;
    else
    {
      if (error)
        *error = QStringLiteral("%1: 深度单位未知（%2），不猜折算")
                     .arg(ref.path, unit);
      return false;
    }
  }

  out->path = ref.path;
  out->versionId = ref.sourceVersionId;
  out->column = ref.column;
  const int n = qMin(depths.values.size(), values.values.size());
  // 无轨迹/轨迹无效时 MD 顶替 TVD 是显式回退（B-08）：留痕让 QC 与下游
  // 深度域消费方能察觉，不再静默。
  const bool tvdByTrajectory = survey && survey->isValid();
  if (!tvdByTrajectory)
    qWarning() << "welllogset: 无有效井斜轨迹，TVD 以 MD 顶替（" << ref.path << "）";
  for (int i = 0; i < n; ++i)
  {
    const double md = depths.values.at(i) * scale;
    if (!std::isfinite(md))
      continue;
    out->md.append(md);
    out->values.append(values.values.at(i));
    out->tvd.append(tvdByTrajectory ? survey->tvdAt(md) : md);
  }
  if (out->md.isEmpty())
  {
    if (error)
      *error = QStringLiteral("%1: 无有限深度样本").arg(ref.path);
    return false;
  }
  return true;
}

bool WellLogSet::timeIndexToDepth(QVector<double> *indexValues,
                                  const QString &indexUnit,
                                  const TimeDepthTable &td, bool preferMd,
                                  QString *error)
{
  if (error)
    error->clear();
  if (!indexValues || indexValues->isEmpty())
  {
    if (error)
      *error = QStringLiteral("索引道为空");
    return false;
  }
  // 时间单位归一到 ms：s ×1000；ms 原样；其余单位不猜（如实报错）
  const QString u = indexUnit.trimmed().toLower();
  double toMs = 1.0;
  if (u == QLatin1String("s") || u == QLatin1String("sec") ||
      u == QLatin1String("seconds"))
    toMs = 1000.0;
  else if (u != QLatin1String("ms"))
  {
    // 未知/缺失单位不猜（空单位也不冒充 ms）——诚实拒绝
    if (error)
      *error = QStringLiteral("时间索引单位未知（%1），不猜折算")
                   .arg(indexUnit.isEmpty() ? QStringLiteral("<空>") : indexUnit);
    return false;
  }
  // 表可用性先验（NoTable/NonMonotonic 在范围判定之前，NaN 探针可区分）；
  // 失败时 indexValues 原样不动（头注释契约）
  const TimeDepthTool::TdDepthResult probe =
      TimeDepthTool::interpolateDepthAtTimeMs(td, qQNaN(), preferMd);
  if (probe.status == TimeDepthTool::TdStatus::NoTable ||
      probe.status == TimeDepthTool::TdStatus::NonMonotonic)
  {
    if (error)
      *error = QStringLiteral("时深表不可用：%1")
                   .arg(TimeDepthTool::reasonText(probe.status));
    return false;
  }
  for (double &t : *indexValues)
  {
    if (!std::isfinite(t))
      continue;
    const TimeDepthTool::TdDepthResult r =
        TimeDepthTool::interpolateDepthAtTimeMs(td, t * toMs, preferMd);
    if (r.ok())
      t = r.depth;
    else
      t = std::numeric_limits<double>::quiet_NaN(); // 超表：不外推，按缺失
  }
  return true;
}
