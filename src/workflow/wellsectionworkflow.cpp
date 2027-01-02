// 层：功能
#include "wellsectionworkflow.h"
#include "documentsession.h"
#include "../qgis/wellattributestore.h"
#include "algorithms/faultsurface/faultsurface.h"
#include "catalog/datacatalog.h"
#include "catalog/wellavailability.h"
#include "domain/faultset.h"
#include "domain/wellnumeric.h"
#include "io/cuttingsdoc.h"
#include "io/lasalias.h"
#include "io/lascache.h"
#include "io/lasdoc.h"
#include "io/projectwelllogread.h"
#include "io/wellfileparsers.h"
#include "metadata/faultsetstore.h"
#include "sectionworkbench.h"
#include "services/imagelod.h"
#include "services/paleotaskservice.h"
#include "services/seismictaskservice.h"
#include "services/seismicdataaccess.h"
#include "services/welllogset.h"
#include "services/wellreadiness.h"
#include "services/areawellchart.h"
#include "services/wellsectioncorrelation.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <optional>

// 一次 request 的共享产物：计划步填井身/分层/时深 + 曲线计划，worker 步
// 只补曲线数据体（catalog 只在其所属线程触）。
struct WellSectionWorkflow::Shared {
  QString project;QStringList mnemonics;QHash<int,qlonglong> nativeWells;
  paleo::document::InterpretationSelection interpretation;
  std::shared_ptr<DataCatalog> catalog;
  QHash<int,paleo::document::RelationInput> selectedTimeDepth;
  QVector<wellsection::Well> wells;
  QStringList warnings;
  struct Entry {
    int wellIndex = -1;
    QString requested;
    WellCurveRef ref;
  };
  QVector<Entry> entries;
  QVector<std::optional<wellsection::Curve>> curves; // 与 entries 同序
  // 图片道清单（GUI 步收集，任务线程装载）：井 id → 待装图片。装载按
  // imagelod 缩略级（LOD 口径：原图驻磁盘按需全载）。
  struct PendingImage {
    QString path;
    double depthMd = 0.0;
    QString caption;
    QString assetId;
  };
  QHash<QString, QVector<PendingImage>> pendingImages;
};

namespace {
bool usableCoords(const ProjectWell &w) {
  return (w.coordinateStatus == QLatin1String("ok") ||
          w.coordinateStatus == QLatin1String("untransformed")) &&
         std::isfinite(w.surfaceX) && std::isfinite(w.surfaceY);
}

// 曲线选择：1) ref.mnemonic 大小写不敏感精确匹配，canonical 优先；
// 2) 规范名归一后同 canonical（别名命中，索引序取先）。
const WellCurveRef *pickCurveRef(const QVector<WellCurveRef> &index,
                                 const QString &requested) {
  const WellCurveRef *exact = nullptr;
  for (const WellCurveRef &ref : index) {
    if (ref.mnemonic.compare(requested, Qt::CaseInsensitive) != 0)
      continue;
    if (ref.canonical)
      return &ref;
    if (!exact)
      exact = &ref;
  }
  if (exact)
    return exact;
  const QString want = LasAliasMap::shared().canonicalCurve(requested);
  for (const WellCurveRef &ref : index)
    if (LasAliasMap::shared().canonicalCurve(ref.mnemonic) == want)
      return &ref;
  return nullptr;
}

struct GapBatch {
  int pending = 0;
  bool armed = false;
};
} // namespace

WellSectionWorkflow::WellSectionWorkflow(DataCatalog *catalog,
                                         QObject *parent)
    : QObject(parent), m_catalog(catalog) {
  qRegisterMetaType<QVector<wellsection::Well>>();
  qRegisterMetaType<wellsection::SeismicStrip>();
}

WellSectionWorkflow::~WellSectionWorkflow() { cancel(); }
void WellSectionWorkflow::setDocumentSession(paleo::document::DocumentSession *session) {
  m_document=session;
  if(session)connect(session,&paleo::document::DocumentSession::interpretationChanged,this,&WellSectionWorkflow::cancel);
}

void WellSectionWorkflow::setTaskService(PaleoTaskService *svc) {
  m_tasks = svc;
}
void WellSectionWorkflow::setSeismicTaskService(
    seismic::SeismicTaskService *svc) {
  m_seismicTasks = svc;
}
void WellSectionWorkflow::setSectionWorkbench(SectionWorkbench *wb) {
  m_workbench = wb;
}

void WellSectionWorkflow::setFaultSetStore(FaultSetStore *store) {
  m_faultStore = store;
}

WellSectionWorkflow::FaultProjection WellSectionWorkflow::faultProjection(
    const QVector<wellsection::Well> &wells) const {
  FaultProjection out;
  if (!m_faultStore) {
    out.status = tr("工程未打开，断层解释不可用");
    return out;
  }
  if (wells.size() < 2) {
    out.status = tr("两口以上的井才能投绘断层");
    return out;
  }
  paleo::fault::FaultSet set;
  QString err;
  if (!m_faultStore->load(set, &err)) {
    out.status = err.isEmpty() ? tr("断层解释读取失败") : err;
    return out;
  }
  if (set.faultCount() == 0) {
    out.status = tr("工程内无断层解释");
    return out;
  }
  QVector<QPair<double, double>> path;
  for (const wellsection::Well &w : wells) {
    if (!w.hasCoordinates()) {
      out.status = tr("井位坐标不全，断层未投绘");
      return out;
    }
    path.push_back({w.x, w.y});
  }
  for (const paleo::fault::Fault &f : set.faults()) {
    if (!f.visible || f.surface.isEmpty())
      continue;
    const paleo::faultsurf::SectionCut cut =
        paleo::faultsurf::intersectSurfaceWithPolyline(f.surface, path);
    if (!cut.ok())
      continue;
    wellsection::FaultTrace trace;
    trace.faultName = f.name;
    for (const paleo::faultsurf::SectionHit &h : cut.hits)
      trace.points.push_back({h.traceFrac, h.z});
    out.traces.push_back(trace);
  }
  if (out.traces.isEmpty())
    out.status = tr("断面不穿过剖面井径");
  return out;
}

QString WellSectionWorkflow::projectDir() const {
  return m_catalog ? QDir::cleanPath(m_catalog->catalogPath() + "/../../..")
                   : QString();
}

void WellSectionWorkflow::syncData() const {
  m_data.setCatalog(m_catalog, projectDir());
}

QVector<WellSectionWorkflow::WellChoice>
WellSectionWorkflow::wellChoices() const {
  QVector<WellChoice> out;
  syncData();
  // MD 井道与地震时间对齐分别判断；无可用时深不能让有曲线的井从入口消失。
  const auto readiness = paleo::analysisReadiness(m_catalog, projectDir());
  for (const ProjectWell &w : m_data.wells())
    if(readiness.value(w.id).hasCurves) out.push_back({w.id, w.name, usableCoords(w),
                   usableCoords(w) ? w.surfaceX : qQNaN(),
                   usableCoords(w) ? w.surfaceY : qQNaN(),
                   readiness.value(w.id).tdUsable?tr("有可用时深；叠加仍校验地震基准"):
                   readiness.value(w.id).hasTimeDepth?tr("有时深；时间对齐不可用，MD 井道可显示"):tr("无时深；MD 井道可显示"), w.coordinateSystem.trimmed()});
  return out;
}

