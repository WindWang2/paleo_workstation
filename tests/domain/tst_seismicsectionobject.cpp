// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include <limits>

#include "domain/seismic/seismicsectionexport.h"
#include "domain/seismic/seismicsectionintersection.h"
#include "domain/seismic/seismicsectionobject.h"
#include "domain/seismic/sectionmarkerstrat.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>

using namespace paleo::seismicobj;

class TstSeismicSectionObject : public QObject {
  Q_OBJECT
private slots:
  void planarMetricsAndProjectionRoundTrip() {
    SectionPlanarGeometry planar;
    planar.crs = QStringLiteral("EPSG:32650");
    planar.polyline = {{0.0, 0.0}, {100.0, 0.0}, {100.0, 100.0}};
    planar.recomputeMetrics();

    QVERIFY(planar.isValid());
    QCOMPARE(planar.cumulativeDistancesM.size(), 3);
    QCOMPARE(planar.totalLengthM, 200.0);
    QCOMPARE(planar.azimuthDeg, 45.0);

    double x = 0.0, y = 0.0, dist = 0.0;
    QVERIFY(planar.pointAtFraction(0.25, &x, &y, &dist));
    QCOMPARE(x, 50.0);
    QCOMPARE(y, 0.0);
    QCOMPARE(dist, 50.0);

    QVERIFY(planar.pointAtFraction(0.75, &x, &y, &dist));
    QCOMPARE(x, 100.0);
    QCOMPARE(y, 50.0);
    QCOMPARE(dist, 150.0);

    double outFrac = 0.0, outDist = 0.0, perp = 0.0;
    QPair<double, double> snapped;
    QVERIFY(planar.projectMapPoint(108.0, 60.0, &outFrac, &outDist, &perp, &snapped));
    QVERIFY(std::abs(outFrac - 0.8) < 1e-6);
    QVERIFY(std::abs(outDist - 160.0) < 1e-6);
    QVERIFY(std::abs(perp - 8.0) < 1e-6);
    QCOMPARE(snapped.first, 100.0);
    QCOMPARE(snapped.second, 60.0);
  }

