// 层：测试壳
#include <QtTest>

#include "../../src/metadata/seismicsectionobjectstore.h"
#include "../../src/workflow/seismicsectionobjectcontroller.h"
#include "../../src/domain/seismic/sectionmarkerstrat.h"
#include "../../src/domain/sequenceframework.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <cmath>

using namespace paleo::seismicobj;

class TstSeismicSectionObjectController : public QObject {
  Q_OBJECT
private slots:
  void crudStrataMarkersAndBidirectionalLinkage() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("ctl.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    const auto opened = store.open();
    QVERIFY2(opened.hasValue(), qPrintable(opened.message()));

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("任意线 AA'");
    sec.profile.kind = SectionKind::ArbitraryLine;
    sec.profile.traceCount = 101;
    sec.planar.crs = QStringLiteral("EPSG:32650");
    sec.planar.polyline = {{1000.0, 2000.0}, {2000.0, 2000.0}};
    sec.planar.recomputeMetrics();

    const auto secRes = ctl.createSection(sec);
    QVERIFY2(secRes.hasValue(), qPrintable(secRes.message()));
    const QString secId = secRes.value();
    QCOMPARE(ctl.activeSectionId(), secId);

    // 地层属性 CRUD
    SectionStratumAttribute st;
    st.name = QStringLiteral("N1y");
    st.topHorizonName = QStringLiteral("T1");
    st.bottomHorizonName = QStringLiteral("T2");
    st.lithology = QStringLiteral("砂岩");
    st.facies = QStringLiteral("河道砂");
    st.avgTwtMs = 1100.0;
    const auto stRes = ctl.upsertStratum(secId, st);
    QVERIFY2(stRes.hasValue(), qPrintable(stRes.message()));
    QCOMPARE(ctl.activeSection()->strata.size(), 1);

    // 点位标注：只给 traceFrac，控制器自动补齐 mapX / mapY / distanceM
    SectionPointMarker mk;
    mk.name = QStringLiteral("异常亮点 M1");
    mk.category = QStringLiteral("亮点");
    mk.traceFrac = 0.25;
    mk.twtMs = 1180.0;
    const auto mkRes = ctl.addMarker(secId, mk);
    QVERIFY2(mkRes.hasValue(), qPrintable(mkRes.message()));
    const QString mkId = mkRes.value();
    const auto *savedMk = ctl.activeSection()->findMarker(mkId);
    QVERIFY(savedMk != nullptr);
    QVERIFY(std::abs(savedMk->mapX - 1250.0) < 1e-6);
    QVERIFY(std::abs(savedMk->mapY - 2000.0) < 1e-6);
    QVERIFY(std::abs(savedMk->distanceM - 250.0) < 1e-6);

    // 剖面光标移动 -> 平面光标同步信号
    QSignalSpy mapCursorSpy(&ctl, &SeismicSectionObjectController::mapCursorPositionChanged);
    ctl.onSectionCursorMoved(0.5, 1200.0);
    QCOMPARE(mapCursorSpy.count(), 1);
    QVERIFY(mapCursorSpy.first().at(0).toBool());
    QVERIFY(std::abs(mapCursorSpy.first().at(1).toDouble() - 1500.0) < 1e-6);
    QVERIFY(std::abs(mapCursorSpy.first().at(2).toDouble() - 2000.0) < 1e-6);

    // 平面图悬停 -> 剖面同步竖线
    QSignalSpy secCursorSpy(&ctl, &SeismicSectionObjectController::sectionCursorHighlightChanged);
    ctl.onMapPointHovered(1750.0, 2005.0, 30.0);
    QCOMPARE(secCursorSpy.count(), 1);
    QVERIFY(secCursorSpy.first().at(0).toBool());
    QVERIFY(std::abs(secCursorSpy.first().at(1).toDouble() - 0.75) < 1e-6);

    // 平面图点击在标注点附近 -> 优先命中该点位标注并触发双向定位
    QSignalSpy focusSpy(&ctl, &SeismicSectionObjectController::sectionPositionFocused);
    ctl.onMapPointClicked(1253.0, 2002.0, 20.0);
    QCOMPARE(focusSpy.count(), 1);
    QCOMPARE(focusSpy.first().at(0).toString(), secId);
    QVERIFY(std::abs(focusSpy.first().at(1).toDouble() - 0.25) < 1e-6);
    QCOMPARE(focusSpy.first().at(3).toString(), mkId);

    // 重载持久化验证
    SeismicSectionObjectController ctl2;
    ctl2.setStore(&store);
    const auto loaded = ctl2.loadFromStore();
    QVERIFY2(loaded.hasValue(), qPrintable(loaded.message()));
    QCOMPARE(ctl2.collection().sections.size(), 1);
    QCOMPARE(ctl2.collection().sections.first().strata.size(), 1);
    QCOMPARE(ctl2.collection().sections.first().markers.size(), 1);
  }

