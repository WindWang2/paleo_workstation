// 层：数据
#include "previewdoc.h"
#include "areawellchart.h"
#include "../io/areamodel.h"
#include "../domain/wellcompositemodel.h"
#include "../domain/wellrecords.h"
#include "../io/vdbgeologyrecords.h"
#include "../io/vdbpropertyrecords.h"
#include "../io/wellfileread.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <paleo_data/service.h>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <cmath>
#include <limits>
#include <algorithm>

// ui 层不得直接 include io/areamodel.h（层白名单），目录口径经本服务转发。
QString areaModelDirectory(const QString &projectDir)
{
  return paleo::area_model::directory(projectDir);
}

namespace {
constexpr qint64 kMaxWaveletJsonBytes = 16LL * 1024 * 1024;
constexpr qint64 kMaxFaultJsonBytes = 64LL * 1024 * 1024;
constexpr int kMaxWaveletSamples = 8192;
QString text(const std::string &s) { return QString::fromUtf8(s); }
bool chartFrom(paleo::data::DataService &service, long long source,
               WellComposite::ComprehensiveWellData &out, std::string &error, qlonglong selected,
               const std::function<bool()> &cancelled,const AreaWellChartQuery *query) {
  std::vector<long long> wells;
  if (!service.listSourceWells(source, wells, error)) return false;
  if (selected && std::find(wells.begin(), wells.end(), selected) == wells.end()) {
    error = "Selected well does not belong to this model source"; return false;
  }
  if (!selected && wells.size() != 1) {
    error = "Select a single model well before drawing this source"; return false;
  }
  QString detail;
  const bool ok = readAreaWellChart(service, selected ? selected : wells.front(), out, &detail, cancelled,query);
  error = detail.toUtf8().toStdString(); return ok;
}
QString kindLabel(const std::string &kind) {
  if (kind == "curves") return QStringLiteral("曲线");
  if (kind == "intervals") return QStringLiteral("分层");
  if (kind == "time_depth") return QStringLiteral("时深");
  if (kind == "trajectories") return QStringLiteral("井斜");
  if (kind == "samples") return QStringLiteral("样品");
  if (kind == "markers") return QStringLiteral("标志层");
  if (kind == "core_photos") return QStringLiteral("岩心照片");
  if (kind == "attachments") return QStringLiteral("附件");
  if (kind == "volumes") return QStringLiteral("地震体");
  if (kind == "horizons") return QStringLiteral("层位");
  return text(kind);
}
bool fillPreview(paleo::data::DataService &service, qlonglong source,
    PreviewDocService::WorkbookPreview *table, WellComposite::ComprehensiveWellData *chart,
    bool *chartOk, QString *error, qlonglong selected = 0, const std::function<bool()> &cancelled = {},
    const AreaWellChartQuery *query = nullptr) {
  if (table) *table = {};
  if (chart) *chart = {};
  if (chartOk) *chartOk = false;
  std::string detail;
  if (table) {
    table->format = QStringLiteral("data_service");
    std::vector<paleo::data::WellInfoRecord> wells;
    QHash<qlonglong, QString> wellNames;
    if (service.listWellInfos(wells, detail)) {
      for (const auto &well : wells) wellNames.insert(well.id, text(well.value.wellName));
    }
    PreviewDocService::WorkbookSheetPreview wellSheet;
    wellSheet.name = QStringLiteral("井");
    wellSheet.headers = {QStringLiteral("井"), QStringLiteral("类别"), QStringLiteral("名称"),
                         QStringLiteral("数量"), QStringLiteral("摘要")};
    PreviewDocService::WorkbookSheetPreview seismicSheet;
    seismicSheet.name = QStringLiteral("地震");
    seismicSheet.headers = {QStringLiteral("类别"), QStringLiteral("名称"), QStringLiteral("数量"),
                            QStringLiteral("摘要")};
    QSet<qlonglong> seismicSources;
    if (detail.empty()) {
      for (const std::string kind : {"curves", "intervals", "time_depth", "trajectories", "samples",
                                     "markers", "core_photos", "attachments"}) {
        std::vector<paleo::data::DataEntry> entries;
        if (!service.listData(kind, 0, entries, detail)) break;
        for (const auto &entry : entries) {
          const QString well = entry.wellId ? wellNames.value(entry.wellId, QString::number(entry.wellId))
                                            : QStringLiteral("未归井");
          wellSheet.rows.append({well, kindLabel(kind), text(entry.name),
                                 QString::number(entry.count), text(entry.detail)});
        }
      }
    }
    if (detail.empty()) {
      for (const std::string kind : {"volumes", "horizons"}) {
        std::vector<paleo::data::DataEntry> entries;
        if (!service.listData(kind, 0, entries, detail)) break;
        for (const auto &entry : entries) {
          seismicSources.insert(entry.sourceId);
          seismicSheet.rows.append({kindLabel(kind), text(entry.name),
                                    QString::number(entry.count), text(entry.detail)});
        }
      }
    }
    if (detail.empty()) {
      std::vector<paleo::data::SourceEntry> sources;
      if (service.listSources(sources, detail)) {
        for (const auto &entry : sources) {
          if ((entry.kind != "volume" && entry.kind != "horizon") || entry.status != "failed"
              || seismicSources.contains(entry.id)) continue;
          seismicSheet.rows.append({kindLabel(entry.kind), QFileInfo(text(entry.path)).fileName(),
                                    QStringLiteral("0"), text(entry.message)});
        }
      }
    }
    std::stable_sort(wellSheet.rows.begin(), wellSheet.rows.end(),
                     [](const QStringList &a, const QStringList &b) { return a.value(0) < b.value(0); });
    table->sheets = {wellSheet, seismicSheet};
    table->ok = detail.empty(); table->error = text(detail);
  }
  if (chart) {
    std::string chartError;
    const bool ok = chartFrom(service,source,*chart,chartError,selected,cancelled,query);
    if (!ok) detail = chartError;
    if (chartOk) *chartOk = ok && !chart->isEmpty();
  }
  if (error) *error = text(detail);
  return true;
}
}
bool PreviewDocService::areaPreviewWell(const QString &project, qlonglong wellId, WorkbookPreview *table,
    WellComposite::ComprehensiveWellData *chart, bool *chartOk, QString *error,
    const std::function<bool()> &cancelled,const AreaWellChartQuery *query) {
  if (table) *table = {};
  if (chart) *chart = {};
  if (chartOk) *chartOk = false;
  paleo::data::DataService service;
  std::string detail;
  if (wellId <= 0 || !service.openProjectReadOnly(paleo::area_model::directory(project).toUtf8().toStdString(), detail)) {
    if (error) *error = detail.empty() ? QStringLiteral("Invalid model well") : text(detail);
    if (table && error) table->error = *error;
    return false;
  }
  paleo::data::WellInfo info;
  QString wellName = QString::number(wellId);
  std::string infoError;
  if (service.readWellInfo(wellId, info, infoError)) wellName = text(info.wellName);
  if (table) {
    table->format = QStringLiteral("data_service");
    PreviewDocService::WorkbookSheetPreview wellSheet;
    wellSheet.name = QStringLiteral("井");
    wellSheet.headers = {QStringLiteral("井"), QStringLiteral("类别"), QStringLiteral("名称"),
                         QStringLiteral("数量"), QStringLiteral("摘要")};
    std::string tableError;
    for (const std::string kind : {"curves", "intervals", "time_depth", "trajectories", "samples",
                                   "markers", "core_photos", "attachments"}) {
      if (cancelled && cancelled()) break;
      std::vector<paleo::data::DataEntry> entries;
      if (!service.listData(kind, wellId, entries, tableError)) break;
      for (const auto &entry : entries)
        wellSheet.rows.append({wellName, kindLabel(kind), text(entry.name),
                               QString::number(entry.count), text(entry.detail)});
    }
    table->sheets = {wellSheet};
    table->ok = tableError.empty();
    table->error = text(tableError);
    if (!tableError.empty() && error) *error = table->error;
  }
  if (chart) {
    QString chartMessage;
    const bool drawn = readAreaWellChart(service,wellId,*chart,&chartMessage,cancelled,query);
    if (chartOk) *chartOk = drawn;
    if (!drawn && error && error->isEmpty()) *error = chartMessage;
  }
  return true;
}
bool PreviewDocService::areaPreviewAt(const QString &path, WorkbookPreview *table,
    WellComposite::ComprehensiveWellData *chart, bool *chartOk, QString *error) {
  paleo::data::DataService service; long long source = 0;
  const auto state = paleo::area_model::openSource(path, service, source, error);
  if (state == paleo::area_model::Read::Unbound) return false;
  if (state == paleo::area_model::Read::Ready) return fillPreview(service,source,table,chart,chartOk,error);
  if(table){*table={};if(error)table->error=*error;}
  if(chart)*chart={};if(chartOk)*chartOk=false;
  return true;
}
bool PreviewDocService::areaPreviewSource(const QString &project, qlonglong source, WorkbookPreview *table,
    WellComposite::ComprehensiveWellData *chart, bool *chartOk, QString *error, qlonglong selected,
    const std::function<bool()> &cancelled,const AreaWellChartQuery *query) {
  if(table)*table={};if(chart)*chart={};if(chartOk)*chartOk=false;
  paleo::data::DataService service;std::string detail;
  if(source<=0 || !service.openProjectReadOnly(paleo::area_model::directory(project).toUtf8().toStdString(),detail)) {
    if(error)*error=detail.empty()?QStringLiteral("Invalid model source"):text(detail);
    if(table&&error)table->error=*error;return false;
  }
  return fillPreview(service,source,table,chart,chartOk,error,selected,cancelled,query);
}

