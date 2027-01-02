// 层：数据（测试壳位于 tests/，被测对象为 services 批处理任务面）
#include "../support/paleo_qtest_batch.h"
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextStream>
#include <QCryptographicHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

#include "catalog/datacatalog.h"
#include "io/lasparser.h"
#include "io/perffixtures.h"
#include "metadata/paleoprojectstore.h"
#include "services/paleotaskservice.h"
#include "services/petrophyscomputeservice.h"

using paleo::petrophys::PetroPhysTaskService;
using Formula = PetroPhysTaskService::Formula;
static constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

namespace
{
// 手工 LAS（值已知，供解析断言）：curves[0] 为 DEPT；NaN 写 -999.25。
bool makeHandLas(const QString &path,
                 const QVector<QPair<QString, QVector<double>>> &curves)
{
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;
  QTextStream ts(&f);
  ts << "~Version Information\nVERS. 2.0:\nWRAP. NO:\n~Well\nNULL. -999.25:\n";
  ts << "~Curve\n";
  for (const auto &c : curves)
    ts << c.first << ".M :\n";
  ts << "~ASCII\n";
  const qsizetype n = curves.first().second.size();
  for (qsizetype i = 0; i < n; ++i)
  {
    for (qsizetype c = 0; c < curves.size(); ++c)
    {
      const double v = curves.at(c).second.at(i);
      if (c)
        ts << " ";
      ts << (std::isnan(v) ? QStringLiteral("-999.25") : QString::number(v, 'f', 4));
    }
    ts << "\n";
  }
  return true;
}

// GR 井：i=0..n-1，GR = 20 + 8i（IGR 线性上升，含 100+ 越上界段），
// k=missingAt 处 NaN。
QVector<QPair<QString, QVector<double>>> grWellCurves(int n, int missingAt = -1)
{
  QVector<double> dept(n), gr(n);
  for (int i = 0; i < n; ++i)
  {
    dept[i] = 1000.0 + 0.125 * i;
    gr[i] = 20.0 + 8.0 * i;
  }
  if (missingAt >= 0 && missingAt < n)
    gr[missingAt] = kNan;
  return {{QStringLiteral("DEPT"), dept}, {QStringLiteral("GR"), gr}};
}

PetroPhysTaskService::FormulaParams vshParams()
{
  PetroPhysTaskService::FormulaParams p;
  p.grAutoBaseline = false;
  p.grMin = 20.0;
  p.grMax = 100.0;
  return p;
}

// 一口井：实体 + 若干 well_log 资产（RAW 外链），首个为主链接。
bool addWellWithLogs(DataCatalog *cat, const QString &wellId, const QStringList &paths,
                     QString *err)
{
  CatalogEntity e;
  e.id = wellId;
  e.entityType = QStringLiteral("well");
  e.name = wellId.mid(5);
  if (!cat->addEntity(e, err))
    return false;
  for (int i = 0; i < paths.size(); ++i)
  {
    CatalogAsset a;
    a.id = cat->nextAssetId();
    a.type = QStringLiteral("well_log");
    a.format = QStringLiteral("las");
    a.displayName = QFileInfo(paths.at(i)).fileName();
    if (!cat->addAsset(a, err))
      return false;
    CatalogVersion v;
    v.id = cat->nextVersionId();
    v.assetId = a.id;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = false;
    v.path = QFileInfo(paths.at(i)).absoluteFilePath();
    v.fileName = QFileInfo(paths.at(i)).fileName();
    if (!cat->addVersion(v, err))
      return false;
    EntityAssetLink l;
    l.entityType = QStringLiteral("well");
    l.entityId = wellId;
    l.assetId = a.id;
    l.role = QStringLiteral("well_log");
    l.isPrimary = i == 0;
    l.ordinal = i;
    if (!cat->addLink(l, err))
      return false;
  }
  return true;
}

// 跑一次批处理并等终态。
bool runBatch(PetroPhysTaskService &svc, const PetroPhysTaskService::BatchRequest &r,
              DataCatalog *catalog, const QString &outDir, PetroPhysTaskService::BatchResult *out)
{
  bool done = false;
  PaleoTask *task = svc.startBatch(r, catalog, outDir,
                                   [&](bool, const PetroPhysTaskService::BatchResult &res) {
                                     done = true;
                                     *out = res;
                                   });
  if (!task)
    return false;
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  return finishedSpy.wait(30000) && done;
}

} // namespace

// 服务面断言口径：数值核正确性已在 tst_petrophys/tst_curveexpr 证明，本测
// 试聚焦编排契约——进度单调、取消协作、产物落盘走写队列、catalog DERIVED
// 可查、QC 统计/异常区间入结果。等待用 QSignalSpy::wait（事件循环驱动）。
class TestPetroPhysBatch : public QObject
{
  Q_OBJECT
private slots:
  void testValidationRejects();
  void testBatchComputeProductAndCatalog();
  void catalogRegistrationFailureKeepsStructuredResult();
  void productStaysWithOriginAfterProjectSwitch();
  void testProgressMonotonic();
  void testCancelCooperative();
  void testExpressionBatch();
  void testQcBandAndStats();
  void testArchieInlineDensity();
  void testResolveWellLas();
  void testPanelAssetIdsMapToWellEntities();
  void testRerunAndNewMnemonicKeepCatalogConsistent();
  void testMergeNormalizesDepthUnitAndDescendingFile();
  void testMergeReportsDriverParseFailureAsParseError();
  void timeSecondaryWithoutTdTableFails();
  void timeDomainLasDriverFailsWithoutTdTable();
};

