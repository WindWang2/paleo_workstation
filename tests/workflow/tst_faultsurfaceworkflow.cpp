// 层：测试壳
// goal/fault-surface — 成面编排：失败不登记，成功的 DERIVED 父版本是源 FaultSet。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QFile>
#include <QTemporaryDir>

#include <cmath>

#include "../src/catalog/datacatalog.h"
#include "../src/metadata/faultsetstore.h"
#include "../src/workflow/derivedassets.h"
#include "../src/workflow/faultsurfaceworkflow.h"

using namespace paleo::fault;
using namespace paleo::faultsurf;

namespace {

SurveyFrame frame()
{
    SurveyFrame f;
    f.inlineStepY = 100;
    f.xlineStepX = 100;
    f.inlineMax = 10;
    f.xlineMax = 10;
    f.zScale = 1;
    return f;
}

FaultStick stick(int index, const QString &id)
{
    FaultStick s;
    s.id = id;
    s.section.kind = FaultSectionRef::Inline;
    s.section.index = index;
    const double slope = std::tan(qDegreesToRadians(30.0));
    s.points.append({0.0, 0.0});
    s.points.append({1.0, 1000.0 * slope});
    return s;
}

Fault twoSticks()
{
    Fault fault;
    fault.id = QStringLiteral("f-1");
    fault.name = QStringLiteral("F1");
    fault.sticks.append(stick(0, QStringLiteral("s-1")));
    fault.sticks.append(stick(2, QStringLiteral("s-2")));
    return fault;
}

} // namespace

class TestFaultSurfaceWorkflow : public QObject
{
    Q_OBJECT

private slots:
    void failedBuildDoesNotRegister();
    void produceCommitsDerivedChildOfFaultSetVersion();
    void saveToStoreRoundTripsMesh();
    void loadWorldFaultJsonParsesVdb302AndRejectsBadInput();
    void loadWorldFaultJsonRejectsMultiFaultMissingIndexAndNullSentinel();
    void loadWorldFaultJsonExcludesGapOutliersAndDegenerateSticks();
};

void TestFaultSurfaceWorkflow::failedBuildDoesNotRegister()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path(), nullptr));
    CatalogAsset parentAsset;
    parentAsset.id = QStringLiteral("ast-fault");
    parentAsset.type = QStringLiteral("fault_set");
    parentAsset.format = QStringLiteral("json");
    parentAsset.displayName = QStringLiteral("fault-set");
    QVERIFY(catalog.addAsset(parentAsset, nullptr));
    CatalogVersion parent;
    parent.id = QStringLiteral("ver-parent");
    parent.assetId = parentAsset.id;
    parent.stage = QStringLiteral("RAW");
    parent.versionNumber = 1;
    parent.fileName = QStringLiteral("fault-set.json");
    QVERIFY(catalog.addVersion(parent, nullptr));
    QCOMPARE(catalog.versions().size(), 1);

    Fault fault;
    fault.id = QStringLiteral("f-1");
    fault.name = QStringLiteral("F1");
    fault.sticks.append(stick(0, QStringLiteral("s-only")));
    DerivedAssetRegistrar registrar(&catalog, dir.path());
    FaultSurfaceRequest request;
    request.fault = fault;
    request.frame = frame();
    request.parentVersionId = parent.id;
    const FaultSurfaceProduceResult result = FaultSurfaceWorkflow().produce(request, registrar);
    QVERIFY(!result.ok);
    QCOMPARE(result.status, SurfaceBuildStatus::TooFewSections);
    QVERIFY(result.versionId.isEmpty());
    QCOMPARE(catalog.versions().size(), 1);

    request.parentVersionId.clear();
    request.fault = twoSticks();
    const FaultSurfaceProduceResult missingParent = FaultSurfaceWorkflow().produce(request, registrar);
    QVERIFY(!missingParent.ok);
    QVERIFY(missingParent.error.contains(QStringLiteral("FaultSet")));
    QCOMPARE(catalog.versions().size(), 1);
}