QStringList
WellSectionWorkflow::availableMnemonics(const QStringList &wellIds) const {
  syncData();
  QStringList out;
  QSet<QString> seen; // 大小写不敏感去重（留首个拼写）
  QVector<qlonglong> native;
  for (const QString &id : wellIds){
    const auto modelId=m_catalog->entityById(id).extra.value("areaModelWellId").toLongLong();
    if(modelId>0){native.append(modelId);continue;}
    for (const WellCurveRef &ref :
         WellLogSet::wellCurveIndex(m_catalog, projectDir(), id)) {
      const QString key = ref.mnemonic.toUpper();
      if (seen.contains(key))
        continue;
      seen.insert(key);
      out << ref.mnemonic;
    }
  }
  for(const auto &name:areaWellCurveNames(projectDir(),native))if(!out.contains(name,Qt::CaseInsensitive))out.append(name);
  out.sort(Qt::CaseInsensitive);
  return out;
}

int WellSectionWorkflow::request(const QStringList &wellIds,
                                 const QStringList &mnemonics) {
  // 计划步（含 m_interpParseCache 读写）只在创建线程执行（review S5-3：
  // 把「无锁、单线程」从注释升级为可执行约束；局部实例在同一线程构造/
  // 消费同样满足）。
  Q_ASSERT(QThread::currentThread() == thread());
  const int generation = ++m_generation;
  if (m_sectionTask) {
    m_sectionTask->requestCancel();
    m_sectionTask.clear();
  }
  auto shared = std::make_shared<Shared>();
  syncData();
  const QVector<ProjectWell> candidates = m_data.wells();
  const QString dir = projectDir();
  shared->project=dir;shared->mnemonics=mnemonics;
  if(m_document)shared->interpretation=m_document->interpretationSelection();
  if(!shared->interpretation.error.isEmpty())shared->warnings<<shared->interpretation.error;
  const bool pinnedTops=!shared->interpretation.error.isEmpty() ||
      (shared->interpretation.context && !shared->interpretation.context->schemeId.isEmpty());
  for (const QString &id : wellIds) {
    const ProjectWell *pw = nullptr;
    for (const ProjectWell &w : candidates)
      if (w.id == id) {
        pw = &w;
        break;
      }
    if (!pw) {
      shared->warnings << tr("未找到井 %1").arg(id);
      continue;
    }
    wellsection::Well well;
    const auto modelId=m_catalog->entityById(id).extra.value("areaModelWellId").toLongLong();
    well.id = pw->id;
    well.name = pw->name;
    if (usableCoords(*pw)) {
      well.x = pw->surfaceX; well.y = pw->surfaceY;
      well.crs = pw->coordinateSystem.trimmed();
    }
    // 缺 KB（NaN）原样带上。真实 KB 为 0 是海平面，同样原样拷贝。
    well.kb = pw->kb;
    if (m_catalog) {
      const double td = m_catalog->entityById(pw->id).td;
      if (std::isfinite(td) && td > 0.0)
        well.totalDepth = td;
    }
    int missingMd = 0;
    WellParseReport topsReport;
    // 分层来源：空 = 各井主 tops 链接（默认）；显式选择时未挂接该资产的井
    // 如实空 tops + 点名（剖面级词表切换，不伪造别的来源）。
    if (!pinnedTops && !m_topsSource.isEmpty()) {
      bool linked = false;
      for (const EntityAssetLink &l : m_catalog->linksForEntity(pw->id))
        if (l.role == QLatin1String("tops") && !l.unresolved &&
            l.assetId == m_topsSource) {
          linked = true;
          break;
        }
      if (!linked)
        shared->warnings << tr("井 %1 未挂接所选分层来源，分层留空")
                                .arg(pw->name);
    }
    const auto tops = pinnedTops ? QVector<WellTop>{} :
        m_topsSource.isEmpty() ? (modelId>0?m_data.topsForMapping(pw->id):m_data.topsFor(pw->id,&topsReport))
                               : m_data.topsForAsset(pw->id,m_topsSource,&topsReport);
    if (!topsReport.issues.isEmpty())
      shared->warnings << tr("井 %1 的分层文件读面：%2")
                              .arg(pw->name, wellParseSummary(topsReport));
    for (const WellTop &t : tops) {
      if (std::isfinite(t.md))
        well.tops.push_back({t.horizon, t.md});
      else
        ++missingMd;
    }
    std::sort(well.tops.begin(), well.tops.end(),
              [](const wellsection::Top &a, const wellsection::Top &b) {
                return a.md < b.md;
              });
    if (missingMd > 0)
      shared->warnings << tr("井 %1 有 %2 个分层缺 MD，未参与连井")
                              .arg(pw->name)
                              .arg(missingMd);
    // 时深：逐井校正优先（workbench），否则主时深表 MD 列严格表。失败
    // 路径如实入警告（对照井斜坏表/分层缺 MD 的既有口径），不静默为空；
    // 原因同时记 timeDepthStatus——井间地震缝据此细化「缺少时深关系」。
    const auto td=m_document?m_document->interpretationRelation(pw->id,paleo::document::RelationKind::TimeDepth):
        paleo::document::RelationInput{};
    using TdState=paleo::document::RelationInput::State;
    if(td.state==TdState::Selected) {
      shared->selectedTimeDepth.insert(shared->wells.size(),td);
    } else if(td.state==TdState::Invalid) {
      applyTimeDepth(well,{},td.error,shared->warnings);
    } else if (m_workbench) {
      seismic::TimeDepthModel model;
      double shift = 0.0;
      QString status;
      QString timeReference;
      if (m_workbench->mdTimeDepth(pw->id, &model, &shift, &status, &timeReference))
        well.timeDepth = wellsection::TimeDepth{model, shift, status, timeReference};
      else if (!status.isEmpty()) {
        well.timeDepthStatus = status;
        shared->warnings << tr("井 %1 的时深不可用：%2").arg(pw->name, status);
      }
    } else {
      const auto rows=m_data.tdTableFor(pw->id);
      applyTimeDepth(well,rows,m_data.lastError(),shared->warnings);
    }
    // 井斜轨迹（TVD 域换算源）：无链接 = 无测斜——几何恒等按 MD 绘制，
    // TVD 域如实标注不可用；不告警（非数据损坏）。资产在但不可解析 →
    // surveyError 如实记 + 告警（TVD 域该井不出几何）。
    // error 出参按本次调用写明（多井同坏文件也不漏记）。
    QString trajErr;
    const auto trajectory = m_data.trajectoryFor(pw->id, &trajErr);
    if (trajectory)
      well.survey = *trajectory;
    else if (!trajErr.isEmpty()) {
      well.surveyError = trajErr;
      shared->warnings
          << tr("井 %1 的井斜轨迹不可用：%2").arg(pw->name, well.surveyError);
    }
    const QVector<WellCurveRef> index = modelId>0?QVector<WellCurveRef>{}:
        WellLogSet::wellCurveIndex(m_catalog, dir, pw->id);
    const int wellIndex = shared->wells.size();
    if(modelId>0)shared->nativeWells.insert(wellIndex,modelId);
    for (const QString &mnemonic : mnemonics) {
      const WellCurveRef *ref = pickCurveRef(index, mnemonic);
      if (ref)
        shared->entries.push_back({wellIndex, mnemonic, *ref});
    }
    shared->wells.push_back(well);
  }
  attachFaciesSegments(shared->wells);
  attachLithoSegments(shared->wells, &shared->warnings);
  collectCoreImages(*shared);
  shared->curves.resize(shared->entries.size());
  if(!shared->selectedTimeDepth.isEmpty())shared->catalog=m_data.catalogSnapshot();
  if (!m_tasks) { loadCurveBodies(*shared, nullptr); emit sectionReady(generation, shared->wells, shared->warnings); return generation; }
  QPointer<WellSectionWorkflow> guard(this);
  PaleoTask *task = m_tasks->start(
      tr("连井剖面取数"),
      [shared](PaleoTask *t) -> QString {
        loadCurveBodies(*shared, t);
        return QString();
      },
      QString(), PaleoTask::Priority::High, /*quiet=*/true);
  m_sectionTask = task;
  if (!task) { loadCurveBodies(*shared, nullptr); emit sectionReady(generation, shared->wells, shared->warnings); return generation; }
  connect(task, &PaleoTask::finished, this,
          [guard, generation, shared, task]() {
            if (!guard || guard->m_generation != generation || guard->m_sectionTask != task) return;
            if (task->state() == PaleoTask::State::Succeeded) {
              emit guard->sectionReady(generation, shared->wells, shared->warnings);
              return;
            }
            // 取消/失败同样给出终态（空剖面 + 原因），面板据此复位 busy 与空态。
            QStringList w = shared->warnings;
            const QString why = task->state() == PaleoTask::State::Cancelled ? WellSectionWorkflow::tr("已取消")
                : task->errorText().isEmpty() ? WellSectionWorkflow::tr("失败") : task->errorText();
            w << WellSectionWorkflow::tr("连井剖面取数") + QStringLiteral("：") + why;
            emit guard->sectionReady(generation, {}, w);
          });
  return generation;
}