void TestPetroPhysBatch::testValidationRejects()
{
  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  auto expectReject = [&](PetroPhysTaskService::BatchRequest r, const char *what)
  {
    bool called = false;
    PaleoTask *t = svc.startBatch(
        r, nullptr, QString(),
        [&](bool ok, const PetroPhysTaskService::BatchResult &) { called = ok; });
    QVERIFY2(t == nullptr && !called, what);
  };

  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-A"), QStringLiteral("/tmp/a.las"), QString()});
  r.outputMnemonic = QStringLiteral("VSH");
  r.formula = Formula::VshGrLinear;
  r.params = vshParams();

  PetroPhysTaskService::BatchRequest bad = r;
  bad.wells.clear();
  expectReject(bad, "empty wells must reject");

  bad = r;
  bad.outputMnemonic = QStringLiteral("V SH");
  expectReject(bad, "mnemonic with space must reject");

  bad = r;
  bad.params.grAutoBaseline = false;
  bad.params.grMin = kNan;
  expectReject(bad, "missing grMin must reject");

  bad = r;
  bad.formula = Formula::PhiDensity;
  expectReject(bad, "missing rho params must reject");

  bad = r;
  bad.formula = Formula::Expression;
  bad.expression = QString();
  expectReject(bad, "empty expression must reject");

  bad = r;
  bad.formula = Formula::SwArchie;
  bad.params.swPorosityMnemonic = QString();
  expectReject(bad, "archie without phi source must reject");
}

void TestPetroPhysBatch::productStaysWithOriginAfterProjectSwitch()
{
  QTemporaryDir first, second;
  DataCatalog catalog;
  QVERIFY(catalog.open(first.path()));
  const auto source = first.filePath("source.las");
  QVERIFY(makeHandLas(source, grWellCurves(10)));
  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService service(&tasks, &store);
  PetroPhysTaskService::BatchRequest request;
  request.wells.append({QStringLiteral("well-A"), source, {}});
  request.formula = Formula::VshGrLinear;
  request.params = vshParams();
  request.outputMnemonic = QStringLiteral("VSH");
  request.writeProduct = true;
  bool finished = false;
  PetroPhysTaskService::BatchResult result;
  QVERIFY(service.startBatch(request, &catalog, first.filePath("out"), [&](bool, const auto &value) {
    finished = true;
    result = value;
  }));
  QVERIFY(catalog.open(second.path()));
  QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
  QVERIFY(!result.ok);
  QCOMPARE(result.wells.size(), 1);
  QVERIFY(QFileInfo::exists(result.wells.front().productPath));
  QVERIFY(result.wells.front().assetId.isEmpty());
  QVERIFY(catalog.assets().isEmpty());
}

void TestPetroPhysBatch::testBatchComputeProductAndCatalog()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  QDir(projDir).mkpath(QStringLiteral("artifacts/metadata"));
  QDir(projDir).mkpath(QStringLiteral("las"));
  QDir(projDir).mkpath(QStringLiteral("out"));

  // 三口手值井：GR = 20+8i（i<10），10 行
  QStringList wells = {QStringLiteral("well-A"), QStringLiteral("well-B"),
                       QStringLiteral("well-C")};
  for (const QString &w : wells)
    QVERIFY(makeHandLas(QStringLiteral("%1/las/%2.las").arg(projDir, w),
                        grWellCurves(10)));

  // catalog：井实体 + well_log RAW 资产/版本/主链接（import 先例的最小同构）
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  for (const QString &w : wells)
  {
    CatalogEntity e;
    e.id = w;
    e.entityType = QStringLiteral("well");
    e.name = w.mid(5);
    QString err;
    QVERIFY2(catalog.addEntity(e, &err), qPrintable(err));
    const QString assetId = catalog.nextAssetId();
    CatalogAsset a;
    a.id = assetId;
    a.type = QStringLiteral("well_log");
    a.format = QStringLiteral("las");
    a.displayName = w + QStringLiteral(".las");
    QVERIFY(catalog.addAsset(a, &err));
    CatalogVersion v;
    v.id = catalog.nextVersionId();
    v.assetId = assetId;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = false;
    v.path = QStringLiteral("%1/las/%2.las").arg(projDir, w);
    v.fileName = w + QStringLiteral(".las");
    QVERIFY(catalog.addVersion(v, &err));
    EntityAssetLink l;
    l.entityType = QStringLiteral("well");
    l.entityId = w;
    l.assetId = assetId;
    l.role = QStringLiteral("well_log");
    l.isPrimary = true;
    QVERIFY(catalog.addLink(l, &err));
    (void)err;
  }

  PaleoProjectStore store;
  QSignalSpy writeSpy(&store, &PaleoProjectStore::writeCompleted);
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  PetroPhysTaskService::BatchRequest r;
  for (const QString &w : wells)
    r.wells.append({w, QStringLiteral("%1/las/%2.las").arg(projDir, w), QString()});
  r.formula = Formula::VshGrLinear;
  r.params = vshParams();
  r.outputMnemonic = QStringLiteral("VSH");
  r.outputUnit = QStringLiteral("v/v");
  r.qcBandEnabled = true;
  r.qcLo = 0.0;
  r.qcHi = 1.0;

  bool done = false;
  PetroPhysTaskService::BatchResult batch;
  PaleoTask *task = svc.startBatch(
      r, &catalog, QStringLiteral("%1/out").arg(projDir),
      [&](bool ok, const PetroPhysTaskService::BatchResult &res)
      {
        done = true;
        batch = res;
        QVERIFY(ok);
      });
  QVERIFY(task != nullptr);
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY(finishedSpy.wait(30000));
  QVERIFY(done);

  // 逐井：结果 + 产物 + 登记
  QCOMPARE(batch.wells.size(), 3);
  QCOMPARE(batch.succeeded, 3);
  QCOMPARE(batch.failed, 0);
  for (const auto &w : batch.wells)
  {
    QVERIFY2(w.ok, qPrintable(w.error));
    QCOMPARE(w.values.size(), 10);
    // 解析断言：IGR = (20+8i−20)/80 钳 [0,1] = i/10（i≤9 全在内域）
    for (int i = 0; i < 10; ++i)
    {
      const double want = i / 10.0;
      QVERIFY2(std::fabs(w.values.at(i) - want) < 1e-9,
               qPrintable(QString("%1 row %2: %3 vs %4")
                              .arg(w.wellId)
                              .arg(i)
                              .arg(w.values.at(i))
                              .arg(want)));
    }
    QVERIFY(QFile::exists(w.productPath));

    // 产物读回闭环：DEPT + VSH，值一致（NaN round-trip 经 -999.25）
    const LasDoc doc = LasParser::parseDoc(w.productPath);
    QVERIFY2(doc.ok, qPrintable(doc.error));
    const QStringList wantNames{QStringLiteral("DEPT"), QStringLiteral("VSH")};
    QVERIFY2(doc.curveNames == wantNames, qPrintable(doc.curveNames.join(u',')));
    QCOMPARE(doc.curves.at(1).values.size(), 10);
    for (int i = 0; i < 10; ++i)
      QVERIFY2(std::fabs(doc.curves.at(1).values.at(i) - i / 10.0) < 1e-6,
               "product value round-trip");

    // catalog DERIVED 可查：资产/版本/父链/井链接
    QVERIFY2(!w.assetId.isEmpty(), qPrintable(w.error));
    QCOMPARE(w.assetId,
             QStringLiteral("petrophys_vsh_lin_vsh_%1").arg(w.wellId));
    const CatalogAsset asset = catalog.assetById(w.assetId);
    QCOMPARE(asset.type, QStringLiteral("well_log"));
    const auto versions = catalog.versionsForAsset(w.assetId);
    QCOMPARE(versions.size(), 1);
    QCOMPARE(versions.first().stage, QStringLiteral("DERIVED"));
    QVERIFY(versions.first().extra.value(QStringLiteral("origin")).toString()
            == QStringLiteral("petrophysics"));
    const auto links = catalog.linksForAsset(w.assetId);
    QCOMPARE(links.size(), 1);
    QCOMPARE(links.first().entityId, w.wellId);
    QCOMPARE(links.first().role, QStringLiteral("well_log"));
    QVERIFY(!links.first().isPrimary);
  }

  // 写路径走队列的证据：writeCompleted 信号（enqueueWrite 终态发射）×3
  QVERIFY2(writeSpy.size() >= 3,
           qPrintable(QString("writeCompleted fired %1 times, want >=3").arg(writeSpy.size())));
}

