// 层：测试壳
// P3/W5–W7：证据确认完成状态、失败注入、定向恢复与后台重复投影幂等。
// 验收矩阵：Catalog 成功而 DS 失败 → 表达已提交但证据未完成（持久 pending），
// 旧成果可读、受管文件不被误删；重试/重复 sync → 绑定按稳定 id 幂等，
// 无影子事实源；agent_result 只精确识别 Host 核验的 constraint.idw 产物。
#include <QtTest>
#include <gdal.h>
#include <qgsapplication.h>
#include "catalog/datacatalog.h"
#include "io/areamodel.h"
#include "metadata/layermanifest.h"
#include "metadata/paleoprojectstore.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprocessingservice.h"
#include "qgis/qgisprojectservice.h"
#include <paleo_data/service.h>
#include "services/subintervalfactors.h"
#include "workflow/analysisresultsync.h"
#include "workflow/workflows.h"
#include "services/stratigraphicsubintervals.h"
#include "workflow/factorevidenceconfirmation.h"
#include "workflow/derivedassets.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <cmath>

using namespace paleo;

namespace {
struct EvidenceFixture
{
  QTemporaryDir dir;
  DataCatalog catalog;
  paleo::strat::UnitSelection unit;
  QString schemeId;

  bool init()
  {
    if (!dir.isValid() || !catalog.open(dir.path()))
      return false;
    std::string detail;
    paleo::data::DataService ds;
    const auto root = area_model::directory(dir.path()).toStdString();
    if (!ds.createProject(root, "evidence-test", detail))
      return false;
    const auto raw = dir.filePath(QStringLiteral("source.txt"));
    {
      QFile file(raw);
      if (!file.open(QIODevice::WriteOnly))
        return false;
      file.write("evidence");
      file.close();
    }
    paleo::data::ParsedFile parsed;
    parsed.path = raw.toStdString();
    parsed.kind = "test";
    parsed.status = "parsed";
    paleo::data::WellDataset well;
    well.wellInfo.wellName = "W-1";
    well.wellInfo.wellheadX = 0;
    well.wellInfo.wellheadY = 0;
    well.defaultDepthInfo.depthType = "MD";
    well.defaultDepthInfo.depthUnit = "m";
    parsed.wells.push_back(well);
    const auto sha = QCryptographicHash::hash(QByteArray("evidence"), QCryptographicHash::Sha256).toHex().toStdString();
    long long sourceId = 0;
    if (!ds.importPreparedFile(raw.toStdString(), raw.toStdString(), raw.toStdString(), sha, parsed, sourceId, detail))
      return false;
    std::vector<paleo::data::WellSummary> wells;
    if (!ds.listWells(wells, detail) || wells.empty())
      return false;
    paleo::data::StratigraphicScheme scheme;
    std::vector<paleo::data::FrameworkIssue> issues;
    auto draft = paleo::strat::draftScheme(
        "scheme", "scheme", {"TOP", "BASE"}, {{wells.front().id, {{"TOP", 100.}, {"BASE", 200.}}}});
    if (!ds.commitStratigraphicScheme(draft, {}, scheme, issues, detail))
      return false;
    unit = paleo::strat::makeSelection(scheme, QString::fromStdString(scheme.intervals.front().id.value));
    schemeId = unit.schemeId;
    return unit.isValid();
  }

  // 提交一个携带冻结单元身份的单因素栅格版本（模拟正式发布产物）。
  QString commitFactorVersion(const QString &assetType, const QVariantMap &extra)
  {
    DerivedAssetRegistrar registrar(&catalog, dir.path());
    QString error;
    const auto st = registrar.stage(assetType, QStringLiteral("f"), QStringLiteral("f.tif"), &error);
    if (!st.isValid())
      return {};
    {
      QFile file(st.absolutePath);
      if (!file.open(QIODevice::WriteOnly))
        return {};
      file.write("factor-raster");
      file.close();
    }
    DerivedFileFingerprint fp = DerivedFileFingerprint::read(st.absolutePath, {}, &error);
    if (fp.sha256.isEmpty())
      return {};
    DerivedOutputSetReceipt receipt;
    if (!registrar.commit(st, {}, QStringLiteral(""), extra, &error, &fp)) {
      qWarning("commitFactorVersion failed: %s", qPrintable(error));
      return {};
    }
    return st.versionId;
  }