  void jsonSerializationPreservesAllNestedFields() {
    SeismicSectionObject obj;
    obj.id = QStringLiteral("sec-inline-108");
    obj.name = QStringLiteral("Inline 108 构造剖面");
    obj.description = QStringLiteral("主构造测线");
    obj.tags = {QStringLiteral("key"), QStringLiteral("inline")};
    obj.createdUtc = QStringLiteral("2026-12-18T00:00:00Z");
    obj.updatedUtc = QStringLiteral("2026-12-18T00:10:00Z");

    obj.profile.kind = SectionKind::ArbitraryLine;
    obj.profile.sourceVolumePath = QStringLiteral("/data/cube.sgy");
    obj.profile.sourceAssetId = QStringLiteral("asset-seis-1");
    obj.profile.lineIndex = -1;
    obj.profile.traceCount = 512;
    obj.profile.sampleCount = 1001;
    obj.profile.startTimeMs = 100.0;
    obj.profile.sampleIntervalMs = 2.0;
    obj.profile.endTimeMs = 2100.0;
    obj.profile.verticalUnit = QStringLiteral("ms");
    obj.profile.wellIds = {QStringLiteral("W1"), QStringLiteral("W2")};
    obj.profile.gridPath = {{10, 20}, {10, 80}};

    obj.planar.crs = QStringLiteral("EPSG:32650");
    obj.planar.polyline = {{1000.0, 2000.0}, {3000.0, 2000.0}};
    obj.planar.recomputeMetrics();

    SectionStratumAttribute st;
    st.id = QStringLiteral("st-1");
    st.horizonId = QStringLiteral("hor-k1");
    st.name = QStringLiteral("K1q");
    st.topHorizonName = QStringLiteral("T_K1q");
    st.bottomHorizonName = QStringLiteral("B_K1q");
    st.lithology = QStringLiteral("砂泥岩互层");
    st.facies = QStringLiteral("三角洲前缘");
    st.avgTwtMs = 1250.0;
    st.thicknessMs = 85.0;
    st.thicknessM = 140.0;
    st.colorHex = QStringLiteral("#43A047");
    st.properties.insert(QStringLiteral("porosity"), 0.16);
    obj.strata.append(st);

    SectionPointMarker mk;
    mk.id = QStringLiteral("mk-1");
    mk.name = QStringLiteral("F1 断点");
    mk.category = QStringLiteral("断层点");
    mk.tracePos = 256.0;
    mk.traceFrac = 0.5;
    mk.distanceM = 1000.0;
    mk.twtMs = 1320.0;
    mk.depthM = 1850.0;
    mk.mapX = 2000.0;
    mk.mapY = 2000.0;
    mk.stratumName = QStringLiteral("K1q");
    mk.note = QStringLiteral("主控断层断面交点");
    mk.colorHex = QStringLiteral("#E53935");
    mk.visible = true;
    obj.markers.append(mk);

    const QByteArray json = obj.toJson();
    bool ok = false;
    const SeismicSectionObject parsed = SeismicSectionObject::fromJson(json, &ok);
    QVERIFY(ok);
    QCOMPARE(parsed.id, obj.id);
    QCOMPARE(parsed.name, obj.name);
    QCOMPARE(parsed.profile.kind, SectionKind::ArbitraryLine);
    QCOMPARE(parsed.profile.gridPath.size(), 2);
    QCOMPARE(parsed.planar.totalLengthM, 2000.0);
    QCOMPARE(parsed.strata.size(), 1);
    QCOMPARE(parsed.strata.first().properties.value(QStringLiteral("porosity")).toDouble(), 0.16);
    QCOMPARE(parsed.markers.size(), 1);
    QCOMPARE(parsed.markers.first().note, QStringLiteral("主控断层断面交点"));

    SeismicSectionCollection col;
    col.upsert(parsed);
    QVERIFY(col.findById(obj.id) != nullptr);
    QVERIFY(col.remove(obj.id));
    QVERIFY(col.findById(obj.id) == nullptr);
  }

  void v1LegacyJsonLoadsWithSafeV2Defaults() {
    const QByteArray v1Json = QByteArrayLiteral(
        R"({"id":"legacy-1","name":"旧剖面","profile":{"kind":"inline","lineIndex":55,"traceCount":120},"planar":{"crs":"EPSG:32650","polyline":[{"x":0,"y":0},{"x":1000,"y":0}]},"strata":[{"id":"st-old","name":"T30","avgTwtMs":1200}],"markers":[{"id":"mk-old","name":"旧点","traceFrac":0.5,"twtMs":1210}]})");
    bool ok = false;
    const SeismicSectionObject parsed = SeismicSectionObject::fromJson(v1Json, &ok);
    QVERIFY(ok);
    QCOMPARE(parsed.schemaVersion, 1);
    QCOMPARE(parsed.id, QStringLiteral("legacy-1"));
    QCOMPARE(parsed.lineCode, QString());
    QCOMPARE(parsed.planar.startLabel, QStringLiteral("A"));
    QCOMPARE(parsed.planar.endLabel, QStringLiteral("A'"));
    QVERIFY(parsed.planar.visibleOnMap);
    QVERIFY(parsed.planar.vertexWellIds.isEmpty());
    QCOMPARE(parsed.markers.size(), 1);
    QCOMPARE(parsed.markers.first().symbolShape, MarkerSymbolShape::Diamond);
    QVERIFY(parsed.zones.isEmpty());
    QCOMPARE(parsed.profile.displayDefaults.gain, 1.0);
  }