// #982 批6：workflow 终态登记 caller 直接消费 Result——catalog 写失败
// 的稳定码与恢复事实必须随 WellResult 出边界，不能只剩 legacy 文案。
void TestPetroPhysBatch::catalogRegistrationFailureKeepsStructuredResult()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  QDir(projDir).mkpath(QStringLiteral("out"));
  const QString las = projDir + QStringLiteral("/A.las");
  QVERIFY(makeHandLas(las, grWellCurves(10)));
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  QString err;
  QVERIFY2(addWellWithLogs(&catalog, QStringLiteral("well-A"), {las}, &err),
           qPrintable(err));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);
  PetroPhysTaskService::BatchRequest request;
  request.wells.append({QStringLiteral("well-A"), las, QString()});
  request.formula = Formula::VshGrLinear;
  request.params = vshParams();
  request.outputMnemonic = QStringLiteral("VSH");

  // 计算与产物写不碰 catalog；登记在任务终态才写 catalog。启动前锁定实例，
  // 因此失败必然落在登记链的第一步 addAsset，且分类不是 message 推断。
  catalog.setLockedReadOnly(true);
  PetroPhysTaskService::BatchResult result;
  QVERIFY(runBatch(svc, request, &catalog, projDir + QStringLiteral("/out"), &result));

  QCOMPARE(result.wells.size(), 1);
  const auto &well = result.wells.at(0);
  QVERIFY(!well.ok);
  QVERIFY(well.assetId.isEmpty());
  QVERIFY(QFileInfo::exists(well.productPath));
  QVERIFY2(well.error.contains(QStringLiteral("catalog 登记失败")),
           qPrintable(well.error));
  QCOMPARE(well.errorCode, QStringLiteral("catalog_write_rejected"));
  QCOMPARE(well.errorContext.value(QStringLiteral("rejection")).toString(),
           QStringLiteral("locked_read_only"));
  QCOMPARE(well.errorContext.value(QStringLiteral("operation")).toString(),
           QStringLiteral("addAsset"));
  QCOMPARE(well.errorContext.value(QStringLiteral("wellId")).toString(),
           QStringLiteral("well-A"));
  QCOMPARE(result.failed, 1);
  QVERIFY(!result.ok);
}

void TestPetroPhysBatch::testProgressMonotonic()
{
  QTemporaryDir dir;
  // 6 口合成井 × 2000 行（PerfFixtures 默认曲线集 DEPT/GR/DT/RHOB/NPHI）
  PetroPhysTaskService::BatchRequest r;
  for (int i = 0; i < 6; ++i)
  {
    const QString p = QStringLiteral("%1/w%2.las").arg(dir.path()).arg(i);
    QVERIFY(PerfFixtures::makeSyntheticLas(p, 2000));
    r.wells.append({QStringLiteral("well-%1").arg(i), p, QString()});
  }
  r.formula = Formula::VshGrLinear; // auto 基线（合成 GR 有分布）
  r.outputMnemonic = QStringLiteral("VSH");
  r.writeProduct = false; // 不落产物：本用例只验证进度单调

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  struct ProgressState
  {
    QVector<int> percents;
    bool done = false;
    PetroPhysTaskService::BatchResult batch;
  };
  auto state = std::make_shared<ProgressState>();
  PaleoTask *task = svc.startBatch(r, nullptr, QString(),
                                   [state](bool, const PetroPhysTaskService::BatchResult &res)
                                   {
                                     state->done = true;
                                     state->batch = res;
                                   });
  QVERIFY(task);
  QObject::connect(task, &PaleoTask::changed, [state, task]()
  {
    state->percents.append(task->percent());
    QVERIFY2(task->bytesDone() >= 0, "bytes known");
  });
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY(finishedSpy.wait(60000));
  QVERIFY(state->done);
  QVERIFY(state->percents.size() >= 3); // 至少若干次变更
  for (int i = 1; i < state->percents.size(); ++i)
    QVERIFY2(state->percents.at(i) >= state->percents.at(i - 1),
             qPrintable(QString("percent regressed: %1 -> %2")
                            .arg(state->percents.at(i - 1))
                            .arg(state->percents.at(i))));
  QCOMPARE(task->state(), PaleoTask::State::Succeeded);
  QCOMPARE(task->percent(), 100);
  QVERIFY(state->batch.ok);
  QCOMPARE(state->batch.wells.size(), 6);
  QCOMPARE(state->batch.succeeded, 6);
  QCOMPARE(state->batch.failed, 0);
  for (const auto &w : state->batch.wells)
    QVERIFY2(w.ok, qPrintable(w.error));
}