  int bindingCount(const QString &versionId)
  {
    return bindingIdCount(QStringLiteral("catalog.") + versionId);
  }

  int bindingIdCount(const QString &bindingId)
  {
    paleo::data::DataService ds;
    std::string detail;
    if (!ds.openProjectReadOnly(area_model::directory(dir.path()).toStdString(), detail))
      return -1;
    std::vector<paleo::data::SubIntervalResultBinding> bindings;
    if (!ds.listSubIntervalResults(schemeId.toStdString(), paleo::data::SubIntervalId{}, bindings, detail))
      return -1;
    const auto id = bindingId.toStdString();
    return static_cast<int>(std::count_if(bindings.begin(), bindings.end(),
                                          [&](const auto &b) { return b.id == id; }));
  }
};

struct EvidenceFlagGuard
{
  EvidenceFlagGuard() { paleo::factor_evidence::setEvidencePublishFailureForTest(false); }
  ~EvidenceFlagGuard() { paleo::factor_evidence::setEvidencePublishFailureForTest(false); }
};

// 真实井 + 分层 + 声明井点，供提取/插值信号验收。坐标与身份测试同系。
struct WorkflowScheme
{
  QTemporaryDir dir;
  DataCatalog catalog;
  QgisProjectService projectSvc;
  PaleoProjectStore store;
  LayerManifest manifest{dir.filePath(QStringLiteral("project.sqlite"))};
  QgisLayerService layers{&projectSvc, &manifest};
  QgisProcessingService proc{&store};
  paleo::strat::UnitSelection unit;
  QString schemeId;

  bool init()
  {
    if (!dir.isValid() || !catalog.open(dir.path()) ||
        !projectSvc.createProject(dir.filePath(QStringLiteral("proj.qgz"))) ||
        !manifest.open())
      return false;
    std::string detail;
    paleo::data::DataService ds;
    const auto root = area_model::directory(dir.path()).toStdString();
    const bool opened = QFileInfo::exists(QString(root.c_str()) + "/data.sqlite")
                            ? ds.openProject(root, detail)
                            : ds.createProject(root, "evidence-workflow", detail);
    if (!opened)
      return false;
    const auto raw = dir.filePath(QStringLiteral("source.txt"));
    {
      QFile file(raw);
      if (!file.open(QIODevice::WriteOnly))
        return false;
      file.write("evidence-workflow");
      file.close();
    }
    paleo::data::ParsedFile parsed;
    parsed.path = raw.toStdString();
    parsed.kind = "test";
    parsed.status = "parsed";
    paleo::data::WellDataset well;
    well.wellInfo.wellName = "W-1";
    well.wellInfo.wellheadX = 500000;
    well.wellInfo.wellheadY = 4000000;
    well.defaultDepthInfo.depthType = "MD";
    well.defaultDepthInfo.depthUnit = "m";
    paleo::data::IntervalTrack track;
    track.trackName = "岩性";
    track.trackType = "岩性";
    track.depthInfo = well.defaultDepthInfo;
    for (const auto &v : {std::tuple{80., 100., "泥岩"}, std::tuple{100., 140., "砂岩"},
                          std::tuple{140., 200., "泥岩"}}) {
      paleo::data::GeologicalInterval row;
      row.topDepth = std::get<0>(v);
      row.bottomDepth = std::get<1>(v);
      row.intervalName = std::get<2>(v);
      track.intervals.push_back(row);
    }
    well.wellbore.intervalTracks.push_back(track);
    parsed.wells.push_back(well);
    long long sourceId = 0;
    const auto sha = QCryptographicHash::hash(QByteArray("evidence-workflow"), QCryptographicHash::Sha256)
                         .toHex()
                         .toStdString();
    if (!ds.importPreparedFile(raw.toStdString(), raw.toStdString(), raw.toStdString(), sha, parsed, sourceId, detail))
      return false;
    std::vector<paleo::data::WellSummary> wells;
    if (!ds.listWells(wells, detail) || wells.empty())
      return false;
    CatalogEntity entity;
    entity.id = "W-1";
    entity.name = "W-1";
    entity.entityType = "well";
    entity.hasSurface = true;
    entity.coordinateStatus = "untransformed";
    entity.surfaceX = 500000;
    entity.surfaceY = 4000000;
    entity.extra.insert("areaModelWellId", wells.front().id);
    QString error;
    if (!catalog.addEntity(entity, &error))
      return false;
    paleo::data::StratigraphicScheme scheme;
    std::vector<paleo::data::FrameworkIssue> issues;
    auto draft = paleo::strat::draftScheme(
        "scheme", "scheme", {"TOP", "BASE"}, {{wells.front().id, {{"TOP", 100.}, {"BASE", 200.}}}});
    if (!ds.commitStratigraphicScheme(draft, {}, scheme, issues, detail))
      return false;
    ds.closeProject();
    unit = paleo::strat::makeSelection(scheme, QString::fromStdString(scheme.intervals.front().id.value));
    schemeId = unit.schemeId;
    return unit.isValid() && QFile::remove(raw);
  }