  void v2ZonesMarkersAndDisplayDefaultsRoundTrip() {
    SeismicSectionObject obj;
    obj.id = QStringLiteral("sec-v2");
    obj.name = QStringLiteral("HZ19 联测");
    obj.lineCode = QStringLiteral("B-B'");
    obj.planar.startLabel = QStringLiteral("B");
    obj.planar.endLabel = QStringLiteral("B'");
    obj.planar.vertexWellIds = {QStringLiteral("W1"), QStringLiteral("W2")};
    obj.planar.visibleOnMap = false;
    obj.profile.displayDefaults.colorMapId = QStringLiteral("rwb");
    obj.profile.displayDefaults.displayMode = QStringLiteral("mixed");
    obj.profile.displayDefaults.gain = 2.5;
    obj.profile.displayDefaults.viewStartFrac = 0.8;
    obj.profile.displayDefaults.viewEndFrac = 0.2;
    obj.profile.displayDefaults.viewTopTwtMs = 900.0;
    obj.profile.displayDefaults.viewBottomTwtMs = 2100.0;

    SectionPointMarker mk;
    mk.id = QStringLiteral("mk-star");
    mk.name = QStringLiteral("高点");
    mk.symbolShape = MarkerSymbolShape::Star;
    mk.wellId = QStringLiteral("W1");
    mk.evidenceId = QStringLiteral("ev-42");
    mk.updatedUtc = QStringLiteral("2026-12-19T10:00:00Z");
    obj.markers.append(mk);

    SectionZoneAnnotation z;
    z.id = QStringLiteral("zn-1");
    z.name = QStringLiteral("强振幅河道带");
    z.startFrac = 0.7;
    z.endFrac = 0.3;
    z.topTwtMs = 1500.0;
    z.bottomTwtMs = 1200.0;
    z.stratumName = QStringLiteral("T30");
    z.note = QStringLiteral("典型下切谷");
    obj.zones.append(z);

    bool ok = false;
    const SeismicSectionObject parsed = SeismicSectionObject::fromJson(obj.toJson(), &ok);
    QVERIFY(ok);
    QCOMPARE(parsed.schemaVersion, 3);
    QCOMPARE(parsed.lineCode, QStringLiteral("B-B'"));
    QCOMPARE(parsed.planar.startLabel, QStringLiteral("B"));
    QCOMPARE(parsed.planar.endLabel, QStringLiteral("B'"));
    QCOMPARE(parsed.planar.vertexWellIds, QStringList({QStringLiteral("W1"), QStringLiteral("W2")}));
    QVERIFY(!parsed.planar.visibleOnMap);
    QCOMPARE(parsed.profile.displayDefaults.viewStartFrac, 0.2);
    QCOMPARE(parsed.profile.displayDefaults.viewEndFrac, 0.8);
    QCOMPARE(parsed.markers.first().symbolShape, MarkerSymbolShape::Star);
    QCOMPARE(parsed.markers.first().wellId, QStringLiteral("W1"));
    QCOMPARE(parsed.markers.first().evidenceId, QStringLiteral("ev-42"));
    QCOMPARE(parsed.zones.size(), 1);
    QCOMPARE(parsed.zones.first().startFrac, 0.3);
    QCOMPARE(parsed.zones.first().endFrac, 0.7);
    QCOMPARE(parsed.zones.first().topTwtMs, 1200.0);
    QCOMPARE(parsed.zones.first().bottomTwtMs, 1500.0);
    QVERIFY(parsed.findZone(QStringLiteral("zn-1")) != nullptr);
  }

