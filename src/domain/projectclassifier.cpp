// 层：数据
#include "projectclassifier.h"
#include "arearules.h"
#include "wellrecords.h"

#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <QRegularExpression>

#include <algorithm>

namespace
{
  QString lowerAscii(const QString &s)
  {
    return s.toLower();
  }

  // path parts（POSIX '/' 分段，等价参考实现的 pathlib.parts）
  QStringList pathParts(const QString &path)
  {
    QStringList parts;
    const QString norm = QDir::fromNativeSeparators(path);
    for (const QString &p : norm.split(QLatin1Char('/'), Qt::SkipEmptyParts))
      parts.append(lowerAscii(p));
    return parts;
  }
  bool hasLasSections(const QByteArray &prefix)
  {
    if (prefix.contains('\0')) return false;
    bool version = false, data = false;
    for (const auto &raw : prefix.split('\n')) {
      const auto line = raw.trimmed().toUpper();
      version |= line.startsWith("~V");
      data |= line.startsWith("~W") || line.startsWith("~C");
    }
    return version && data;
  }
} // namespace

ProjectClassification classifyProjectPath(const QString &path)
{
  const QFileInfo fi(path);
  const QString ext = lowerAscii(fi.suffix());
  const QString name = lowerAscii(fi.fileName());
  const QStringList parts = pathParts(path);

  auto make = [](QString t, QString f, QString s) { return ProjectClassification{t, f, s}; };

  if (ext == QLatin1String("las"))
    return make(QStringLiteral("well_log"), ext, QStringLiteral("input"));
  // 方向44：DLIS (RP66 v1) / LIS (LIS79) 进词表登记（读面已实装：
  // io/dlisparser + io/lisparser，井名/曲线目录/帧数据/单位/深度基准全集）。
  // 「.be」查无公开规范定位（ledger 调查记录）——不给假能力，仍走下方
  // unknown → reference 口径：确认表里显式呈现为「参考」而非静默消失。
  if (ext == QLatin1String("dlis") || ext == QLatin1String("lis"))
    return make(QStringLiteral("well_log"), ext, QStringLiteral("input"));
  if (ext == QLatin1String("sgy") || ext == QLatin1String("segy"))
    return make(QStringLiteral("seismic"), ext, QStringLiteral("input"));
  if (ext == QLatin1String("geojson"))
    return make(QStringLiteral("geojson"), ext, QStringLiteral("input"));
  // 方向41：外委格式进词表登记（不旁路分类器）。
  // .sfpkg = 上游单因素无损包（facies_workflow/sfpkg.py），.xlsx = 外委 OOXML
  // 工作簿。旧的二进制 .xls 同档归 outsource_workbook——原生读取面不覆盖它，
  // 预览走离线 Office 页面渲染；数据解析能力独立于预览能力。
  if (ext == QLatin1String("sfpkg"))
    return make(QStringLiteral("single_factor_package"), ext, QStringLiteral("input"));
  if (ext == QLatin1String("xlsx") || ext == QLatin1String("xls"))
    return make(QStringLiteral("outsource_workbook"), ext, QStringLiteral("input"));
  if (ext == QLatin1String("dat"))
  {
    // 目录段规则经 AreaRules（默认 = 原中文目录名表：时深(td)/层位/井分层/
    // 井位 + 文件名 wellhead；第二工区经 project_area.json 换表，见
    // docs/AREA_PARAMETERS.md）。规则按表序先中先得；段/文件名大小写不敏感。
    const AreaRules::ClassifierRules rules = AreaRules::active().classifier;
    for (const AreaRules::DatPathRule &rule : rules.datPathRules)
    {
      for (const QString &p : parts)
      {
        const bool exact = std::any_of(rule.exactSegments.begin(), rule.exactSegments.end(),
                                       [&p](const QString &s) {
                                         return p.compare(s, Qt::CaseInsensitive) == 0;
                                       });
        const bool keyword = std::any_of(rule.segmentKeywords.begin(), rule.segmentKeywords.end(),
                                         [&p](const QString &k) {
                                           return p.contains(k, Qt::CaseInsensitive);
                                         });
        if (exact || keyword)
          return make(rule.type, ext, QStringLiteral("input"));
      }
      for (const QString &k : rule.filenameKeywords)
        if (name.contains(k, Qt::CaseInsensitive))
          return make(rule.type, ext, QStringLiteral("input"));
    }
    return make(QStringLiteral("tabular"), ext, QStringLiteral("input"));
  }
  // 方向68：脚本产出落地通道——csv 与未命中目录规则的 .dat 同档
  //（通用表格，导入走 aux 实体存储；不假装解析列语义）。
  if (ext == QLatin1String("csv"))
    return make(QStringLiteral("tabular"), ext, QStringLiteral("input"));
  if (ext == QLatin1String("pdf") || ext == QLatin1String("ppt") ||
      ext == QLatin1String("pptx") || ext == QLatin1String("doc") ||
      ext == QLatin1String("docx"))
    return make(QStringLiteral("document"), ext, QStringLiteral("reference"));
  if (ext == QLatin1String("png") || ext == QLatin1String("jpg") ||
      ext == QLatin1String("jpeg") || ext == QLatin1String("tif") ||
      ext == QLatin1String("tiff"))
    return make(QStringLiteral("image_reference"), ext, QStringLiteral("reference"));
  if (ext == QLatin1String("xml"))
    return make(QStringLiteral("unknown"), ext, QStringLiteral("reference"));
  return make(QStringLiteral("unknown"), ext.isEmpty() ? QStringLiteral("none") : ext,
              QStringLiteral("reference"));
}