  QString declareWells(const QString &layerId)
  {
    const auto path = dir.filePath(QStringLiteral("wells-%1.geojson").arg(layerId));
    {
      QFile f(path);
      if (!f.open(QIODevice::WriteOnly))
        return {};
      f.write("{\"type\":\"FeatureCollection\",\"crs\":{\"type\":\"name\",\"properties\":{\"name\":\"EPSG:32650\"}},\"features\":["
              "{\"type\":\"Feature\",\"properties\":{\"well_id\":\"W-1\",\"z\":0.25},\"geometry\":{\"type\":\"Point\",\"coordinates\":[500000.0,4000000.0]}},"
              "{\"type\":\"Feature\",\"properties\":{\"well_id\":\"W-2\",\"z\":0.50},\"geometry\":{\"type\":\"Point\",\"coordinates\":[500004.0,4000000.0]}},"
              "{\"type\":\"Feature\",\"properties\":{\"well_id\":\"W-3\",\"z\":0.75},\"geometry\":{\"type\":\"Point\",\"coordinates\":[500000.0,4000004.0]}}"
              "]}");
      f.close();
    }
    LayerDeclaration d;
    d.layerId = layerId;
    d.horizon = QStringLiteral("TOP");
    d.type = QStringLiteral("vector");
    d.source = path;
    if (!layers.declare(d))
      return {};
    return d.layerId;
  }
};

QVariantMap directParams(const paleo::strat::UnitSelection &unit, double cellSize)
{
  return QVariantMap{{QStringLiteral("factorMode"), QStringLiteral("direct")},
                     {QStringLiteral("valueField"), QStringLiteral("z")},
                     {QStringLiteral("unitSelection"), paleo::strat::toMap(unit)},
                     {QStringLiteral("analysisLayerKey"), paleo::strat::analysisLayerKey(unit)},
                     {QStringLiteral("constraintHorizon"), unit.topBoundary},
                     {QStringLiteral("method"), QStringLiteral("idw")},
                     {QStringLiteral("cellSize"), cellSize}};
}

CatalogVersion versionWithFactor(const DataCatalog &catalog, const QString &factorId, const QString &kind)
{
  for (const auto &v : catalog.versions())
    if (v.extra.value(QStringLiteral("factor_id")).toString() == factorId &&
        v.extra.value(QStringLiteral("kind")).toString() == kind)
      return v;
  return {};
}
} // namespace