  void computeIntersectionsHandlesCrossingsFiltersAndTieDiffs() {
    auto makeSec = [](const QString &id, const QString &code, const QString &crs,
                      const QVector<QPair<double, double>> &pts, bool visible, double t30) {
      SeismicSectionObject s;
      s.id = id;
      s.name = id;
      s.lineCode = code;
      s.planar.crs = crs;
      s.planar.polyline = pts;
      s.planar.visibleOnMap = visible;
      s.planar.recomputeMetrics();
      SectionStratumAttribute st;
      st.id = id + QStringLiteral("-t30");
      st.horizonId = QStringLiteral("h-t30");
      st.name = QStringLiteral("T30");
      st.avgTwtMs = t30;
      s.strata.append(st);
      return s;
    };

    const auto target = makeSec(QStringLiteral("a"), QStringLiteral("A-A'"),
                                QStringLiteral("EPSG:32650"), {{0, 0}, {1000, 0}}, true, 1200.0);
    const auto crossLate = makeSec(QStringLiteral("b"), QStringLiteral("B-B'"),
                                   QStringLiteral("EPSG:32650"), {{750, -200}, {750, 200}}, true, 1212.5);
    const auto crossEarly = makeSec(QStringLiteral("c"), QStringLiteral("C-C'"),
                                    QStringLiteral("EPSG:32650"), {{250, -100}, {250, 0}}, true, 1195.0);
    const auto parallel = makeSec(QStringLiteral("p"), QStringLiteral("P-P'"),
                                  QStringLiteral("EPSG:32650"), {{0, 50}, {1000, 50}}, true, 1200.0);
    const auto wrongCrs = makeSec(QStringLiteral("crs"), QStringLiteral("D-D'"),
                                  QStringLiteral("EPSG:4326"), {{500, -100}, {500, 100}}, true, 1200.0);
    const auto hidden = makeSec(QStringLiteral("hid"), QStringLiteral("H-H'"),
                                QStringLiteral("EPSG:32650"), {{500, -100}, {500, 100}}, false, 1200.0);

    const QVector<SeismicSectionObject> all{target, crossLate, crossEarly, parallel, wrongCrs, hidden};
    const auto hits = computeSectionIntersections(target, all, true);
    QCOMPARE(hits.size(), 2);
    QCOMPARE(hits.at(0).otherSectionId, QStringLiteral("c")); // T-junction sorted first
    QVERIFY(std::abs(hits.at(0).thisFrac - 0.25) < 1e-6);
    QCOMPARE(hits.at(0).horizonDiffs.size(), 1);
    QVERIFY(std::abs(hits.at(0).horizonDiffs.first().deltaMs - (-5.0)) < 1e-6);

    QCOMPARE(hits.at(1).otherSectionId, QStringLiteral("b"));
    QVERIFY(std::abs(hits.at(1).thisFrac - 0.75) < 1e-6);
    QVERIFY(std::abs(hits.at(1).otherFrac - 0.5) < 1e-6);
    QCOMPARE(hits.at(1).otherLineCode, QStringLiteral("B-B'"));
    QVERIFY(std::abs(hits.at(1).horizonDiffs.first().deltaMs - 12.5) < 1e-6);

    const auto hitsInclHidden = computeSectionIntersections(target, all, false);
    QCOMPARE(hitsInclHidden.size(), 3);
  }

