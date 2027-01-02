// 层：功能
#include "vdbexchangeworkflow.h"

#include "../catalog/datacatalog.h"
#include "../io/vdbgeologyrecords.h"
#include "../io/vdbpropertyrecords.h"
#include "../io/vdbwellrecords.h"
#include "../metadata/paleoprojectfile.h"
#include "../services/projectdata.h"
#include "../services/vdbgateway.h"
#include "../services/welllogset.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>

#include <cmath>
#include <memory>
#include <optional>

namespace paleo::vdb {
namespace {
using LonLat = QPair<double, double>;
using paleo::io::vdbrecords::StratigraphyRow;
using paleo::io::vdbrecords::prefillBottomMd;

// 匿名命名空间里的自由函数拿不到类的 tr()：这里经编排的 tr() 翻译，调用处用 QT_TRANSLATE_NOOP
// 标出同一个 context（做法与理由同下载编排）。
QString text(const char *source) { return VdbExchangeWorkflow::tr(source); }
constexpr qint64 kMaxOutboundJsonBytes = 256LL * 1024 * 1024; // 出站 JSON 资产整读上限，防 OOM

bool has(double value) { return std::isfinite(value); }

// 井位坐标的单位（导入时记下的来源单位，不从工程坐标系推断）。度：X、Y 就是经纬度，不能再当投影坐标
// 写出去；英尺：一期不换算，也不写（适配器写出的 Coord_Units 是米）。
bool degreeUnit(const QString &unit) {
  const QString text = unit.trimmed().toLower();
  return text.startsWith(QLatin1String("deg")) || text == QStringLiteral("°") || text.contains(QStringLiteral("度"));
}
bool footUnit(const QString &unit) {
  const QString text = unit.trimmed().toLower();
  return text == QLatin1String("ft") || text == QLatin1String("feet") || text == QLatin1String("foot") ||
         text.contains(QStringLiteral("英尺"));
}

// 一口井上传要用的全部事实，一次读齐。都在工程线程上读（目录与井文件解析要求在目录所属的线程）。
struct WellFacts {
  ProjectWell well;
  CatalogEntity entity;
  LonLat position{qQNaN(), qQNaN()}; // 经纬度；NaN = 没有
  QVector<StratigraphyRow> layers;    // 层底已按“其下最近一个层顶”预填；没补上的仍是 NaN
  bool layersComplete = false;        // 预填之后是不是每一层都有层底
  std::optional<paleo::WellDeviationSurvey> survey;
  QString surveyError; // 空 = 没有井斜资料；非空 = 井斜文件读不出来
  QVector<TdSample> td;
  QVector<WellLogFile> logs;
};

// 经纬度（设计 §6.3）：井位带 projectLon / projectLat（导入时算好存下的）直接用；来源坐标本来就是度的，
// X、Y 就是经纬度；否则用工程大地参考由 X、Y 正算。都没有就是没有，不猜。
LonLat positionOf(const CatalogEntity &entity, const PaleoGeoreference *georeference) {
  bool hasLongitude = false, hasLatitude = false;
  const double longitude = entity.extra.value(QStringLiteral("projectLon")).toDouble(&hasLongitude);
  const double latitude = entity.extra.value(QStringLiteral("projectLat")).toDouble(&hasLatitude);
  if (hasLongitude && hasLatitude && has(longitude) && has(latitude)) return {longitude, latitude};
  // 来源坐标本来就是度的：X、Y 就是经纬度（范围不对的不算）。
  const QString unit = entity.extra.value(QStringLiteral("wellCoordinateUnit")).toString();
  if (degreeUnit(unit) && entity.hasSurface && has(entity.surfaceX) && has(entity.surfaceY) &&
      qAbs(entity.surfaceX) <= 180 && qAbs(entity.surfaceY) <= 90)
    return {entity.surfaceX, entity.surfaceY};
  double lonDeg = 0, latDeg = 0;
  if (georeference && georeference->isComplete() && entity.hasSurface &&
      applyGeoreference(*georeference, entity.surfaceX, entity.surfaceY, &lonDeg, &latDeg))
    return {lonDeg, latDeg};
  return {qQNaN(), qQNaN()};
}

// 井头坐标写在哪个坐标系：坐标状态是 ok 的，井位已经在工程坐标系里（导入器按大地参考换算过）；
// 没换算过的用它自己声明的来源坐标系。两处都没有时还有一种说得出的情形：工程的大地参考是从数据收养的
// 坐标系（kind 是 crs），而井位是导入时的原样——先下载进一个还没有大地参考的工程、之后工程才收养坐标系
// 的井就是这样。经纬度正是拿这个坐标系由 X、Y 正算的，所以 X、Y 也按它写。别的情况（局部网格的大地参考、
// 没有大地参考）说不出坐标系，不写 X/Y（适配器同样会拒）。
QString headCrs(const ProjectWell &well, const QString &projectCrs, const PaleoGeoreference *georeference) {
  if (well.coordinateStatus == QLatin1String("ok")) return projectCrs;
  if (!well.coordinateSystem.isEmpty()) return well.coordinateSystem;
  return georeference && georeference->isComplete() && georeference->kind == QLatin1String("crs") ? projectCrs
                                                                                                   : QString();
}

WellFacts loadWellFacts(const ProjectDataFacade &project, const DataCatalog &catalog, const ProjectWell &well,
                        const PaleoGeoreference *georeference) {
  WellFacts facts;
  facts.well = well;
  facts.entity = catalog.entityById(well.id);
  facts.position = positionOf(facts.entity, georeference);
  // Paleo 的分层只有层顶（WellTop），井筒名、地层级别、层底界都没有：井筒名预填井名，层底按
  // “其下最近一个层顶”预填（适配器的 prefillBottomMd），每口井最深的一层要用户补填。
  for (const WellTop &top : project.topsFor(well.id)) {
    StratigraphyRow row;
    row.well = well.name;
    row.wellbore = well.name;
    row.horizon = top.horizon;
    row.topMd = top.md;
    row.bottomMd = qQNaN();
    row.hasTvd = has(top.tvd);
    row.tvd = row.hasTvd ? top.tvd : 0;
    facts.layers.append(row);
  }
  facts.layersComplete = prefillBottomMd(&facts.layers);
  facts.survey = project.trajectoryFor(well.id, &facts.surveyError);
  facts.td = project.tdTableFor(well.id);
  facts.logs = WellLogSet::wellLogFiles(&catalog, catalog.projectDir(), well.id, nullptr);
  return facts;
}

// VDB_16 的必填是 MD、TVDSS、TWT。海拔垂深 Paleo 的时深读取面不直接给（TdSample 只有垂深 tvd 和
// 没带深度类型的来源 Z）：由补心海拔减垂深折算——垂深沿井口向下为正，海拔以海平面为零。折不出来
// 的行不生成记录（设计 §6.3）。这里先说清楚整口井的时深到底缺哪一样。
QString timeDepthProblem(const WellFacts &facts) {
  if (facts.td.isEmpty()) return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有时深"));
  const bool kbKnown = facts.entity.kbValue().has_value();
  bool anyTime = false, anyMd = false, anyTvd = false;
  int complete = 0;
  const bool hasSurvey = facts.survey && !facts.survey->isEmpty();
  for (const TdSample &sample : facts.td) {
    const bool hasTime = has(sample.timeMs);
    const bool hasMd = has(sample.md);
    const double tvd = (!has(sample.tvd) && hasMd && hasSurvey)
                           ? facts.survey->tvdAt(sample.md)
                           : sample.tvd;
    const bool hasTvd = has(tvd);
    anyTime = anyTime || hasTime;
    anyMd = anyMd || hasMd;
    anyTvd = anyTvd || hasTvd;
    if (hasTime && hasMd && hasTvd && kbKnown) ++complete;
  }
  if (complete > 0) return {};
  if (!anyTime) return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "时深表没有时间"));
  if (!anyMd) return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "时深表没有 MD"));
  if (!kbKnown) return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井没有补心海拔，算不出海拔垂深"));
  if (!anyTvd) return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "时深表没有垂深，算不出海拔垂深"));
  return text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "时深表没有同一行同时具备时间、MD 与垂深"));
}