void WellSectionWorkflow::applyTimeDepth(wellsection::Well &well,const QVector<TdSample> &rows,
                                       const QString &error,QStringList &warnings) {
  if(rows.isEmpty()) {
    if(!error.isEmpty()) {
      well.timeDepthStatus=error;
      warnings<<tr("井 %1 的时深不可用：%2").arg(well.name,error);
    }
    return;
  }
  std::vector<seismic::TdPoint> points;
  bool tvdOnlyRows=false;
  for(const auto &row:rows) {
    // 地震时间域之外的点保留在原时深表，严格插值模型只取有效的非负时间。
    if(std::isfinite(row.md) && std::isfinite(row.timeMs) && row.timeMs>=0.)
      points.push_back({row.md,row.timeMs});
    else if(!std::isfinite(row.md) && std::isfinite(row.tvd))tvdOnlyRows=true;
  }
  seismic::TimeDepthModel model;
  // 与导入期建框架同一套归一化（TimeDepthModel::normalizeCheckshots）：时间回落的点剔除后
  // 建严格表，不再因一处回落整表被拒；剔除数如实入警告，不静默。
  std::size_t dropped=0;
  const auto normalized=seismic::TimeDepthModel::normalizeCheckshots(points,&dropped);
  if(model.setCheckshots(normalized)) {
    well.timeDepth=wellsection::TimeDepth{model,0.,tr("时深表"),rows.front().timeReference};
    if(dropped)
      warnings<<tr("井 %1 的时深表有 %2 个时间回落点，已按导入期同口径剔除后使用").arg(well.name).arg(qulonglong(dropped));
  } else if(tvdOnlyRows && points.empty()) {
    well.timeDepthStatus=tr("时深表只有 TVD 列，连井剖面按 MD 域装配不可用");
    warnings<<tr("井 %1 的时深表只有 TVD 列，连井剖面按 MD 域装配不可用").arg(well.name);
  } else {
    well.timeDepthStatus=tr("时深表无效（有效样点不足）");
    warnings<<tr("井 %1 的时深表无效（有效样点不足），未参与井间地震").arg(well.name);
  }
}

void WellSectionWorkflow::loadCurveBodies(Shared &shared,
                                          PaleoTask *task) {
  const auto cancelled=[task]{return task&&task->cancelRequested();};
  if(!shared.selectedTimeDepth.isEmpty()) {
    ProjectDataFacade data;
    data.setCatalog(shared.catalog.get(),shared.project);
    for(auto it=shared.selectedTimeDepth.cbegin();it!=shared.selectedTimeDepth.cend();++it) {
      if(cancelled())return;
      auto &well=shared.wells[it.key()];
      const auto rows=data.tdTableForSelection(well.id,it.value(),cancelled);
      applyTimeDepth(well,rows,data.lastError(),shared.warnings);
    }
  }
  if(shared.interpretation.error.isEmpty()) {
    auto context=shared.interpretation.context;
    if(context)context->purpose=paleo::document::RelationPurpose::Correlation;
    paleo::loadSeismicCorrelationTops(shared.project,shared.nativeWells,shared.wells,shared.warnings,
        context&&!context->schemeId.isEmpty()?&*context:nullptr,cancelled);
    if(context && !context->schemeId.isEmpty())
      for(auto &well:shared.wells)
        if(well.correlationTops)well.tops=*well.correlationTops;
  }
  if(!shared.mnemonics.isEmpty())for(auto it=shared.nativeWells.cbegin();it!=shared.nativeWells.cend();++it){
    if(task&&task->cancelRequested())return;
    QString reason;QVector<wellsection::Curve> curves;
    readAreaWellSectionCurves(shared.project,it.value(),shared.mnemonics,curves,&reason,[task]{return task&&task->cancelRequested();});
    shared.wells[it.key()].curves=curves;
    if(!reason.isEmpty())shared.warnings.append(shared.wells[it.key()].name+QStringLiteral(": ")+reason);
  }
  // 按路径分组，一份 LAS 只载一次（LasCache 线程安全）。
  QStringList order;
  QHash<QString, QVector<int>> byPath;
  for (int i = 0; i < shared.entries.size(); ++i) {
    const QString &path = shared.entries[i].ref.path;
    if (!byPath.contains(path))
      order << path;
    byPath[path].append(i);
  }
  for (const QString &path : order) {
    if (task && task->cancelRequested())
      return;
    const auto format = ProjectWellLogRead::detect(path);
    const bool explicitAxis = format != WellLogFormat::Las;
    LasDoc doc;
    LasHeaderInfo header;
    if (explicitAxis) {
      doc.ok = ProjectWellLogRead::parse(path, format, header, doc.curves, &doc.error);
      doc.curveNames = header.curveNames;
      if (doc.ok && header.indexBasis != QLatin1String("MD")) {
        doc.ok = false;
        doc.error = tr("连井剖面需要 MD 测深，当前索引为 %1；请先转换")
            .arg(header.indexBasis.isEmpty() ? tr("未声明") : header.indexBasis);
      }
    } else doc = LasCache::shared().load(path);
    if (!doc.ok || doc.curves.size() < 2) {
      // #480 P3-1：坏文件不再静默——剖面曲线缺失必须可感知（warnings 通道，
      // 与单位未知同口径：井名 + 文件名 + 原因）。
      const QString name =
          shared.wells.value(
              shared.entries.value(byPath.value(path).first()).wellIndex)
              .name;
      shared.warnings << tr("井 %1 的测井文件解析失败（%2），曲线未加载：%3")
                             .arg(name, QFileInfo(path).fileName(), doc.error);
      continue;
    }
    const QString unit = doc.curves.at(0).unit.trimmed().toUpper();
    // 走 wellnumeric 权威词表（M/METER/METERS/METRE/METRES、FT/F/FOOT/FEET）：
    // 此前只认 FT/F/M，METER 等规范别名的 LAS 被整文件丢弃，与
    // sectionworkbench/PetroPhysTaskService 的接受面分裂。
    const std::optional<double> unitScale =
        paleo::wellnumeric::depthScaleToMetres(unit);
    if (!unitScale) {
      // 单位未知跳过这一份文件的全部曲线，同井其它文件照常。
      const QString name =
          shared.wells.value(
              shared.entries.value(byPath.value(path).first()).wellIndex)
              .name;
      shared.warnings << tr("井 %1 的测井文件深度单位未知，曲线未加载")
                             .arg(name);
      continue;
    }
    const double scale = *unitScale;
    const auto &depths = doc.curves.at(0);
    for (const int ei : byPath.value(path)) {
      const Shared::Entry &e = shared.entries.at(ei);
      if (e.ref.column < 1 || e.ref.column >= doc.curves.size())
        continue;
      const auto &values = doc.curves.at(e.ref.column);
      wellsection::Curve curve;
      curve.mnemonic = e.requested;
      curve.sourceMnemonic = e.ref.mnemonic;
      curve.unit = values.unit;
      const int size = qMin(depths.values.size(), values.values.size());
      curve.depths.reserve(size);
      curve.values.reserve(size);
      for (int i = 0; i < size; ++i) {
        curve.depths.push_back(static_cast<float>(depths.values[i] * scale));
        curve.values.push_back(static_cast<float>(values.values[i]));
      }
      shared.curves[ei] = curve;
    }
  }
  for (int i = 0; i < shared.entries.size(); ++i)
    if (shared.curves[i])
      shared.wells[shared.entries[i].wellIndex].curves.push_back(
          *shared.curves[i]);

  // 图片道装载（任务线程）：imagelod 缩略级（解码期降采样——装载内存峰值
  // = 缩略字节而非全图字节；EXIF Orientation 在装载路径统一应用）。QImage
  // 是非 GUI 类型，QPixmap 转换归视图线程。单张失败跳过（坏图不让整段
  // 剖面失败——warnings 如实记）。
  for (wellsection::Well &w : shared.wells) {
    QVector<wellsection::ImageAnchor> loaded;
    for (const auto &pending : shared.pendingImages.value(w.id)) {
      const paleo::imagelod::TrackImage ti =
          paleo::imagelod::loadThumbnail(pending.path);
      if (ti.isNull()) {
        shared.warnings << tr("图片道装载失败：%1").arg(pending.path);
        continue;
      }
      wellsection::ImageAnchor a;
      a.md = pending.depthMd;
      a.caption = pending.caption;
      a.image = ti.thumbnail;
      a.assetId = pending.assetId;
      a.path = pending.path;
      a.fullSize = ti.fullSize;
      loaded.append(a);
    }
    if (!loaded.isEmpty()) {
      std::sort(loaded.begin(), loaded.end(),
                [](const wellsection::ImageAnchor &a, const wellsection::ImageAnchor &b) {
                  return a.md < b.md;
                });
      w.images = loaded;
    }
  }
}