class P3FactorEvidenceTest : public QObject
{
  Q_OBJECT
private slots:
  // W6：提交成功 + DS 失败 → 「已提交但证据未确认」：持久 pending、精确原因、
  // 旧成果可读；恢复后重试收敛且不重复。
  void catalogCommitWithDsFailureKeepsRecoverablePendingState()
  {
    EvidenceFixture f;
    QVERIFY(f.init());
    QVariantMap extra;
    extra.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(f.unit));
    extra.insert(QStringLiteral("horizon"), paleo::strat::analysisLayerKey(f.unit));
    extra.insert(QStringLiteral("manifest_layer_id"),
                 QStringLiteral("factor.%1.sandthick").arg(paleo::strat::analysisLayerKey(f.unit)));
    const QString versionId = f.commitFactorVersion(QStringLiteral("single_factor_raster"), extra);
    QVERIFY(!versionId.isEmpty());

    // 注入 DS 故障：挪走 area model 的 data.sqlite。
    const auto sqlite = area_model::directory(f.dir.path()) + QStringLiteral("/data.sqlite");
    const auto parked = f.dir.filePath(QStringLiteral("data.sqlite.parked"));
    QVERIFY(QFile::rename(sqlite, parked));

    const auto pending = paleo::factor_evidence::confirmVersionEvidence(&f.catalog, f.dir.path(), versionId, f.unit);
    QVERIFY(pending.catalogCommitted);
    QVERIFY(!pending.evidenceConfirmed);
    QVERIFY(!pending.pendingReason.isEmpty());
    QCOMPARE(pending.bindingId, QStringLiteral("catalog.") + versionId);
    // 未完成步骤沿既有扩展记录接缝持久化（版本仍可读、受管文件不动）。
    const auto marked = f.catalog.versionById(versionId);
    QCOMPARE(marked.id, versionId);
    QVERIFY(marked.extra.contains(QStringLiteral("evidence_pending")));
    QVERIFY(marked.extra.value(QStringLiteral("evidence_pending")).toMap()
                .value(QStringLiteral("step")).toString() == QStringLiteral("ds_binding"));
    QVERIFY(QFile::exists(f.dir.path() + QLatin1Char('/') + marked.path));

    // 恢复 DS → 定向重试只补确认：绑定出现、标记清除、版本数不变。
    QVERIFY(QFile::rename(parked, sqlite));
    QString error;
    QCOMPARE(paleo::factor_evidence::retryPendingEvidence(&f.catalog, f.dir.path(), &error), 0);
    QCOMPARE(f.bindingCount(versionId), 1);
    QVERIFY(!f.catalog.versionById(versionId).extra.contains(QStringLiteral("evidence_pending")));