void TestPetroPhysBatch::testCancelCooperative()
{
  QTemporaryDir dir;
  // 40 口 × 8000 行：足够长，井间检查点必然在循环内命中
  PetroPhysTaskService::BatchRequest r;
  for (int i = 0; i < 40; ++i)
  {
    const QString p = QStringLiteral("%1/c%2.las").arg(dir.path()).arg(i);
    QVERIFY(PerfFixtures::makeSyntheticLas(p, 8000));
    r.wells.append({QStringLiteral("well-%1").arg(i), p, QString()});
  }
  r.formula = Formula::VshGrLinear;
  r.outputMnemonic = QStringLiteral("VSH");
  r.writeProduct = false;

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  bool done = false;
  PetroPhysTaskService::BatchResult batch;
  PaleoTask *task = svc.startBatch(r, nullptr, QString(),
                                   [&](bool, const PetroPhysTaskService::BatchResult &res)
                                   {
                                     done = true;
                                     batch = res;
                                   });
  QVERIFY(task);
  // 等至少一口井完成（detail 有井名）再取消——验证「中途」语义
  QVERIFY(QTest::qWaitFor([&]() { return !task->detailText().isEmpty(); }, 30000));
  task->requestCancel();
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY(finishedSpy.wait(60000));
  QVERIFY(done);
  QCOMPARE(task->state(), PaleoTask::State::Cancelled);
  QVERIFY(!batch.ok);
  QCOMPARE(batch.error, QStringLiteral("cancelled"));
  QVERIFY2(batch.wells.size() < 40,
           qPrintable(QString("cancel too late: %1 wells done").arg(batch.wells.size())));
  QVERIFY(batch.wells.size() >= 1);
}

void TestPetroPhysBatch::testExpressionBatch()
{
  QTemporaryDir dir;
  // 手值井：RHOB = 2.0+0.1i，NPHI(%) = 10+i；expr = RHOB - 0.05*NPHI
  // → 2.0+0.1i − (10+i)/20 = 1.5 + 0.05i … 井 B 缺 NPHI → 逐井失败路径
  QVector<QPair<QString, QVector<double>>> a;
  {
    const int n = 10;
    QVector<double> dept(n), rb(n), np(n);
    for (int i = 0; i < n; ++i)
    {
      dept[i] = 2000.0 + i;
      rb[i] = 2.0 + 0.1 * i;
      np[i] = 10.0 + i;
    }
    a = {{QStringLiteral("DEPT"), dept}, {QStringLiteral("RHOB"), rb},
         {QStringLiteral("NPHI"), np}};
  }
  QVERIFY(makeHandLas(QStringLiteral("%1/A.las").arg(dir.path()), a));
  {
    QVector<double> dept(10), rb(10);
    for (int i = 0; i < 10; ++i)
    {
      dept[i] = 3000.0 + i;
      rb[i] = 2.5;
    }
    QVERIFY(makeHandLas(QStringLiteral("%1/B.las").arg(dir.path()),
                        {{QStringLiteral("DEPT"), dept}, {QStringLiteral("RHOB"), rb}}));
  }

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-A"),
                  QStringLiteral("%1/A.las").arg(dir.path()), QString()});
  r.wells.append({QStringLiteral("well-B"),
                  QStringLiteral("%1/B.las").arg(dir.path()), QString()});
  r.formula = Formula::Expression;
  r.expression = QStringLiteral("RHOB - 0.05*NPHI");
  r.outputMnemonic = QStringLiteral("EXR");
  r.writeProduct = false;

  bool done = false;
  PetroPhysTaskService::BatchResult batch;
  PaleoTask *task = svc.startBatch(r, nullptr, QString(),
                                   [&](bool, const PetroPhysTaskService::BatchResult &res)
                                   {
                                     done = true;
                                     batch = res;
                                   });
  QVERIFY(task);
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY(finishedSpy.wait(30000));
  QVERIFY(done);

  QCOMPARE(batch.wells.size(), 2);
  QVERIFY(batch.wells.at(0).ok);
  QVERIFY(!batch.wells.at(1).ok); // B 井缺 NPHI → 未知曲线报错
  QVERIFY2(batch.wells.at(1).error.contains(QStringLiteral("unknown curve")),
           qPrintable(batch.wells.at(1).error));
  for (int i = 0; i < 10; ++i)
  {
    const double want = 1.5 + 0.05 * i;
    QVERIFY2(std::fabs(batch.wells.at(0).values.at(i) - want) < 1e-9,
             qPrintable(QString("expr row %1: %2 vs %3")
                            .arg(i)
                            .arg(batch.wells.at(0).values.at(i))
                            .arg(want)));
  }
  QCOMPARE(batch.succeeded, 1);
  QCOMPARE(batch.failed, 1);
  QVERIFY(!batch.ok);
}