// 交会分类井层段（catalog 派生资产 well_facies_intervals 的最新版本）挂到
// 各井 facies；文件缺/坏 → 静默跳过（相代码道显示空，不出告警）。
// 图片道清单（GUI 计划步）：经 facade imagesFor 拿 core/lab_analysis 角色
// 深度锚图片的绝对路径——只记清单，QImage 装载在任务线程（loadCurveBodies）。
void WellSectionWorkflow::collectCoreImages(Shared &shared) const
{
  for (const wellsection::Well &w : shared.wells) {
    for (const WellImageAnchor &a : m_data.imagesFor(w.id)) {
      Shared::PendingImage p;
      p.path = a.path;
      p.depthMd = a.depthMd;
      p.caption = a.caption;
      p.assetId = a.assetId;
      shared.pendingImages[w.id].append(p);
    }
  }
}

// 解释资产解析缓存键：版本解析路径 + 文件 mtime（内容替换自然失效）。
static QString interpParseCacheKey(const QString &projectDir,
                                   const CatalogVersion &version) {
  const QString path = DataCatalog::resolvedVersionPath(projectDir, version);
  return path + QLatin1Char('|') +
         QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch());
}

// 缓存上限（review S5-2）：超限整表清空——粗粒度但有界；解析结果按需重建，
// 长会话不单调增长。解释资产在真实工程里个数有限，正常永不触顶。
static constexpr int kInterpParseCacheMaxEntries = 64;

void WellSectionWorkflow::attachFaciesSegments(
    QVector<wellsection::Well> &wells) const {
  if (!m_catalog || wells.isEmpty())
    return;
  // versionsForAsset 按值返回临时容器——迭代器/指针不能跨循环存活，
  // 拷贝持有再比较（UAF 防线）。
  CatalogVersion best;
  bool has = false;
  for (const CatalogAsset &a : m_catalog->assets()) {
    if (a.type != QLatin1String("well_facies_intervals"))
      continue;
    for (const CatalogVersion &v : m_catalog->versionsForAsset(a.id))
      if (!has || v.versionNumber > best.versionNumber) {
        best = v;
        has = true;
      }
  }
  if (!has)
    return;
  // 跨请求解析缓存：换曲线/换井的重复请求不再整文件重读盘（键含 mtime，
  // 内容替换自然失效；仅 GUI 线程计划步触达，无锁）。
  const QString key = interpParseCacheKey(projectDir(), best);
  const auto cached = m_interpParseCache.constFind(key);
  if (cached == m_interpParseCache.constEnd() || !cached->parsed) {
    QFile file(DataCatalog::resolvedVersionPath(projectDir(), best));
    InterpParseCacheEntry entry;
    if (!file.open(QIODevice::ReadOnly)) return; // 读失败不缓存（review S5-1）
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    file.close();
    if (parseError.error != QJsonParseError::NoError || !doc.isObject() || !doc.object().value(QLatin1String("intervals")).isArray()) return;
    const QJsonObject root = doc.object();
    for (const QJsonValue &iv : root.value(QLatin1String("intervals")).toArray()) {
      const QJsonObject o = iv.toObject();
      wellsection::FaciesSegment seg;
      seg.topMd = o.value(QLatin1String("top")).toDouble();
      seg.baseMd = o.value(QLatin1String("base")).toDouble();
      seg.classId = o.value(QLatin1String("classId")).toInt(-1);
      if (seg.classId < 0 || !(seg.baseMd > seg.topMd))
        continue;
      entry.faciesByWell[o.value(QLatin1String("wellId")).toString()].push_back(seg);
    }
    entry.parsed = true;
    if (!m_interpParseCache.contains(key) &&
        m_interpParseCache.size() >= kInterpParseCacheMaxEntries)
      m_interpParseCache.clear(); // 先腾位再插（防逐出刚插入的键）
    m_interpParseCache.insert(key, entry);
  }
  const QHash<QString, QVector<wellsection::FaciesSegment>> &byWell =
      m_interpParseCache.constFind(key).value().faciesByWell;
  for (wellsection::Well &w : wells) {
    const auto it = byWell.constFind(w.id);
    if (it == byWell.constEnd())
      continue;
    w.facies = it.value();
    std::sort(w.facies.begin(), w.facies.end(),
              [](const wellsection::FaciesSegment &a,
                 const wellsection::FaciesSegment &b) {
                return a.topMd < b.topMd;
              });
  }
}

