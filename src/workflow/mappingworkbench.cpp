// 层：功能
#include "mappingworkbench.h"
#include "domain/mapproductcaption.h"
#include "../domain/seismicclusterproduct.h"
#include "mappingevidenceindexsync.h"
#include "mappingconstraintimportjob.h"
#include "mappingimpactanalyzer.h"
#include "mappingcomposeservice.h"
#include "mappingexplanationservice.h"
#include "../services/canonicalfilepath.h"
#include "../services/faciesdisplaysettings.h"
#include "mapversionvalidation_internal.h"
#include "../algorithms/faciesmapping/formationdominance.h"
#include "../catalog/catalogversionunit.h"
#include "../domain/faciescatalog.h"
#include "../domain/faciestaxonomy.h"
#include "../domain/interpretationevidence.h"
#include "../domain/mappinghorizons.h"
#include "../domain/singlefactorrequest.h"
#include "../services/wellreadiness.h"
#include "../qgis/facieshierarchyrenderer.h"
#include "../qgis/faciespartitioneditor.h"
#include "../qgis/faciespartitionstate.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/layervocabulary.h"
#include "../qgis/mappingartifactwriter.h"
#include "../qgis/mappingfeatureidentity.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgisstyleservice.h"
#include "../qgis/samplepointstyle.h"
#include "../qgis/wellattributestore.h"
#include "../services/futuretask.h"
#include "../services/jobrunner.h"
#include "../services/paleotaskservice.h"
#include "derivedassets.h"
#include "algorithmpublish.h"
#include "evidencerecord.h"
#include "services/projectdata.h"
#include "services/seismichorizoncluster.h"
#include "wellpredictionservice.h"
#include "workflows.h"
#include "services/subintervalfactors.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <qgscoordinatereferencesystem.h>
#include <qgseditorwidgetsetup.h>
#include <qgsgeometry.h>
#include <qgsfeaturerequest.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgsunittypes.h>
#include <qgsvectorlayer.h>
namespace {
void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}
QString filePath(const QString &source) { return source.section('|', 0, 0); }

QString versionPathKey(const QString &source) {
  const auto path = filePath(source);
  if (path.isEmpty()) return {};
  const auto canonical = paleo::canonicalLocalFilePath(QFileInfo(path));
  if (canonical.isEmpty()) return path;
#ifdef Q_OS_WIN
  return canonical.toCaseFolded();
#else
  return canonical;
#endif
}
void rememberNativeFailure(QgsVectorLayer *layer, const QString &target, const QString &error) {
  auto failures = FaciesPartitionState::evidenceFailures(layer);
  if (error.isEmpty()) failures.remove(target); else failures.insert(target, error);
  FaciesPartitionState::setEvidenceFailures(layer, failures);
  const auto reason = failures.isEmpty() ? QString() : failures.cbegin().value().toString();
  FaciesPartitionState::setEvidenceFailure(layer, reason);
  layer->setAllowCommit(failures.isEmpty());
}

bool validWorkingEvidence(QgsVectorLayer *layer, const QString &horizon,
                          const DataCatalog *catalog, QString *error) {
  if (MapVersionEvidenceCommitProof::validFor(layer, horizon, catalog)) return true;
  QSet<QString> identities;
  QgsFeatureRequest request;
  QgsAttributeList attributes;
  for (const auto &field : {MappingFeatureIdentity::UidField, QStringLiteral("facies_evidence"), QStringLiteral("paleo_interpretation")})
    if (const int index = layer->fields().indexOf(field); index >= 0) attributes << index;
  request.setSubsetOfAttributes(attributes);
  request.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
  auto features = layer->getFeatures(request); QgsFeature feature;
  while (features.nextFeature(feature)) {
    const auto identity = MappingFeatureIdentity::uid(feature);
    if (identity.isEmpty() || identities.contains(identity)) {
      fail(error, QObject::tr("图元身份缺失或重复，不能提交；请修复工作副本或撤销修改")); return false;
    }
    identities.insert(identity);
    QVariantList records; QVariantMap interpretation;
    if (layer->fields().indexOf("facies_evidence") >= 0 &&
        !paleo::evidence::decodeRecords(feature.attribute("facies_evidence").toString(), &records, error)) return false;
    if (layer->fields().indexOf("paleo_interpretation") >= 0 &&
        !paleo::evidence::decodeInterpretation(feature.attribute("paleo_interpretation").toString(), &interpretation, error)) return false;
    if (!interpretation.isEmpty() &&
        (interpretation.value("feature_uid").toString() != identity ||
         interpretation.value("horizon").toString() != horizon)) {
      fail(error, QObject::tr("解释身份或层位与图元不一致，不能提交")); return false;
    }
    for (const auto &entry : records) {
      const auto row = entry.toMap();
      if (!row.value("feature_uid").toString().isEmpty() && row.value("feature_uid").toString() != identity) {
        fail(error, QObject::tr("证据关联指向其他图元，不能提交")); return false;
      }
      if (catalog && !row.value("unlinked", row.value("tombstone", false)).toBool()) {
        const auto source = row.value("source_version").toString();
        if (!source.isEmpty() && catalog->versionById(source).id.isEmpty()) {
          fail(error, QObject::tr("证据来源版本不存在：%1").arg(source)); return false;
        }
      }
    }
    const QVariantMap target{{"horizon", horizon}, {"feature_uid", identity}};
    for (const auto &finding : paleo::evidence::check(records, interpretation, target))
      if (finding.toMap().value("severity").toString() == QStringLiteral("Blocking")) {
        fail(error, finding.toMap().value("message").toString()); return false;
      }
  }
  return true;
}