QVector<VdbExchangeWorkflow::OutboundSample> samplesOf(const WellFacts &facts) {
  QVector<VdbExchangeWorkflow::OutboundSample> out;
  const auto kb = facts.entity.kbValue();
  if (!kb) return out;
  const bool hasSurvey = facts.survey && !facts.survey->isEmpty();
  for (const TdSample &sample : facts.td) {
    if (!has(sample.timeMs) || !has(sample.md)) continue;
    const double tvd = (!has(sample.tvd) && hasSurvey)
                           ? facts.survey->tvdAt(sample.md)
                           : sample.tvd;
    if (!has(tvd)) continue;
    VdbExchangeWorkflow::OutboundSample row;
    row.twtMs = sample.timeMs;
    row.tvdss = *kb - tvd;
    row.hasTvd = true;
    row.tvd = tvd;
    row.hasMd = true;
    row.md = sample.md;
    out.append(row);
  }
  return out;
}
} // namespace

paleo::Result<QVector<VdbExchangeWorkflow::Uploadable>> VdbExchangeWorkflow::listUploadable() const {
  QVector<Uploadable> out;
  if (!hasProject())
    return paleo::Result<QVector<Uploadable>>::error(
        QStringLiteral("vdb_project_not_open"),
        text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有打开的工程")),
        {{QStringLiteral("operation"), QStringLiteral("listUploadable")}});
  const QString noPosition =
      text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "缺经纬度：工程未设置大地参考或井位无坐标"));
  for (const ProjectWell &well : m_project->wells()) {
    const WellFacts facts = loadWellFacts(*m_project, *m_catalog, well, m_georeference.get());
    const bool positioned = has(facts.position.first) && has(facts.position.second);
    const auto add = [&out, &well](const char *dataset, const QString &label, const QString &reason) {
      Uploadable item;
      item.wellId = well.id;
      item.wellName = well.name;
      item.wellboreName = well.name; // Paleo 的分层没有井筒名：预填井名，清单里可改
      item.dataset = QString::fromLatin1(dataset);
      item.displayName = well.name + QLatin1Char(' ') + label;
      item.available = reason.isEmpty();
      item.reason = reason;
      out.append(item);
    };
    QString headReason;
    if (!facts.entity.hasSurface || !has(well.surfaceX) || !has(well.surfaceY))
      headReason = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "缺井位坐标"));
    else if (footUnit(well.coordinateUnit))
      headReason = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井位坐标的单位是 %1，一期只上传米制和经纬度"))
                         .arg(well.coordinateUnit);
    else if (!positioned)
      headReason = noPosition;
    else if (!degreeUnit(well.coordinateUnit) && headCrs(well, m_projectCrs, m_georeference.get()).isEmpty())
      headReason = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow",
                                          "缺坐标系：工程没有设置坐标系，井位也没有声明来源坐标系"));
    add("VDB_1", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井头")), headReason);
    add("VDB_3", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "分层")),
        facts.layers.isEmpty()
            ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有分层"))
            : (positioned ? QString() : noPosition));
    QString surveyReason;
    if (!facts.survey || facts.survey->isEmpty())
      surveyReason = facts.surveyError.isEmpty()
                         ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有井斜"))
                         : facts.surveyError;
    add("VDB_4", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井斜")), surveyReason);
    add("VDB_16", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "时深")), timeDepthProblem(facts));
    add("VDB_5", text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "测井")),
        facts.logs.isEmpty() ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有测井")) : QString());
  }
  // 扩展工区资产（井属性表、断层、断层多边形、层位/网格、地震体、子波）
  const auto defaultCodeForType = [](const QString &type, const QString &path) -> QString {
    if (type == QLatin1String("seismic")) return QStringLiteral("VDB_2067");
    if (type == QLatin1String("wavelet")) return QStringLiteral("VDB_2268");
    if (type == QLatin1String("fault") || type == QLatin1String("fault_set") || type == QLatin1String("fault_surface"))
      return QStringLiteral("VDB_302");
    if (type == QLatin1String("horizon")) {
      const QString lower = path.toLower();
      if (lower.endsWith(QLatin1String(".grid")) || lower.endsWith(QLatin1String(".zmap")) ||
          lower.endsWith(QLatin1String(".zmap+grid"))) {
        return lower.contains(QStringLiteral("depth")) ? QStringLiteral("VDB_306") : QStringLiteral("VDB_305");
      }
      return QStringLiteral("VDB_313");
    }
    if (type == QLatin1String("geojson")) return QStringLiteral("VDB_2208");
    return {};
  };
  for (const CatalogAsset &asset : m_catalog->assets()) {
    const CatalogVersion ver = m_catalog->currentVersion(asset.id);
    if (ver.id.isEmpty()) continue;
    const QString abs = DataCatalog::resolvedVersionPath(m_catalog->projectDir(), ver);
    QString code = ver.extra.value(QStringLiteral("vdb")).toMap().value(QStringLiteral("typeCode")).toString();
    if (code.isEmpty()) code = defaultCodeForType(asset.type, abs);
    const bool isExtended = asset.type == QLatin1String("vdb_table") || asset.type == QLatin1String("wavelet") ||
                            asset.type == QLatin1String("seismic") || asset.type == QLatin1String("horizon") ||
                            asset.type == QLatin1String("fault") || asset.type == QLatin1String("fault_set") ||
                            asset.type == QLatin1String("fault_surface") ||
                            (asset.type == QLatin1String("geojson") &&
                             (code == QLatin1String("VDB_308") || code == QLatin1String("VDB_2208")));
    if (!isExtended || code.isEmpty()) continue;
    Uploadable row;
    row.wellId = QStringLiteral("asset:") + asset.id;
    row.wellName = asset.displayName.isEmpty() ? asset.id : asset.displayName;
    row.dataset = code;
    row.displayName = QStringLiteral("%1 (%2)").arg(row.wellName, code);
    if (code == QLatin1String("VDB_308") || code == QLatin1String("VDB_314") || code == QLatin1String("VDB_504")) {
      row.available = false;
      row.reason = code == QLatin1String("VDB_504")
                       ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow",
                                                "沉积相(VDB_504)格式待平台确认，暂不支持上传"))
                       : text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow",
                                                "A01/A02 规范中该数据集上传方向待平台确认"));
    } else {
      row.available = QFileInfo::exists(abs);
      if (!row.available)
        row.reason = text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "源文件不存在"));
    }
    out.append(row);
  }
  return paleo::Result<QVector<Uploadable>>::ok(out);
}