// 解释岩性段的按井链接消费 provider（方向 69）：经 linksForEntity(wellId)
// 找 interpretation 角色且类型为 well_litho_intervals 的链接（解释链接还
// 有交会相分类等其它类型——按类型过滤，见 faciesclassify 登记面），多份
// 资产取 currentVersion 版本号最新者 → resolvedVersionPath → 解析 schema 1
// JSON → Interpreted 段（provenance 带上资产来源标注）。版本解析结果按
// version id 缓存：共享资产的多口井不重复读盘/重复告警。
// 来源仲裁（方向 98 显式选择）：调用方可给 wellId → assetId 选择表——
// 选择在候选内则消费该资产（非最新亦可）；无选择/选择失效 → 默认取最新
//（原行为不变）。多份候选时消费对象与落选对象都点名（告警 + provenance
// 后缀——TODOS:75「落选文件无提示」收口）；单份候选零改动。
// 第二解释源（69 扩展）：解释资产无该井段命中 → role=="cuttings" 链接
// （岩屑录井表，readCuttingsFile）→ Interpreted 段（provenance=「岩屑录井」）。
// 优先级（按井）：有该井段的 well_litho_intervals 解释资产 > cuttings >
// 无（GR 回落）。
class CatalogWellLithologyProvider
    : public wellsection::WellLithologyProvider {
public:
  CatalogWellLithologyProvider(
      DataCatalog *catalog, const QString &projectDir, QStringList *warnings,
      const QHash<QString, QString> *selection = nullptr,
      QHash<QString, WellSectionWorkflow::InterpParseCacheEntry> *parseCache = nullptr)
      : m_catalog(catalog), m_projectDir(projectDir),
        m_warnings(warnings), m_selection(selection), m_parseCache(parseCache) {}

  QVector<wellsection::LithoSegment>
  lithologyFor(const QString &wellId) const override {
    if (!m_catalog)
      return {};
    const auto maintained = WellAttributeStore::rows(m_projectDir, nullptr, false, wellId);
    if (!maintained.isEmpty()) {
      QVector<wellsection::LithoSegment> segments;
      bool hasMaintainedLithology = false;
      for (const auto &v : maintained) {
        const auto row = v.toMap();
        // 空串单元格不算「已维护岩性」：isNull() 只区分列缺失/值为 null，
        // 列在而值全空时提前 return 会掐断解释资产/岩屑回落（岩性道空白）。
        hasMaintainedLithology =
            hasMaintainedLithology || !row.value("lithology").toString().isEmpty();
        if (row.value("lithology").toString().isEmpty()) continue;
        wellsection::LithoSegment segment;
        segment.topMd = row.value("top_md").toDouble(); segment.baseMd = row.value("base_md").toDouble();
        segment.litho = row.value("lithology").toString(); segment.source = wellsection::LithoSource::Interpreted;
        segment.provenance = WellSectionWorkflow::tr("测井矢量属性表"); segments << segment;
      }
      // 预测相不是岩性；仅有相而无岩性时仍允许读取已有解释源。
      if (hasMaintainedLithology && !segments.isEmpty()) return segments;
    }
    // 候选收集：interpretation 角色 + well_litho_intervals 类型 + 有版本。
    struct Cand {
      QString assetId, displayName;
      CatalogVersion version;
    };
    QVector<Cand> cands;
    for (const EntityAssetLink &link : m_catalog->linksForEntity(wellId)) {
      if (link.role != QLatin1String("interpretation"))
        continue;
      const CatalogAsset a = m_catalog->assetById(link.assetId);
      if (a.type != QLatin1String("well_litho_intervals"))
        continue;
      const CatalogVersion v = m_catalog->currentVersion(link.assetId);
      if (v.id.isEmpty())
        continue;
      cands.push_back({link.assetId, a.displayName, v});
    }
    // 仲裁（方向 98）：显式选择优先（须在候选内——资产删链后回落默认并
    // 告警）；无选择 → 最新版本号（默认行为不变）。多份候选时消费对象与
    // 落选对象点名（来源可见）。
    QString chosenAssetId;
    CatalogVersion chosen;
    if (!cands.isEmpty()) {
      const Cand *latest = &cands.first();
      for (const Cand &c : cands)
        if (c.version.versionNumber > latest->version.versionNumber)
          latest = &c;
      const QString wanted =
          m_selection ? m_selection->value(wellId) : QString();
      const Cand *picked = nullptr;
      if (!wanted.isEmpty())
        for (const Cand &c : cands)
          if (c.assetId == wanted)
            picked = &c;
      if (picked) {
        chosenAssetId = picked->assetId;
        chosen = picked->version;
      } else {
        chosenAssetId = latest->assetId;
        chosen = latest->version;
        if (!wanted.isEmpty() && m_warnings)
          *m_warnings << WellSectionWorkflow::tr(
              "所选解释岩性资产已不在井 %1 的链接中，回落最新版本")
                             .arg(wellId);
      }
      if (cands.size() > 1 && m_warnings) {
        const auto label = [](const Cand &c) {
          return WellSectionWorkflow::tr("%1（v%2）")
              .arg(c.displayName.isEmpty() ? c.assetId : c.displayName)
              .arg(c.version.versionNumber);
        };
        QStringList dropped;
        for (const Cand &c : cands)
          if (c.assetId != chosenAssetId)
            dropped << label(c);
        *m_warnings << (picked
                            ? WellSectionWorkflow::tr(
                  "井 %1 解释岩性按显式选择消费 %2；另有 %3 份落选：%4")
                                  .arg(wellId, label(*picked))
                                  .arg(dropped.size())
                                  .arg(dropped.join(QStringLiteral("、")))
                            : WellSectionWorkflow::tr(
                  "井 %1 有 %2 份解释岩性资产，默认取最新 %3；落选：%4"
                  "（可在剖面「解释来源」改选）")
                                  .arg(wellId)
                                  .arg(cands.size())
                                  .arg(label(*latest))
                                  .arg(dropped.join(QStringLiteral("、"))));
      }
    }
    // 第二解释源（方向 69 扩展）按井兜底：解释资产未链接、读失败（parse
    // 已告警）或不含该井段 → role=="cuttings" 链接（岩屑录井，一井一份）→
    // 无 → 静默留空（GR 回落是正常态，不告警）。cuttings 多份取
    // currentVersion 版本号最新者，与解释资产同确定性口径。
    if (!chosenAssetId.isEmpty()) {
      QVector<wellsection::LithoSegment> segs =
          parse(chosen).byWell.value(wellId);
      if (!segs.isEmpty()) {
        // 多份候选时 provenance 点名消费资产（题注可见具体来源）；单份
        // 候选零改动（默认路径对拍不变）。parse 返回副本，后缀不污染缓存。
        if (cands.size() > 1) {
          QString displayName;
          for (const Cand &c : cands)
            if (c.assetId == chosenAssetId)
              displayName = c.displayName;
          const QString suffix =
              WellSectionWorkflow::tr("%1（v%2）")
                  .arg(displayName.isEmpty() ? chosenAssetId : displayName)
                  .arg(chosen.versionNumber);
          for (wellsection::LithoSegment &seg : segs)
            seg.provenance = seg.provenance.isEmpty()
                                 ? suffix
                                 : seg.provenance + QStringLiteral(" · ") +
                                       suffix;
        }
        return segs;
      }
      // 资产读失败（已告警）或无该井段：落 cuttings 兜底（不重复告警）。
    }
    const auto modelWell=m_catalog->entityById(wellId).extra.value("areaModelWellId").toLongLong();
    if (modelWell > 0) {
      QVector<wellsection::LithoSegment> segments; QString error;
      if (!readAreaWellLithology(m_projectDir,modelWell,segments,&error) && m_warnings)
        *m_warnings << wellId + QStringLiteral(": ") + error;
      return segments; // Model-backed wells never fall through to stale source files.
    }
    return cuttingsLithologyFor(wellId);
  }

  QString sourceLabel() const override { return QStringLiteral("catalog"); }

private:
  struct Parsed {
    bool readable = false;
    int dropped = 0;
    QHash<QString, QVector<wellsection::LithoSegment>> byWell;
  };
  Parsed parse(const CatalogVersion &v) const {
    const QString cacheKey = interpParseCacheKey(m_projectDir, v);
    if (m_parseCache) {
      const auto hit = m_parseCache->constFind(cacheKey);
      if (hit != m_parseCache->constEnd() && hit->parsed)
        return {true, hit->dropped, hit->lithoByWell};
    }
    Parsed p;
    const auto warn = [this](const QString &msg) {
      if (m_warnings)
        *m_warnings << msg;
    };
    QFile file(DataCatalog::resolvedVersionPath(m_projectDir, v));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16LL * 1024 * 1024) {
      // 读失败不缓存（review S5-1）：瞬时占用/权限问题恢复后 mtime 可能
      // 不变，钉死会永不重试——失败路径保持旧语义（每次请求重试+告警）。
      warn(WellSectionWorkflow::tr("解释岩性资产读取失败：%1").arg(v.fileName));
      return p;
    }
    const QJsonObject root =
        QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    const QJsonValue schema = root.value(QLatin1String("schema"));
    if (!schema.isNull() && schema.toInt(-1) != 1) {
      warn(WellSectionWorkflow::tr(
               "解释岩性资产 schema 版本不支持（%1），已忽略：%2")
               .arg(QString::number(schema.toDouble()), v.fileName));
      return p;
    }
    // 来源标注：JSON provenance（生产者 welllogfacies 落）拼为题注词面；
    // 无 provenance 的老资产 → 空（题注回落「解释」，不伪造来源）。
    const QJsonObject prov =
        root.value(QLatin1String("provenance")).toObject();
    QStringList provParts;
    for (const char *key :
         {"source", "modelName", "modelVersion"})
      if (!prov.value(QLatin1String(key)).toString().trimmed().isEmpty())
        provParts << prov.value(QLatin1String(key)).toString().trimmed();
    const QString provenance = provParts.join(QLatin1Char(' '));
    for (const QJsonValue &iv :
         root.value(QLatin1String("intervals")).toArray()) {
      const QJsonObject o = iv.toObject();
      wellsection::LithoSegment seg;
      seg.topMd = o.value(QLatin1String("top")).toDouble();
      seg.baseMd = o.value(QLatin1String("base")).toDouble();
      seg.litho = o.value(QLatin1String("litho")).toString().trimmed();
      seg.source = wellsection::LithoSource::Interpreted;
      seg.provenance = provenance;
      if (seg.litho.isEmpty() || !(seg.baseMd > seg.topMd)) {
        ++p.dropped;
        continue;
      }
      p.byWell[o.value(QLatin1String("wellId")).toString()].push_back(seg);
    }
    if (p.byWell.isEmpty() && p.dropped == 0)
      warn(WellSectionWorkflow::tr("解释岩性资产无有效数据段：%1")
               .arg(v.fileName));
    if (p.dropped > 0)
      warn(WellSectionWorkflow::tr(
               "解释岩性资产有 %1 个无效段（逆序/空词面）已跳过：%2")
               .arg(p.dropped)
               .arg(v.fileName));
    p.readable = true;
    if (m_parseCache) {
      if (!m_parseCache->contains(cacheKey) &&
          m_parseCache->size() >= kInterpParseCacheMaxEntries)
        m_parseCache->clear();
      WellSectionWorkflow::InterpParseCacheEntry &entry = (*m_parseCache)[cacheKey];
      entry.parsed = true;
      entry.dropped = p.dropped;
      entry.lithoByWell = p.byWell;
    }
    return p;
  }

  DataCatalog *m_catalog;
  QString m_projectDir;
  QStringList *m_warnings;
  // 方向 98 显式选择表（wellId → assetId；拥有方 WellSectionWorkflow，
  // 指针共享——provider 构造后选择变化同样生效）。
  const QHash<QString, QString> *m_selection = nullptr;
  // 跨请求解析缓存（拥有方 WellSectionWorkflow；键 = 解析路径 + mtime）。
  // provider 此前每请求新建、m_parsed 随实例销毁——共享同一份后，换曲线/
  // 换井的重复请求不再重读盘与重复告警。空指针 = 不缓存（独立使用时）。
  QHash<QString, WellSectionWorkflow::InterpParseCacheEntry> *m_parseCache = nullptr;

  // ---- 第二解释源：岩屑录井（cuttings）文件（一井一份，readCuttingsFile） ----

  QVector<wellsection::LithoSegment>
  cuttingsLithologyFor(const QString &wellId) const {
    struct Candidate {
      QString assetId;
      CatalogVersion version;
    };
    QVector<Candidate> candidates;
    for (const EntityAssetLink &link : m_catalog->linksForEntity(wellId)) {
      if (link.role != QLatin1String("cuttings"))
        continue;
      // currentVersion 会选到版本号更高的 PDF 派生件。岩性只读表文件。
      CatalogVersion table;
      for (const CatalogVersion &v : m_catalog->versionsForAsset(link.assetId)) {
        const QString name = v.fileName.isEmpty() ? v.path : v.fileName;
        const QString ext = QFileInfo(name).suffix().toLower();
        if (ext != QLatin1String("xlsx") && ext != QLatin1String("xls")
            && ext != QLatin1String("xml") && ext != QLatin1String("csv")
            && ext != QLatin1String("txt") && ext != QLatin1String("tsv"))
          continue;
        if (table.id.isEmpty() || v.versionNumber > table.versionNumber
            || (v.versionNumber == table.versionNumber && v.id > table.id))
          table = v;
      }
      if (table.id.isEmpty())
        continue;
      candidates.push_back({link.assetId, table});
    }
    if (candidates.isEmpty())
      return {}; // 无 cuttings 链接井静默留空（GR 回落是正常态，不告警）

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate &a, const Candidate &b) {
                if (a.version.versionNumber != b.version.versionNumber)
                  return a.version.versionNumber > b.version.versionNumber;
                return a.version.id > b.version.id;
              });

    const Candidate &best = candidates.first();
    if (candidates.size() > 1) {
      for (int i = 1; i < candidates.size(); ++i) {
        const Candidate &unselected = candidates[i];
        if (m_warnings) {
          *m_warnings << WellSectionWorkflow::tr(
              "井 %1 存在多份岩屑录井数据，已优先选用最新版本 %2（版本号 %3）；未选用：%4（版本号 %5）")
                             .arg(wellId, best.version.fileName)
                             .arg(best.version.versionNumber)
                             .arg(unselected.version.fileName)
                             .arg(unselected.version.versionNumber);
        }
        if (m_catalog) {
          QVariantMap extraPatch;
          extraPatch.insert(QStringLiteral("cuttings_selection"),
                            QStringLiteral("unselected"));
          extraPatch.insert(QStringLiteral("unselected_reason"),
                            QStringLiteral("superseded_by_newer_version"));
          extraPatch.insert(QStringLiteral("unselected_superseded_by"),
                            best.version.fileName);
          m_catalog->updateAssetExtra(unselected.assetId, extraPatch);
        }
      }
    }
    return parseCuttings(best.version);
  }

  // 解析结果按 version id 缓存（与解释资产 m_parsed 同款）：共享文件的多
  // 次渲染不重复读盘/重复告警。诚实面与解释资产同款：文件读不了/解析不出
  // 有效段 → 告警带 fileName 后返回空；跳过行进一条汇总告警（计数+fileName）。
  QVector<wellsection::LithoSegment>
  parseCuttings(const CatalogVersion &v) const {
    const auto it = m_cuttingsParsed.constFind(v.id);
    if (it != m_cuttingsParsed.constEnd())
      return it.value();
    const auto warn = [this](const QString &msg) {
      if (m_warnings)
        *m_warnings << msg;
    };
    QVector<wellsection::LithoSegment> segments;
    const paleo::io::CuttingsTable table =
        paleo::io::readCuttingsFile(DataCatalog::resolvedVersionPath(m_projectDir, v));
    if (!table.ok) {
      warn(WellSectionWorkflow::tr("岩屑录井文件读取失败：%1（%2）")
               .arg(v.fileName, table.error));
      m_cuttingsParsed.insert(v.id, segments);
      return segments;
    }
    if (table.intervals.isEmpty())
      warn(WellSectionWorkflow::tr("岩屑录井文件无有效岩屑段：%1").arg(v.fileName));
    if (!table.issues.isEmpty())
      warn(WellSectionWorkflow::tr("岩屑录井文件有 %1 条数据问题已跳过：%2")
               .arg(table.issues.size())
               .arg(v.fileName));
    for (const paleo::io::CuttingsInterval &interval : table.intervals) {
      wellsection::LithoSegment seg;
      seg.topMd = interval.topMd;
      seg.baseMd = interval.baseMd;
      seg.litho = interval.litho;
      seg.source = wellsection::LithoSource::Interpreted;
      seg.provenance = v.fileName.isEmpty()
                           ? WellSectionWorkflow::tr("岩屑录井")
                           : WellSectionWorkflow::tr("岩屑录井（%1）").arg(v.fileName);
      if (!interval.source.isEmpty()) seg.provenance += QStringLiteral("；") + interval.source;
      segments.push_back(seg);
    }
    m_cuttingsParsed.insert(v.id, segments);
    return segments;
  }

  mutable QHash<QString, QVector<wellsection::LithoSegment>> m_cuttingsParsed;
};