void TestFaultSurfaceWorkflow::produceCommitsDerivedChildOfFaultSetVersion()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY(catalog.open(dir.path(), nullptr));
    CatalogAsset parentAsset;
    parentAsset.id = QStringLiteral("ast-fault");
    parentAsset.type = QStringLiteral("fault_set");
    parentAsset.format = QStringLiteral("json");
    parentAsset.displayName = QStringLiteral("fault-set");
    QVERIFY(catalog.addAsset(parentAsset, nullptr));
    CatalogVersion parent;
    parent.id = QStringLiteral("ver-parent");
    parent.assetId = parentAsset.id;
    parent.stage = QStringLiteral("RAW");
    parent.versionNumber = 1;
    parent.fileName = QStringLiteral("fault-set.json");
    QVERIFY(catalog.addVersion(parent, nullptr));

    DerivedAssetRegistrar registrar(&catalog, dir.path());
    FaultSurfaceRequest request;
    request.fault = twoSticks();
    request.frame = frame();
    request.parentVersionId = parent.id;
    const FaultSurfaceProduceResult result = FaultSurfaceWorkflow().produce(request, registrar);
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(!result.versionId.isEmpty());
    CatalogVersion derived;
    bool found = false;
    for (const CatalogVersion &version : catalog.versions()) {
        if (version.id == result.versionId) {
            derived = version;
            found = true;
        }
    }
    QVERIFY(found);
    QCOMPARE(derived.stage, QStringLiteral("DERIVED"));
    QCOMPARE(derived.parentVersionIds, QStringList({parent.id}));
    QVERIFY(QFile::exists(dir.filePath(result.relativePath)));
}

void TestFaultSurfaceWorkflow::saveToStoreRoundTripsMesh()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FaultSet set;
    const QString id = set.addFault(QStringLiteral("F1"));
    QVERIFY(set.addStick(id, stick(0, QStringLiteral("s-1"))));
    QVERIFY(set.addStick(id, stick(2, QStringLiteral("s-2"))));
    const FaultSurfaceProduceResult built = FaultSurfaceWorkflow().build(set.faults().at(0), frame());
    QVERIFY2(built.ok, qPrintable(built.error));

    FaultSetStore store(dir.filePath(QStringLiteral("project.sqlite")));
    QVERIFY(store.open(nullptr));
    QVERIFY(FaultSurfaceWorkflow().saveToStore(store, set, id, built.mesh));

    FaultSet loaded;
    QVERIFY(store.load(loaded));
    const Fault *loadedFault = loaded.faultById(id);
    QVERIFY(loadedFault);
    const FaultSurfaceMesh &surface = loadedFault->surface;
    QCOMPARE(surface.vertices.size(), built.mesh.vertices.size());
    QCOMPARE(surface.triangles.size(), built.mesh.triangles.size());
    for (int i = 0; i < built.mesh.vertices.size(); ++i) {
        const FaultSurfaceVertex &got = surface.vertices.at(i);
        const FaultSurfaceVertex &want = built.mesh.vertices.at(i);
        QVERIFY(std::abs(got.x - want.x) < 1e-9);
        QVERIFY(std::abs(got.y - want.y) < 1e-9);
        QVERIFY(std::abs(got.z - want.z) < 1e-9);
        QCOMPARE(got.stickId, want.stickId);
        QCOMPARE(got.pointIndex, want.pointIndex);
        QVERIFY(got.provenance == want.provenance);
    }
    for (int i = 0; i < built.mesh.triangles.size(); ++i) {
        QCOMPARE(surface.triangles.at(i).a, built.mesh.triangles.at(i).a);
        QCOMPARE(surface.triangles.at(i).b, built.mesh.triangles.at(i).b);
        QCOMPARE(surface.triangles.at(i).c, built.mesh.triangles.at(i).c);
    }
    const QVector<FaultStick> &wantSticks = set.faults().at(0).sticks;
    QCOMPARE(loadedFault->sticks.size(), wantSticks.size());
    for (int i = 0; i < wantSticks.size(); ++i) {
        const FaultStick &got = loadedFault->sticks.at(i);
        const FaultStick &want = wantSticks.at(i);
        QCOMPARE(got.section.kind, want.section.kind);
        QCOMPARE(got.section.index, want.section.index);
        QCOMPARE(got.points.size(), want.points.size());
        for (int j = 0; j < want.points.size(); ++j) {
            QVERIFY(std::abs(got.points.at(j).first - want.points.at(j).first) < 1e-9);
            QVERIFY(std::abs(got.points.at(j).second - want.points.at(j).second) < 1e-9);
        }
    }
}