  void autoLineCodeZonesHorizonsIntersectionsAndUndoRedo() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("s0.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    QVERIFY2(store.open().hasValue(), "open failed");

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject s1;
    s1.name = QStringLiteral("主测线");
    s1.planar.crs = QStringLiteral("EPSG:32650");
    s1.planar.polyline = {{0.0, 0.0}, {1000.0, 0.0}};
    const auto r1 = ctl.createSection(s1);
    QVERIFY2(r1.hasValue(), qPrintable(r1.message()));
    const QString id1 = r1.value();
    QCOMPARE(ctl.sectionById(id1)->lineCode, QStringLiteral("A-A'"));
    QCOMPARE(ctl.sectionById(id1)->planar.startLabel, QStringLiteral("A"));
    QCOMPARE(ctl.sectionById(id1)->planar.endLabel, QStringLiteral("A'"));

    SeismicSectionObject s2;
    s2.name = QStringLiteral("联络线");
    s2.planar.crs = QStringLiteral("EPSG:32650");
    s2.planar.polyline = {{500.0, -400.0}, {500.0, 400.0}};
    const auto r2 = ctl.createSection(s2);
    QVERIFY2(r2.hasValue(), qPrintable(r2.message()));
    const QString id2 = r2.value();
    QCOMPARE(ctl.sectionById(id2)->lineCode, QStringLiteral("B-B'"));
    QCOMPARE(ctl.sectionById(id2)->planar.startLabel, QStringLiteral("B"));
    QCOMPARE(ctl.sectionById(id2)->planar.endLabel, QStringLiteral("B'"));

    // Preserve manual facies/lithology while refreshing stats from horizons.
    SectionStratumAttribute manual;
    manual.horizonId = QStringLiteral("h-t30");
    manual.name = QStringLiteral("T30");
    manual.lithology = QStringLiteral("砂岩");
    manual.facies = QStringLiteral("辨状河");
    QVERIFY(ctl.upsertStratum(id1, manual).hasValue());

    QVector<HorizonProfileSample> samples;
    samples.append({QStringLiteral("h-t30"), QStringLiteral("T30"), QStringLiteral("#228833"),
                    {1000.0, 1020.0, qQNaN(), 1040.0}});
    samples.append({QStringLiteral("h-t32"), QStringLiteral("T32"), QStringLiteral("#4477AA"),
                    {1100.0, 1120.0}});
    QVERIFY2(ctl.refreshStrataFromHorizons(id1, samples).hasValue(), "refresh failed");
    const auto *sec1 = ctl.sectionById(id1);
    QCOMPARE(sec1->strata.size(), 2);
    QCOMPARE(sec1->strata.at(0).lithology, QStringLiteral("砂岩"));
    QCOMPARE(sec1->strata.at(0).facies, QStringLiteral("辨状河"));
    QVERIFY(std::abs(sec1->strata.at(0).avgTwtMs - 1020.0) < 1e-6);
    QVERIFY(std::abs(sec1->strata.at(0).minTwtMs - 1000.0) < 1e-6);
    QVERIFY(std::abs(sec1->strata.at(0).maxTwtMs - 1040.0) < 1e-6);
    QVERIFY(std::abs(sec1->strata.at(0).sampleCoverage - 0.75) < 1e-6);
    QVERIFY(std::abs(sec1->strata.at(0).thicknessMs - 90.0) < 1e-6);

    // Intersection query + map visibility toggle.
    QCOMPARE(ctl.intersectionsForSection(id1, true).size(), 1);
    QVERIFY(ctl.setSectionMapVisible(id2, false).hasValue());
    QCOMPARE(ctl.intersectionsForSection(id1, true).size(), 0);
    QCOMPARE(ctl.intersectionsForSection(id1, false).size(), 1);
    QVERIFY(ctl.undo().hasValue()); // undo hide
    QCOMPARE(ctl.intersectionsForSection(id1, true).size(), 1);

    // Zone CRUD + selection + undo/redo persisted to store.
    SectionZoneAnnotation z;
    z.name = QStringLiteral("河道异常带");
    z.startFrac = 0.6;
    z.endFrac = 0.2;
    const auto zr = ctl.addZone(id1, z);
    QVERIFY2(zr.hasValue(), qPrintable(zr.message()));
    const QString zId = zr.value();
    QCOMPARE(ctl.activeZoneId(), zId);
    QCOMPARE(ctl.sectionById(id1)->zones.first().startFrac, 0.2);
    QCOMPARE(ctl.sectionById(id1)->zones.first().endFrac, 0.6);

    SectionZoneAnnotation zMod = *ctl.sectionById(id1)->findZone(zId);
    zMod.note = QStringLiteral("updated");
    QVERIFY(ctl.updateZone(id1, zMod).hasValue());
    QVERIFY(ctl.undo().hasValue());
    QCOMPARE(ctl.sectionById(id1)->findZone(zId)->note, QString());
    QVERIFY(ctl.redo().hasValue());
    QCOMPARE(ctl.sectionById(id1)->findZone(zId)->note, QStringLiteral("updated"));

    QVERIFY(ctl.removeZone(id1, zId).hasValue());
    QVERIFY(ctl.sectionById(id1)->zones.isEmpty());
    QVERIFY(ctl.undo().hasValue());
    QCOMPARE(ctl.sectionById(id1)->zones.size(), 1);

    // Reload from SQLite verifies undo/redo persisted properly.
    SeismicSectionObjectController reader;
    reader.setStore(&store);
    QVERIFY(reader.loadFromStore().hasValue());
    QCOMPARE(reader.sectionById(id1)->zones.size(), 1);
    QVERIFY(!reader.canUndo());
  }