  void exportGeoJsonAndCsvRoundTrip() {
    SeismicSectionObject s;
    s.id = QStringLiteral("sec-e1");
    s.name = QStringLiteral("Export, \"Main\"");
    s.lineCode = QStringLiteral("E-01");
    s.planar.crs = QStringLiteral("EPSG:32650");
    s.planar.polyline = {{100.0, 200.0}, {1100.0, 200.0}};
    s.planar.recomputeMetrics();

    SectionStratumAttribute st;
    st.id = QStringLiteral("st-1");
    st.name = QStringLiteral("T30, Main");
    st.avgTwtMs = 1234.5;
    st.minTwtMs = 1200.0;
    st.maxTwtMs = 1260.0;
    s.strata.append(st);

    SectionPointMarker mk;
    mk.id = QStringLiteral("mk-1");
    mk.name = QStringLiteral("Bright, Spot");
    mk.category = QStringLiteral("亮点");
    mk.traceFrac = 0.5;
    mk.twtMs = 1220.0;
    mk.mapX = 600.0;
    mk.mapY = 200.0;
    mk.evidenceId = QStringLiteral("ev_seismic_abc123");
    mk.note = QStringLiteral("with \"quotes\"");
    s.markers.append(mk);

    SectionZoneAnnotation zn;
    zn.id = QStringLiteral("zn-1");
    zn.name = QStringLiteral("Channel");
    zn.startFrac = 0.2;
    zn.endFrac = 0.8;
    zn.topTwtMs = 1100.0;
    zn.bottomTwtMs = 1300.0;
    s.zones.append(zn);

    SeismicSectionCollection col;
    col.sections.append(s);

    const QByteArray geoBytes = exportCollectionToGeoJson(col);
    const QJsonDocument doc = QJsonDocument::fromJson(geoBytes);
    QVERIFY(doc.isObject());
    const QJsonArray feats = doc.object().value(QStringLiteral("features")).toArray();
    QCOMPARE(feats.size(), 3); // line + zone + marker
    bool sawLine = false, sawZone = false, sawMarker = false;
    for (const auto &fv : feats) {
      const auto props = fv.toObject().value(QStringLiteral("properties")).toObject();
      const QString ft = props.value(QStringLiteral("featureType")).toString();
      if (ft == QLatin1String("section_line")) sawLine = true;
      else if (ft == QLatin1String("section_zone")) sawZone = true;
      else if (ft == QLatin1String("section_marker")) {
        sawMarker = true;
        QCOMPARE(props.value(QStringLiteral("evidenceId")).toString(), QStringLiteral("ev_seismic_abc123"));
      }
    }
    QVERIFY(sawLine && sawZone && sawMarker);

    const QByteArray mkCsv = exportMarkersToCsv(col);
    QVERIFY(mkCsv.startsWith("\xEF\xBB\xBF"));
    QVERIFY(mkCsv.contains("\"Bright, Spot\""));
    QVERIFY(mkCsv.contains("\"with \"\"quotes\"\"\""));
    QVERIFY(mkCsv.contains("ev_seismic_abc123"));

    const QByteArray stCsv = exportStrataToCsv(col);
    QVERIFY(stCsv.startsWith("\xEF\xBB\xBF"));
    QVERIFY(stCsv.contains("\"T30, Main\""));

    const QByteArray znCsv = exportZonesToCsv(col);
    QVERIFY(znCsv.startsWith("\xEF\xBB\xBF"));
    QVERIFY(znCsv.contains("Channel"));
  }

  void depthSourceAndCreatedUtcRoundTrip() {
    SectionPointMarker m;
    m.id = QStringLiteral("m1");
    m.name = QStringLiteral("n");
    m.traceFrac = 0.3;
    m.depthM = 1200.0;
    m.depthSource = DepthSource::Manual;
    m.createdUtc = QStringLiteral("2026-12-23T01:00:00Z");
    const QJsonObject obj = m.toJsonObject();
    QCOMPARE(obj.value(QStringLiteral("depthSource")).toString(), QStringLiteral("manual"));
    QCOMPARE(obj.value(QStringLiteral("createdUtc")).toString(), m.createdUtc);
    const SectionPointMarker back = SectionPointMarker::fromJsonObject(obj);
    QCOMPARE(back.depthSource, DepthSource::Manual);
    QCOMPARE(back.createdUtc, m.createdUtc);

    QJsonObject legacy;
    legacy.insert(QStringLiteral("id"), QStringLiteral("m2"));
    legacy.insert(QStringLiteral("name"), QStringLiteral("old"));
    legacy.insert(QStringLiteral("traceFrac"), 0.1);
    const SectionPointMarker oldMk = SectionPointMarker::fromJsonObject(legacy);
    QCOMPARE(oldMk.depthSource, DepthSource::Unknown);
    QVERIFY(oldMk.createdUtc.isEmpty());
    QVERIFY(!std::isfinite(oldMk.depthM));
  }