void TestPetroPhysBatch::testQcBandAndStats()
{
  QTemporaryDir dir;
  // DEN 曲线：[2.3, 2.4, 1.4, 1.3, NaN, 2.4, 3.5, 2.3]——qc [1.5,3.0]：
  // 两段越界（行 2-3 / 行 6），NaN 断段；stats 数值手算。
  const QVector<double> dept = {1000, 1001, 1002, 1003, 1004, 1005, 1006, 1007};
  const QVector<double> den = {2.3, 2.4, 1.4, 1.3, kNan, 2.4, 3.5, 2.3};
  QVERIFY(makeHandLas(QStringLiteral("%1/Q.las").arg(dir.path()),
                      {{QStringLiteral("DEPT"), dept}, {QStringLiteral("DEN"), den}}));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-Q"),
                  QStringLiteral("%1/Q.las").arg(dir.path()), QString()});
  r.formula = Formula::Expression;
  r.expression = QStringLiteral("DEN");
  r.outputMnemonic = QStringLiteral("DENCOPY");
  r.writeProduct = false;
  r.qcBandEnabled = true;
  r.qcLo = 1.5;
  r.qcHi = 3.0;

  bool done = false;
  PetroPhysTaskService::BatchResult batch;
  PaleoTask *task = svc.startBatch(r, nullptr, QString(),
                                   [&](bool, const PetroPhysTaskService::BatchResult &res)
                                   {
                                     done = true;
                                     batch = res;
                                   });
  QVERIFY(task);
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY(finishedSpy.wait(30000));
  QVERIFY(done);
  QVERIFY(batch.wells.at(0).ok);

  const auto &w = batch.wells.at(0);
  QCOMPARE(w.stats.n, 8);
  QCOMPARE(w.stats.valid, 7);
  QCOMPARE(w.stats.nulls, 1);
  QVERIFY2(std::fabs(w.stats.nullRate - 0.125) < 1e-12, "1/8");
  QCOMPARE(w.stats.min, 1.3);
  QCOMPARE(w.stats.max, 3.5);
  QVERIFY(std::isnan(w.values.at(4))); // null 传播端到端
  QCOMPARE(w.anomalies.size(), 2);
  QCOMPARE(w.anomalies.at(0).fromIndex, 2);
  QCOMPARE(w.anomalies.at(0).toIndex, 3);
  QCOMPARE(w.anomalies.at(0).samples, 2);
  QCOMPARE(w.anomalies.at(0).from, 1002.0);
  QCOMPARE(w.anomalies.at(1).fromIndex, 6); // NaN 断段
  QCOMPARE(w.anomalies.at(1).samples, 1);
}

void TestPetroPhysBatch::testArchieInlineDensity()
{
  QTemporaryDir dir;
  // RHOB = 2.45（φD = (2.65−2.45)/1.65 = 0.2/1.65）、RT = 5：
  // Sw = sqrt(0.1/(φ²·5))；a=1/m=2/n=2/rw=0.1（tst_petrophys 同口径）
  const int n = 4;
  QVector<double> dept(n), rb(n), rt(n);
  for (int i = 0; i < n; ++i)
  {
    dept[i] = 1500.0 + i;
    rb[i] = 2.45;
    rt[i] = 5.0;
  }
  QVERIFY(makeHandLas(QStringLiteral("%1/S.las").arg(dir.path()),
                      {{QStringLiteral("DEPT"), dept}, {QStringLiteral("RHOB"), rb},
                       {QStringLiteral("RT"), rt}}));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);

  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-S"),
                  QStringLiteral("%1/S.las").arg(dir.path()), QString()});
  r.formula = Formula::SwArchie;
  PetroPhysTaskService::FormulaParams p;
  p.rhoMa = 2.65;
  p.rhoFluid = 1.0;
  p.archieA = 1.0;
  p.archieM = 2.0;
  p.archieN = 2.0;
  p.rw = 0.1;
  r.params = p;
  r.outputMnemonic = QStringLiteral("SW");
  r.writeProduct = false;

  bool done = false;
  PetroPhysTaskService::BatchResult batch;
  PaleoTask *task = svc.startBatch(r, nullptr, QString(),
                                   [&](bool, const PetroPhysTaskService::BatchResult &res)
                                   {
                                     done = true;
                                     batch = res;
                                   });
  QVERIFY(task);
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY(finishedSpy.wait(30000));
  QVERIFY(done);
  QVERIFY2(batch.wells.at(0).ok, qPrintable(batch.wells.at(0).error));
  const double phi = 0.2 / 1.65;
  // R6 #838（已确认）：Archie Sw 物理上限钳到 1（未钳值 ≈1.167）。
  const double sw = std::min(1.0, std::sqrt(0.1 / (phi * phi * 5.0)));
  for (int i = 0; i < n; ++i)
    QVERIFY2(std::fabs(batch.wells.at(0).values.at(i) - sw) < 1e-9,
             qPrintable(QString("sw %1 vs %2").arg(batch.wells.at(0).values.at(i)).arg(sw)));
}