ProjectClassification classifyProjectImport(const QString &path, const QByteArray &content)
{
  const QString ext = lowerAscii(QFileInfo(path).suffix());
  const QByteArray probe = content.trimmed();
  // 文件内容自声明优先；不要求用户先修正扩展名。
  const QByteArray upper = probe.toUpper();
  if (hasLasSections(content))
    return {QStringLiteral("well_log"), QStringLiteral("las"), QStringLiteral("input")};
  // Native exported tables declare their schema independently of their folder.
  const QByteArray firstLine = upper.split('\n').value(0).trimmed();
  if (firstLine.startsWith("#WELLTOPS FILE"))
    return {QStringLiteral("well_stratification"), ext, QStringLiteral("input")};
  if (firstLine.startsWith("#TIMEDEPTH FILE"))
    return {QStringLiteral("time_depth"), ext, QStringLiteral("input")};
  if (probe.startsWith('<') || probe.startsWith("\xEF\xBB\xBF<"))
  {
    const WellXmlKind kind = sniffWellXml(content);
    if (kind == WellXmlKind::WellHead)
      return {QStringLiteral("well_head"), QStringLiteral("xml"), QStringLiteral("input")};
    if (kind == WellXmlKind::WellLog)
      return {QStringLiteral("well_log"), QStringLiteral("xml"), QStringLiteral("input")};
    if (kind == WellXmlKind::WellDeviation)
      return {QStringLiteral("well_deviation"), QStringLiteral("xml"), QStringLiteral("input")};
    // 判不出 → 参考（§3）
  }
  const auto byPath = classifyProjectPath(path);
  if ((ext.isEmpty() || ext == QLatin1String("dat") || ext == QLatin1String("csv") ||
       ext == QLatin1String("txt") || ext == QLatin1String("tsv")) &&
      (byPath.type == QLatin1String("tabular") || byPath.type == QLatin1String("unknown")))
  {
    QByteArray headBytes = content.left(4096);
    if (headBytes.startsWith("\xEF\xBB\xBF"))
      headBytes.remove(0, 3);
    static const QRegularExpression asciiHorizonHeader(
        QStringLiteral(R"(^\s*INLINE\s*:\s*[+-]?[0-9]+\s+XLINE\s*:)"),
        QRegularExpression::CaseInsensitiveOption);
    for (const QByteArray &rawLine : headBytes.split('\n')) {
      const QString line = QString::fromUtf8(rawLine).trimmed();
      if (line.isEmpty()) continue;
      if (asciiHorizonHeader.match(line).hasMatch())
        return {QStringLiteral("horizon"), ext.isEmpty() ? QStringLiteral("dat") : ext, QStringLiteral("input")};
      break;
    }
    const QString header = QString::fromUtf8(content.left(65536)).toUpper();
    const auto has = [&header](const QString &column) {
      return header.contains(QRegularExpression(QStringLiteral("\\b%1\\b").arg(column)));
    };
    QString type;
    if (header.contains("GRID_SIZE") && header.contains("P1:") && header.contains("Z_UNITS"))
      type = QStringLiteral("horizon");
    else if ((has("TIME") || has("TWT")) && (has("TVD") || has("MD")))
      type = QStringLiteral("time_depth");
    else if (has("MD") && (has("INCL") || has("INCLINATION")) &&
             (has("AZI") || has("AZIM") || has("AZIMUTH")))
      type = QStringLiteral("well_deviation");
    else if ((has("HORIZON") || has("TOP") || has("LAYER")) && (has("MD") || has("TVD")))
      type = QStringLiteral("well_stratification");
    else if ((has("WELL") || has("NAME")) && has("X") && has("Y"))
      type = QStringLiteral("well_head");
    if (!type.isEmpty())
      return {type, ext, QStringLiteral("input")};
  }
  // 只把明确索引列的文本提议为曲线；完整语法/数值由读取器校验。
  if (!probe.startsWith('<'))
  {
    for (const QByteArray &raw : probe.split('\n'))
    {
      QString line = QString::fromUtf8(raw).trimmed();
      if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
        continue;
      line.remove(QLatin1Char('"')); // 引号只用于候选识别，读取器仍严格校验闭合/转义。
      static const QRegularExpression indexHeader(QStringLiteral(
          "(?:^|[,;\\t])\\s*(DEPTH|DEPT|MD|TVD|TVDSS|TIME|深度|井深)(?:\\s*\\[[^\\]]*\\]|\\s*\\([^)]*\\))?\\s*(?:[,;\\t]|$)"),
          QRegularExpression::CaseInsensitiveOption);
      static const QRegularExpression spacedIndex(QStringLiteral(
          "^(DEPTH|DEPT|MD|TVD|TVDSS|TIME|深度|井深)(?:\\[[^\\]]*\\]|\\([^)]*\\))?\\s+\\S+"),
          QRegularExpression::CaseInsensitiveOption);
      if (indexHeader.match(line).hasMatch() || spacedIndex.match(line).hasMatch())
        return {QStringLiteral("well_log"), ext, QStringLiteral("input")};
      break;
    }
  }
  return byPath;
}

