// 层：功能
#include "sectionworkbench.h"
#include "../catalog/datacatalog.h"
#include "documentsession.h"
#include "services/sectionwellgeometry.h"
#include "catalog/wellavailability.h"
#include "services/wellreadiness.h"
#include "../domain/wellnumeric.h"
#include "../services/futuretask.h"
#include "derivedassets.h"
#include "io/projectwelllogread.h"
#include "io/wellfileparsers.h"
#include "services/welllogset.h"
#include "services/areawellchart.h"
#include "services/timedepthalignment.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QJsonParseError>
#include <QFutureWatcher>
#include <QHash>
#include <QSet>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringList>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <limits>

SectionWorkbench::SectionWorkbench(DataCatalog *catalog, QObject *parent)
    : QObject(parent), m_catalog(catalog) {
  syncProject();
}
void SectionWorkbench::setDocumentSession(paleo::document::DocumentSession *session) {
  m_document=session;
  if(session)connect(session,&paleo::document::DocumentSession::interpretationChanged,this,[this] {
    cancelPreviewData();emit alignmentsChanged();
  });
}
paleo::document::InterpretationSelection SectionWorkbench::sectionInterpretation(const QString &volumePath) const {
  auto result=m_document?m_document->interpretationSelection():paleo::document::InterpretationSelection{};
  if(!result.context || !result.error.isEmpty())return result;
  if(!result.context->targetVolume)result.error=tr("请为当前解释上下文选择目标地震体");
  else if(volumePath.isEmpty() || QDir::cleanPath(result.volume.path)!=QDir::cleanPath(volumePath))
    result.error=tr("当前地震视图与文档所选目标地震体不一致");
  return result;
}
paleo::document::RelationInput SectionWorkbench::timeDepthInput(const QString &id) const {
  return m_document?m_document->interpretationRelation(id,paleo::document::RelationKind::TimeDepth):m_timeDepthInputs.value(id);
}
QVariantMap SectionWorkbench::timeDepthAlignmentOptions(const QStringList &ids,QString *error) const {
  return paleo::timeDepthAlignmentOptions(m_catalog,ids,error);
}
bool SectionWorkbench::saveTimeDepthAlignment(const QVariantMap &selection,QString *error){
  if(!paleo::saveTimeDepthAlignment(m_catalog,selection,error))return false;
  cancelPreviewData();emit alignmentsChanged();return true;
}
void SectionWorkbench::requestPreviewData(std::function<void(const PreviewData &)> ready,bool includeSections) {
  m_previewReady = std::move(ready);
  m_previewIncludeSections=includeSections;
  ++m_previewGeneration;
  if (!m_catalog || !m_catalog->isOpen()) {
    auto callback=std::move(m_previewReady);
    if(callback)callback(PreviewData{});
    return;
  }
  if (m_previewRunning) { m_previewPending = true; return; }
  m_previewRunning = true; m_previewPending = false;
  const auto generation = m_previewGeneration;
  const auto sequence = m_catalog->mutationSeq();
  const QString path = m_catalog->catalogPath();
  auto snapshot = std::shared_ptr<DataCatalog>(m_catalog->createStagingCopy(QString()));
  const auto plan=m_document?m_document->captureInterpretationPlan():nullptr;
  m_previewStop = std::make_shared<std::atomic_bool>(false);
  const auto stop = m_previewStop;
  auto *watcher = new QFutureWatcher<PreviewData>(this);
  watcher->setObjectName("sectionWellPreviewWatcher");
  connect(watcher, &QFutureWatcherBase::finished, this,
          [this, watcher, generation, sequence, path, includeSections, stop] {
            const bool cancelled = stop->load() || watcher->future().isCanceled();
            const auto data = !cancelled && watcher->future().resultCount()
                                  ? watcher->result()
                                  : PreviewData{};
            watcher->deleteLater();
            m_previewRunning = false;
            if (!cancelled && generation == m_previewGeneration && m_catalog &&
                m_catalog->catalogPath() == path &&
                m_catalog->mutationSeq() == sequence) {
              auto ready = std::move(m_previewReady);
              m_previewReady = {};
              if (ready)
                ready(data);
            } else if (!cancelled && generation == m_previewGeneration &&
                       m_catalog && m_catalog->catalogPath() == path &&
                       m_previewReady) {
              m_previewPending = true; // 同目录数据已更新，重读最新快照
            } else if (cancelled && generation == m_previewGeneration) {
              m_previewReady = {};
            }
            if (m_previewPending)
            {
              // #415：并入的请求拿到的快照仍最新（同目录、序号未变）——在飞
              // 结果直接交付，不再整轮 staging 拷贝 + LAS/井重解析。
              if (!cancelled && m_previewReady && m_catalog &&
                  m_catalog->catalogPath() == path &&
                  m_catalog->mutationSeq() == sequence && includeSections==m_previewIncludeSections)
              {
                m_previewPending = false;
                auto ready = std::move(m_previewReady);
                m_previewReady = {};
                ready(data);
              }
              else if (m_previewReady)
              {
                requestPreviewData(std::move(m_previewReady),m_previewIncludeSections);
              }
              else
              {
                m_previewPending = false; // 无收者——重跑只会空烧
              }
            }
          });
  const auto future =
      QtConcurrent::run(paleo::tasks::pool(m_tasks), [snapshot, stop,includeSections,plan] {
        SectionWorkbench worker(snapshot.get());
        if(plan)worker.m_timeDepthInputs=plan->timeDepth;
        PreviewData data;data.wells=worker.wells(stop);
        if(includeSections) {
          data.sectionWells=worker.sectionWells(stop);
        }
        return data;
      });
  auto *task = paleo::tasks::track(m_tasks, watcher, future,
                                   tr("读取井震剖面测井数据"), true);
  if (task)
    connect(task, &PaleoTask::cancelAsked, watcher,
            [stop] { stop->store(true); });
  watcher->setFuture(future);
}
void SectionWorkbench::cancelPreviewData() {
  ++m_previewGeneration; m_previewPending = false; m_previewReady = {};
  if (m_previewStop) m_previewStop->store(true);
}
QString SectionWorkbench::projectDir() const {
  // PW-035：工程目录取 catalog 自报的根，不按 catalog.json 的目录深度倒推。
  return m_catalog ? m_catalog->projectDir() : QString();
}
void SectionWorkbench::syncProject() {
  const auto path = m_catalog ? m_catalog->catalogPath() : QString();
  if (path != m_catalogPath) {
    m_calibrations.clear();
    m_logs.clear();
    m_parentVersion.clear();
    m_catalogPath = path;
    m_calibrationLoadError.clear();
    QFile stored(QDir(projectDir()).filePath("artifacts/metadata/well_time_depth_alignment.json"));
    constexpr qint64 kMaxAlignmentJsonBytes = 16 * 1024 * 1024;
    if (!path.isEmpty() && stored.open(QIODevice::ReadOnly)) {
      // PW-035：坏 JSON 不静默当作「无标定」——如实记录，时深结果标为默认口径。
      const bool oversized = stored.size() > kMaxAlignmentJsonBytes;
      QJsonParseError pe{};
      const QJsonDocument doc = oversized ? QJsonDocument()
                                          : QJsonDocument::fromJson(stored.readAll(), &pe);
      if (oversized || pe.error != QJsonParseError::NoError || !doc.isObject()) {
        m_calibrationLoadError = tr("时深标定文件损坏（%1）：%2，已回退默认 2500 m/s")
                                     .arg(oversized ? QStringLiteral("文件过大") : pe.errorString(),
                                          stored.fileName());
        qWarning().noquote() << m_calibrationLoadError;
      } else {
        m_calibrations = doc.toVariant().toMap();
      }
    }
  }
  m_data.setCatalog(m_catalog, projectDir());
}
QVariantMap SectionWorkbench::calibration(const QString &id) const {
  auto c = m_calibrations.value(id).toMap();
  if (c.isEmpty())
    c = {{"constant", false}, {"velocity", 2500.0}, {"shift", 0.0},
         {"defaulted", true}}; // PW-035：调用方可如实标注默认标定
  return c;
}
seismic::TimeDepthModel SectionWorkbench::modelFor(const QString &id, bool md,
                                                   bool *ok,const QVector<TdSample> &samples,bool allowConstant,
                                                   std::size_t *dropped) const {
  const auto c = calibration(id);
  seismic::TimeDepthModel model(c.value("velocity").toDouble());
  *ok = allowConstant && c.value("constant").toBool();
  if (dropped) *dropped = 0;
  if (*ok)
    return model;
  std::vector<seismic::TdPoint> points;
  for (const auto &p : samples) {
    double d = md ? p.md : p.tvd;
    // 时间基准面以上的采样（确认 negated 口径后时间为负——海拔在零点之上）
    // 在地震时间域之外（体自 0ms 起，之上无同相轴可对），裁掉域外段再建
    // 严格表；不改值（#476：负时间进表即整表拒，由调用方守域）。
    if (std::isfinite(d) && std::isfinite(p.timeMs) && p.timeMs >= 0.0)
      points.push_back({d, p.timeMs});
  }
  // 与导入期建框架同一套归一化：时间回落的点剔除后建严格表，不再因一处回落整表
  // 被拒（HY 验收里 HZ19-3-2 的 826 行含 53 处回落即属此类）；剔除数回报给调用方。
  std::size_t removed = 0;
  const auto normalized = seismic::TimeDepthModel::normalizeCheckshots(points, &removed);
  if (dropped) *dropped = removed;
  *ok = model.setCheckshots(normalized);
  return model;
}
bool SectionWorkbench::setCalibration(const QString &id, bool constant,
                                      double velocity, double shift,
                                      QString *error) {
  syncProject();
  if (!m_catalog || m_catalog->entityById(id).entityType != QLatin1String("well") || !std::isfinite(velocity) ||
      velocity <= 100 || velocity >= 20000 || !std::isfinite(shift) ||
      std::abs(shift) > 10000) {
    if (error)
      *error = tr(
          "请选择有效井，速度需在 100–20000 m/s 之间，时间平移在 ±10000 ms 内");
    return false;
  }
  if (m_catalog->refusesWrites()) {
    if (error)
      *error = tr("工程为只读，不能保存时深校正");
    return false;
  }
  auto updated = m_calibrations;
  updated[id] = QVariantMap{
      {"constant", constant}, {"velocity", velocity}, {"shift", shift}};
  if (!storeCalibrations(updated, error))
    return false;
  m_calibrations = updated;
  cancelPreviewData();
  emit alignmentsChanged();
  return true;
}