// 解释岩性段（方向 69 按井链接消费：有该井段的解释资产
// well_litho_intervals 优先，无该井段回落 role=="cuttings" 的岩屑录井
// 文件；再空走 GR 回落）挂到各井
// litho；两源皆无链接的井静默留空（GR 回落是正常态）。资产在但读不了/
// 解析不出有效段 → 如实告警（回落不是静默伪装解释缺失）；schema 未知 →
// 拒读。cuttings 段 source=Interpreted、provenance=「岩屑录井」，题注自然
// 呈「解释·岩屑录井」——不新增 LithoSource 枚举。
// 资产契约：{"schema":1,"provenance":{...},"intervals":[{"wellId","top",
// "base","litho"}]}，深度 MD 米；生产者 = wellfaciesworkflow（welllogfacies
// 预测结果落 DERIVED）。岩屑表契约：顶深/底深/岩性必需列 + 描述可选列
// （方言表头见 cuttingsdoc.h），一井一份。
QHash<QString, QVector<wellsection::LithoSegment>> WellSectionWorkflow::lithologiesFor(
    const QStringList &wellIds, QStringList *warnings,QHash<QString,QStringList> *perWellWarnings) const {
  Q_ASSERT(QThread::currentThread() == thread());
  QStringList localWarnings;if(!warnings)warnings=&localWarnings;
  if(perWellWarnings)perWellWarnings->clear();
  CatalogWellLithologyProvider provider(m_catalog, projectDir(), warnings,
                                        &m_lithoSelection, &m_interpParseCache);
  QHash<QString, QVector<wellsection::LithoSegment>> result;
  for (const QString &id : wellIds){const auto first=warnings->size();result.insert(id, provider.lithologyFor(id));
    if(perWellWarnings)perWellWarnings->insert(id,warnings->mid(first));}
  return result;
}