void TestFaultSurfaceWorkflow::loadWorldFaultJsonParsesVdb302AndRejectsBadInput()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString goodPath = dir.filePath(QStringLiteral("fl14.json"));
    QFile good(goodPath);
    QVERIFY(good.open(QIODevice::WriteOnly));
    good.write(R"([
        {"Fault_Name":"FL14","Survey_Name":"PSTMss","Index":1,"X":638000.0,"Y":1283000.0,"Z":-1200.0},
        {"Fault_Name":"FL14","Survey_Name":"PSTMss","Index":1,"X":"638010.0","Y":"1283010.0","Z":"-2200.0"},
        {"Fault_Name":"FL14","Survey_Name":"PSTMss","Index":"2","X":638200.0,"Y":1283100.0,"Z":-1250.0},
        {"Fault_Name":"FL14","Survey_Name":"PSTMss","Index":"2","X":638220.0,"Y":1283120.0,"Z":-2250.0}
    ])");
    good.close();

    const WorldFaultLoadResult loaded = FaultSurfaceWorkflow().loadWorldFaultJson(goodPath);
    QVERIFY2(loaded.ok, qPrintable(loaded.error));
    QCOMPARE(loaded.faultName, QStringLiteral("FL14"));
    QCOMPARE(loaded.surveyName, QStringLiteral("PSTMss"));
    QCOMPARE(loaded.stickCount, 2);
    QCOMPARE(loaded.pointCount, 4);
    QCOMPARE(loaded.mesh.vertices.size(), 4);
    QCOMPARE(loaded.mesh.triangles.size(), 2);
    QCOMPARE(loaded.zMin, -2250.0);
    QCOMPARE(loaded.zMax, -1200.0);

    const QString badPath = dir.filePath(QStringLiteral("bad.json"));
    QFile bad(badPath);
    QVERIFY(bad.open(QIODevice::WriteOnly));
    bad.write(R"([{"Fault_Name":"FL14","Index":1,"X":1,"Y":2,"Z":3}])");
    bad.close();
    const WorldFaultLoadResult rejected = FaultSurfaceWorkflow().loadWorldFaultJson(badPath);
    QVERIFY(!rejected.ok);
    QVERIFY(!rejected.error.isEmpty());
}