bool PreviewDocService::wellCompositeForWell(const QString &areaPath, qlonglong wellId,
    WellComposite::ComprehensiveWellData *out, QString *error) {
  if (!out || wellId <= 0) return false;
  *out = {};
  paleo::data::DataService service;std::string detail;
  if(!service.openProjectReadOnly(areaPath.toUtf8().toStdString(),detail)) {
    if(error)*error=QString::fromUtf8(detail);return false;
  }
  return readAreaWellChart(service,wellId,*out,error,{});
}

paleo::Result<DeviationTable> PreviewDocService::deviationAt(const QString &absPath) {
  return readDeviation(absPath);
}

VdbPropertyTablePreview PreviewDocService::vdbPropertyTableAt(const QString &absPath,
                                                              const QString &typeCode) {
  VdbPropertyTablePreview out;
  const auto res = paleo::io::vdbprops::readPropertyTableFile(absPath, typeCode);
  if (!res) { out.error = res.message(); return out; }
  const auto &t = res.value();
  out.ok = true;
  out.typeCode = t.typeCode;
  out.title = t.title;
  out.wellName = t.wellName;
  out.schemaSource = t.schemaSource;
  out.columns = t.columns;
  out.rows = t.rows;
  out.categoryCol = t.categoryCol;
  out.topDepthCol = t.topDepthCol;
  out.bottomDepthCol = t.bottomDepthCol;
  return out;
}