// #213：同上，但仲裁表由调用方给出（剖面页显式选择的解释岩性资产）。worker
// 线程也可调用——只读传入的值表，不碰任何 QObject 状态。
QHash<QString, QVector<wellsection::LithoSegment>> WellSectionWorkflow::lithologiesForSelection(
    DataCatalog *catalog, const QString &projectDir, const QStringList &wellIds,
    const QHash<QString, QString> &selection, QStringList *warnings) {
  CatalogWellLithologyProvider provider(catalog, projectDir, warnings, &selection, nullptr);
  QHash<QString, QVector<wellsection::LithoSegment>> result;
  for (const QString &id : wellIds) result.insert(id, provider.lithologyFor(id));
  return result;
}

QVector<WellSectionWorkflow::LithoSourceChoice>
WellSectionWorkflow::lithoSourceChoices(const QString &wellId) const {
  QVector<LithoSourceChoice> out;
  if (!m_catalog)
    return out;
  for (const EntityAssetLink &link : m_catalog->linksForEntity(wellId)) {
    if (link.role != QLatin1String("interpretation"))
      continue;
    const CatalogAsset a = m_catalog->assetById(link.assetId);
    if (a.type != QLatin1String("well_litho_intervals"))
      continue;
    const CatalogVersion v = m_catalog->currentVersion(link.assetId);
    if (v.id.isEmpty())
      continue;
    LithoSourceChoice c;
    c.assetId = link.assetId;
    c.versionNumber = v.versionNumber;
    c.label = tr("%1（v%2）")
                  .arg(a.displayName.isEmpty() ? link.assetId : a.displayName)
                  .arg(v.versionNumber);
    out.push_back(c);
  }
  std::sort(out.begin(), out.end(),
            [](const LithoSourceChoice &a, const LithoSourceChoice &b) {
              return a.versionNumber > b.versionNumber; // 最新在前
            });
  return out;
}

void WellSectionWorkflow::setLithoAssetSelection(const QString &wellId,
                                                 const QString &assetId) {
  const QString current = m_lithoSelection.value(wellId);
  const QString next = assetId.trimmed();
  if (next.isEmpty()) {
    if (!m_lithoSelection.contains(wellId))
      return; // 已是默认态
    m_lithoSelection.remove(wellId);
  } else {
    if (current == next)
      return;
    m_lithoSelection.insert(wellId, next);
  }
  emit lithoSelectionChanged(wellId, next);
}

void WellSectionWorkflow::setLithoAssetSelections(
    const QHash<QString, QString> &selection) {
  m_lithoSelection = selection;
  // 整表灌入也逐井广播（#213）：测井预测等订阅方据此同步「剖面页显式选择的
  // 解释岩性资产」，否则恢复路径的选择对订阅方不可见。广播内容是事实（表已变）。
  for (auto it = m_lithoSelection.cbegin(); it != m_lithoSelection.cend(); ++it)
    emit lithoSelectionChanged(it.key(), it.value());
}

QVector<WellSectionWorkflow::TopsSourceChoice>
WellSectionWorkflow::topsSourceChoices(const QStringList &wellIds) const {
  QVector<TopsSourceChoice> out;
  if (!m_catalog)
    return out;
  syncData();
  QSet<QString> ids(wellIds.begin(), wellIds.end());
  QSet<QString> seen;
  for (const ProjectWell &w : m_data.wells()) {
    if (!ids.isEmpty() && !ids.contains(w.id))
      continue;
    for (const EntityAssetLink &l : m_catalog->linksForEntity(w.id)) {
      if (l.role != QLatin1String("tops") || l.unresolved ||
          seen.contains(l.assetId))
        continue;
      const CatalogVersion v = m_catalog->currentVersion(l.assetId);
      if (v.id.isEmpty())
        continue; // 无版本 = 无可消费内容，不进候选
      seen.insert(l.assetId);
      const QString name = m_catalog->assetById(l.assetId).displayName;
      out.push_back({l.assetId,
                     tr("%1（v%2）").arg(name.isEmpty() ? l.assetId : name)
                         .arg(v.versionNumber)});
    }
  }
  return out;
}