void TestPetroPhysBatch::testResolveWellLas()
{
  QTemporaryDir dir;
  DataCatalog catalog;
  QVERIFY(catalog.open(dir.path()));
  CatalogEntity e;
  e.id = QStringLiteral("well-R1");
  e.entityType = QStringLiteral("well");
  e.name = QStringLiteral("R1");
  QString err;
  QVERIFY(catalog.addEntity(e, &err));
  const QString assetId = catalog.nextAssetId();
  CatalogAsset a;
  a.id = assetId;
  a.type = QStringLiteral("well_log");
  a.format = QStringLiteral("las");
  QVERIFY(catalog.addAsset(a, &err));
  CatalogVersion v;
  v.id = catalog.nextVersionId();
  v.assetId = assetId;
  v.stage = QStringLiteral("RAW");
  v.versionNumber = 1;
  v.managed = false;
  v.path = QStringLiteral("/data/r1.las");
  QVERIFY(catalog.addVersion(v, &err));
  EntityAssetLink l;
  l.entityType = QStringLiteral("well");
  l.entityId = QStringLiteral("well-R1");
  l.assetId = assetId;
  l.role = QStringLiteral("well_log");
  l.isPrimary = true;
  QVERIFY(catalog.addLink(l, &err));

  QStringList missing;
  const auto refs = PetroPhysTaskService::resolveWellLas(
      &catalog, dir.path(),
      {QStringLiteral("well-R1"), QStringLiteral("well-Ghost")}, &missing);
  QCOMPARE(refs.size(), 1);
  QCOMPARE(refs.first().wellId, QStringLiteral("well-R1"));
  QCOMPARE(refs.first().sourceVersionId, v.id);
  QVERIFY(refs.first().lasPath.contains(QStringLiteral("r1.las")));
  QCOMPARE(missing.size(), 1);
  QVERIFY(missing.first().contains(QStringLiteral("well-Ghost")));
}

// #276 装配缝：连井面板持有资产 id（ast-N），resolveWellLas 要井实体 id
// （well-N）。映射函数须把资产 id 反查成实体 id（isPrimary 优先、unresolved
// 跳过）、实体 id 原样通过、解析不了如实记 missing；映射结果可直接喂
// resolveWellLas——修前面板井表恒报「井实体不存在」。
void TestPetroPhysBatch::testPanelAssetIdsMapToWellEntities()
{
  QTemporaryDir dir;
  DataCatalog catalog;
  QVERIFY(catalog.open(dir.path()));
  CatalogEntity e;
  e.id = QStringLiteral("well-R1");
  e.entityType = QStringLiteral("well");
  e.name = QStringLiteral("R1");
  QString err;
  QVERIFY(catalog.addEntity(e, &err));
  // 资产 id 走 nextAssetId（ast-N 域），与井实体 id（well-N）不同域。
  const QString assetId = catalog.nextAssetId();
  QVERIFY(assetId.startsWith(QStringLiteral("ast-")));
  CatalogAsset a;
  a.id = assetId;
  a.type = QStringLiteral("well_log");
  a.format = QStringLiteral("las");
  QVERIFY(catalog.addAsset(a, &err));
  CatalogVersion v;
  v.id = catalog.nextVersionId();
  v.assetId = assetId;
  v.stage = QStringLiteral("RAW");
  v.versionNumber = 1;
  v.managed = false;
  v.path = QStringLiteral("/data/r1.las");
  QVERIFY(catalog.addVersion(v, &err));
  EntityAssetLink l;
  l.entityType = QStringLiteral("well");
  l.entityId = QStringLiteral("well-R1");
  l.assetId = assetId;
  l.role = QStringLiteral("well_log");
  l.isPrimary = true;
  QVERIFY(catalog.addLink(l, &err));

  QStringList missing;
  const auto mapped = PetroPhysTaskService::mapPanelWellsToEntities(
      &catalog, {assetId, QStringLiteral("well-R1"), QStringLiteral("ast-Ghost")}, &missing);
  QCOMPARE(mapped.size(), 2);
  // 保序：资产 id → 实体 id；实体 id 原样通过。
  QCOMPARE(mapped.at(0).panelId, assetId);
  QCOMPARE(mapped.at(0).entityId, QStringLiteral("well-R1"));
  QCOMPARE(mapped.at(1).panelId, QStringLiteral("well-R1"));
  QCOMPARE(mapped.at(1).entityId, QStringLiteral("well-R1"));
  // 解析不了的如实记 missing（装配编排会把这份清单展示给用户）。
  QCOMPARE(missing.size(), 1);
  QVERIFY(missing.first().contains(QStringLiteral("ast-Ghost")));

  // 映射结果直接喂 resolveWellLas：不再报「井实体不存在」，LAS 解析成功。
  QStringList entityIds;
  for (const auto &m : mapped)
    entityIds.append(m.entityId);
  QStringList missing2;
  const auto refs = PetroPhysTaskService::resolveWellLas(&catalog, dir.path(), entityIds, &missing2);
  QCOMPARE(refs.size(), 2);
  QVERIFY(missing2.isEmpty());
  for (const auto &ref : refs)
  {
    QCOMPARE(ref.wellId, QStringLiteral("well-R1"));
    QCOMPARE(ref.sourceVersionId, v.id);
  }

  // 反向映射键（成果回填用，与 paleomainwindow_attach.cpp 编排同构）：
  // 先出现的面板 id 赢——生产面板只有资产 id（ast-N），混入直传实体 id
  // （well-N）的旧路径时曲线仍并回资产行。
  QHash<QString, QString> entityToPanel;
  for (const auto &m : mapped)
    if (!entityToPanel.contains(m.entityId))
      entityToPanel.insert(m.entityId, m.panelId);
  QCOMPARE(entityToPanel.value(QStringLiteral("well-R1")), assetId);
}