WaveletPreview PreviewDocService::waveletPreviewAt(const QString &absPath) {
  WaveletPreview out;
  QFile f(absPath);
  if (!f.open(QIODevice::ReadOnly)) { out.error = f.errorString(); return out; }
  if (f.size() > kMaxWaveletJsonBytes) {
    out.error = QStringLiteral("子波 JSON 文件过大（超过 %1 MB 上限）")
                    .arg(kMaxWaveletJsonBytes / (1024 * 1024));
    return out;
  }
  const QByteArray raw = f.readAll();
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
  if (pe.error != QJsonParseError::NoError || (!doc.isObject() && !doc.isArray())) {
    out.error = QStringLiteral("子波 JSON 格式无效：%1").arg(pe.errorString());
    return out;
  }
  const QJsonObject o = doc.isObject()
                            ? doc.object()
                            : (!doc.array().isEmpty() ? doc.array().first().toObject() : QJsonObject{});
  const bool isV2Standard = o.contains(QLatin1String("Wavelet_Name")) ||
                            o.contains(QLatin1String("Vec_Value")) ||
                            o.contains(QLatin1String("Sample_Rate"));
  if (isV2Standard) {
    const auto parsed = paleo::io::vdbgeo::parseVdbWaveletJson(QStringLiteral("VDB_2268"), raw);
    if (!parsed) { out.error = parsed.message(); return out; }
    const auto &w = parsed.value();
    out.name = w.waveletName.isEmpty() ? QFileInfo(absPath).completeBaseName() : w.waveletName;
    out.sampleIntervalMs = double(w.sampleRateMs);
    out.t0Ms = 0.0;
    out.amplitudeScale = 1.0;
    out.samples = w.samples;
    out.timesMs.reserve(w.samples.size());
    double peak = 0.0;
    for (int i = 0; i < w.samples.size(); ++i) {
      out.timesMs.append(out.t0Ms + i * out.sampleIntervalMs);
      peak = qMax(peak, std::abs(w.samples[i]));
    }
    out.peakAmplitude = peak;
  } else {
    out.name = o.value(QLatin1String("name")).toString(QFileInfo(absPath).completeBaseName());
    out.sampleIntervalMs = o.value(QLatin1String("sampleIntervalMs")).toDouble(0.0);
    out.t0Ms = o.value(QLatin1String("t0Ms")).toDouble(0.0);
    out.amplitudeScale = o.value(QLatin1String("amplitudeScale")).toDouble(0.0);
    const QJsonArray arr = o.value(QLatin1String("samples")).toArray();
    if (out.sampleIntervalMs <= 0.0 || arr.isEmpty()) {
      out.error = QStringLiteral("子波缺少合法的 sampleIntervalMs 或 samples");
      return out;
    }
    if (arr.size() > kMaxWaveletSamples) {
      out.error = QStringLiteral("子波 samples 过多（%1 > 上限 %2）").arg(arr.size()).arg(kMaxWaveletSamples);
      return out;
    }
    out.samples.reserve(arr.size());
    out.timesMs.reserve(arr.size());
    double peak = 0.0;
    for (int i = 0; i < arr.size(); ++i) {
      const double s = arr[i].toDouble(0.0);
      out.samples.append(s);
      out.timesMs.append(out.t0Ms + i * out.sampleIntervalMs);
      peak = qMax(peak, std::abs(s));
    }
    out.peakAmplitude = peak;
  }
  // 计算幅度谱（零填充 DFT，样本按 nFft 截断封顶，复杂度与文件大小解耦）
  int nFft = 256;
  while (nFft < out.samples.size() && nFft < 2048) nFft *= 2;
  const int half = nFft / 2;
  const double df = 1000.0 / (nFft * out.sampleIntervalMs);
  constexpr double kTwoPi = 6.28318530717958647692;
  double maxAmp = 0.0;
  double domFreq = 0.0;
  out.freqsHz.reserve(half + 1);
  out.amplitudes.reserve(half + 1);
  const int nSamples = std::min(static_cast<int>(out.samples.size()), nFft);
  for (int k = 0; k <= half; ++k) {
    double re = 0.0, im = 0.0;
    const double step = -kTwoPi * double(k) / double(nFft);
    for (int n = 0; n < nSamples; ++n) {
      const double ang = step * n;
      re += out.samples[n] * std::cos(ang);
      im += out.samples[n] * std::sin(ang);
    }
    const double mag = std::hypot(re, im);
    const double freq = k * df;
    out.freqsHz.append(freq);
    out.amplitudes.append(mag);
    if (mag > maxAmp) { maxAmp = mag; domFreq = freq; }
  }
  out.dominantFreqHz = domFreq;
  if (maxAmp > 0.0) {
    for (double &a : out.amplitudes) a /= maxAmp;
  }
  for (auto it = o.begin(); it != o.end(); ++it) {
    if (it.key() == QLatin1String("samples") || it.key() == QLatin1String("Vec_Value")) continue;
    out.metaLines.append(QStringLiteral("%1: %2").arg(it.key(), it.value().toVariant().toString()));
  }
  out.ok = true;
  return out;
}