void TestFaultSurfaceWorkflow::loadWorldFaultJsonRejectsMultiFaultMissingIndexAndNullSentinel()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString multiPath = dir.filePath(QStringLiteral("multi.json"));
    {
        QFile f(multiPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"([
            {"Fault_Name":"F1","Index":1,"X":100,"Y":100,"Z":-100},
            {"Fault_Name":"F1","Index":1,"X":100,"Y":100,"Z":-200},
            {"Fault_Name":"F1","Index":2,"X":200,"Y":100,"Z":-100},
            {"Fault_Name":"F1","Index":2,"X":200,"Y":100,"Z":-200},
            {"Fault_Name":"F2","Index":1,"X":500,"Y":100,"Z":-100},
            {"Fault_Name":"F2","Index":1,"X":500,"Y":100,"Z":-200},
            {"Fault_Name":"F2","Index":2,"X":600,"Y":100,"Z":-100},
            {"Fault_Name":"F2","Index":2,"X":600,"Y":100,"Z":-200}
        ])");
    }
    const WorldFaultLoadResult multiRes = FaultSurfaceWorkflow().loadWorldFaultJson(multiPath);
    QVERIFY(!multiRes.ok);
    QVERIFY(multiRes.error.contains(QStringLiteral("不同断层")));

    const QString noIdxPath = dir.filePath(QStringLiteral("noidx.json"));
    {
        QFile f(noIdxPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"([
            {"Fault_Name":"F1","X":100,"Y":100,"Z":-100},
            {"Fault_Name":"F1","X":100,"Y":100,"Z":-200}
        ])");
    }
    const WorldFaultLoadResult noIdxRes = FaultSurfaceWorkflow().loadWorldFaultJson(noIdxPath);
    QVERIFY(!noIdxRes.ok);
    QVERIFY(noIdxRes.error.contains(QStringLiteral("Index")));

    const QString sentinelPath = dir.filePath(QStringLiteral("sentinel.json"));
    {
        QFile f(sentinelPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"([
            {"Fault_Name":"F1","Index":1,"X":100,"Y":100,"Z":-999.25},
            {"Fault_Name":"F1","Index":1,"X":100,"Y":100,"Z":-200},
            {"Fault_Name":"F1","Index":2,"X":200,"Y":100,"Z":-100},
            {"Fault_Name":"F1","Index":2,"X":200,"Y":100,"Z":-200}
        ])");
    }
    const WorldFaultLoadResult sentinelRes = FaultSurfaceWorkflow().loadWorldFaultJson(sentinelPath);
    QVERIFY(!sentinelRes.ok);
    QVERIFY(sentinelRes.error.contains(QStringLiteral("哨兵")));
}

void TestFaultSurfaceWorkflow::loadWorldFaultJsonExcludesGapOutliersAndDegenerateSticks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString outlierPath = dir.filePath(QStringLiteral("outlier.json"));
    {
        QFile f(outlierPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"([
            {"Fault_Name":"F1","Index":1,"X":0,"Y":0,"Z":-100},
            {"Fault_Name":"F1","Index":1,"X":0,"Y":0,"Z":-200},
            {"Fault_Name":"F1","Index":2,"X":100,"Y":0,"Z":-100},
            {"Fault_Name":"F1","Index":2,"X":100,"Y":0,"Z":-200},
            {"Fault_Name":"F1","Index":3,"X":50000,"Y":0,"Z":-900},
            {"Fault_Name":"F1","Index":3,"X":50000,"Y":0,"Z":-1000}
        ])");
    }
    const WorldFaultLoadResult outlierRes = FaultSurfaceWorkflow().loadWorldFaultJson(outlierPath, 500.0);
    QVERIFY2(outlierRes.ok, qPrintable(outlierRes.error));
    QCOMPARE(outlierRes.stickCount, 2);
    QCOMPARE(outlierRes.pointCount, 4);
    QCOMPARE(outlierRes.mesh.vertices.size(), 4);
    QCOMPARE(outlierRes.xMax, 100.0);
    QCOMPARE(outlierRes.zMin, -200.0);

    const QString degenPath = dir.filePath(QStringLiteral("degen.json"));
    {
        QFile f(degenPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"([
            {"Fault_Name":"F1","Index":1,"X":100,"Y":100,"Z":-100},
            {"Fault_Name":"F1","Index":1,"X":100,"Y":100,"Z":-200},
            {"Fault_Name":"F1","Index":2,"X":100,"Y":100,"Z":-100},
            {"Fault_Name":"F1","Index":2,"X":100,"Y":100,"Z":-200}
        ])");
    }
    const WorldFaultLoadResult degenRes = FaultSurfaceWorkflow().loadWorldFaultJson(degenPath);
    QVERIFY(!degenRes.ok);
    QCOMPARE(degenRes.status, SurfaceBuildStatus::DegenerateMesh);
}

PALEO_QTEST_MAIN(TestFaultSurfaceWorkflow)
#include "tst_faultsurfaceworkflow.moc"