VdbExchangeWorkflow::UploadPreparation
VdbExchangeWorkflow::prepareUpload(const QVector<Uploadable> &chosen) const {
  UploadPreparation out;
  const auto all = listUploadable().valueOr(QVector<Uploadable>());
  // 每口井的事实只读一次。
  QHash<QString, std::shared_ptr<WellFacts>> loaded;
  const auto factsOf = [this, &loaded](const QString &wellId) -> const WellFacts * {
    if (!loaded.contains(wellId)) {
      for (const ProjectWell &well : m_project->wells()) {
        if (well.id != wellId) continue;
        loaded.insert(wellId, std::make_shared<WellFacts>(
                                  loadWellFacts(*m_project, *m_catalog, well, m_georeference.get())));
        break;
      }
      if (!loaded.contains(wellId)) return nullptr;
    }
    return loaded.value(wellId).get();
  };
  for (const Uploadable &entry : chosen) {
    UploadItemInput item;
    item.wellId = entry.wellId;
    item.wellName = entry.wellName;
    item.wellboreName = entry.wellboreName;
    item.dataset = entry.dataset;
    item.displayName = entry.displayName;
    item.objectName = entry.wellName;
    item.projectName = projectName();
    if (entry.wellId.startsWith(QLatin1String("asset:")) && hasProject()) {
      const QString assetId = entry.wellId.mid(6);
      const CatalogVersion ver = m_catalog->currentVersion(assetId);
      const QString abs = ver.id.isEmpty() ? QString() : DataCatalog::resolvedVersionPath(m_catalog->projectDir(), ver);
      if (ver.id.isEmpty() || !QFileInfo::exists(abs)) {
        out.refused << text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "资产 %1：源文件不存在")).arg(entry.wellName);
        continue;
      }
      if (entry.dataset == QLatin1String("VDB_308") || entry.dataset == QLatin1String("VDB_314") ||
          entry.dataset == QLatin1String("VDB_504")) {
        out.refused << text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "资产 %1：上传方向待平台确认")).arg(entry.wellName);
        continue;
      }
      item.versionId = ver.id;
      item.filePath = abs;
      item.bytes = QFileInfo(abs).size();
      out.items.append(item);
      continue;
    }
    // 以现在的工程为准重新看一遍能不能传：选好之后工程可能变过。
    const Uploadable *current = nullptr;
    for (const Uploadable &candidate : all)
      if (candidate.wellId == entry.wellId && candidate.dataset == entry.dataset) current = &candidate;
    const WellFacts *facts = hasProject() ? factsOf(entry.wellId) : nullptr;
    if (!facts || !current || !current->available) {
      out.refused << text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井 %1：%2"))
                         .arg(entry.wellName, current ? current->reason : text(QT_TRANSLATE_NOOP(
                                                  "paleo::vdb::VdbExchangeWorkflow", "工程里已经没有这口井")));
      continue;
    }
    if (entry.dataset == "VDB_5") {
      // 一口井的测井有几个文件就是几条：平台上每个资源带一个文件。
      for (const WellLogFile &file : facts->logs) {
        item.versionId = file.versionId;
        item.displayName = QFileInfo(file.path).fileName();
        item.filePath = file.path;
        item.bytes = QFileInfo(file.path).size();
        out.items.append(item);
      }
      continue;
    }
    item.filePath = entry.wellName + QLatin1Char('_') + entry.dataset + QStringLiteral(".json");
    if (entry.dataset == "VDB_3") {
      QStringList missing;
      for (const StratigraphyRow &row : facts->layers)
        if (!has(row.bottomMd)) missing << row.horizon;
      item.unfilledLayers = missing;
      if (!missing.isEmpty())
        out.blockers << text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井 %1 分层：缺层底 MD（%2）"))
                             .arg(entry.wellName, missing.join(QStringLiteral("、")));
    }
    out.items.append(item);
  }
  return out;
}