QStringList projectClassifierTypes()
{
  // 与 classifyProjectPath/classifyProjectImport 的输出对齐（确认表词表）；
  // "reference" 是确认表伪类型；"boundary" 供测区范围入口显式选择，
  // 通用矢量不按文件名猜测是否为测区；其余可由分类器产出。
  return {QStringLiteral("well_head"),        QStringLiteral("well_log"),
          QStringLiteral("well_stratification"), QStringLiteral("time_depth"),
          QStringLiteral("well_deviation"),    QStringLiteral("horizon"),
          QStringLiteral("seismic"),           QStringLiteral("fault"),
          QStringLiteral("wavelet"),           QStringLiteral("vdb_table"),
          QStringLiteral("tabular"),
          QStringLiteral("geojson"),           QStringLiteral("boundary"),
          QStringLiteral("document"),
          QStringLiteral("image_reference"),   QStringLiteral("single_factor_package"),
          QStringLiteral("outsource_workbook"), QStringLiteral("reference"),
          QStringLiteral("unknown")};
}

bool isClassifierType(const QString &type)
{
  return projectClassifierTypes().contains(type);
}

QStringList projectImportExtensions(const QString &type)
{
  if (type == "well_log") return {"las", "dlis", "lis", "xml", "csv", "txt", "tsv", "dat"};
  if (type == "well_head" || type == "well_stratification")
    return {"xlsx", "xml", "dat", "csv", "txt", "tsv", "shp", "gpkg", "geojson"};
  if (type == "time_depth" || type == "well_deviation") return {"dat", "txt", "csv", "tsv", "xml"};
  if (type == "horizon") return {"dat", "txt", "csv", "tsv"};
  if (type == "seismic") return {"sgy", "segy"};
  if (type == "fault" || type == "wavelet") return {"json", "dat", "txt", "csv"};
  if (type == "vdb_table") return {"json"};
  if (type == "geojson" || type == "boundary") return {"geojson", "shp", "gpkg"};
  if (type == "tabular") return {"csv", "txt", "tsv", "dat"};
  if (type == "document") return {"pdf", "ppt", "pptx", "doc", "docx"};
  if (type == "image_reference") return {"png", "jpg", "jpeg", "tif", "tiff"};
  if (type == "single_factor_package") return {"sfpkg"};
  if (type == "outsource_workbook") return {"xlsx", "xls"};
  return {};
}

QString suggestedProjectImportType(const QString &path, const QString &detected, const QString &hint)
{
  if (isFixedAuxiliaryPath(path)) return QStringLiteral("reference");
  if (isDefaultReferencePath(path) && QStringList{"well_head", "well_log", "unknown"}.contains(detected))
    return QStringLiteral("reference");
  const QString type = detected.isEmpty() ? QStringLiteral("unknown") : detected;
  // Never turn a recognized well table, log or seismic volume into another
  // type merely because it was picked through a different category's entry.
  if (!QStringList{"unknown", "tabular", "outsource_workbook", "geojson"}.contains(type)) return type;
  if (isClassifierType(hint) &&
      (projectImportExtensions(hint).contains(QFileInfo(path).suffix().toLower()) ||
       (hint == QLatin1String("horizon") && QFileInfo(path).suffix().isEmpty()))) return hint;
  return type;
}

QString resolvedProjectImportType(const QString &path, const QString &detected, const QString &overrideType)
{
  if (isFixedAuxiliaryPath(path)) return QStringLiteral("reference");
  return isClassifierType(overrideType) ? overrideType : suggestedProjectImportType(path, detected);
}

bool isFixedAuxiliaryPath(const QString &path)
{
  // T22：只锁 HZ28-6-1 命名文件；「参考资料」整目录锁定已拆成
  // isDefaultReferencePath（默认显示「参考」，可改）。钉死值经 AreaRules
  // （本工区默认 HZ28-6-1；空串 = 显式无固定辅助）。
  const QString stem = AreaRules::active().classifier.fixedAuxiliaryNameStem;
  if (stem.isEmpty())
    return false;
  return QFileInfo(path).completeBaseName().contains(stem);
}

bool isDefaultReferencePath(const QString &path)
{
  // 目录段名经 AreaRules（本工区默认「参考资料」；原文精确匹配，不小写化——
  // 中文名无大小写，英文目录名保持字面）。
  const QStringList names = AreaRules::active().classifier.referenceDirNames;
  if (names.isEmpty())
    return false;
  const QStringList parts = QFileInfo(path).absolutePath().split(QLatin1Char('/'));
  for (const QString &p : parts)
    if (std::any_of(names.begin(), names.end(),
                    [&p](const QString &n) { return p == n; }))
      return true;
  return false;
}