FaultSummaryPreview PreviewDocService::faultSummaryAt(const QString &absPath,
                                                      const QString &typeCode) {
  FaultSummaryPreview out;
  QFile f(absPath);
  if (!f.open(QIODevice::ReadOnly)) { out.error = f.errorString(); return out; }
  if (f.size() > kMaxFaultJsonBytes) {
    out.error = QStringLiteral("断层 JSON 文件过大（超过 %1 MB 上限）")
                    .arg(kMaxFaultJsonBytes / (1024 * 1024));
    return out;
  }
  const QByteArray raw = f.readAll();
  const QString effectiveCode = typeCode.isEmpty() ? QStringLiteral("VDB_302") : typeCode;
  const auto parsed = paleo::io::vdbgeo::parseVdbFaultJson(effectiveCode, raw);
  if (parsed) {
    const auto &faults = parsed.value();
    out.ok = true;
    out.typeCode = effectiveCode;
    const bool isDepth = faults.first().verticalDomain == paleo::fault::VerticalDomain::Depth;
    out.verticalDomainLabel = isDepth ? QStringLiteral("深度域") : QStringLiteral("时间域 TWT");
    out.zUnit = faults.first().zUnit;
    out.faultCount = faults.size();
    for (const auto &fl : faults) {
      out.stickCount += fl.sticks.size();
      out.pointCount += fl.pointCount;
      for (const auto &st : fl.sticks) {
        double zLo = std::numeric_limits<double>::max(), zHi = std::numeric_limits<double>::lowest();
        for (const auto &pt : st.points) { zLo = std::min(zLo, pt.z); zHi = std::max(zHi, pt.z); }
        out.rows.append({fl.faultName, st.surveyOrLine.isEmpty() ? fl.surveyOrLine : st.surveyOrLine,
                         st.stickId, out.verticalDomainLabel,
                         QString::number(st.points.size()),
                         st.points.isEmpty() ? QString()
                                             : QStringLiteral("%1–%2 %3").arg(QString::number(zLo, 'f', 1),
                                                                              QString::number(zHi, 'f', 1),
                                                                              out.zUnit)});
      }
    }
    return out;
  }
  out.error = parsed.message();
  return out;
}