void WellSectionWorkflow::attachLithoSegments(
    QVector<wellsection::Well> &wells, QStringList *warnings) const {
  if (!m_catalog || wells.isEmpty())
    return;
  CatalogWellLithologyProvider provider(m_catalog, projectDir(), warnings,
                                        &m_lithoSelection, &m_interpParseCache);
  for (wellsection::Well &w : wells) {
    QVector<wellsection::LithoSegment> segs = provider.lithologyFor(w.id);
    if (segs.isEmpty())
      continue;
    std::sort(segs.begin(), segs.end(),
              [](const wellsection::LithoSegment &a,
                 const wellsection::LithoSegment &b) {
                return a.topMd < b.topMd;
              });
    w.litho = segs;
  }
}

WellSectionWorkflow::SeismicSource WellSectionWorkflow::seismicSource(const QString& preferred) const {
  SeismicSource source;
  if(m_document)source.interpretation=m_document->interpretationSelection();
  source.status=source.interpretation.error;
  if(!source.status.isEmpty())return source;
  if(source.interpretation.context && source.interpretation.context->targetVolume)
    source.path=source.interpretation.volume.path;
  else if(source.interpretation.context && !source.interpretation.context->schemeId.isEmpty())
    source.status=tr("请为所选分层方案指定目标地震体");
  else source.path=paleo::seismicProjectSource(projectDir(),preferred,&source.status);
  return source;
}

namespace {
seismic::SeismicDataSectionQuery sectionQuery(const paleo::document::InterpretationSelection &selection,
    const wellsection::TimeDepth &a,const wellsection::TimeDepth &b,int gaps) {
  seismic::SeismicDataSectionQuery query;
  query.context=*selection.context;query.source=selection.volume;
  query.maxValues=qMax<qlonglong>(1,query.maxValues/qMax(1,gaps));
  const auto &left=a.model.points(),&right=b.model.points();
  if(!left.empty() && !right.empty()) {
    query.firstTimeMs=qMax(0.0,qMin(left.front().timeMs+a.shiftMs,right.front().timeMs+b.shiftMs));
    query.lastTimeMs=qMax(left.back().timeMs+a.shiftMs,right.back().timeMs+b.shiftMs);
  }
  return query;
}
}
int WellSectionWorkflow::requestSeismic(
    const QVector<wellsection::Well> &wells, const SeismicSource &source) {
  const int generation = ++m_seismicGeneration;
  for (const QPointer<PaleoTask> &t : m_gapTasks)
    if (t)
      t->requestCancel();
  m_gapTasks.clear();
  auto strip = std::make_shared<wellsection::SeismicStrip>();
  const int gaps = qMax(0, wells.size() - 1);
  strip->gaps.resize(gaps);
  if (wells.size() < 2) {
    emit seismicReady(generation, *strip);
    return generation;
  }
  const auto emitStatus = [&](const QString &status) {
    strip->status = status;
    for (auto &g : strip->gaps)
      g.reason = status;
    emit seismicReady(generation, *strip);
    return generation;
  };
  if(m_document && m_document->interpretationSelection().context!=source.interpretation.context)
    return emitStatus(tr("解释选择已变化，请刷新剖面"));
  const bool pinned=source.interpretation.context && source.interpretation.context->targetVolume;
  if (source.path.isEmpty())
    return emitStatus(source.status.isEmpty()?tr("未选择数据服务中的地震体"):source.status);
  if (!m_seismicTasks)
    return emitStatus(tr("地震任务服务不可用"));

  QPointer<WellSectionWorkflow> guard(this);
  auto batch = std::make_shared<GapBatch>();
  // 全部缝终态后统一收尾：自适应截幅 + 全失效时把首条原因提为总体状态。
  const auto finalize = [guard, generation, strip]() {
    strip->clip = wellsection::adaptiveClip(strip->gaps);
    if (!strip->anyValid())
      for (const auto &g : strip->gaps)
        if (!g.reason.isEmpty()) {
          strip->status = g.reason;
          break;
        }
    if (guard && guard->m_seismicGeneration == generation)
      emit guard->seismicReady(generation, *strip);
  };
  const auto finishOne = [batch, finalize]() {
    if (--batch->pending == 0 && batch->armed)
      finalize();
  };
  for (int i = 0; i < gaps; ++i) {
    const wellsection::Well &a = wells[i];
    const wellsection::Well &b = wells[i + 1];
    auto &gap = strip->gaps[i];
    if (!a.hasCoordinates())
      gap.reason = tr("%1 缺少井口坐标").arg(a.name);
    else if (!b.hasCoordinates())
      gap.reason = tr("%1 缺少井口坐标").arg(b.name);
    else if (!a.timeDepth)
      // 装配层知道原因（服务拒绝/坏表/Petrel 拒收）时细化，避免把「有表
      // 未确认」误报成「缺少」；真未挂链维持原句。
      gap.reason = a.timeDepthStatus.isEmpty()
                       ? tr("%1 缺少时深关系").arg(a.name)
                       : tr("%1 时深不可用：%2").arg(a.name, a.timeDepthStatus);
    else if (!b.timeDepth)
      gap.reason = b.timeDepthStatus.isEmpty()
                       ? tr("%1 缺少时深关系").arg(b.name)
                       : tr("%1 时深不可用：%2").arg(b.name, b.timeDepthStatus);
    else if (a.timeDepth->timeReference.isEmpty() || b.timeDepth->timeReference.isEmpty())
      gap.reason = tr("%1 / %2 的时深时间基准尚未确认").arg(a.name,b.name);
    else if (a.timeDepth->timeReference != b.timeDepth->timeReference)
      gap.reason = tr("%1 / %2 的时深时间基准不一致，请先校正").arg(a.name,b.name);
    if (!gap.reason.isEmpty())
      continue;
    const auto query=pinned?sectionQuery(source.interpretation,*a.timeDepth,*b.timeDepth,gaps):seismic::SeismicDataSectionQuery{};
    ++batch->pending;
    auto settled = std::make_shared<bool>(false);
    const auto finishGap = [settled, finishOne]() { if (*settled) return; *settled = true; finishOne(); };
    PaleoTask *task = m_seismicTasks->startDataSection(
        source.path,{{a.x,a.y},{b.x,b.y}},a.timeDepth->timeReference,
        [strip, finishGap, i](bool ok,std::shared_ptr<const seismic::SeismicSectionData> section,const QString &error) {
          auto &gap = strip->gaps[i];
          if(ok&&section&&section->columns>0&&section->samples>0&&section->values.size()==size_t(section->columns)*section->samples) {
            gap.columns=section->columns;gap.samples=section->samples;
            gap.startMs=section->firstTimeMs;gap.stepMs=section->sampleIntervalMs;
            gap.values=section->values;gap.columnDistancesM=section->distancesM;gap.horizons=section->horizons;
          } else {
            gap.columns = 0; gap.samples = 0; gap.values.clear();
            gap.reason =
                error.isEmpty() ? QCoreApplication::translate("WellSectionWorkflow", "剖面提取失败") : error;
          }
          finishGap();
        },pinned?&query:nullptr);
    if (task) m_gapTasks << task;
    else if (!*settled) { *settled = true; gap.reason = tr("地震剖面任务启动失败"); finishOne(); }
  }
  batch->armed = true;
  if (batch->pending == 0)
    finalize();
  return generation;
}

void WellSectionWorkflow::cancel() {
  ++m_generation;
  ++m_seismicGeneration;
  if (m_sectionTask) {
    m_sectionTask->requestCancel();
    m_sectionTask.clear();
  }
  for (const QPointer<PaleoTask> &t : m_gapTasks)
    if (t)
      t->requestCancel();
  m_gapTasks.clear();
}