bool SectionWorkbench::storeCalibrations(const QVariantMap &calibrations, QString *error) const {
  const auto bytes = QJsonDocument::fromVariant(calibrations).toJson();
  QSaveFile stored(QDir(projectDir()).filePath("artifacts/metadata/well_time_depth_alignment.json"));
  if (!stored.open(QIODevice::WriteOnly) || stored.write(bytes) != bytes.size() || !stored.commit()) {
    if (error)
      *error = tr("时深校正保存失败：%1").arg(stored.errorString());
    return false;
  }
  return true;
}

QString SectionWorkbench::wellForSource(const QString &path, const QString &name) {
  syncProject();
  if (!m_catalog || !m_catalog->isOpen())
    return {};
  for (const auto &version : m_catalog->versions())
    if (!path.isEmpty() && QDir::cleanPath(DataCatalog::resolvedVersionPath(projectDir(), version)) == QDir::cleanPath(path))
      for (const auto &link : m_catalog->linksForAsset(version.assetId))
        if (!link.unresolved && link.entityType == QLatin1String("well"))
          return link.entityId;
  QString found;
  for (const auto &well : m_catalog->entities(QStringLiteral("well")))
    if (!name.isEmpty() && well.name.compare(name, Qt::CaseInsensitive) == 0) {
      if (!found.isEmpty())
        return {}; // 同名井不能猜关联
      found = well.id;
    }
  return found;
}
QString SectionWorkbench::wellForModel(qlonglong modelWellId) const {
  if(!m_catalog || modelWellId<=0)return {};
  QString result;
  for(const auto &well:m_catalog->storedEntities("well"))
    if(well.extra.value("areaModelWellId").toLongLong()==modelWellId) {
      if(!result.isEmpty())return {};
      result=well.id;
    }
  return result;
}
QVariantList SectionWorkbench::wells(const std::shared_ptr<std::atomic_bool> &stop) {
  syncProject();
  QVariantList result;
  // 列表展示有曲线的井及其对齐诊断；真正井震叠加由 sectionWells 严格校验。
  const auto readiness = paleo::analysisReadiness(m_catalog, projectDir());
  for (const auto &w : m_data.wells()) {
    if (stop && stop->load()) return result;
    if(!readiness.value(w.id).hasCurves)continue;
    auto c = calibration(w.id);
    bool tvdOk = false, mdOk = false;
    const auto input=timeDepthInput(w.id);
    const auto samples=m_data.tdTableForSelection(w.id,input);
    const bool allowConstant=input.state==paleo::document::RelationInput::State::Unselected;
    modelFor(w.id,false,&tvdOk,samples,allowConstant);
    modelFor(w.id,true,&mdOk,samples,allowConstant);
    QString status =
        c.value("constant").toBool()
            ? tr("常速近似（需复核）")
            : (samples.isEmpty()
                   ? (readiness.value(w.id).hasTimeDepth?tr("有时深资料；对齐不可用：%1").arg(m_data.lastError()):tr("无时深资料；不叠加井道"))
                   : (!tvdOk && !mdOk
                          ? tr("时深表有效样点不足")
                          : (tvdOk && mdOk ? tr("时深表：TVD / MD")
                             : tvdOk       ? tr("仅 TVD；测井曲线缺 MD 对齐")
                                           : tr("仅 MD；TVD 分层不可对齐"))));
    QVariantList table;
    for (const auto &p : samples)
      table << QVariantMap{{"tvd", p.tvd}, {"md", p.md}, {"time", p.timeMs}, {"x",p.x},{"y",p.y},{"sourceZ",p.z}};
    if(m_catalog->entityById(w.id).extra.value("areaModelWellId").toLongLong()>0){
      if(mdOk&&!c.value("constant").toBool())status=tr("时深表：MD → TWT");
      seismic::SectionWellInfo geometry;geometry.requiresSpatialPath=true;geometry.surfaceX=w.surfaceX;geometry.surfaceY=w.surfaceY;
      attachSectionWellGeometry(geometry,samples,m_data.trajectoryFor(w.id),nullptr,nullptr,0);
      status+=QStringLiteral(" · ")+geometry.trajectoryStatus;c.insert("trajectorySource",geometry.trajectorySource);
      c.insert("trajectoryStatus",geometry.trajectoryStatus);
    }
    c.insert("id", w.id);
    c.insert("name", w.name);
    c.insert("status", status);
    c.insert("samples", table);
    c.insert("coordinates", (w.coordinateStatus == "ok" ||
                             w.coordinateStatus == "untransformed") &&
                                std::isfinite(w.surfaceX) &&
                                std::isfinite(w.surfaceY));
    result << c;
  }
  return result;
}
bool SectionWorkbench::mdTimeDepth(const QString &wellId,
                                   seismic::TimeDepthModel *model,
                                   double *shiftMs, QString *status, QString *timeReference) {
  syncProject();
  const auto c = calibration(wellId);
  bool ok = false;
  std::size_t dropped = 0;
  const auto input=timeDepthInput(wellId);
  const auto samples=m_data.tdTableForSelection(wellId,input);
  const auto m = modelFor(wellId,true,&ok,samples,input.state==paleo::document::RelationInput::State::Unselected,&dropped);
  if(timeReference)*timeReference=samples.isEmpty()?QString():samples.front().timeReference;
  if (!ok) {
    if (status)
      *status = samples.isEmpty()
                    ? (m_data.lastError().isEmpty()?tr("无时深表"):m_data.lastError())
                    : tr("时深表有效样点不足");
    return false;
  }
  if (model)
    *model = m;
  if (shiftMs)
    *shiftMs = input.state==paleo::document::RelationInput::State::Unselected?c.value("shift").toDouble():0.;
  if (status)
    *status =
        input.state==paleo::document::RelationInput::State::Unselected && c.value("constant").toBool()
            ? tr("常速校正")
            : (dropped ? tr("时深表（%1 个时间回落点未用）").arg(qulonglong(dropped)) : tr("时深表"));
  return true;
}
std::vector<glm::dvec2> SectionWorkbench::wellRoute(const QStringList &ids,
    QString *error,const std::vector<seismic::SectionWellInfo> *snapshot) {
  QHash<QString,glm::dvec2> heads;
  if(snapshot) {
    for(const auto &well:*snapshot)heads.insert(well.wellId,{well.surfaceX,well.surfaceY});
  } else {
    syncProject();
    for(const auto &well:m_data.wells())
      if(well.coordinateStatus=="ok" || well.coordinateStatus=="untransformed")
        heads.insert(well.id,{well.surfaceX,well.surfaceY});
  }
  std::vector<glm::dvec2> route;
  for (const auto &id : ids) {
    const auto it=heads.constFind(id);
    if (it==heads.constEnd() || !std::isfinite(it->x) || !std::isfinite(it->y)) {
      if (error)
        *error = tr("所选井缺少有效井口坐标");
      return {};
    }
    const auto p=it.value();
    if (route.empty() || glm::length(p - route.back()) > 1e-6)
      route.push_back(p);
  }
  if (route.size() < 2) {
    if (error)
      *error = tr("至少选择两口坐标不同的井（列表顺序即剖面顺序）");
    return {};
  }
  return route;
}
QStringList SectionWorkbench::spatiallyOrderedWells(const QStringList &ids,
                                                    const QString &mode) {
  syncProject();
  const QVector<wellsection::Well> wells = wellSnapWells();
  if (mode == QLatin1String("nearest"))
    return wellsection::orderWellsNearestNeighbor(ids, wells);
  if (mode == QLatin1String("pca"))
    return wellsection::orderWellsByPosition(ids, wells);
  return ids; // 未知 mode 原样返回（调用方拼错不改序）
}
QVector<wellsection::Well> SectionWorkbench::wellSnapWells(bool analysisOnly) {
  syncProject();
  QVector<wellsection::Well> out;
  // 路线取样只需要井位和曲线；时深条件在井道叠加时校验，不阻挡地震剖面路线。
  const auto readiness = paleo::analysisReadiness(m_catalog, projectDir());
  for (const auto &w : m_data.wells()) {
    if ((w.coordinateStatus != QLatin1String("ok") &&
         w.coordinateStatus != QLatin1String("untransformed")) ||
        !std::isfinite(w.surfaceX) || !std::isfinite(w.surfaceY))
      continue; // 与 wellRoute 同口径：无效坐标井不进吸附集
    if(analysisOnly&&!readiness.value(w.id).hasCurves)continue;
    wellsection::Well snap;
    snap.id = w.id;
    snap.name = w.name;
    snap.x = w.surfaceX;
    snap.y = w.surfaceY;
    out << snap;
  }
  return out;
}
std::vector<seismic::SectionWellInfo> SectionWorkbench::sectionWells(
    const std::shared_ptr<std::atomic_bool> &stop) {
  syncProject();
  std::vector<seismic::SectionWellInfo> result;
  // Spatial tracks need time/depth and position, not a log curve. Curve-only wells
  // retain their location for explicitly selected routes without inventing TWT.
  for (const auto &w : m_data.wells()) {
    if (stop && stop->load()) return result;
    if (w.coordinateStatus != "ok" && w.coordinateStatus != "untransformed")
      continue;
    seismic::SectionWellInfo out;
    const auto nativeId=m_catalog->entityById(w.id).extra.value("areaModelWellId").toLongLong();
    out.wellId = w.id;
    out.wellName = w.name;
    out.surfaceX = w.surfaceX;
    out.surfaceY = w.surfaceY;
    out.totalDepth = m_catalog->entityById(w.id).td;
    out.calibrated = true;
    out.requiresSpatialPath=nativeId>0;
    bool tvdOk = false, mdOk = false;
    const auto input=timeDepthInput(w.id);
    const auto timeDepthRows=m_data.tdTableForSelection(w.id,input,[&stop]{return stop && stop->load();});
    const bool allowConstant=input.state==paleo::document::RelationInput::State::Unselected;
    auto tvd = modelFor(w.id,false,&tvdOk,timeDepthRows,allowConstant), md = modelFor(w.id,true,&mdOk,timeDepthRows,allowConstant);
    // #916 在无时深表时一律提前返回，把已 setCalibration 的常速近似也裁掉，
    // 剖面工作台读不到曲线、也发不出「深度单位未知」。常速模型已就绪时
    // 应继续走曲线/分层加载（测试 unitFilesReachSectionWorkbench 覆盖此路径）。
    if ((!tvdOk && !mdOk) || (timeDepthRows.isEmpty() && !allowConstant)) {
      if(observedMdTimeIsMonotone(timeDepthRows)){
        out.timeReference=timeDepthRows.first().timeReference;out.alignmentStatus=tr("时深不能唯一反算");
        attachSectionWellGeometry(out,timeDepthRows,m_data.trajectoryFor(w.id),nullptr,nullptr,
            allowConstant?calibration(w.id).value("shift").toDouble():0.);
        result.push_back(std::move(out));continue; // Observed geometry only; no ambiguous inverse ties/curves.
      }
      out.alignmentStatus=m_data.lastError().isEmpty()?tr("缺少可用时深关系，仅显示井位"):m_data.lastError();
      out.requiresSpatialPath=true;out.trajectoryStatus=out.alignmentStatus;result.push_back(std::move(out));continue;
    }
    if(!timeDepthRows.isEmpty())out.timeReference=timeDepthRows.first().timeReference;
    const QVariantMap c = calibration(w.id);
    const double shift = allowConstant?c.value("shift").toDouble():0.;
    if(nativeId>0&&mdOk){out.mdTimeDepth=md;out.timeShiftMs=shift;}
    const double velocity = c.value("velocity").toDouble();
    out.alignmentStatus=allowConstant && c.value("constant").toBool()?tr("常速近似"):tr("时深表");
    bool partial = false;
    auto timeFor = [&](double d, bool useMd) {
      if (!std::isfinite(d))
        return qQNaN();
      if (useMd ? mdOk : tvdOk)
      {
        const double result = (useMd ? md : tvd).DepthToTwtMs(d) + shift;
        if (!std::isfinite(result))
          partial = true;
        return result;
      }
      partial=true;return qQNaN(); // Never manufacture the missing depth axis with a default velocity.
    };
    out.bottomTwtMs = timeFor(out.totalDepth, true);
    const auto survey = m_data.trajectoryFor(w.id);
    attachSectionWellGeometry(out,timeDepthRows,survey,mdOk?&md:nullptr,tvdOk?&tvd:nullptr,shift);
    WellParseReport topsReport;
    const auto tops = nativeId>0?QVector<WellTop>{}:m_data.topsFor(w.id, &topsReport);
    if (!topsReport.issues.isEmpty())
      out.alignmentStatus += tr(" · 分层文件读面：%1").arg(wellParseSummary(topsReport));
    for (const auto &t : tops) {
      seismic::WellTopItem top;
      top.topName = t.horizon;
      top.md = t.md;
      top.tvd = t.tvd;
      // 域回退（opt-02）：目标域时深模型缺席而该行另一域值在手时，经可用
      // 模型精确换算（与上方 trajTwt 同口径）；有可用模型时绝不把 TVD 值
      // 当深度喂常速模型；缺另一域关系时保留缺失。
      const bool preferMd = !std::isfinite(t.tvd);
      bool useMd = preferMd;
      double depth = preferMd ? t.md : t.tvd;
      if (!preferMd && !tvdOk && mdOk && std::isfinite(t.md)) {
        useMd = true;
        depth = t.md;
      } else if (preferMd && !mdOk && tvdOk && survey) {
        // MD 顶 + 仅 TVD 表：测斜换 TVD 后精确换算；无测斜不虚构。
        const double tvd = survey->tvdAt(t.md);
        if (std::isfinite(tvd)) {
          useMd = false;
          depth = tvd;
        }
      }
      top.twtMs = timeFor(depth, useMd);
      if (std::isfinite(top.twtMs))
        out.bottomTwtMs = std::isfinite(out.bottomTwtMs)
                              ? std::max(out.bottomTwtMs, top.twtMs)
                              : top.twtMs;
      out.tops.push_back(top);
    }
    QVector<WellCurveRef> curveIndex;QHash<QString,LasDoc> nativeDocs;
    if(nativeId>0){
      QVector<wellsection::Curve> curves;QString reason;
      AreaWellCurveWindow window;
      if(input.state==paleo::document::RelationInput::State::Selected && mdOk) {
        // Samples outside the selected relation have no time coordinate on this section.
        window.topMd=md.points().front().depthM;
        window.bottomMd=md.points().back().depthM;
      }
      readAreaWellSectionCurves(projectDir(),nativeId,{},curves,&reason,[&]{return stop&&stop->load();},window);
      if(!reason.isEmpty())out.alignmentStatus+=" · "+reason;
      for(const auto &curve:curves){
        const auto key=QStringLiteral("native:%1:%2").arg(nativeId).arg(nativeDocs.size());
        LasDoc doc;doc.ok=true;LasCurve depth,values;depth.name="MD";depth.unit="m";
        values.name=curve.sourceMnemonic;values.unit=curve.unit;
        for(float v:curve.depths)depth.values.append(v);for(float v:curve.values)values.values.append(v);
        doc.curves={depth,values};doc.curveNames={"MD",curve.sourceMnemonic};nativeDocs.insert(key,doc);
        WellCurveRef ref;ref.path=key;ref.sourceVersionId=key;ref.mnemonic=curve.sourceMnemonic;ref.column=1;curveIndex.append(ref);
      }
    }else curveIndex=WellLogSet::wellCurveIndex(m_catalog,projectDir(),w.id);
    auto &logs=nativeId>0?nativeDocs:m_logs;
    QStringList fileOrder;
    QHash<QString, QVector<WellCurveRef>> byFile;
    for (const WellCurveRef &ref : curveIndex) {
      const QString key =
          ref.sourceVersionId.isEmpty() ? ref.path : ref.sourceVersionId;
      if (key.isEmpty() || ref.path.isEmpty())
        continue;
      if (!byFile.contains(key))
        fileOrder.append(key);
      byFile[key].append(ref);
    }
    for (const QString &key : fileOrder) {
      const QVector<WellCurveRef> refs = byFile.value(key);
      if (refs.isEmpty())
        continue;
      const QString cacheKey = refs.first().sourceVersionId.isEmpty()
                                   ? key
                                   : refs.first().sourceVersionId;
      if (!logs.contains(cacheKey)) {
        // 遗留 P3：整份 LasDoc 按版本 id 常驻无上限（版本翻新后旧键永不
        // 释放，长会话内存单调涨）——64 条上限近似 LRU（对齐 wellsectionworkflow
        // kInterpParseCacheMaxEntries 口径）。
        while (logs.size() >= 64)
          logs.remove(logs.constBegin().key());
        LasDoc doc;
        LasHeaderInfo header;
        const auto &path = refs.first().path;
        const auto format = ProjectWellLogRead::detect(path);
        doc.ok = ProjectWellLogRead::parse(path, format, header, doc.curves, &doc.error);
        doc.curveNames = header.curveNames;
        if (doc.ok && format != WellLogFormat::Las && header.indexBasis != QLatin1String("MD")) {
          doc.ok = false;
          doc.curves.clear();
          doc.error = tr("剖面叠加需要 MD 测深，索引基准为 %1；请先完成深度转换")
              .arg(header.indexBasis.isEmpty() ? tr("未声明") : header.indexBasis);
        }
        logs.insert(cacheKey, doc);
      }
      const auto &doc = logs[cacheKey];
      if (!doc.ok || doc.curves.size() < 2) {
        // #480 P3-1：坏文件不再静默——解析失败写进对齐状态（同单位未知口径），
        // 剖面曲线缺失有感知。
        out.alignmentStatus += tr(" · 测井文件解析失败（%1），曲线未叠加：%2")
                                   .arg(QFileInfo(refs.first().path).fileName(), doc.error);
        continue;
      }
      const WellCurveRef *gr = nullptr;
      const WellCurveRef *first = nullptr;
      for (const WellCurveRef &ref : refs) {
        if (ref.column < 1 || ref.column >= doc.curves.size())
          continue;
        if (!first || ref.column < first->column)
          first = &ref;
        const bool columnGr =
            doc.curves.at(ref.column).name.compare("GR", Qt::CaseInsensitive) ==
            0;
        const bool mnemonicGr =
            ref.mnemonic.compare("GR", Qt::CaseInsensitive) == 0;
        if ((columnGr || mnemonicGr) && (!gr || ref.column < gr->column))
          gr = &ref;
      }
      const WellCurveRef *chosen = gr ? gr : first;
      if (!chosen)
        continue;
      const int column = chosen->column;
      const QString curveName = chosen->mnemonic;
      const auto &depths = doc.curves.at(0);
      const auto &values = doc.curves.at(column);
      const auto scaleToM = paleo::wellnumeric::depthScaleToMetres(depths.unit);
      if (!scaleToM) {
        out.alignmentStatus += tr(" · 深度单位未知（%1），曲线未叠加")
                                   .arg(depths.unit.trimmed().isEmpty() ? tr("空") : depths.unit);
        continue;
      }
      // 值单位：声波/密度族按词表换算到 µs/m / g/cc（合成记录、反演与子波
      // 提取的阻抗 Z=ρ·V 都按该口径计算；µs/ft 井不换算会给 3.28× 速度误差）。
      // 空单位 = 遗留数据无元数据，按 µs/m、g/cc 假设；未知非空单位拒绝该曲线。
      // 族判定取 @ 前基础助记符：跨文件重名曲线被限定为「AC@文件基名」，
      // 整名比较会让限定名静默绕过换算。
      double valueScale = 1.0;
      const QString baseMnemonic = seismic::baseCurveMnemonic(curveName);
      const bool isAcoustic = baseMnemonic.compare(QLatin1String("AC"), Qt::CaseInsensitive) == 0 ||
                              baseMnemonic.startsWith(QLatin1String("DT"), Qt::CaseInsensitive);
      const bool isDensity = baseMnemonic.compare(QLatin1String("DEN"), Qt::CaseInsensitive) == 0 ||
                             baseMnemonic.compare(QLatin1String("RHOB"), Qt::CaseInsensitive) == 0 ||
                             baseMnemonic.compare(QLatin1String("ZDEN"), Qt::CaseInsensitive) == 0;
      if (isAcoustic || isDensity) {
        const auto valueScaleOpt =
            isAcoustic ? paleo::wellnumeric::acousticScaleToUsPerM(values.unit)
                       : paleo::wellnumeric::densityScaleToGPerCc(values.unit);
        if (!valueScaleOpt) {
          out.alignmentStatus += tr(" · %1 单位未知（%2），曲线未叠加")
                                     .arg(curveName,
                                          values.unit.trimmed().isEmpty() ? tr("空") : values.unit);
          continue;
        }
        valueScale = *valueScaleOpt;
      }
      const double scale = *scaleToM;
      seismic::WellCurveItem curve;
      curve.curveName = curveName;
      const int size = std::min(depths.values.size(), values.values.size());
      const int step = std::max(1, size / 4000);
      float vMin = std::numeric_limits<float>::infinity();
      float vMax = -vMin;
      for (int i = 0; i < size; i += step) {
        const double d = depths.values[i] * scale, t = timeFor(d, true);
        const float sample = static_cast<float>(values.values[i] * valueScale);
        curve.depthsM.push_back(d);
        curve.twtMs.push_back(t);
        curve.values.push_back(paleo::wellnumeric::isNullCurveValue(sample)?qQNaN():sample);
        // 空值判定走 domain 权威口径（C.4 / #589）：此前这里硬编码第三套
        // 阈值——-9999.0 在 wellnumeric/welllogfacies 链是哨兵（判缺失），
        // 在这里却算合法样值并进 min/max 统计，把曲线量程压成 -9999。
        if (!paleo::wellnumeric::isNullCurveValue(sample))
        {
          vMin = std::min(vMin, sample);
          vMax = std::max(vMax, sample);
        }
        if (std::isfinite(t))
          out.bottomTwtMs =
              std::isfinite(out.bottomTwtMs) ? std::max(out.bottomTwtMs, t) : t;
      }
      curve.minVal = std::isfinite(vMin) ? vMin : 0.0f;
      curve.maxVal = vMax > curve.minVal ? vMax : curve.minVal + 1.0f;
      out.curves.push_back(curve);
    }
    if (partial && (mdOk || tvdOk))
      out.alignmentStatus += tr(" · 部分未对齐");
    result.push_back(out);
  }
  return result;
}
QVariantList SectionWorkbench::savedSections() const {
  QVariantList result;
  if (m_catalog)
    for (const auto &v : m_catalog->versions())
      if (v.extra.value("kind") == "section_session")
        result.prepend(
            QVariantMap{{"id", v.id},
                        {"name", m_catalog->assetById(v.assetId).displayName +
                                     tr(" · v%1").arg(v.versionNumber)}});
  return result;
}
bool SectionWorkbench::save(const QString &name,
                            const std::vector<glm::dvec2> &route,
                            const QString &seismicPath, const QString &horizon,
                            QString *error,const QStringList &wellIds) {
  syncProject();
  if (!m_catalog || !m_catalog->isOpen() || route.size() < 2 ||
      name.trimmed().isEmpty()) {
    if (error)
      *error = tr("请打开工程并生成剖面后命名保存");
    return false;
  }
  DerivedAssetRegistrar registrar(m_catalog, projectDir());
  auto staging =
      registrar.stage("section", name.trimmed(), "section.json", error);
  if (!staging.isValid())
    return false;
  QVariantList points;
  for (const auto &p : route)
    points << QVariantMap{{"x", p.x}, {"y", p.y}};
  QVariantMap data{{"kind", "section_session"},
                   {"route", points},
                   {"well_ids", wellIds},
                   {"calibrations", m_calibrations},
                   {"seismic_path", seismicPath},
                   {"horizon", horizon},
                   {"coordinate_unit", "m"}};
  QStringList parents = registrar.parentVersionIdsFor({seismicPath});
  if (!parents.isEmpty())
    data["seismic_version"] = parents.front();
  QVariantMap sources;
  for (const auto &link : m_catalog->links())
    if (link.entityType == "well" && link.isPrimary && !link.unresolved &&
        (link.role == "well_log" || link.role == "tops" ||
         link.role == "time_depth")) {
      const auto v = m_catalog->currentVersion(link.assetId);
      if (!v.id.isEmpty()) {
        parents << v.id;
        sources[link.entityId + ":" + link.role] = v.id;
      }
    }
  if (!m_parentVersion.isEmpty())
    parents << m_parentVersion;
  parents.removeDuplicates();
  data["sources"] = sources;
  QSaveFile file(staging.absolutePath);
  const auto bytes = QJsonDocument::fromVariant(data).toJson();
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() ||
      !file.commit()) {
    if (error)
      *error = file.errorString();
    return false;
  }
  if (!registrar.commit(staging, parents, "paleo:section", data, error))
    return false;
  m_parentVersion = staging.versionId;
  return true;
}
QVariantMap SectionWorkbench::restore(const QString &id, QString *error,
                                      const QString &activeSeismicPath) {
  syncProject();
  const auto v = m_catalog ? m_catalog->versionById(id) : CatalogVersion();
  if (v.extra.value("kind") != "section_session") {
    if (error)
      *error = tr("未找到保存的剖面版本");
    return {};
  }
  const auto sources = v.extra.value("sources").toMap();
  QVariantMap current;
  for (const auto &link : m_catalog->links())
    if (link.isPrimary && !link.unresolved)
      current[link.entityId + ":" + link.role] =
          m_catalog->currentVersion(link.assetId).id;
  for (auto it = sources.cbegin(); it != sources.cend(); ++it) {
    if (current.value(it.key()) != it.value()) {
      if (error)
        *error = tr("源数据版本已变化，请按当前数据重新生成剖面；保存版本保留原"
                    "始来源关系。");
      return {};
    }
  }
  auto result = v.extra;
  const auto seismic =
      m_catalog->versionById(v.extra.value("seismic_version").toString());
  if (!seismic.id.isEmpty())
    result["seismic_path"] =
        DataCatalog::resolvedVersionPath(projectDir(), seismic);
  if (!activeSeismicPath.isEmpty() &&
      QDir::cleanPath(activeSeismicPath) !=
          QDir::cleanPath(result.value("seismic_path").toString())) {
    if (error)
      *error = tr("此版本使用其他地震体，请先加载对应地震体：%1")
                   .arg(result.value("seismic_path").toString());
    return {};
  }
  const auto restored = v.extra.value("calibrations").toMap();
  if (!m_catalog->refusesWrites() && !storeCalibrations(restored, error))
    return {};
  m_calibrations = restored;
  m_parentVersion = id;
  emit alignmentsChanged();
  return result;
}

SectionWorkbench::~SectionWorkbench() { cancelPreviewData(); }