  void markerDragSyncsTracePosAndMap() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("drag.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());
    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("IL-10");
    sec.profile.traceCount = 101;
    sec.planar.crs = QStringLiteral("EPSG:32650");
    sec.planar.polyline = {{1000.0, 2000.0}, {2000.0, 2000.0}};
    sec.planar.recomputeMetrics();
    const QString secId = ctl.createSection(sec).value();

    SectionPointMarker mk;
    mk.name = QStringLiteral("P0");
    mk.traceFrac = 0.20;
    mk.twtMs = 1000.0;
    const QString mkId = ctl.addMarker(secId, mk).value();
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->tracePos, 20.0);

    SectionPointMarker moved = *ctl.sectionById(secId)->findMarker(mkId);
    moved.traceFrac = 0.80;
    moved.twtMs = 1100.0;
    moved.mapX = 1200.0;
    moved.mapY = 2000.0;
    QVERIFY(ctl.updateMarkerFromSection(secId, moved).hasValue());
    const auto *after = ctl.sectionById(secId)->findMarker(mkId);
    QVERIFY(after != nullptr);
    QCOMPARE(after->tracePos, 80.0);
    QVERIFY(std::abs(after->mapX - 1800.0) < 1e-6);
    QVERIFY(std::abs(after->mapY - 2000.0) < 1e-6);
    QVERIFY(std::abs(after->distanceM - 800.0) < 1e-6);
  }

  void updateMarkerFromMapProjectsToSection() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("map.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());
    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("IL-11");
    sec.profile.traceCount = 101;
    sec.planar.polyline = {{1000.0, 2000.0}, {2000.0, 2000.0}};
    sec.planar.recomputeMetrics();
    const QString secId = ctl.createSection(sec).value();

    SectionPointMarker mk;
    mk.name = QStringLiteral("MapP");
    mk.traceFrac = 0.10;
    mk.twtMs = 900.0;
    const QString mkId = ctl.addMarker(secId, mk).value();

    SectionPointMarker edited = *ctl.sectionById(secId)->findMarker(mkId);
    edited.mapX = 1500.0;
    edited.mapY = 2000.0;
    QVERIFY(ctl.updateMarkerFromMap(secId, edited).hasValue());
    const auto *after = ctl.sectionById(secId)->findMarker(mkId);
    QVERIFY(std::abs(after->traceFrac - 0.50) < 1e-6);
    QCOMPARE(after->tracePos, 50.0);
    QVERIFY(std::abs(after->distanceM - 500.0) < 1e-6);
  }

  void autoDomainKeepsCanvasMapButRefreshesDistance() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("auto.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());
    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("IL-12");
    sec.profile.traceCount = 101;
    sec.planar.polyline = {{1000.0, 2000.0}, {2000.0, 2000.0}};
    sec.planar.recomputeMetrics();
    const QString secId = ctl.createSection(sec).value();

    SectionPointMarker mk;
    mk.name = QStringLiteral("Canvas");
    mk.traceFrac = 0.50;
    mk.twtMs = 1000.0;
    mk.mapX = 1505.0;
    mk.mapY = 2001.0;
    const QString mkId = ctl.addMarker(secId, mk).value();
    const auto *saved = ctl.sectionById(secId)->findMarker(mkId);
    QVERIFY(std::abs(saved->mapX - 1505.0) < 1e-9);
    QVERIFY(std::abs(saved->mapY - 2001.0) < 1e-9);
    QVERIFY(std::abs(saved->distanceM - 500.0) < 1e-6);
    QCOMPARE(saved->tracePos, 50.0);
  }

  void autoRebindAndManualNotOverwritten() {
    using SequenceFramework::Framework;
    using SequenceFramework::FrameworkUnit;
    using SequenceFramework::UnitLevel;

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("strat.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());
    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("IL-S");
    sec.profile.traceCount = 101;
    sec.planar.polyline = {{0.0, 0.0}, {1000.0, 0.0}};
    sec.planar.recomputeMetrics();
    const QString secId = ctl.createSection(sec).value();

    SectionPointMarker mk;
    mk.name = QStringLiteral("S1");
    mk.traceFrac = 0.50;
    mk.twtMs = 1100.0;
    const QString mkId = ctl.addMarker(secId, mk).value();

    Framework fw;
    FrameworkUnit sq; sq.id = QStringLiteral("sfu-1"); sq.name = QStringLiteral("SQ1");
    sq.level = UnitLevel::Sequence; sq.topBoundary = QStringLiteral("T1"); sq.baseBoundary = QStringLiteral("T3");
    FrameworkUnit tst; tst.id = QStringLiteral("sfu-2"); tst.parentId = sq.id; tst.name = QStringLiteral("TST");
    tst.level = UnitLevel::SystemsTract; tst.topBoundary = QStringLiteral("T1"); tst.baseBoundary = QStringLiteral("T2");
    FrameworkUnit hst; hst.id = QStringLiteral("sfu-3"); hst.parentId = sq.id; hst.name = QStringLiteral("HST");
    hst.level = UnitLevel::SystemsTract; hst.topBoundary = QStringLiteral("T2"); hst.baseBoundary = QStringLiteral("T3");
    fw.units = {sq, tst, hst};

    MarkerStratInferInput ctx;
    ctx.framework = fw;
    ctx.mappingHorizons = QStringList{QStringLiteral("T1"), QStringLiteral("T2"), QStringLiteral("T3")};
    ctx.frameworkAssetId = QStringLiteral("fw");
    ctx.schemeId = QStringLiteral("sch");
    ctx.revision = QStringLiteral("r1");

    QVector<MarkerHorizonColumnSample> column = {
        {QStringLiteral("T1"), 1000.0},
        {QStringLiteral("T2"), 1200.0},
        {QStringLiteral("T3"), 1400.0},
    };
    QVERIFY(ctl.rebindMarkerStratigraphy(secId, mkId, column, ctx).hasValue());
    const auto *bound = ctl.sectionById(secId)->findMarker(mkId);
    QCOMPARE(bound->strat.mode, StratBindingMode::Auto);
    QCOMPARE(bound->strat.unitId, QStringLiteral("sfu-2"));
    QVERIFY(!bound->strat.stale);

    SectionPointMarker moved = *bound;
    moved.traceFrac = 0.60;
    moved.twtMs = 1300.0;
    QVERIFY(ctl.updateMarkerFromSection(secId, moved).hasValue());
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.stale, true);

    QVector<HorizonProfileSample> profiles;
    HorizonProfileSample t1; t1.name = QStringLiteral("T1"); t1.twtMsSamples = QVector<double>(101, 1000.0);
    HorizonProfileSample t2; t2.name = QStringLiteral("T2"); t2.twtMsSamples = QVector<double>(101, 1200.0);
    HorizonProfileSample t3; t3.name = QStringLiteral("T3"); t3.twtMsSamples = QVector<double>(101, 1400.0);
    profiles = {t1, t2, t3};
    QVERIFY(ctl.refreshMarkersStratigraphy(secId, profiles, ctx).hasValue());
    const auto *refreshed = ctl.sectionById(secId)->findMarker(mkId);
    QCOMPARE(refreshed->strat.mode, StratBindingMode::Auto);
    QCOMPARE(refreshed->strat.unitId, QStringLiteral("sfu-3"));
    QVERIFY(!refreshed->strat.stale);

    SectionPointStratPosition manual;
    manual.unitId = QStringLiteral("sfu-2");
    manual.topHorizonName = QStringLiteral("T1");
    manual.bottomHorizonName = QStringLiteral("T2");
    QVERIFY(ctl.bindMarkerStratigraphyManual(secId, mkId, manual).hasValue());
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.mode, StratBindingMode::Manual);
    QVERIFY(ctl.refreshMarkersStratigraphy(secId, profiles, ctx).hasValue());
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.mode, StratBindingMode::Manual);
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.unitId, QStringLiteral("sfu-2"));
    // 来源刷新：手动绑定不覆盖，只标待复核。
    QVERIFY(ctl.sectionById(secId)->findMarker(mkId)->strat.stale);

    QVERIFY(ctl.undo().hasValue());  // 撤销刷新：手动绑定恢复为未待复核
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.mode, StratBindingMode::Manual);
    QVERIFY(!ctl.sectionById(secId)->findMarker(mkId)->strat.stale);
    QVERIFY(ctl.undo().hasValue());  // 撤销手动指定：恢复 Auto
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.mode, StratBindingMode::Auto);
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.unitId, QStringLiteral("sfu-3"));
  }

  void autoRecomputesAfterMoveWhenSourceKnown() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    metadata::SeismicSectionObjectStore store(tmp.filePath(QStringLiteral("strat-move.sqlite")), nullptr);
    QVERIFY(store.open().hasValue());
    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("MV");
    sec.profile.traceCount = 101;
    sec.planar.polyline = {{0.0, 0.0}, {1000.0, 0.0}};
    sec.planar.recomputeMetrics();
    const QString secId = ctl.createSection(sec).value();
    SectionPointMarker mk;
    mk.name = QStringLiteral("A");
    mk.traceFrac = 0.5;
    mk.twtMs = 1100.0;
    const QString mkId = ctl.addMarker(secId, mk).value();
    const QString mk2Id = [&] {
      SectionPointMarker m2;
      m2.name = QStringLiteral("M");
      m2.traceFrac = 0.5;
      m2.twtMs = 1100.0;
      return ctl.addMarker(secId, m2).value();
    }();

    SequenceFramework::Framework fw;
    SequenceFramework::FrameworkUnit sq; sq.id = QStringLiteral("sfu-1"); sq.name = QStringLiteral("SQ1");
    sq.level = SequenceFramework::UnitLevel::Sequence; sq.topBoundary = QStringLiteral("T1"); sq.baseBoundary = QStringLiteral("T3");
    SequenceFramework::FrameworkUnit tst; tst.id = QStringLiteral("sfu-2"); tst.parentId = sq.id; tst.name = QStringLiteral("TST");
    tst.level = SequenceFramework::UnitLevel::SystemsTract; tst.topBoundary = QStringLiteral("T1"); tst.baseBoundary = QStringLiteral("T2");
    SequenceFramework::FrameworkUnit hst; hst.id = QStringLiteral("sfu-3"); hst.parentId = sq.id; hst.name = QStringLiteral("HST");
    hst.level = SequenceFramework::UnitLevel::SystemsTract; hst.topBoundary = QStringLiteral("T2"); hst.baseBoundary = QStringLiteral("T3");
    fw.units = {sq, tst, hst};
    MarkerStratInferInput ctx;
    ctx.framework = fw;
    ctx.mappingHorizons = QStringList{QStringLiteral("T1"), QStringLiteral("T2"), QStringLiteral("T3")};

    QVector<HorizonProfileSample> profiles;
    HorizonProfileSample t1; t1.name = QStringLiteral("T1"); t1.twtMsSamples = QVector<double>(101, 1000.0);
    HorizonProfileSample t2; t2.name = QStringLiteral("T2"); t2.twtMsSamples = QVector<double>(101, 1200.0);
    HorizonProfileSample t3; t3.name = QStringLiteral("T3"); t3.twtMsSamples = QVector<double>(101, 1400.0);
    profiles = {t1, t2, t3};
    QVERIFY(ctl.refreshMarkersStratigraphy(secId, profiles, ctx).hasValue());
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.unitId, QStringLiteral("sfu-2"));
    const SectionPointStratPosition autoBefore = ctl.sectionById(secId)->findMarker(mkId)->strat;

    // Auto：移动后立即按缓存层位重算，落入 HST。
    SectionPointMarker moved = *ctl.sectionById(secId)->findMarker(mkId);
    moved.twtMs = 1300.0;
    QVERIFY(ctl.updateMarkerFromSection(secId, moved).hasValue());
    const auto *afterMove = ctl.sectionById(secId)->findMarker(mkId);
    QCOMPARE(afterMove->strat.mode, StratBindingMode::Auto);
    QCOMPARE(afterMove->strat.unitId, QStringLiteral("sfu-3"));
    QVERIFY(!afterMove->strat.stale);

    // 撤销恢复移动前的 strat。
    QVERIFY(ctl.undo().hasValue());
    const auto *undone = ctl.sectionById(secId)->findMarker(mkId);
    QCOMPARE(undone->twtMs, 1100.0);
    QVERIFY(undone->strat == autoBefore);

    // 独立标签路径（快照编辑）同样重算。
    {
      const SeismicSectionObject snap = *ctl.sectionById(secId);
      SeismicSectionObject next = snap;
      next.findMarker(mkId)->twtMs = 1300.0;
      QVERIFY(ctl.applySectionSnapshot(next, QString(), true).hasValue());
      QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.unitId, QStringLiteral("sfu-3"));
      // 撤销/重做恢复原样：不重算。
      QVERIFY(ctl.applySectionSnapshot(snap).hasValue());
      QVERIFY(ctl.sectionById(secId)->findMarker(mkId)->strat == autoBefore);
    }

    // Manual：移动只标待复核，不被覆盖。
    SectionPointStratPosition manual;
    manual.unitId = QStringLiteral("sfu-2");
    QVERIFY(ctl.bindMarkerStratigraphyManual(secId, mk2Id, manual).hasValue());
    SectionPointMarker movedManual = *ctl.sectionById(secId)->findMarker(mk2Id);
    movedManual.twtMs = 1300.0;
    QVERIFY(ctl.updateMarkerFromSection(secId, movedManual).hasValue());
    const auto *mm = ctl.sectionById(secId)->findMarker(mk2Id);
    QCOMPARE(mm->strat.mode, StratBindingMode::Manual);
    QCOMPARE(mm->strat.unitId, QStringLiteral("sfu-2"));
    QVERIFY(mm->strat.stale);

    // 层位叠加变化：Auto 重算，Manual 标待复核。
    QVERIFY(ctl.undo().hasValue()); // 回到 manual 未 stale
    QVERIFY(!ctl.sectionById(secId)->findMarker(mk2Id)->strat.stale);
    QVector<HorizonProfileSample> shifted = profiles;
    shifted[1].twtMsSamples = QVector<double>(101, 1050.0); // T2 上移，1100 落入 T2–T3
    QVERIFY(ctl.refreshMarkersStratigraphy(secId, shifted, ctx).hasValue());
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.unitId, QStringLiteral("sfu-3"));
    QVERIFY(ctl.sectionById(secId)->findMarker(mk2Id)->strat.stale);
    QCOMPARE(ctl.sectionById(secId)->findMarker(mk2Id)->strat.unitId, QStringLiteral("sfu-2"));

    // 层位曲线不可用：只标待复核，不臆造绑定。
    const QString unitBefore = ctl.sectionById(secId)->findMarker(mkId)->strat.unitId;
    QVERIFY(ctl.markMarkersStratigraphyStale(secId).hasValue());
    QCOMPARE(ctl.sectionById(secId)->findMarker(mkId)->strat.unitId, unitBefore);
    QVERIFY(ctl.sectionById(secId)->findMarker(mkId)->strat.stale);
  }

};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TstSeismicSectionObjectController)
#include "tst_seismicsectionobjectcontroller.moc"