    // 重复重试与后台重复投影：绑定数量稳定，无影子事实源。
    QCOMPARE(paleo::factor_evidence::retryPendingEvidence(&f.catalog, f.dir.path(), &error), 0);
    QVERIFY(syncAnalysisResults(&f.catalog, f.dir.path()).isEmpty());
    QVERIFY(syncAnalysisResults(&f.catalog, f.dir.path()).isEmpty());
    QCOMPARE(f.bindingCount(versionId), 1);
    QCOMPARE(f.catalog.versions().size(), 1);
  }

  // W6：部分确认——一个可确认版本 + 一个无单元历史版本（只读兼容，不虚构身份）。
  void partialConfirmationLeavesLegacyVersionsPendingWithoutForgingIdentity()
  {
    EvidenceFixture f;
    QVERIFY(f.init());
    QVariantMap withUnit;
    withUnit.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(f.unit));
    const QString v1 = f.commitFactorVersion(QStringLiteral("single_factor_raster"), withUnit);
    // 无单元的历史产物（legacy）：先人为标 pending（模拟历史失败），重试不得补登记。
    QVariantMap legacy;
    legacy.insert(QStringLiteral("horizon"), QStringLiteral("T70"));
    const QString v2 = f.commitFactorVersion(QStringLiteral("single_factor_raster"), legacy);
    QVERIFY(!v1.isEmpty() && !v2.isEmpty());
    QString error;
    // 两个版本都处于「已提交但证据未确认」的持久待办状态。
    for (const QString &id : {v1, v2})
      QVERIFY(f.catalog.updateVersionExtra(id, QStringLiteral("evidence_pending"),
                                           QVariantMap{{QStringLiteral("step"), QStringLiteral("ds_binding")}}, &error));

    QCOMPARE(paleo::factor_evidence::retryPendingEvidence(&f.catalog, f.dir.path(), &error), 1);
    QCOMPARE(f.bindingCount(v1), 1);      // 可确认的已确认
    QCOMPARE(f.bindingCount(v2), 0);      // 无单元不产生绑定（不虚构身份）
    QVERIFY(!f.catalog.versionById(v1).extra.contains(QStringLiteral("evidence_pending")));
    QVERIFY(f.catalog.versionById(v2).extra.contains(QStringLiteral("evidence_pending"))); // 如实保留
  }

  // W5：agent_result 只精确识别 Host 核验的 constraint.idw 产物。
  void agentResultRecognitionRequiresHostVerifiedIdentity()
  {
    EvidenceFixture f;
    QVERIFY(f.init());
    // 带宿主核验标记 + 冻结单元 + 受信算法契约 → single_factor 绑定。
    QVariantMap verified;
    verified.insert(QStringLiteral("interval_verified"), true);
    verified.insert(QStringLiteral("algorithm_id"), QStringLiteral("paleo:paleo_constraint_idw"));
    verified.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(f.unit));
    verified.insert(QStringLiteral("intervalId"), f.unit.intervalId);
    verified.insert(QStringLiteral("schemeId"), f.unit.schemeId);
    verified.insert(QStringLiteral("schemeRevision"), f.unit.revision);
    verified.insert(QStringLiteral("kind"), QStringLiteral("single_factor_raster"));
    const QString v1 = f.commitFactorVersion(QStringLiteral("agent_result"), verified);
    // 无核验标记的普通 agent_result → 不冒充 single_factor。
    QVariantMap unverified;
    unverified.insert(QStringLiteral("kind"), QStringLiteral("single_factor_raster"));
    unverified.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(f.unit));
    const QString v2 = f.commitFactorVersion(QStringLiteral("agent_result"), unverified);
    QVERIFY(!v1.isEmpty() && !v2.isEmpty());

    QVERIFY(syncAnalysisResults(&f.catalog, f.dir.path()).isEmpty());
    QCOMPARE(f.bindingCount(v1), 1);
    QCOMPARE(f.bindingCount(v2), 0);
  }

  // W7：workflow 入口的定向恢复（现有任务入口；不重算、不新建版本）。
  void workflowRetryEntryIsIdempotent()
  {
    EvidenceFixture f;
    QVERIFY(f.init());
    QString error;
    QVariantMap extra;
    extra.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(f.unit));
    const QString versionId = f.commitFactorVersion(QStringLiteral("single_factor_raster"), extra);
    QVERIFY(!versionId.isEmpty());
    // 先制造「已提交但证据未确认」的持久状态（与 DS 失败注入同一形状），
    // 再验证恢复入口的幂等收敛。
    QVariantMap pending;
    pending.insert(QStringLiteral("step"), QStringLiteral("ds_binding"));
    QVERIFY(f.catalog.updateVersionExtra(versionId, QStringLiteral("evidence_pending"), pending, &error));
    ConstraintWorkflow workflow(nullptr, nullptr);
    workflow.setCatalog(&f.catalog, f.dir.path());
    QCOMPARE(workflow.retryPendingFactorEvidence(&error), 0);
    const auto versions = f.catalog.versions().size();
    QCOMPARE(f.bindingCount(versionId), 1);
    QVERIFY(!f.catalog.versionById(versionId).extra.contains(QStringLiteral("evidence_pending")));
    // 重复到达：不新增版本、不重复绑定。
    QCOMPARE(workflow.retryPendingFactorEvidence(&error), 0);
    QCOMPARE(f.catalog.versions().size(), versions);
    QCOMPARE(f.bindingCount(versionId), 1);
  }

  // #1004：有效单元下砂地比、另一单因素、插值栅格和 QC 旁路都有证据引用。
  // 重复发布与 retryPendingEvidence 不新增版本、不重复绑定。
  void validUnitPublishesEvidenceRefForFactorsRasterAndQc()
  {
    EvidenceFlagGuard guard;
    EvidenceFixture f;
    QVERIFY(f.init());
    const auto publishOne = [&](const QString &assetType, const QString &factorId, bool withQc) -> QString {
      QVariantMap extra;
      extra.insert(QStringLiteral("unitSelection"), paleo::strat::toMap(f.unit));
      extra.insert(QStringLiteral("factor_id"), factorId);
      extra.insert(QStringLiteral("kind"), assetType);
      if (withQc) {
        extra.insert(QStringLiteral("qc_path"), QStringLiteral("artifacts/factor.qc.json"));
        extra.insert(QStringLiteral("qc_sha256"), QStringLiteral("abc"));
      }
      const QString id = f.commitFactorVersion(assetType, extra);
      if (id.isEmpty())
        return {};
      const auto result = paleo::factor_evidence::publishMappingEvidence(
          &f.catalog, f.dir.path(), id, f.unit, QStringLiteral("single_factor"), id);
      if (!result.evidenceConfirmed) {
        qWarning("%s", qPrintable(result.pendingReason));
        return {};
      }
      const auto stored = f.catalog.versionById(id);
      if (stored.extra.value(QStringLiteral("evidence_ref")).toString() != QStringLiteral("catalog.") + id)
        return {};
      if (f.bindingCount(id) != 1)
        return {};
      const QString qcId = QStringLiteral("catalog.") + id + QStringLiteral("/qc");
      if (withQc) {
        if (stored.extra.value(QStringLiteral("qc_evidence_ref")).toString() != qcId)
          return {};
        if (f.bindingIdCount(qcId) != 1)
          return {};
      } else if (stored.extra.contains(QStringLiteral("qc_evidence_ref")) || f.bindingIdCount(qcId) != 0) {
        return {};
      }
      return id;
    };
    const QString sand = publishOne(QStringLiteral("well_factor_points"), QStringLiteral("sandratio"), false);
    const QString thick = publishOne(QStringLiteral("well_factor_points"), QStringLiteral("sandthick"), false);
    const QString raster = publishOne(QStringLiteral("single_factor_raster"), QStringLiteral("sandthick"), true);
    QVERIFY(!sand.isEmpty() && !thick.isEmpty() && !raster.isEmpty());
    const auto versions = f.catalog.versions().size();
    const auto again = paleo::factor_evidence::publishMappingEvidence(
        &f.catalog, f.dir.path(), raster, f.unit, QStringLiteral("single_factor"), raster);
    QVERIFY(again.evidenceConfirmed);
    QString error;
    QCOMPARE(paleo::factor_evidence::retryPendingEvidence(&f.catalog, f.dir.path(), &error), 0);
    QCOMPARE(f.catalog.versions().size(), versions);
    QCOMPARE(f.bindingCount(sand), 1);
    QCOMPARE(f.bindingCount(thick), 1);
    QCOMPARE(f.bindingCount(raster), 1);
    QCOMPARE(f.bindingIdCount(QStringLiteral("catalog.") + raster + QStringLiteral("/qc")), 1);
    QVERIFY(!f.catalog.versionById(raster).extra.contains(QStringLiteral("evidence_pending")));
  }

  // #1004：注入的 DS 故障不发 wellFactorsExtracted / factorGenerated，作业返回失败。
  // 已提交版本和 evidence_pending 留在盘上。清钩子后 retryPendingEvidence 只补绑定。
  void injectedDsFailureIsNotReportedAsSuccess()
  {
    EvidenceFlagGuard guard;
    WorkflowScheme f;
    QVERIFY(f.init());
    QVERIFY(!f.declareWells(QStringLiteral("wells.main")).isEmpty());
    ConstraintWorkflow workflow(&f.proc, &f.layers);
    workflow.setCatalog(&f.catalog, f.dir.path());
    QSignalSpy extracted(&workflow, &ConstraintWorkflow::wellFactorsExtracted);
    QSignalSpy generated(&workflow, &ConstraintWorkflow::factorGenerated);
    QString error;
    const auto okParams = directParams(f.unit, 1.0);
    QVERIFY2(workflow.extractWellFactors(QStringLiteral("TOP"), QStringLiteral("sandthick"), okParams, &error),
             qPrintable(error));
    QVERIFY2(workflow.extractWellFactors(QStringLiteral("TOP"), QStringLiteral("sandratio"), okParams, &error),
             qPrintable(error));
    QCOMPARE(extracted.count(), 2);
    const auto thickPoints = versionWithFactor(f.catalog, QStringLiteral("sandthick"),
                                               QStringLiteral("well_factor_points"));
    const auto ratioPoints = versionWithFactor(f.catalog, QStringLiteral("sandratio"),
                                               QStringLiteral("well_factor_points"));
    QVERIFY(!thickPoints.id.isEmpty() && !ratioPoints.id.isEmpty());
    QCOMPARE(thickPoints.extra.value(QStringLiteral("evidence_ref")).toString(),
             QStringLiteral("catalog.") + thickPoints.id);
    QCOMPARE(ratioPoints.extra.value(QStringLiteral("evidence_ref")).toString(),
             QStringLiteral("catalog.") + ratioPoints.id);
    QVERIFY(!thickPoints.extra.contains(QStringLiteral("qc_evidence_ref")));
    QVERIFY2(workflow.generateFactor(QStringLiteral("TOP"), QStringLiteral("sandthick"), okParams, &error),
             qPrintable(error));
    QCOMPARE(generated.count(), 1);
    const auto raster = versionWithFactor(f.catalog, QStringLiteral("sandthick"),
                                          QStringLiteral("single_factor_raster"));
    QVERIFY(!raster.id.isEmpty());
    QCOMPARE(raster.extra.value(QStringLiteral("evidence_ref")).toString(),
             QStringLiteral("catalog.") + raster.id);
    QVERIFY(raster.extra.value(QStringLiteral("qc_path")).toString().isEmpty());

    paleo::factor_evidence::setEvidencePublishFailureForTest(true);
    const auto versionsBeforeFail = f.catalog.versions().size();
    QVERIFY(!workflow.extractWellFactors(QStringLiteral("TOP"), QStringLiteral("poro"), okParams, &error));
    QVERIFY(error.contains(QStringLiteral("注入的 Data Service 故障")));
    QCOMPARE(extracted.count(), 2);
    QCOMPARE(generated.count(), 1);
    const auto poro = versionWithFactor(f.catalog, QStringLiteral("poro"), QStringLiteral("well_factor_points"));
    QVERIFY(!poro.id.isEmpty());
    QVERIFY(poro.extra.contains(QStringLiteral("evidence_pending")));
    QVERIFY(!poro.extra.contains(QStringLiteral("evidence_ref")));
    QVERIFY(QFile::exists(f.dir.path() + QLatin1Char('/') + poro.path));
    QVERIFY(f.catalog.versions().size() > versionsBeforeFail);

    auto failedRasterParams = okParams;
    failedRasterParams.insert(QStringLiteral("cellSize"), 2.0);
    const auto versionsBeforeRaster = f.catalog.versions().size();
    QVERIFY(!workflow.generateFactor(QStringLiteral("TOP"), QStringLiteral("sandthick"), failedRasterParams, &error));
    QVERIFY(error.contains(QStringLiteral("注入的 Data Service 故障")));
    QCOMPARE(generated.count(), 1);
    QCOMPARE(extracted.count(), 2);
    CatalogVersion pendingRaster;
    for (const auto &v : f.catalog.versions()) {
      if (v.extra.value(QStringLiteral("kind")).toString() == QStringLiteral("single_factor_raster") &&
          v.extra.contains(QStringLiteral("evidence_pending")))
        pendingRaster = v;
    }
    QVERIFY(!pendingRaster.id.isEmpty());
    QVERIFY(pendingRaster.id != raster.id);
    QVERIFY(!pendingRaster.extra.contains(QStringLiteral("evidence_ref")));
    QVERIFY(QFile::exists(f.dir.path() + QLatin1Char('/') + pendingRaster.path));
    QVERIFY(f.catalog.versions().size() > versionsBeforeRaster);
    const auto versionsAfterCommit = f.catalog.versions().size();

    paleo::factor_evidence::setEvidencePublishFailureForTest(false);
    QCOMPARE(workflow.retryPendingFactorEvidence(&error), 0);
    QCOMPARE(f.catalog.versions().size(), versionsAfterCommit);
    const auto poroAfter = f.catalog.versionById(poro.id);
    const auto rasterAfter = f.catalog.versionById(pendingRaster.id);
    QVERIFY(!poroAfter.extra.contains(QStringLiteral("evidence_pending")));
    QVERIFY(!rasterAfter.extra.contains(QStringLiteral("evidence_pending")));
    QCOMPARE(poroAfter.extra.value(QStringLiteral("evidence_ref")).toString(),
             QStringLiteral("catalog.") + poro.id);
    QCOMPARE(rasterAfter.extra.value(QStringLiteral("evidence_ref")).toString(),
             QStringLiteral("catalog.") + pendingRaster.id);
    paleo::data::DataService ds;
    std::string detail;
    QVERIFY(ds.openProjectReadOnly(area_model::directory(f.dir.path()).toStdString(), detail));
    std::vector<paleo::data::SubIntervalResultBinding> bindings;
    QVERIFY(ds.listSubIntervalResults(f.schemeId.toStdString(), {}, bindings, detail));
    const auto countId = [&](const QString &id) {
      return static_cast<int>(std::count_if(bindings.begin(), bindings.end(), [&](const auto &b) {
        return b.id == id.toStdString();
      }));
    };
    QCOMPARE(countId(QStringLiteral("catalog.") + poro.id), 1);
    QCOMPARE(countId(QStringLiteral("catalog.") + pendingRaster.id), 1);
    QCOMPARE(workflow.retryPendingFactorEvidence(&error), 0);
    std::vector<paleo::data::SubIntervalResultBinding> again;
    QVERIFY(ds.listSubIntervalResults(f.schemeId.toStdString(), {}, again, detail));
    QCOMPARE(static_cast<int>(std::count_if(again.begin(), again.end(), [&](const auto &b) {
              return b.id == (QStringLiteral("catalog.") + poro.id).toStdString();
            })),
             1);
    QCOMPARE(f.catalog.versions().size(), versionsAfterCommit);
  }
};

int main(int argc, char *argv[])
{
  QgsApplication app(argc, argv, false);
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  app.initQgis();
  QgsApplication::processingRegistry();
  GDALAllRegister();
  P3FactorEvidenceTest tc;
  QByteArray logPath = QByteArray(QT_TESTCASE_BUILDDIR) + "/tst_p3_factor_evidence-result.txt";
  QList<QByteArray> forwarded;
  forwarded << QByteArray(argv[0]);
  for (int i = 1; i < argc; ++i)
    forwarded << QByteArray(argv[i]);
  forwarded << QByteArray("-o") << logPath + ",txt";
  QList<char *> cargv;
  cargv.reserve(forwarded.size());
  for (QByteArray &a : forwarded)
    cargv << a.data();
  const int rc = QTest::qExec(&tc, cargv.size(), cargv.data());
  QgsApplication::exitQgis();
  return rc;
}

#include "tst_p3_factor_evidence.moc"
