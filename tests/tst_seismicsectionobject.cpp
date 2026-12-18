// 层：测试壳
#include <QtTest>

#include "domain/seismic/seismicsectionobject.h"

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
};

QTEST_MAIN(TstSeismicSectionObject)
#include "tst_seismicsectionobject.moc"
