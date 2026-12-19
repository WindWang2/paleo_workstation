// 层：测试壳
#include <QtTest>

#include "metadata/seismicsectionobjectstore.h"
#include "workflow/seismicsectionobjectcontroller.h"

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
    QVERIFY2(opened, qPrintable(opened.message()));

    SeismicSectionObjectController ctl;
    ctl.setStore(&store);

    SeismicSectionObject sec;
    sec.name = QStringLiteral("任意线 AA'");
    sec.profile.kind = SectionKind::ArbitraryLine;
    sec.profile.traceCount = 101;
    sec.planar.crs = QStringLiteral("EPSG:32650");
    sec.planar.polyline = {{1000.0, 2000.0}, {2000.0, 2000.0}};
    sec.planar.recomputeMetrics();

    const auto createdSection = ctl.createSection(sec);
    QVERIFY2(createdSection, qPrintable(createdSection.message()));
    const QString secId = createdSection.value();
    QCOMPARE(ctl.activeSectionId(), secId);

    // 地层属性 CRUD
    SectionStratumAttribute st;
    st.name = QStringLiteral("N1y");
    st.topHorizonName = QStringLiteral("T1");
    st.bottomHorizonName = QStringLiteral("T2");
    st.lithology = QStringLiteral("砂岩");
    st.facies = QStringLiteral("河道砂");
    st.avgTwtMs = 1100.0;
    const auto addedStratum = ctl.upsertStratum(secId, st);
    QVERIFY2(addedStratum, qPrintable(addedStratum.message()));
    QCOMPARE(ctl.activeSection()->strata.size(), 1);

    // 点位标注：只给 traceFrac，控制器自动补齐 mapX / mapY / distanceM
    SectionPointMarker mk;
    mk.name = QStringLiteral("异常亮点 M1");
    mk.category = QStringLiteral("亮点");
    mk.traceFrac = 0.25;
    mk.twtMs = 1180.0;
    const auto addedMarker = ctl.addMarker(secId, mk);
    QVERIFY2(addedMarker, qPrintable(addedMarker.message()));
    const QString mkId = addedMarker.value();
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
    QVERIFY2(loaded, qPrintable(loaded.message()));
    QCOMPARE(ctl2.collection().sections.size(), 1);
    QCOMPARE(ctl2.collection().sections.first().strata.size(), 1);
    QCOMPARE(ctl2.collection().sections.first().markers.size(), 1);
  }
};

QTEST_MAIN(TstSeismicSectionObjectController)
#include "tst_seismicsectionobjectcontroller.moc"