// #157：VSH → VSH（重算）→ VSHX。旧代码：1 资产 3 版本 vnum 全 1、首版 sha 失配
// （产物被覆盖）、3 条重复链接、VSH 被 VSHX 顶掉。
void TestPetroPhysBatch::testRerunAndNewMnemonicKeepCatalogConsistent()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  QDir(projDir).mkpath(QStringLiteral("out"));
  const QString las = projDir + QStringLiteral("/A.las");
  QVERIFY(makeHandLas(las, grWellCurves(10)));
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  QString err;
  QVERIFY2(addWellWithLogs(&catalog, QStringLiteral("well-A"), {las}, &err), qPrintable(err));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);
  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-A"), las, QString()});
  r.formula = Formula::VshGrLinear;
  r.params = vshParams();
  const QString outDir = projDir + QStringLiteral("/out");
  for (const QString &mnem : {QStringLiteral("VSH"), QStringLiteral("VSH"), QStringLiteral("VSHX")})
  {
    r.outputMnemonic = mnem;
    PetroPhysTaskService::BatchResult res;
    QVERIFY(runBatch(svc, r, &catalog, outDir, &res));
    QCOMPARE(res.wells.size(), 1);
    QVERIFY2(res.wells.at(0).ok, qPrintable(res.wells.at(0).error));
    QVERIFY2(!res.wells.at(0).assetId.isEmpty(), qPrintable(res.wells.at(0).error));
  }

  const QString vshId = QStringLiteral("petrophys_vsh_lin_vsh_well-A");
  const QString vshxId = QStringLiteral("petrophys_vsh_lin_vshx_well-A");
  QVERIFY(!catalog.assetById(vshId).id.isEmpty());
  QVERIFY(!catalog.assetById(vshxId).id.isEmpty());
  const auto vshVersions = catalog.versionsForAsset(vshId);
  QCOMPARE(vshVersions.size(), 2);
  QList<int> numbers;
  QSet<QString> paths;
  for (const CatalogVersion &v : vshVersions)
  {
    numbers.append(v.versionNumber);
    paths.insert(v.path);
  }
  std::sort(numbers.begin(), numbers.end());
  QCOMPARE(numbers, (QList<int>{1, 2}));
  QCOMPARE(paths.size(), 2); // 重算另起文件，不覆盖旧版本
  QCOMPARE(catalog.versionsForAsset(vshxId).size(), 1);
  // 每个版本的 sha 都仍与盘上文件一致。
  for (const QString &id : {vshId, vshxId})
    for (const CatalogVersion &v : catalog.versionsForAsset(id))
    {
      QFile f(v.path);
      QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(v.path));
      QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex()),
               v.sha256);
    }
  QCOMPARE(catalog.linksForAsset(vshId).size(), 1);
  QCOMPARE(catalog.linksForAsset(vshxId).size(), 1);
}

// #166：driver 为 M；副文件 FT 且降序（STEP<0）。旧代码：FT 原值当米插值 →
// 全落在范围外，且降序直接判不可用 → 副曲线全 NaN。
void TestPetroPhysBatch::testMergeNormalizesDepthUnitAndDescendingFile()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  const QString fileA = projDir + QStringLiteral("/A_m.las");
  const QString fileB = projDir + QStringLiteral("/B_ft.las");
  {
    QFile f(fileA);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream ts(&f);
    ts << "~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nDEPT.M :\nGR.API :\n~A\n";
    for (int i = 0; i <= 4; ++i)
      ts << QString::number(1000.0 + i, 'f', 4) << " " << (40 + i) << "\n";
  }
  {
    // 1000..1004 m 对应的英尺值，降序写出；NPHI 线性随深度 0.20 + 0.01*(m-1000)
    QFile f(fileB);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream ts(&f);
    ts << "~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nDEPT.FT :\nNPHI.V/V :\n~A\n";
    for (int i = 9; i >= -2; --i) // 999 … 1004.5 m
    {
      const double m = 1000.0 + 0.5 * i;
      ts << QString::number(m / 0.3048, 'f', 6) << " "
         << QString::number(0.20 + 0.01 * (m - 1000.0), 'f', 6) << "\n";
    }
  }
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  QString err;
  QVERIFY2(addWellWithLogs(&catalog, QStringLiteral("well-U"), {fileA, fileB}, &err),
           qPrintable(err));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);
  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-U"), QFileInfo(fileA).absoluteFilePath(), QString()});
  // 表达式引用两份文件的曲线 → driver 取主文件 A（米制网格），NPHI 从 B 并入。
  r.formula = Formula::Expression;
  r.expression = QStringLiteral("NPHI + 0 * GR");
  r.outputMnemonic = QStringLiteral("PHIN");
  r.writeProduct = false;
  PetroPhysTaskService::BatchResult res;
  QVERIFY(runBatch(svc, r, &catalog, QString(), &res));
  QCOMPARE(res.wells.size(), 1);
  QVERIFY2(res.wells.at(0).ok, qPrintable(res.wells.at(0).error));
  const QVector<double> &vals = res.wells.at(0).values;
  QCOMPARE(vals.size(), 5);
  for (int i = 0; i <= 4; ++i)
    QVERIFY2(std::isfinite(vals.at(i)) && std::fabs(vals.at(i) - (0.20 + 0.01 * i)) < 1e-4,
             qPrintable(QStringLiteral("row %1: %2").arg(i).arg(vals.at(i))));
}