VdbExchangeWorkflow::UploadPreparation VdbExchangeWorkflow::prepareAllUploadable() const {
  QVector<Uploadable> available;
  for (const Uploadable &entry : listUploadable().valueOr(QVector<Uploadable>()))
    if (entry.available) available.append(entry);
  return prepareUpload(available);
}

QVector<VdbPreviewFile> VdbExchangeWorkflow::previewUploads(const QVector<UploadItemInput> &items) const {
  QVector<VdbPreviewFile> files;
  files.reserve(items.size());
  for (const UploadItemInput &item : items) {
    const paleo::Result<QString> preview = previewUpload(item);
    VdbPreviewFile row;
    row.id = item.wellId + QLatin1Char(':') + item.dataset + QLatin1Char(':') + item.versionId;
    row.name = item.displayName;
    row.fileName = item.filePath.isEmpty() ? item.displayName : QFileInfo(item.filePath).fileName();
    row.content = preview.valueOr(QString());
    row.error = preview.message();
    row.ok = preview.hasValue();
    files.append(std::move(row));
  }
  return files;
}

std::optional<VdbExchangeWorkflow::OutboundSource>
VdbExchangeWorkflow::outboundSource(const UploadItemInput &item, QString *reason) const {
  if (reason) reason->clear();
  const auto refuse = [reason](const QString &why) {
    if (reason) *reason = why;
    return std::nullopt;
  };
  if (!hasProject()) return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有打开的工程")));
  if (item.wellId.trimmed().isEmpty())
    return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "上传条目缺少井 ID")));
  if (item.wellId.startsWith(QLatin1String("asset:"))) {
    const QString assetId = item.wellId.mid(6);
    const CatalogVersion ver = m_catalog->currentVersion(assetId);
    const QString abs = ver.id.isEmpty() ? QString() : DataCatalog::resolvedVersionPath(m_catalog->projectDir(), ver);
    if (ver.id.isEmpty() || !QFileInfo::exists(abs))
      return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "资产源文件不存在")));
    if (item.dataset == QLatin1String("VDB_308") || item.dataset == QLatin1String("VDB_314") ||
        item.dataset == QLatin1String("VDB_504"))
      return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "A01/A02 规范中该数据集上传方向待平台确认")));
    if (item.dataset == QLatin1String("VDB_2268")) {
      QFile wf(abs);
      if (!wf.open(QIODevice::ReadOnly)) return refuse(wf.errorString());
      if (wf.size() > kMaxOutboundJsonBytes) return refuse(QStringLiteral("子波文件过大"));
      const auto parsed = paleo::io::vdbgeo::parseVdbWaveletJson(item.dataset, wf.readAll());
      if (!parsed) return refuse(parsed.message());
    } else if (paleo::io::vdbgeo::isVdbHorizonGridCode(item.dataset)) {
      QFile gf(abs);
      if (!gf.open(QIODevice::ReadOnly)) return refuse(gf.errorString());
      const QByteArray head = gf.peek(256);
      gf.close();
      if (paleo::io::vdbgeo::looksLikeZmapGrid(head, abs)) {
        const auto zmap = VdbGateway::decodeZmapGrid(item.dataset, abs);
        if (!zmap) return refuse(zmap.message());
      }
    }
    OutboundSource src;
    src.typeCode = item.dataset;
    src.well = item.wellName;
    src.wellbore = item.wellboreName;
    src.assetPath = abs;
    src.georef = m_georeference;
    return src;
  }
  WellFacts facts;
  for (const ProjectWell &well : m_project->wells()) {
    if (well.id != item.wellId) continue;
    facts = loadWellFacts(*m_project, *m_catalog, well, m_georeference.get());
    break;
  }
  if (facts.well.id.isEmpty())
    return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "工程里没有井 %1"))
                      .arg(item.wellName.trimmed().isEmpty() ? item.wellId : item.wellName));
  if (!item.wellName.trimmed().isEmpty() && item.wellName != facts.well.name)
    return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow",
                                         "井 %1 与当前工程井名 %2 不一致，请刷新上传清单"))
                      .arg(item.wellName, facts.well.name));
  const QString name = facts.well.name;
  const QString dataset = item.dataset;
  OutboundSource source;
  source.typeCode = dataset;
  source.well = name;
  source.wellbore = item.wellboreName.trimmed().isEmpty() ? name : item.wellboreName.trimmed();
  source.longitude = facts.position.first;
  source.latitude = facts.position.second;
  source.georef = m_georeference;
  if (dataset == QLatin1String("VDB_5")) {
    // 要哪一个文件：指定了版本号就是它；没指定就是主文件，没有主文件时取第一个。
    const WellLogFile *log = nullptr;
    for (const WellLogFile &file : facts.logs) {
      if (!item.versionId.isEmpty() && file.versionId == item.versionId) log = &file;
      else if (item.versionId.isEmpty() && file.isPrimary) log = &file;
    }
    if (!log && item.versionId.isEmpty() && !facts.logs.isEmpty()) log = &facts.logs.first();
    if (!log) return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "工程里没有这个测井文件")));
    source.logPath = log->path;
    source.logName = QFileInfo(log->path).fileName();
    source.logIsLas = log->format == QLatin1String("las");
    // 不是 LAS 原件的要转 LAS 2.0。LAS 的 DEPT 是测深：深度基准不是 MD 的转出来是错的，不转。
    if (!source.logIsLas && !log->indexBasis.isEmpty() && log->indexBasis != QLatin1String("MD"))
      return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "测井的深度基准是 %1，不是 MD，一期不转 LAS"))
                        .arg(log->indexBasis));
    return source;
  }
  if (dataset == QLatin1String("VDB_1")) {
    if (!facts.entity.hasSurface) return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "缺井位坐标")));
    source.geographic = degreeUnit(facts.well.coordinateUnit);
    if (footUnit(facts.well.coordinateUnit))
      return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "井位坐标的单位是 %1，一期只上传米制和经纬度"))
                    .arg(facts.well.coordinateUnit));
    if (!source.geographic) {
      source.crs = headCrs(facts.well, m_projectCrs, m_georeference.get());
      if (source.crs.isEmpty())
        return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow",
                                             "缺坐标系：工程没有设置坐标系，井位也没有声明来源坐标系")));
    }
    source.hasHead = true;
    source.x = facts.well.surfaceX;
    source.y = facts.well.surfaceY;
    if (const auto kb = facts.entity.kbValue()) source.kb = *kb;
    if (const auto td = facts.entity.tdValue()) source.td = *td;
    return source;
  }
  if (dataset == QLatin1String("VDB_3")) {
    if (facts.layers.isEmpty()) return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有分层")));
    if (!has(source.longitude) || !has(source.latitude))
      return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "缺经纬度：工程未设置大地参考或井位无坐标")));
    source.strataLevel = item.strataLevel.trimmed().isEmpty() ? QStringLiteral("组") : item.strataLevel.trimmed();
    // 用户补填的层底只落到没补上的层；预填得出来的（其下最近一个层顶）不动。
    const double fill = item.hasBottomMd ? item.bottomMd : qQNaN();
    for (const StratigraphyRow &row : facts.layers) {
      OutboundLayer layer;
      layer.name = row.horizon;
      layer.topMd = row.topMd;
      layer.bottomMd = has(row.bottomMd) ? row.bottomMd : fill;
      layer.hasTvd = row.hasTvd;
      layer.tvd = row.tvd;
      source.layers.append(layer);
    }
    return source;
  }
  if (dataset == QLatin1String("VDB_4")) {
    if (!facts.survey || facts.survey->isEmpty())
      return refuse(facts.surveyError.isEmpty() ? text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "没有井斜"))
                                                : facts.surveyError);
    for (const paleo::DeviationStation &station : facts.survey->stations()) {
      OutboundStation row;
      row.md = station.md;
      row.incl = station.inclinationDeg;
      row.azim = station.azimuthDeg;
      source.stations.append(row);
    }
    return source;
  }
  if (dataset == QLatin1String("VDB_16")) {
    source.samples = samplesOf(facts);
    if (source.samples.isEmpty()) return refuse(timeDepthProblem(facts));
    return source;
  }
  return refuse(text(QT_TRANSLATE_NOOP("paleo::vdb::VdbExchangeWorkflow", "不支持上传的数据集 %1")).arg(dataset));
}
} // namespace paleo::vdb