  void stratPositionLegacyJsonIsUnbound() {
    QJsonObject legacy;
    legacy.insert(QStringLiteral("id"), QStringLiteral("m-legacy"));
    legacy.insert(QStringLiteral("name"), QStringLiteral("old"));
    legacy.insert(QStringLiteral("traceFrac"), 0.2);
    legacy.insert(QStringLiteral("stratumName"), QStringLiteral("N1y"));
    const SectionPointMarker m = SectionPointMarker::fromJsonObject(legacy);
    QCOMPARE(m.strat.mode, StratBindingMode::Unbound);
    QVERIFY(!m.strat.stale);
    QVERIFY(m.strat.unitId.isEmpty());
    QCOMPARE(m.stratumName, QStringLiteral("N1y"));
  }

  void stratPositionRoundTrip() {
    SectionPointMarker m;
    m.id = QStringLiteral("m-strat");
    m.name = QStringLiteral("亮点");
    m.traceFrac = 0.4;
    m.strat.mode = StratBindingMode::Auto;
    m.strat.frameworkAssetId = QStringLiteral("fw-1");
    m.strat.frameworkVersionId = QStringLiteral("v1");
    m.strat.unitId = QStringLiteral("sfu-2");
    m.strat.topHorizonName = QStringLiteral("T1");
    m.strat.bottomHorizonName = QStringLiteral("T2");
    m.strat.topTwtMs = 1000.0;
    m.strat.bottomTwtMs = 1200.0;
    m.strat.relativePosition = 0.25;
    m.strat.schemeId = QStringLiteral("schemeA");
    m.strat.revision = QStringLiteral("r3");
    m.strat.boundUtc = QStringLiteral("2026-12-23T02:00:00Z");
    const QJsonObject obj = m.toJsonObject();
    QVERIFY(obj.contains(QStringLiteral("strat")));
    const SectionPointMarker back = SectionPointMarker::fromJsonObject(obj);
    QCOMPARE(back.strat, m.strat);
  }

  void inferMarkerStratPositionBetweenHorizons() {
    using SequenceFramework::Framework;
    using SequenceFramework::FrameworkUnit;
    using SequenceFramework::UnitLevel;

    Framework fw;
    FrameworkUnit sq;
    sq.id = QStringLiteral("sfu-1");
    sq.name = QStringLiteral("SQ1");
    sq.level = UnitLevel::Sequence;
    sq.topBoundary = QStringLiteral("T1");
    sq.baseBoundary = QStringLiteral("T3");
    FrameworkUnit tst;
    tst.id = QStringLiteral("sfu-2");
    tst.parentId = sq.id;
    tst.name = QStringLiteral("TST");
    tst.level = UnitLevel::SystemsTract;
    tst.topBoundary = QStringLiteral("T1");
    tst.baseBoundary = QStringLiteral("T2");
    FrameworkUnit hst;
    hst.id = QStringLiteral("sfu-3");
    hst.parentId = sq.id;
    hst.name = QStringLiteral("HST");
    hst.level = UnitLevel::SystemsTract;
    hst.topBoundary = QStringLiteral("T2");
    hst.baseBoundary = QStringLiteral("T3");
    fw.units = {sq, tst, hst};

    MarkerStratInferInput in;
    in.twtMs = 1100.0;
    in.columnHorizons = {
        {QStringLiteral("T1"), 1000.0},
        {QStringLiteral("T2"), 1200.0},
        {QStringLiteral("T3"), 1400.0},
    };
    in.framework = fw;
    in.mappingHorizons = QStringList{QStringLiteral("T1"), QStringLiteral("T2"), QStringLiteral("T3")};
    in.frameworkAssetId = QStringLiteral("fw");
    in.boundUtc = QStringLiteral("now");

    const SectionPointStratPosition mid = inferMarkerStratPosition(in);
    QCOMPARE(mid.mode, StratBindingMode::Auto);
    QCOMPARE(mid.topHorizonName, QStringLiteral("T1"));
    QCOMPARE(mid.bottomHorizonName, QStringLiteral("T2"));
    QVERIFY(std::abs(mid.relativePosition - 0.5) < 1e-6);
    QCOMPARE(mid.unitId, QStringLiteral("sfu-2"));

    in.twtMs = 900.0; // above all
    const SectionPointStratPosition above = inferMarkerStratPosition(in);
    QVERIFY(above.topHorizonName.isEmpty());
    QCOMPARE(above.bottomHorizonName, QStringLiteral("T1"));
    QVERIFY(!std::isfinite(above.relativePosition));

    in.twtMs = 1500.0; // below all
    const SectionPointStratPosition below = inferMarkerStratPosition(in);
    QCOMPARE(below.topHorizonName, QStringLiteral("T3"));
    QVERIFY(below.bottomHorizonName.isEmpty());

    // missing column value for T2
    in.twtMs = 1100.0;
    in.columnHorizons = {
        {QStringLiteral("T1"), 1000.0},
        {QStringLiteral("T2"), qQNaN()},
        {QStringLiteral("T3"), 1400.0},
    };
    const SectionPointStratPosition gap = inferMarkerStratPosition(in);
    QCOMPARE(gap.topHorizonName, QStringLiteral("T1"));
    QCOMPARE(gap.bottomHorizonName, QStringLiteral("T3"));
  }