// B-03：驱动文件解析失败必须透传解析错误，而不是先落 MD 闸文案
// 「请先校正索引元数据」误导诊断方向。目录 extra 里带 MD 基准（storedHeader
// 短路文件读），文件本体损坏 → LasCache::load 失败 → 真因上抛。
void TestPetroPhysBatch::testMergeReportsDriverParseFailureAsParseError()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  const QString badCsv = projDir + QStringLiteral("/bad.csv");
  {
    QFile f(badCsv);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    f.write("garbage that no log parser accepts\n\n\n");
  }
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  QString err;
  CatalogEntity e;
  e.id = QStringLiteral("well-B03");
  e.entityType = QStringLiteral("well");
  e.name = QStringLiteral("B03");
  QVERIFY(catalog.addEntity(e, &err));
  CatalogAsset a;
  a.id = catalog.nextAssetId();
  a.type = QStringLiteral("well_log");
  a.format = QStringLiteral("csv");
  a.displayName = QStringLiteral("bad.csv");
  QVERIFY(catalog.addAsset(a, &err));
  CatalogVersion v;
  v.id = catalog.nextVersionId();
  v.assetId = a.id;
  v.stage = QStringLiteral("RAW");
  v.versionNumber = 1;
  v.managed = false;
  v.path = badCsv;
  v.fileName = QStringLiteral("bad.csv");
  QVariantMap extra;
  extra.insert(QStringLiteral("logIndexBasis"), QStringLiteral("MD"));
  extra.insert(QStringLiteral("logCurveNames"), QStringList{QStringLiteral("MD"), QStringLiteral("GR")});
  v.extra = extra;
  QVERIFY(catalog.addVersion(v, &err));
  EntityAssetLink l;
  l.entityType = QStringLiteral("well");
  l.entityId = QStringLiteral("well-B03");
  l.assetId = a.id;
  l.role = QStringLiteral("well_log");
  l.isPrimary = true;
  l.ordinal = 0;
  QVERIFY(catalog.addLink(l, &err));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);
  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-B03"), badCsv, QString()});
  r.formula = Formula::Expression;
  r.expression = QStringLiteral("GR");
  r.outputMnemonic = QStringLiteral("GRX");
  r.writeProduct = false;
  PetroPhysTaskService::BatchResult res;
  QVERIFY(runBatch(svc, r, &catalog, QString(), &res));
  QVERIFY(!res.ok);
  QCOMPARE(res.wells.size(), 1);
  const QString wellError = res.wells.at(0).error;
  QVERIFY2(!wellError.isEmpty(), "井级错误为空");
  QVERIFY2(!wellError.contains(QStringLiteral("校正索引元数据")),
           qPrintable(QStringLiteral("误导文案: ") + wellError));
  QVERIFY2(wellError.contains(QStringLiteral("bad.csv")),
           qPrintable(QStringLiteral("缺少真因: ") + wellError));
}


void TestPetroPhysBatch::timeSecondaryWithoutTdTableFails()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  const QString fileMd = projDir + QStringLiteral("/A_md.las");
  const QString fileTime = projDir + QStringLiteral("/B_time.las");
  {
    QFile f(fileMd);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream ts(&f);
    ts << "~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nDEPT.M :\nGR.API :\n~A\n";
    for (int i = 0; i <= 4; ++i)
      ts << QString::number(1000.0 + i, 'f', 4) << " " << (40 + i) << "\n";
  }
  {
    QFile f(fileTime);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream ts(&f);
    ts << "~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nTIME.ms :\nNPHI.V/V :\n~A\n";
    for (int i = 0; i <= 4; ++i)
      ts << QString::number(1000.0 + i, 'f', 4) << " "
         << QString::number(0.20 + 0.01 * i, 'f', 6) << "\n";
  }
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  QString err;
  QVERIFY2(addWellWithLogs(&catalog, QStringLiteral("well-T"), {fileMd, fileTime}, &err),
           qPrintable(err));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);
  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-T"), QFileInfo(fileMd).absoluteFilePath(), QString()});
  r.formula = Formula::Expression;
  r.expression = QStringLiteral("NPHI + 0 * GR");
  r.outputMnemonic = QStringLiteral("PHIN");
  r.writeProduct = false;
  PetroPhysTaskService::BatchResult res;
  QVERIFY(runBatch(svc, r, &catalog, QString(), &res));
  QVERIFY(!res.ok);
  QCOMPARE(res.wells.size(), 1);
  QVERIFY(!res.wells.at(0).ok);
  const QString wellError = res.wells.at(0).error;
  QVERIFY2(wellError.contains(QStringLiteral("时深")) ||
               wellError.contains(QStringLiteral("时间域")),
           qPrintable(wellError));
}

void TestPetroPhysBatch::timeDomainLasDriverFailsWithoutTdTable()
{
  QTemporaryDir dir;
  const QString projDir = dir.path();
  const QString fileTime = projDir + QStringLiteral("/T_only.las");
  {
    QFile f(fileTime);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream ts(&f);
    ts << "~V\nVERS. 2.0:\nWRAP. NO:\n~W\nNULL. -999.25:\n~C\nTIME.ms :\nGR.API :\n~A\n";
    for (int i = 0; i <= 4; ++i)
      ts << QString::number(i * 100.0, 'f', 4) << " " << (40 + i) << "\n";
  }
  DataCatalog catalog;
  QVERIFY(catalog.open(projDir));
  QString err;
  QVERIFY2(addWellWithLogs(&catalog, QStringLiteral("well-TD"), {fileTime}, &err),
           qPrintable(err));

  PaleoProjectStore store;
  PaleoTaskService tasks(&store);
  PetroPhysTaskService svc(&tasks, &store);
  PetroPhysTaskService::BatchRequest r;
  r.wells.append({QStringLiteral("well-TD"), QFileInfo(fileTime).absoluteFilePath(), QString()});
  r.formula = Formula::Expression;
  r.expression = QStringLiteral("GR + 0");
  r.writeProduct = false;
  PetroPhysTaskService::BatchResult res;
  bool done = false;
  // 规划阶段直接拒绝（startBatch 返回空）或井计算失败都算明确报错；
  // 但任务创建后挂死/终态丢失必须判红，不能当成功提前返回。
  PaleoTask *task = svc.startBatch(r, &catalog, QString(),
                                   [&](bool, const PetroPhysTaskService::BatchResult &batch)
                                   {
                                     done = true;
                                     res = batch;
                                   });
  if (!task)
    return; // 规划阶段明确拒绝（无时深表不建任务）
  QSignalSpy finishedSpy(task, &PaleoTask::finished);
  QVERIFY2(finishedSpy.wait(30000), "batch hung or finished missing");
  QVERIFY(done);
  QVERIFY(!res.ok);
  QCOMPARE(res.wells.size(), 1);
  QVERIFY(!res.wells.at(0).ok);
  const QString wellError = res.wells.at(0).error;
  QVERIFY2(wellError.contains(QStringLiteral("时深")) ||
               wellError.contains(QStringLiteral("时间域")) ||
               wellError.contains(QStringLiteral("MD")),
           qPrintable(wellError));
}

PALEO_QTEST_MAIN( TestPetroPhysBatch )
#include "tst_petrophysbatch.moc"