// wellAttributeUpdates / acceptsLocalGrid 在 workflows_internal.h，三处共用一份。
// uid 仍留各 TU。导入门与画布 toStoreWkt 有意分叉，不再各写一份判定。
bool writeJson(const QString &path, const QVariant &value, QString *error) {
  QSaveFile f(path);
  const auto bytes = QJsonDocument::fromVariant(value).toJson();
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() ||
      !f.commit()) {
    fail(error, f.errorString());
    return false;
  }
  return true;
}
} // namespace
MappingWorkbench::MappingWorkbench(QgisLayerService *layers,
                                   QgisProcessingService *processing,
                                   QgisProjectService *project,
                                   ConstraintWorkflow *constraints,
                                   QObject *parent)
    : QObject(parent), m_layers(layers), m_processing(processing),
      m_project(project), m_constraints(constraints) {
  if (m_constraints) // #742：会话外绘制约束与固定层级共用工作台撤销栈
    m_constraints->setPropertyEditStack(&m_propertyEdits);
  m_explanationSvc = new MappingExplanationService(this);
  // G08/X9 证据索引同步子系统（#978 提取）：终态信号原样外发，公共 API
  // evidenceReverseQuery/startEvidenceIndexSync 由 impactadapter.cpp 委托组件。
  m_evidenceIndexSync = std::make_unique<MappingEvidenceIndexSync>(this);
  connect(m_evidenceIndexSync.get(), &MappingEvidenceIndexSync::synced, this,
          &MappingWorkbench::evidenceIndexSynced);
  wireJobComponents();
  connect(m_explanationSvc, &MappingExplanationService::statusChanged, this,
          &MappingWorkbench::explanationStatusChanged);
  connect(m_explanationSvc, &MappingExplanationService::busyChanged, this,
          [this](bool, const QString &) { emit explanationStatusChanged(); });
  connect(m_explanationSvc, &MappingExplanationService::explanationReady, this,
          &MappingWorkbench::onBackgroundExplanationReady);
  connect(&FaciesDisplaySettings::instance(), &FaciesDisplaySettings::thresholdsChanged,
      this, [this] { updateDisplayScale(m_displayScale); emit changed(); });
  // 方向51：不再自装测试替身（原先这里 setPredictionService(new <替身>(this))，
  // 产品里的远端预测就这样悄悄跑着假数据）。
  // 远端预测由装配根显式注入（app/aiwiring.cpp）；本地层位窗聚类是用户
  // 显式选择的 Mock 模式，产物记录真实反射特征来源与 Mock 类别解释。
  if (m_constraints) {
    connect(m_constraints, &ConstraintWorkflow::factorJobFailed, this,
            &MappingWorkbench::errorOccurred);
    // 发布的成果（单因素栅格/等值线）一律激活：补 product.<v> 不可变别名、
    // 发 productReady（上图 + 选中 + 提示）。不能按 factorBusy() 门控——约束页
    // 的等值线走 m_taskSvc 手工任务而非 runFactorWork，m_factorJobTask 从未
    // 设置，门控会把那条链的成果挡在成果列表外。
    connect(m_constraints, &ConstraintWorkflow::factorGenerated, this,
            [this](const QString &h, const QString &, const QString &id) {
              publishFactorAlias(h, id);
            });
    connect(m_constraints, &ConstraintWorkflow::contoursGenerated, this,
            [this](const QString &h, const QString &, const QString &id) {
              publishFactorAlias(h, id);
            });
  }
  connect(m_layers, &QgisLayerService::layerInstantiated, this,
          &MappingWorkbench::styleLayer);
  // .qgz 恢复的图层由 adoptProjectLayers 收编、不发 layerInstantiated，
  // styleLayer 永远不会跑——旧版本烘焙进图层的渲染/标注（相面默认带 ID
  // 序号）原样残留，draft 层的编辑接线同样缺席。工程打开后对在场声明
  // 图层补一次样式：显式选过的按工程条目，没选过的回当前默认口径。
  // 排队连接：等 store/目录在 projectOpened 各处理器里重绑完再跑，
  // versionForLayer 需要新工程的版本库。
  if (m_project)
    connect(m_project, &QgisProjectService::projectOpened, this,
            [this] {
              QVector<LayerDeclaration> declarations;
              if (!m_layers->tryDeclared(&declarations, nullptr))
                return;
              for (const auto &d : declarations)
                if (m_layers->layer(d.layerId))
                  styleLayer(d.layerId);
            },
            Qt::QueuedConnection);
  connect(m_layers, &QgisLayerService::layerDeclared, this,
          [this] { m_productsValid = false; emit changed(); });
  connect(this, &MappingWorkbench::predictionProgress, this, [this](int p) {
    if (m_task)
      m_task->reportBytes(std::clamp(p, 0, 100), 100);
  });
  connect(this, &MappingWorkbench::predictionDetailChanged, this, [this](const QString &detail) {
    if (m_task) m_task->reportDetail(detail);
  });
  // 不在 constraintAdded 上自动快照：每画一条线出一个「约束过程·vN」版本
  // 会刷屏图层树。快照只在使用点做——generateFactor/importConstraints
  // 前置 snapshotConstraints（谱系语义：被计算的约束状态）；实时显示走
  // constraints.<horizon> 声明图层（直读 store，reload 即新）。
}
MappingWorkbench::~MappingWorkbench() {
  cancelClusterWellPreview();
  cancelBackgroundExplanation();
  delete m_explanationSvc;
  m_explanationSvc = nullptr;
  if (m_constraints)
    m_constraints->setPropertyEditStack(nullptr);
  if (m_predictionSession.mockCancelled)
    m_predictionSession.mockCancelled->store(true);
  if (m_predictionSession.prepareCancelled)
    m_predictionSession.prepareCancelled->store(true);
}
void MappingWorkbench::bindCatalog(DataCatalog *catalog, const QString &dir) {
  cancelClusterWellPreview();
  m_propertyEdits.clear(); // #741：旧工程的属性撤销历史随工程切换作废
  cancelPrediction();
  // 综合编图的在飞取消与代次作废由组件 bind 按旧 inline runner 同序收口。
  m_composeService->bind(catalog, dir);
  // 编辑版本保存是同步状态机；切换工程后后续 reserve/resume 一律按新
  // projectDir/catalog 解释 EditSaveJournal，不沿用旧工程目录。
  m_editingVersionService->bind(catalog, dir);
  m_polygonizeService->bind(catalog, dir); // 转面在飞取消/代次作废由组件收口
  // 影响分析/版本对比的在飞取消与代次作废由组件 bind 按旧 inline runner 同序收口。
  m_impactAnalyzer->bind(catalog, dir);
  if (m_catalog)
    disconnect(m_catalog, nullptr, this, nullptr);
  m_constraints->clearConstraintSnapshots(); // L-01：替代动态属性前缀清理暗道
  cancelBackgroundExplanation();
  m_generatedExplanations.clear();
  m_loadedDraftExplanations.clear();
  m_lastAutoExplanations.clear();
  m_editEvidence.clear();
  m_draftEvidence.clear();
  emit editEvidenceChanged();
  emit explanationStatusChanged();
  m_catalog = catalog;
  m_catalogSyncQueued = false;
  m_dir = dir;
  m_versionIndexValid = m_productsValid = false;
  m_aliasVersions.clear(); m_pathVersions.clear(); m_productsCache.clear();
  for (const auto &adapter : std::as_const(m_evidenceSpatialAdapters)) delete adapter.data();
  m_evidenceSpatialAdapters.clear();
  m_attributionLayers.clear(); // shared_ptr 缓存：清表即释放缓存引用
  m_attributionLru.clear();
  // G08：反向索引 sidecar 绑定工程目录——切工程必须重置，否则反查打到
  // 旧工程的索引（头文件注释承诺的行为）。#978：重置与新上下文一并委托组件。
  m_evidenceIndexSync->bind(catalog, dir);
  m_constraintImportJob->bind(catalog, dir); // 重绑作废跨工程晚到 commit
  if (m_wellRemote) m_wellRemote->bindCatalog(catalog, dir);
  m_logVersion.clear();
  m_logCache = {};
  if (catalog)
    connect(catalog, &DataCatalog::changed, this, [this] {
      m_versionIndexValid = m_productsValid = false;
      if (m_catalogSyncQueued)
        return;
      m_catalogSyncQueued = true;
      const QPointer<DataCatalog> bound = m_catalog;
      QMetaObject::invokeMethod(
          this,
          [this, bound] {
            if (m_catalog != bound)
              return;
            m_catalogSyncQueued = false;
            synchronizeCatalogLayers();
            emit changed();
          },
          Qt::QueuedConnection);
    });
  synchronizeCatalogLayers();
  emit catalogBound();
  emit changed();
}
void MappingWorkbench::synchronizeCatalogLayers() {
  if (!m_catalog || !m_catalog->isOpen())
    return;
  QVector<LayerDeclaration> declarations;
  QString error;
  if (!m_layers->tryDeclared(&declarations, &error)) {
    emit errorOccurred(error);
    return;
  }
  QHash<QString, LayerDeclaration> known;
  for (const auto &d : declarations)
    known.insert(d.layerId, d);
  const auto declareMissing = [this, &known](const LayerDeclaration &d, const QString &legacyTitle) {
    // Reopened QGIS projects may still have the original generated display name.
    if (auto *layer = m_layers->layer(d.layerId); layer && layer->name() == legacyTitle && legacyTitle != d.title)
      layer->setName(d.title);
    const auto old = known.value(d.layerId);
    if (old.source == d.source && old.horizon == d.horizon &&
        old.type == d.type && old.title == d.title && old.group == d.group)
      return;
    QString error;
    if (m_layers->declare(d, &error))
      known.insert(d.layerId, d);
    else
      emit errorOccurred(error);
  };
  // Catalog also receives products from the single-factor advanced tools.
  // Every saved version gets its own immutable layer, including products
  // whose original manifest_layer_id or layer_id is a moving current alias.
  for (const auto &a : m_catalog->assets())
    for (const auto &v : m_catalog->versionsForAsset(a.id)) {
      const auto e = v.extra;
      if (!e.value("mapping_product").toBool() ||
          (e.value("layer_type") != "vector" &&
           e.value("layer_type") != "raster"))
        continue;
      LayerDeclaration d;
      d.layerId = QStringLiteral("product.%1").arg(v.id);
      d.horizon = e.value("horizon").toString();
      d.type = e.value("layer_type").toString();
      d.source = DataCatalog::resolvedVersionPath(m_dir, v) +
                 e.value("source_suffix").toString();
      d.group = e.value("group").toString();
      const auto title = e.value("title", a.displayName).toString();
      const auto unit = e.value("unitSelection").toMap();
      const auto legacyTitle = title + tr(" · v%1").arg(v.versionNumber);
      d.title = paleo::mapcaption::productTitle(title, d.horizon, unit, m_analysisUnit, v.versionNumber, true);
      d.title.replace(QStringLiteral("测井优势相"), QStringLiteral("测井相"));
      if (e.value("kind") == "constraint_snapshot" &&
          m_catalog->currentVersion(a.id).id != v.id) {
        m_layers->removeDeclaration(d.layerId);
        continue;
      }
      declareMissing(d, legacyTitle);
      if (e.value("kind") == "constraint_snapshot")
        m_constraints->setConstraintSnapshotPath( // L-01：typed 通道替代动态属性
            d.horizon, filePath(d.source));
      const auto draftId = e.value("draft_id").toString();
      const auto working = e.value("working_path").toString();
      if (!draftId.isEmpty() && !working.isEmpty()) {
        CatalogVersion pathCheck;
        pathCheck.managed = true;
        pathCheck.path = working;
        const auto wp = DataCatalog::resolvedVersionPath(m_dir, pathCheck);
        if (!wp.isEmpty() && QFileInfo::exists(wp)) {
          d.layerId = draftId;
          d.source = wp + QStringLiteral("|layername=features");
          const auto legacyDraft = e.value("title").toString() + tr(" · 工作副本");
          d.title = paleo::mapcaption::productTitle(legacyDraft, d.horizon, unit, m_analysisUnit, 0, true);
          d.title.replace(QStringLiteral("测井优势相"), QStringLiteral("测井相"));
          declareMissing(d, legacyDraft);
        }
      }
    }
}
QString MappingWorkbench::layerForVersion(const QString &versionId,
                                          QString *error) {
  const auto v =
      m_catalog ? m_catalog->versionById(versionId) : CatalogVersion();
  if (!v.id.isEmpty() && !v.extra.value("mapping_product").toBool()) {
    // Reuse an already declared spatial RAW/reference layer whose exact
    // catalog version matches. Never guess by display name or force an editor.
    for (const auto &decl : m_layers->declared())
      if ((decl.type == "vector" || decl.type == "raster") && !decl.layerId.startsWith("draft.") && versionForLayer(decl.layerId).id == v.id)
        return decl.layerId;
    fail(error, tr("该来源版本尚未作为空间图层加载；可在数据管理查看或加载原始资料")); return {};
  }
  if (v.id.isEmpty() || !v.extra.value("mapping_product").toBool() ||
      (v.extra.value("layer_type") != "vector" &&
       v.extra.value("layer_type") != "raster")) {
    fail(error, tr("所选版本不是可联动的编图或单因素图件"));
    return {};
  }
  const auto id = QStringLiteral("product.%1").arg(v.id);
  synchronizeCatalogLayers();
  if (declaration(id).layerId.isEmpty()) {
    fail(error, tr("所选图件版本尚未登记到图层目录"));
    return {};
  }
  return id;
}
void MappingWorkbench::setPredictionService(RemotePredictionService *service) {
  cancelPrediction();
  if (m_remote)
    disconnect(m_remote, nullptr, this, nullptr);
  m_remote = service;
  connectPredictionService(service);
}
void MappingWorkbench::setWellPredictionService(WellPredictionService *service) {
  cancelPrediction();
  if (m_wellRemote) disconnect(m_wellRemote, nullptr, this, nullptr);
  m_wellRemote = service;
  if (service) {
    service->setTaskService(m_taskSvc);
    service->bindCatalog(m_catalog, m_dir);
    connect(service, &WellPredictionService::detailChanged, this,
            [this](const QString &id, const QString &detail) {
      if (id != m_predictionSession.request.id) return;
      emit predictionDetailChanged(detail);
    });
    connect(service, &WellPredictionService::readinessReady, this,
            [this](const QString &id, const QVariantList &wells, const QString &error) {
      if (id.isEmpty() || id != m_readinessId) return; // 迟到/被取代的检查不回显
      const QString horizon = m_readinessHorizon;
      const QStringList missing = m_readinessMissing;
      m_readinessId.clear();
      m_readinessHorizon.clear();
      m_readinessMissing.clear();
      QVariantList rows = wells;
      if (error.isEmpty())
        for (const auto &idMissing : missing)
          rows << QVariantMap{{"id", idMissing}, {"name", idMissing}, {"ready", false},
                              {"reason", tr("缺少可读源文件、测井曲线或有效井坐标")}};
      emit wellReadinessReady(horizon, rows, error);
    });
  }
  connectPredictionService(service);
  emit predictionStatusChanged();
}
QString MappingWorkbench::wellPredictionStatusHint() const {
  return m_wellRemote ? m_wellRemote->statusHint() : predictionStatusHint();
}
void MappingWorkbench::connectPredictionService(RemotePredictionService *service) {
  if (!service)
    return;
  connect(service, &RemotePredictionService::completed, this,
          &MappingWorkbench::finishPrediction);
  connect(service, &RemotePredictionService::progress, this,
          [this](const QString &id, int p) {
            if (id == m_predictionSession.request.id)
              emit predictionProgress(p);
          });
  connect(service, &RemotePredictionService::failed, this,
          [this](const QString &id, const QString &message) {
            if (id != m_predictionSession.request.id)
              return;
            m_predictionSession.request = {};
            endPredictionTask(message);
            emit predictionBusyChanged(false);
            emit errorOccurred(message);
          });
}
void MappingWorkbench::setPredictionStatusHint(const QString &hint) {
  if (m_predictionHint == hint)
    return;
  m_predictionHint = hint;
  emit predictionStatusChanged();
}
bool MappingWorkbench::ready(const QString &h, QString *error, const paleo::strat::UnitSelection *sourceUnit) const {
  const auto &unit = sourceUnit ? *sourceUnit : m_analysisUnit;
  if (!m_catalog || !m_catalog->isOpen() || m_dir.isEmpty()) {
    fail(error, tr("请先打开可写工程"));
    return false;
  }
  if (h.isEmpty() || !DataCatalog::isSafePathSegment(h) ||
      (!isMappingHorizon(h) && h!=paleo::strat::analysisLayerKey(unit))) {
    fail(error, tr("请先选择有效编图层位"));
    return false;
  }
  if(!isMappingHorizon(h)) {
    paleo::data::StratigraphicScheme scheme;
    if(unit.revision.isEmpty()){fail(error,tr("请先选择有效编图层位"));return false;}
    if(!paleo::strat::loadProjectSchemeFromDir(m_dir,unit.schemeId,unit.revision,scheme,nullptr,error))return false;
    const auto *interval = paleo::data::framework::findInterval(scheme,{unit.intervalId.toStdString()});
    if(!unit.isValid() || !interval || interval->status!="valid") {
      fail(error,tr("请先选择有效编图层位"));return false;
    }
  }
  return true;
}
QString MappingWorkbench::schemaVersion(const QString &h) const {
  if (m_catalog)
    for (const auto &a : m_catalog->assets())
      if (a.type == QLatin1String("facies_schema") &&
          a.displayName == QStringLiteral("facies-schema-%1").arg(h))
        return m_catalog->currentVersion(a.id).id;
  return {};
}
QVariantList MappingWorkbench::facies(const QString &h) const {
  const auto id = schemaVersion(h);
  if (!id.isEmpty()) {
    const auto stored =
        m_catalog->versionById(id).extra.value("facies").toList();
    // 旧分类读出即迁移进三级体系（未细分/未归类），项目里不出现未定义相。
    QVariantList upgraded;
    if (FaciesTaxonomy::upgrade(stored, &upgraded)) return upgraded;
    return stored;
  }
  return FaciesCatalog::defaults();
}
bool MappingWorkbench::saveFacies(const QString &h, const QVariantList &items,
                                  QString *error) {
  return saveFaciesForUnit(h, items, m_analysisUnit, error);
}
bool MappingWorkbench::saveFaciesForUnit(const QString &h, const QVariantList &items,
                                         const paleo::strat::UnitSelection &unit, QString *error) {
  if (!readyForAnalysisResult(h, error, &unit))
    return false;
  if (items.isEmpty() || items.size() > 32) {
    fail(error, tr("每个层位需要 1–32 个相类别"));
    return false;
  }
  QVariantList normalized;
  if (!FaciesTaxonomy::normalize(items, &normalized, error)) return false;
  QSet<int> codes;
  for (const auto &v : normalized) {
    const auto f = v.toMap();
    bool ok = false;
    int code = f.value("code").toInt(&ok);
    if (!ok || code < 1 || code > 32767 || codes.contains(code) ||
        f.value("name").toString().trimmed().isEmpty() ||
        !QColor(f.value("color").toString()).isValid()) {
      fail(error, tr("相编码须为不重复的正整数，名称与颜色不能为空"));
      return false;
    }
    if (!f.value("texture").toString().isEmpty() &&
        FaciesCatalog::resourcePath(f.value("texture").toString()).isEmpty()) {
      fail(error, tr("纹理不在本工程纹理库中"));
      return false;
    }
    codes.insert(code);
  }
  DerivedAssetRegistrar r(m_catalog, m_dir);
  auto st = r.stage("facies_schema", QStringLiteral("facies-schema-%1").arg(h),
                    "facies.json", error);
  if (!st.isValid() || !writeJson(st.absolutePath, normalized, error))
    return false;
  QStringList parents;
  if (!schemaVersion(h).isEmpty())
    parents << schemaVersion(h);
  // algo-atom：相图式元数据经 publishArtifacts（staging 路径 ≡ commit；非 Processing OUTPUT，但仍是 DERIVED 登记）
  AlgorithmRunResult schemaRun = paleo::runResultFromOutputPath( st.absolutePath );
  schemaRun.diagnostics.insert( QStringLiteral( "asset_role" ), QStringLiteral( "facies_schema" ) );
  QVariantMap schemaExtra = {
    { QStringLiteral( "horizon" ), h },
    { QStringLiteral( "facies" ), normalized },
    { QStringLiteral( "facies_schema" ), QStringLiteral( "paleo_facies_hierarchy_v1" ) },
    { QStringLiteral( "prediction_level" ), QStringLiteral( "micro_facies" ) },
  };
  if (unit.isValid() && h == paleo::strat::analysisLayerKey(unit))
    schemaExtra.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(unit));
  const bool ok = paleo::publishArtifacts( r, st, schemaRun, parents,
                                           QStringLiteral( "facies-schema" ), schemaExtra, error );
  if (ok) {
    // facies-ux 3：在场的测井相点层跟随新分类重着色。
    const auto schemas = WellAttributeStore::faciesSchemas(m_catalog);
    if (auto *formations = qobject_cast<QgsVectorLayer *>(
            m_layers->layer(WellAttributeStore::formationLayerId())))
      QgisStyleService::applyWellFormationLayerStyle(formations, schemas);
    if (auto *intervals = qobject_cast<QgsVectorLayer *>(
            m_layers->layer(WellAttributeStore::intervalLayerId())))
      QgisStyleService::applyWellAttributeLayerStyle(intervals, schemas);
    emit faciesChanged(h);
  }
  return ok;
}
QVariantList MappingWorkbench::inputs(const QString &kind) const {
  QVariantList out;
  if (!m_catalog || !m_catalog->isOpen())
    return out;
  if (kind == QLatin1String("wells")) {
    // 井相预测按 MD 曲线取样，不依赖井震时深换算；所选层段的窗口与
    // 有效样点由 WellPredictionService 同时用于准备检查和正式运行。
    const auto readiness = paleo::analysisReadiness(m_catalog, m_dir);
    for (const auto &well : m_catalog->entities("well")) {
      if (!readiness.value(well.id).hasCurves)
        continue;
      QStringList parents;
      QString logVersion;
      for (const auto &link : m_catalog->linksForEntity(well.id))
        if (!link.unresolved &&
            QStringList{"well_log", "well_head", "tops", "time_depth", "interpretation", "cuttings", "core"}.contains(
                link.role)) {
          const auto v = m_catalog->currentVersion(link.assetId);
          if (!v.id.isEmpty() &&
              QFileInfo::exists(DataCatalog::resolvedVersionPath(m_dir, v))) {
            parents << v.id;
            if (link.role == "well_log" &&
                (logVersion.isEmpty() || link.isPrimary))
              logVersion = v.id;
          }
        }
      QVariantMap input{{"id", well.id}, {"name", well.name},
                        {"parents", parents}, {"log_version_id", logVersion}};
      // MD prediction does not require a map location. Keep unlocated wells
      // in the result table with null geometry rather than inventing (0, 0).
      if (well.hasSurface && std::isfinite(well.surfaceX) && std::isfinite(well.surfaceY)) {
        input.insert("x", well.surfaceX); input.insert("y", well.surfaceY);
      }
      out << input;
    }
  } else
    for (const auto &a : m_catalog->assets()) {
      bool volume = a.type == QLatin1String("seismic") ||
                    a.type == QLatin1String("seismic_volume");
      for (const auto &l : m_catalog->linksForAsset(a.id))
        volume = volume ||
                 (!l.unresolved && l.role == QLatin1String("seismic_volume"));
      const auto v = m_catalog->currentVersion(a.id);
      if (volume && !v.id.isEmpty() &&
          QFileInfo::exists(DataCatalog::resolvedVersionPath(m_dir, v)))
        out << QVariantMap{{"id", a.id},
                           {"name", a.displayName},
                           {"parents", QStringList{v.id}}};
    }
  return out;
}
LayerDeclaration MappingWorkbench::declaration(const QString &id) const {
  auto result = m_layers->declaration(id);
  result.title.replace(QStringLiteral("测井优势相"), QStringLiteral("测井相"));
  return result;
}
void MappingWorkbench::ensureVersionIndex() const {
  if (!m_catalog) return;
  if (m_versionIndexValid && m_versionIndexSeq == m_catalog->mutationSeq() &&
      m_versionIndexRevision == m_catalog->catalogRevision()) return;
  m_aliasVersions.clear(); m_pathVersions.clear(); m_productsValid = false;
  const auto insert = [](auto &index, const QString &key, const CatalogVersion &v) {
    if (key.isEmpty()) return;
    auto it = index.find(key);
    if (it == index.end() || it->versionNumber < v.versionNumber) index.insert(key, v);
  };
  for (const auto &v : m_catalog->versions()) {
    insert(m_aliasVersions, v.extra.value("layer_id").toString(), v);
    insert(m_aliasVersions, v.extra.value("draft_id").toString(), v);
    insert(m_pathVersions, versionPathKey(DataCatalog::resolvedVersionPath(m_dir, v)), v);
  }
  m_versionIndexSeq = m_catalog->mutationSeq();
  m_versionIndexRevision = m_catalog->catalogRevision();
  m_versionIndexValid = true;
}
CatalogVersion MappingWorkbench::versionForLayer(const QString &id) const {
  if (!m_catalog || id.isEmpty()) return {};
  if (id.startsWith("product.")) {
    const auto exact = m_catalog->versionById(id.mid(8));
    if (!exact.id.isEmpty()) return exact;
  }
  ensureVersionIndex();
  auto found = m_aliasVersions.value(id);
  const auto byPath = m_pathVersions.value(versionPathKey(declaration(id).source));
  if (found.id.isEmpty() || byPath.versionNumber > found.versionNumber) found = byPath;
  return found;
}
QVariantList MappingWorkbench::products(const QString &h) const {
  ensureVersionIndex();
  const auto filter = [&h](const QVariantList &all) {
    if (h.isEmpty()) return all;
    QVariantList out;
    for (const auto &v : all) {
      const auto horizon = v.toMap().value("horizon").toString();
      if (horizon.isEmpty() || horizon == h) out << v;
    }
    return out;
  };
  if (m_productsValid) return filter(m_productsCache);
  QHash<QString, QStringList> children;
  if (m_catalog)
    for (const auto &v : m_catalog->versions()) {
      const auto asset = m_catalog->assetById(v.assetId);
      const auto title = tr("%1 · v%2").arg(v.extra.value("title", asset.displayName).toString()).arg(v.versionNumber);
      for (const auto &parent : v.parentVersionIds) children[parent] << title;
    }
  QVariantList rows;
  for (const auto &d : m_layers->declared()) {
    // h 为空 = 不按层位圈定（全部层位的成果都列出）；有 h 时精确匹配，
    // 无层位声明（井位/测区/底图）在任何视图都保留。
    const auto v = versionForLayer(d.layerId);
    const auto e = v.extra;
    if (m_retiredAnalysisHorizons.contains(d.horizon) || paleo::strat::isRetiredLayerHorizon(d.horizon) ||
        paleo::strat::isRetiredAnalysisResult(e)) continue;
    // Current aliases remain in the layer tree; the result list shows one row
    // per immutable version plus each writable draft.
    if (e.value("mapping_product").toBool() &&
        d.layerId != QStringLiteral("product.%1").arg(v.id) &&
        !d.layerId.startsWith("draft."))
      continue;
    QStringList parentNames, childNames;
    if (m_catalog) {
      for (const auto &parentId : v.parentVersionIds) {
        const auto p = m_catalog->versionById(parentId);
        const auto asset = m_catalog->assetById(p.assetId);
        parentNames
            << tr("%1 · v%2")
                   .arg(p.extra.value("title", asset.displayName).toString())
                   .arg(p.versionNumber);
      }
      childNames = children.value(v.id);
    }
    rows << QVariantMap{{"id", d.layerId},
                        {"name", d.title.isEmpty() ? d.layerId : QString(d.title).replace(QStringLiteral("测井优势相"), QStringLiteral("测井相"))},
                        {"horizon", d.horizon},
                        {"type", d.type},
                        {"version", v.id.isEmpty() ? 0 : v.versionNumber},
                        {"unregistered_product", v.id.isEmpty() && (d.layerId.startsWith("product.") || d.layerId.startsWith("draft."))},
                        {"version_id", v.id},
                        {"asset_id", v.assetId},
                        {"parents", v.parentVersionIds},
                        {"parent_names", parentNames},
                        {"children", childNames},
                        {"kind", e.value("kind")},
                        {"mock", e.value("mock")},
                        {"path", d.source},
                        {"method", v.sourceUri},
                        {"parameters", e},
                        {"draft", d.layerId.startsWith("draft.")}};
  }
  m_productsCache = rows;
  m_productsValid = true;
  return filter(rows);
}
QString MappingWorkbench::record(const QString &path, const QString &h,
                                 const QString &kind, const QString &title,
                                 const QString &type,
                                 const QStringList &parents, QVariantMap extra,
                                 QString *error, const QString &suffix,
                                 const QString &assetKey,
                                 const DerivedFileFingerprint *fingerprint) {
  if (!prepareRecordUnit(h, kind, parents, extra, error))
    return {};
  DataCatalog::BatchSave transaction(m_catalog);
  DerivedAssetRegistrar r(m_catalog, m_dir);
  auto st = r.stage(
      kind,
      assetKey.isEmpty() ? QStringLiteral("%1-%2").arg(h, kind) : assetKey,
      QStringLiteral("result.%1").arg(QFileInfo(path).suffix()), error);
  // #200：调用方传入的 staging 临时 gpkg（artifacts/staging/<uid>.gpkg）在
  // 失败路径上无人回收——多个调用点在失败后残留文件（含 -wal/-shm/-journal/
  // .aux.xml 边车）。只清理 staging 目录下的输入，不动受管副本与用户目录。
  const auto discardStagingInput = [this, &path]() {
    if (!QDir::cleanPath(path).startsWith(
            QDir(m_dir).filePath("artifacts/staging/")))
      return;
    for (const QString &candidate : QStringList{path, path + "-wal", path + "-shm",
                                                path + "-journal", path + ".aux.xml"})
      QFile::remove(candidate);
  };
  if (!st.isValid())
  {
    discardStagingInput();
    return {};
  }
  bool published = false;
  QString registeredPath = st.absolutePath;
  const auto cleanup = qScopeGuard([&] {
    if (!published) {
      transaction.abort();
      QFile::setPermissions(registeredPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
      QFile::remove(registeredPath);
    }
  });
  const auto id = QStringLiteral("product.%1").arg(st.versionId);
  const auto group =
      (kind.contains("prediction") || paleo::seismic::isRawClusterProduct(kind)) ? QStringLiteral("02_Prediction")
      : kind.contains("constraint") ? PaleoLayerVocabulary::kConstraintsGroup
                                    : QStringLiteral("05_PaleoMap");
  if (extra.contains("spatial_edit_events")) {
    auto events = extra.value("spatial_edit_events").toList();
    for (auto &entry : events) {
      auto event = entry.toMap();
      if (event.value("version_id").toString().isEmpty()) {
        event.insert("version_id", st.versionId); event.insert("after_revision", st.versionNumber);
        entry = event;
      }
    }
    extra.insert("spatial_edit_events", events);
  }
  extra.insert("mapping_product", true);
  extra.insert("layer_id", id);
  extra.insert("horizon", h);
  extra.insert("kind", kind);
  extra.insert("display_mode", FaciesHierarchy::productDisplayMode(kind,
      extra.value("display_mode", "auto").toString()));
  extra.insert("title", title);
  extra.insert("layer_type", type);
  extra.insert("source_suffix", suffix);
  extra.insert("group", group);
  extra.insert("created_at",
               QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
  for (const auto &parent : parents) {
    const auto source = m_catalog->versionById(parent).extra;
    if (source.value("mock").toBool()) extra.insert("mock", true);
    if (source.value("synthetic_input").toBool()) extra.insert("synthetic_input", true);
  }
  if (!extra.contains("facies") && !paleo::seismic::isRawClusterProduct(kind))
    extra.insert("facies", facies(h));
  // facies-ux 5：证据链（输入版本 + 模型/参数指纹 + 支撑井/地震属性 + 软件版本）。
  if (!extra.contains("evidence"))
    extra.insert("evidence", paleo::workflow_detail::evidenceRecord(m_catalog, parents, extra));
  auto attested = fingerprint ? *fingerprint : DerivedFileFingerprint{};
  QString actual = path;
  if (fingerprint) {
    if (!fingerprint->matches(path) || !QFile::rename(path, st.absolutePath)) {
      fail(error, tr("无法发布已校验的计算成果"));
      discardStagingInput(); // rename 未成功时输入仍在原处
      return {};
    }
    actual = st.absolutePath;
    attested.path = actual;
  }
  // algo-atom P1-extend：MappingWorkbench::record 经 publishArtifacts
  // （覆盖 polygonize / 编图产品等走 record 的算法类产出）
  const AlgorithmRunResult runResult = paleo::runResultFromOutputPath(actual);
  if (!paleo::publishArtifacts(r, st, runResult, parents,
                               extra.value("method", kind).toString(), extra, error,
                               fingerprint ? &attested : nullptr)) {
    if (fingerprint)
      QFile::remove(actual);
    discardStagingInput();
    return {};
  }
  const auto registered = m_catalog->versionById(st.versionId);
  registeredPath = DataCatalog::resolvedVersionPath(m_dir, registered);
  LayerDeclaration d;
  d.layerId = id;
  d.horizon = h;
  d.type = type;
  d.source = registeredPath + suffix;
  d.group = group;
  d.title = paleo::mapcaption::productTitle(title, h, registered.extra.value("unitSelection").toMap(),
                                           m_analysisUnit, registered.versionNumber, true);
  if (!m_layers->declare(d, error)) {
    discardStagingInput();
    return {};
  }
  if (!transaction.flush(error)) {
    m_layers->removeDeclaration(id);
    discardStagingInput();
    return {};
  }
  published = true;
  discardStagingInput();
  emit changed();
  emit productReady(h, id);
  if (m_project && !m_project->projectPath().isEmpty() &&
      !m_project->writeProject())
    emit errorOccurred(tr("图件已登记，但工程视图保存失败：%1")
                           .arg(m_project->lastErrors().join("；")));
  return id;
}
QString MappingWorkbench::openWellAttributes(QString *error) {
  return WellAttributeStore::open(m_catalog, m_dir, m_layers, false, true, error)
             ? WellAttributeStore::intervalLayerId() : QString();
}
QString MappingWorkbench::openWellFormations(QString *error) {
  return WellAttributeStore::open(m_catalog, m_dir, m_layers,
                                  WellAttributeStore::Table::Formations, true, error)
             ? WellAttributeStore::formationLayerId() : QString();
}
void MappingWorkbench::ensureWellBaseLayers() {
  if (!m_layers)
    return;
  // #202：井位层/属性表物化失败此前只写进局部 error 后无人消费——井位层
  // 没了完全静默。收集最后一次非空 error 经 errorOccurred 如实上抛。
  QString error;
  for (const auto table : {WellAttributeStore::Table::Intervals,
                           WellAttributeStore::Table::Formations,
                           WellAttributeStore::Table::Factors}) {
    QString tableError;
    if (!WellAttributeStore::open(m_catalog, m_dir, m_layers, table,
                                  /*create=*/false, &tableError) &&
        !tableError.isEmpty())
      error = tableError;
  }
  // 未声明 wells = 工区尚无可定位井（AppContext 约定不声明空图层），静默降级；
  // 只有已声明却物化失败才上抛（#202）。
  if (!m_layers->layer(QStringLiteral("wells")) &&
      !m_layers->declaration(QStringLiteral("wells")).layerId.isEmpty()) {
    QString wellsError;
    m_layers->instantiate(QStringLiteral("wells"), &wellsError);
    if (!wellsError.isEmpty())
      error = wellsError;
    else if (error.isEmpty() && !m_layers->layer(QStringLiteral("wells")))
      error = tr("井位图层未能物化");
  }
  if (!error.isEmpty())
    emit errorOccurred(error);
}
QVariantList MappingWorkbench::wellFormationUpdates(
    const QVariantList &points, const QVariantList &schema, bool predicted,
    const QString &method, const QString &jobId) const {
  QVariantList updates;
  if (!m_catalog)
    return updates;
  ProjectDataFacade data;
  data.setCatalog(m_catalog.data(), m_dir);
  for (const auto &v : points) {
    const auto point = v.toMap();
    if (point.value("depth_mock").toBool())
      continue; // 合成深度只供旧结果展示，不能维护真实地层。
    const QString wellId = point.value("id").toString();
    QVector<FaciesSpan> spans;
    double bottom = 0;
    for (const auto &value :
         QJsonDocument::fromJson(point.value("facies_intervals").toString().toUtf8())
             .toVariant().toList()) {
      const auto interval = value.toMap();
      const auto code = interval.value("code");
      spans.append({interval.value("top").toDouble(), interval.value("bottom").toDouble(),
                    FaciesCatalog::find(schema, code).value("name").toString(), code.toInt()});
      bottom = std::max(bottom, interval.value("bottom").toDouble());
    }
    auto tops = data.topsForMapping(wellId);
    tops.erase(std::remove_if(tops.begin(), tops.end(),
                              [](const WellTop &t) { return !std::isfinite(t.md); }),
               tops.end());
    std::stable_sort(tops.begin(), tops.end(),
                     [](const WellTop &a, const WellTop &b) { return a.md < b.md; });
    QVector<WellComposite::FormationInterval> formations;
    QSet<QString> names;
    for (qsizetype i = 0; i < tops.size(); ++i) {
      const double base = i + 1 < tops.size() ? tops[i + 1].md : bottom;
      if (tops[i].horizon.trimmed().isEmpty() || !(base > tops[i].md) ||
          names.contains(tops[i].horizon.trimmed()))
        continue;
      names.insert(tops[i].horizon.trimmed());
      WellComposite::FormationInterval f;
      f.name = tops[i].horizon.trimmed();
      f.topDepth = float(tops[i].md);
      f.bottomDepth = float(base);
      f.unitType = f.name.endsWith(QStringLiteral("组")) ? QStringLiteral("组")
                                                         : QStringLiteral("段");
      formations.append(f);
    }
    if (point.contains("formation_intervals")) {
      formations.clear();
      const auto stored = point.value("formation_intervals");
      const auto frozen = stored.metaType().id() == QMetaType::QVariantList
          ? stored.toList()
          : QJsonDocument::fromJson(stored.toString().toUtf8()).toVariant().toList();
      for (const auto &value : frozen) {
        const auto row = value.toMap();
        WellComposite::FormationInterval formation;
        formation.name = row.value("name").toString();
        formation.unitType = row.value("unit_type").toString();
        formation.topDepth = float(row.value("top").toDouble());
        formation.bottomDepth = float(row.value("bottom").toDouble());
        formations.append(formation);
      }
    }
    for (const auto &d : paleo::faciesmapping::dominantFaciesByFormation(formations, spans)) {
      QVariantMap row{{"well_id", wellId}, {"formation", d.formation},
        {"unit_type", d.unitType}, {"top_md", d.top}, {"base_md", d.bottom},
        {"thickness_md", d.thickness}, {"dominant_facies", d.dominant},
        {"facies_code", d.dominantCode > 0 ? QVariant(d.dominantCode) : QVariant()},
        {"dominant_thickness_md", d.dominantThickness}, {"dominant_ratio", d.ratio},
        {"coverage", d.coverage}, {"tie", d.tie}, {"facies_composition", d.composition}};
      const auto hierarchy = FaciesCatalog::attributes(schema, d.dominantCode);
      row.insert("facies", hierarchy.value("facies_name"));
      row.insert("sub_facies", hierarchy.value("subfacies"));
      row.insert("micro_facies", hierarchy.value("microfacies"));
      if (predicted) {
        row.insert("predicted_dominant", d.dominant);
        if (point.contains("prediction_status")) {
          row.insert("prediction_status", point.value("prediction_status"));
          row.insert("prediction_reason", point.value("prediction_reason"));
        }
        row.insert("source", QStringLiteral("wells_prediction"));
        row.insert("model", point.value("prediction_model", method));
        row.insert("job_id", point.value("prediction_job_id", jobId));
      }
      updates << row;
    }
  }
  return updates;
}


bool MappingWorkbench::generateFactor(const QString &h, const QString &factor,
                                      const QVariantMap &params,
                                      QString *error) {
  if (!readyForAnalysisResult(h, error))
    return false;
  if (!m_constraints) {
    fail(error, tr("约束工作流未绑定"));
    return false;
  }
  if (!m_constraints->saveConstraintEdits(h, error))
    return false;
  if (!m_constraints->loadConstraints(h).isEmpty() &&
      snapshotConstraints(h, {}, error).isEmpty())
    return false;
  const auto points = params.value("pointsLayerId").toString();
  auto options = params;
  // P3：正式单因素生成携带冻结单元上下文——引擎入口（ConstraintWorkflow::
  // generateFactor）已按 DS 实体核验并统一派生成果/约束双键；映射层位界面名
  // 不再单独驱动成果键。无有效单元时由引擎按工程方案存在性明确拒绝。
  if (m_analysisUnit.isValid() && h == paleo::strat::analysisLayerKey(m_analysisUnit))
    options.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(m_analysisUnit));
  if (!points.isEmpty()) {
    auto parent = ensureInputVersion(points, error);
    if (parent.isEmpty())
      return false;
    options.insert("parentVersionIds", QStringList{parent});
    const auto snapshot =
        m_catalog->versionById(parent).extra.value("layer_id").toString();
    if (!snapshot.isEmpty())
      options.insert("pointsLayerId", snapshot);
  }
  // structural_idw 按格网分辨率成图，没有 cellSize 契约——跳过像元数闸门
  //（其域规模由边界多边形 + GRID_RESOLUTION 控制，引擎自限）。
  const bool structural =
      options.value("method").toString() == QLatin1String("structural_idw");
  if (!structural) {
    if (auto *samples = m_layers->instantiate(
            options.value("pointsLayerId").toString(), error)) {
      const auto extent = samples->extent();
      const double cell = options.value("cellSize", 100).toDouble();
      if (!std::isfinite(cell) || cell <= 0 ||
          std::ceil(std::max(extent.width() * 1.2, cell * 2) / cell) *
                  std::ceil(std::max(extent.height() * 1.2, cell * 2) / cell) >
              4 * 1024 * 1024) {
        fail(error,
             tr("单因素网格超过 400 万像元，请增大网格间距或缩小输入范围"));
        return false;
      }
    } else
      return false;
  }
  if (!m_constraints->generateFactor(h, factor, options, error))
    return false;
  // 在途任务由 factorGenerated→publishFactorAlias 收尾；同步路径同一条
  // 信号链已在调用内发射，这里不再自行 declare/productReady（否则双发）。
  if (m_constraints->factorBusy())
    return true;
  if (m_project && !m_project->projectPath().isEmpty())
    m_project->writeProject();
  return true;
}
bool MappingWorkbench::generateContours(const QString &h, const QString &id,
                                        double interval, QString *error) {
  if (!readyForAnalysisResult(h, error) || declaration(id).horizon != h) {
    if (error && error->isEmpty()) fail(error, tr("等值线输入必须属于当前层位"));
    return false;
  }
  if (!m_constraints) {
    fail(error, tr("约束工作流未绑定"));
    return false;
  }
  const auto contourExtra = versionForLayer(id).extra;
  const auto contourKind = contourExtra.value("kind").toString();
  const auto contourSource = contourExtra.value("value_source").toString();
  if (paleo::singlefactor::rejectsQuantitativeUse(contourKind, contourSource)) {
    fail(error, tr("解释性制图成果不能当作分析场提取等值线"));
    return false;
  }
  if (contourKind != QLatin1String("single_factor_raster") &&
      !id.startsWith("factor.")) {
    fail(error, tr("请选择连续单因素栅格，类别相图不能生成等值线"));
    return false;
  }
  if (!m_constraints->generateContours(h, id, interval, error))
    return false;
  // 在途任务由 contoursGenerated→publishFactorAlias 收尾；同步路径同一条
  // 信号链已在调用内发射，这里不再自行 declare/productReady（否则双发）。
  if (m_constraints->factorBusy())
    return true;
  if (m_project && !m_project->projectPath().isEmpty())
    m_project->writeProject();
  return true;
}
int MappingWorkbench::labelMode(const QString &id) const {
  // 只有「应用标注」显式选过才写工程条目；没选过按几何给默认（面只标相名，
  // 不带 ID 序号——2026-10-10 用户要求）。
  const int fallback = MappingArtifactWriter::defaultFaciesLabelMode(
      qobject_cast<QgsVectorLayer *>(m_layers ? m_layers->layer(id) : nullptr));
  return m_project && m_project->project()
             ? m_project->project()->readNumEntry("paleo/faciesLabels", id,
                                                  fallback)
             : fallback;
}
bool MappingWorkbench::setLabelMode(const QString &id, int mode,
                                    QString *error) {
  auto *layer = qobject_cast<QgsVectorLayer *>(m_layers->instantiate(id));
  if (!layer || layer->fields().indexOf("facies_code") < 0 || mode < 0 ||
      mode > 4) {
    fail(error, tr("请选择井相点图或矢量相面；栅格请先转为相面。"));
    return false;
  }
  MappingArtifactWriter::applyFaciesLabels(layer, mode);
  if (m_project && m_project->project())
    m_project->project()->writeEntry("paleo/faciesLabels", id, mode);
  emit changed();
  return true;
}
bool MappingWorkbench::supportsFaciesDisplay(const QString &id) const {
  const auto extra = versionForLayer(id).extra;
  const auto kind = extra.value("kind").toString();
  const auto source = extra.value("value_source").toString();
  return extra.value("mapping_product").toBool() &&
      !extra.value("facies").toList().isEmpty() &&
      !kind.startsWith(QLatin1String("constraint")) &&
      !paleo::singlefactor::isAnalysisFactorRaster(kind, source) &&
      !paleo::singlefactor::rejectsQuantitativeUse(kind, source) &&
      kind != QLatin1String("contour_lines") && kind != QLatin1String("well_factor_points");
}

void MappingWorkbench::styleLayer(const QString &id) {
  // 约束线图层（constraints.<层位>）按 type 语义分类渲染——方向线/打断线
  // /软边界等在图面可辨（版本目录不入册，mapping_product 分支管不着）。
  if (id.startsWith(QLatin1String("constraints."))) {
    if (auto *v = qobject_cast<QgsVectorLayer *>(m_layers->layer(id)))
      QgisStyleService::applyConstraintLayerStyle(v);
    return;
  }
  const auto v = versionForLayer(id);
  if (!v.extra.value("mapping_product").toBool())
    return;
  auto *layer = m_layers->layer(id);
  if (!layer)
    return;
  if (layer->name().contains(QStringLiteral("测井优势相")))
    layer->setName(QString(layer->name()).replace(QStringLiteral("测井优势相"), QStringLiteral("测井相")));
  layer->setCustomProperty("paleoAssetId", v.assetId);
  layer->setCustomProperty("paleoVersionId", v.id);
  const auto styledKind = v.extra.value("kind").toString();
  if (paleo::seismic::isRawClusterProduct(styledKind)) {
    QgisStyleService::applySeismicClusterStyle(layer, v.extra.value("cluster_ids").toList());
    return;
  }
  const auto styledSource = v.extra.value("value_source").toString();
  const bool analysisRaster =
      paleo::singlefactor::isAnalysisFactorRaster(styledKind, styledSource);
  const bool cartographic =
      paleo::singlefactor::rejectsQuantitativeUse(styledKind, styledSource);
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
    vector->setReadOnly(!id.startsWith("draft."));
    if (id.startsWith("draft.") && vector->geometryType() == Qgis::GeometryType::Polygon) {
      // P5 W6（#1015）：编辑器绑定按签名判定——版本 id、footprint 来源（sidecar
      // 路径 + 摘要）或相表变化才重新 install 并读取 sidecar；普通编辑命令
      // 结束、undo/redo、选中变化只走下方轻量刷新，不重装编辑生命周期、
      // 不重复读取冻结覆盖范围。签名存图层实例：图层重建/换源自然重装；
      // install 失败不记签名（下次照实重试，不跳过业务校验）。
      const auto footprintSummary =
          v.extra.value(QString::fromLatin1(FaciesPartitionState::kFootprintSummaryKey)).toMap();
      const QString signature =
          v.id + QChar(0x1f) +
          v.extra.value(QString::fromLatin1(FaciesPartitionState::kFootprintPathKey)).toString() +
          QChar(0x1f) + footprintSummary.value(QStringLiteral("sha256")).toString() + QChar(0x1f) +
          QString::fromUtf8(QJsonDocument(QJsonArray::fromVariantList(v.extra.value("facies").toList()))
                                .toJson(QJsonDocument::Compact));
      if (FaciesPartitionState::bindingSignature(vector) != signature) {
        QString error;
        // #540 子项 2：冻结覆盖范围读 sidecar，旧版本字段（partition_footprint_wkb）兜底。
        if (!FaciesPartitionEditor::install(vector, v.extra.value("facies").toList(),
                                            FaciesPartitionState::loadFootprint(m_dir, v.extra), &error)) {
          vector->setAllowCommit(false); emit errorOccurred(error); return;
        }
        FaciesPartitionState::setBindingSignature(vector, signature);
      }
    }
    // facies-ux 4：属性表里 facies_code 用相名称下拉（值映射到编码），
    // 地震相 / 测井相工作副本可直接在列表中改相（改动由 DraftAutosave 随时保存）。
    if (const int codeField = vector->fields().indexOf("facies_code"); codeField >= 0) {
      const auto schema = v.extra.value("facies").toList();
      if (!schema.isEmpty()) {
        QVariantList map;
        for (const auto &entry : schema) {
          const auto f = entry.toMap();
          map << QVariantMap{{QStringLiteral("%1 · %2").arg(f.value("code").toInt()).arg(f.value("name").toString()),
                              f.value("code").toInt()}};
        }
        vector->setEditorWidgetSetup(
            codeField, QgsEditorWidgetSetup(QStringLiteral("ValueMap"), {{QStringLiteral("map"), map}}));
      }
    }
    if (!vector->property("faciesSelectionAttached").toBool()) {
      vector->setProperty("faciesSelectionAttached", true);
      connect(vector, &QgsVectorLayer::selectionChanged, this,
              [this, id] { emit displayChanged(id); });
    }
    if (id.startsWith("draft.") && vector->fields().indexOf(MappingFeatureIdentity::UidField) >= 0) {
      QString identityError;
      if (auto *observer = MappingFeatureIdentity::Observer::attach(vector, &identityError)) {
        if (FaciesPartitionState::workbenchBinding(observer) != this) {
          FaciesPartitionState::setWorkbenchBinding(observer, this);
          const QPointer<QgsVectorLayer> safeVector(vector);
          connect(observer, &MappingFeatureIdentity::Observer::editHistoryChanged,
                  this, [this, id] { refreshLastExplanation(id); }, Qt::QueuedConnection);
          connect(this, &QObject::destroyed, observer, [observer] {
            FaciesPartitionState::setWorkbenchBinding(observer, nullptr);
          });
          connect(observer, &MappingFeatureIdentity::Observer::publicationStateChanged,
                  this, [this, id] { emit displayChanged(id); });
          connect(observer, &MappingFeatureIdentity::Observer::businessEdit, this,
                  [this, safeVector, id](qint64 fid, const QString &kind) {
            if (!safeVector) return;
            QString error;
            if (!recordSpatialInterpretationEdit(id, fid, kind, &error)) {
              rememberNativeFailure(safeVector, "feature:" + QString::number(fid), error);
              emit errorOccurred(error);
            } else {
              // A successful B cannot erase A's failed audit in the same command.
              rememberNativeFailure(safeVector, "feature:" + QString::number(fid), {});
            }
          });
          connect(observer, &MappingFeatureIdentity::Observer::failed, this,
                  [this, safeVector](const QString &reason) {
            if (safeVector) {
              rememberNativeFailure(safeVector, QStringLiteral("observer"), reason);
            }
            emit errorOccurred(reason);
          });
          connect(vector, &QgsVectorLayer::afterRollBack, this, [this, safeVector, id] {
            if (!safeVector) return;
            QString error;
            const bool valid = validWorkingEvidence(safeVector, declaration(id).horizon, m_catalog, &error);
            FaciesPartitionState::setEvidenceFailures(safeVector, {});
            FaciesPartitionState::setEvidenceFailure(safeVector, {});
            if (!valid) rememberNativeFailure(safeVector, QStringLiteral("rollback"), error);
            else safeVector->setAllowCommit(true);
          });
        }
      } else {
        vector->setAllowCommit(false); emit errorOccurred(identityError);
      }
    }
    if (id.startsWith("draft.") &&
        !vector->property("faciesSyncAttached").toBool()) {
      vector->setProperty("faciesSyncAttached", true);
      FaciesPartitionState::setRequireTopology(vector,
                                              vector->geometryType() == Qgis::GeometryType::Polygon);
      connect(vector, &QgsVectorLayer::editCommandEnded, this, [this, id] {
        styleLayer(id);
        emit displayChanged(id);
      });
      connect(vector, &QgsVectorLayer::afterCommitChanges, this, [this, id, vector] {
        confirmMaterializedExplanations(id);
        vector->setProperty("paleoEditSaveReservation", {});
      });
      connect(vector, &QgsVectorLayer::afterRollBack, this, [this, id, vector] {
        abortPendingMaterializedExplanations(id);
        discardEditSaveReservation(id, vector->property("paleoEditSaveReservation").toString());
        vector->setProperty("paleoEditSaveReservation", {});
        styleLayer(id);
        emit displayChanged(id);
      });
      FaciesHierarchyRenderer::watchUndo(vector, this, [this, id] {
        if (auto *current = qobject_cast<QgsVectorLayer *>(m_layers->layer(id))) {
          // Release only our own coverage veto after native undo/repair. A
          // rejected commit must not permanently lock a now-valid edit buffer.
          if (FaciesPartitionState::commitRejected(current) &&
              FaciesPartitionState::evidenceFailure(current).isEmpty() &&
              FaciesHierarchyRenderer::validateTopology(current, nullptr)) {
            FaciesPartitionState::setCommitRejected(current, false);
            current->setAllowCommit(true);
          }
          styleLayer(id);
          emit displayChanged(id);
        }
      });
      connect(vector, &QgsVectorLayer::beforeCommitChanges, this,
              [this, vector, id] {
                // #1093：提交时再读当前版本的相分类，不得在接线时按值捕获过期 schema。
                const auto schema = versionForLayer(id).extra.value("facies").toList();
                // Capture the user's buffer before normalization opens its own native
                // edit command. An empty commit must not reserve a new map version.
                const bool hadLayerEdits = vector->isModified();
                const bool previouslyAllowed = vector->allowCommit();
                QString error = FaciesPartitionState::evidenceFailure(vector);
                const bool evidenceOk = previouslyAllowed && error.isEmpty() &&
                    validWorkingEvidence(vector, declaration(id).horizon, m_catalog, &error);
                const bool topologyOk = evidenceOk && FaciesHierarchyRenderer::validateTopology(vector, &error);
                if (evidenceOk) FaciesPartitionState::setCommitRejected(vector, !topologyOk);
                const bool synced = topologyOk &&
                    MappingArtifactWriter::syncFaciesAttributes(vector, schema, &error);
                if (synced)
                  materializePendingExplanations(vector, id);
                else
                  abortPendingMaterializedExplanations(id);
                bool ok = synced && validWorkingEvidence(vector, declaration(id).horizon, m_catalog, &error);
                vector->setProperty("paleoEditSaveError", {});
                if (ok && hadLayerEdits) {
                  QString token;
                  ok = reserveEditSave(id, &token);
                  if (!token.isEmpty()) vector->setProperty("paleoEditSaveReservation", token);
                  if (!ok) {
                    error = tr("无法写入版本登记记录，图层修改保留在编辑缓冲区。请恢复工程目录的写入权限后重试。");
                    vector->setProperty("paleoEditSaveError", error);
                    // The veto covers this provider write. Restore it on return to the
                    // event loop so a repaired directory can be retried in the same session.
                    QMetaObject::invokeMethod(vector, [vector] {
                      if (vector->isEditable() && vector->property("paleoEditSaveError").isValid() &&
                          FaciesPartitionState::evidenceFailure(vector).isEmpty() &&
                          !FaciesPartitionState::commitRejected(vector)) vector->setAllowCommit(true);
                    }, Qt::QueuedConnection);
                  }
                }
                // Never override a rejection from an earlier beforeCommit consumer.
                vector->setAllowCommit(ok && vector->allowCommit());
                if (!ok)
                  abortPendingMaterializedExplanations(id);
                if (!ok && error.isEmpty()) error = tr("图层提交已被证据或图元身份校验拒绝，请修复或撤销修改");
                if (!ok)
                  emit errorOccurred(error);
              });
    }
  }
  if (analysisRaster || cartographic)
    FactorStyleWriter::applyTo(qobject_cast<QgsRasterLayer *>(layer),
                               v.extra.value("factor_id").toString());
  // P5-W2：井点因子成果层（product.<versionId> 历史成果与工程重开同路）——
  // 井名 + factor_value 实际值双行标注。语义核对不过（缺 factor_value 等）
  // 如实报错，不借其他字段冒充因子值；套用后即返回，不走相显示。
  if (styledKind == QLatin1String("well_factor_points")) {
    if (auto *sampleVector = qobject_cast<QgsVectorLayer *>(layer)) {
      QString sampleError;
      if (!PaleoSamplePointStyle::applyWellFactorLabels(sampleVector, &sampleError))
        emit errorOccurred(sampleError);
    }
    return;
  }
  if (!supportsFaciesDisplay(id)) {
    // 分析与制图绕行等值线共用双描边和数字 halo，兼容 ELEV/level。
    if ((styledKind == QLatin1String("contour_lines") ||
         styledKind == QLatin1String("single_factor_cartographic_contour")))
      if (auto *vector = qobject_cast<QgsVectorLayer *>(layer))
        QgisStyleService::applyContourLayerStyle(vector);
    return;
  }
  layer->setCustomProperty("paleo/faciesDisplayMode", FaciesHierarchy::productDisplayMode(styledKind,
      layer->customProperty("paleo/faciesDisplayMode", v.extra.value("display_mode", "auto")).toString()));
  // 新图层（编辑副本、保存的新版本）尚无固定属性时，从版本记录带入相类固定；
  // 图层上已有（含显式清空的 "{}"）则以图层为准，旧版本无该字段即无固定。
  if (!layer->customProperty("paleo/faciesPinnedLevels").isValid() &&
      !v.extra.value("pinned_levels").toString().isEmpty())
    layer->setCustomProperty("paleo/faciesPinnedLevels", FaciesHierarchy::encodePins(
        FaciesHierarchy::parsePins(v.extra.value("pinned_levels").toString())));
  FaciesHierarchyRenderer::apply(layer, v.extra.value("facies").toList(),
                                 resolvedLevel(id));
  if (auto *vector = qobject_cast<QgsVectorLayer *>(layer)) {
    MappingArtifactWriter::applyFaciesLabels(vector, labelMode(id));
    vector->setReadOnly(!id.startsWith("draft."));
  }
}