  void markerCsvAppendsStratColumns() {
    SeismicSectionObject s;
    s.id = QStringLiteral("sec-csv");
    s.name = QStringLiteral("CSV");
    SectionPointMarker mk;
    mk.id = QStringLiteral("m1");
    mk.name = QStringLiteral("A");
    mk.strat.mode = StratBindingMode::Auto;
    mk.strat.unitId = QStringLiteral("sfu-2");
    mk.strat.topHorizonName = QStringLiteral("T1");
    mk.strat.bottomHorizonName = QStringLiteral("T2");
    mk.strat.relativePosition = 0.25;
    s.markers.append(mk);
    SeismicSectionCollection col;
    col.sections.append(s);
    const QByteArray csv = exportMarkersToCsv(col);
    const QList<QByteArray> lines = csv.split('\n');
    QVERIFY(lines.size() >= 2);
    const QByteArray header = lines.first();
    QVERIFY(header.contains("note,unit_path,top_horizon,bottom_horizon,relative_position,strat_mode,strat_stale"));
    QVERIFY(header.indexOf("section_id") < header.indexOf("unit_path"));
    QVERIFY(lines.at(1).contains("sfu-2"));
    QVERIFY(lines.at(1).contains("auto"));
  }

  void computeIntersectionsRejectsMixedCrsAndNonFiniteCumulative() {
    SeismicSectionObject target;
    target.id = QStringLiteral("sec-a");
    target.name = QStringLiteral("A");
    target.planar.crs = QStringLiteral("EPSG:32650");
    target.planar.polyline = {QPointF(0.0, 50.0), QPointF(100.0, 50.0)};

    SeismicSectionObject noCrs;
    noCrs.id = QStringLiteral("sec-nocrs");
    noCrs.name = QStringLiteral("NoCrs");
    noCrs.planar.polyline = {QPointF(50.0, 0.0), QPointF(50.0, 100.0)};

    SeismicSectionObject sameCrs = noCrs;
    sameCrs.id = QStringLiteral("sec-same");
    sameCrs.planar.crs = QStringLiteral("EPSG:32650");

    // 单侧有 CRS、另一侧空 CRS 不得求交；同 CRS 正常求交
    const auto hits = computeSectionIntersections(target, {noCrs, sameCrs}, false);
    QCOMPARE(hits.size(), 1);
    QCOMPARE(hits.first().otherSectionId, QStringLiteral("sec-same"));

    // cumulativeDistancesM 含 NaN 时不得产生 NaN 交点或破坏排序
    target.planar.cumulativeDistancesM = {0.0, std::numeric_limits<double>::quiet_NaN()};
    QVERIFY(computeSectionIntersections(target, {sameCrs}, false).isEmpty());
  }

};

PALEO_QTEST_MAIN( TstSeismicSectionObject )
#include "tst_seismicsectionobject.moc"
