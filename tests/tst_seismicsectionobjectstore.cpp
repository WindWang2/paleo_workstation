// 层：测试壳
#include <QtTest>

#include "metadata/seismicsectionobjectstore.h"

#include <QDir>
#include <QTemporaryDir>

using namespace paleo::seismicobj;

class TstSeismicSectionObjectStore : public QObject {
  Q_OBJECT
private slots:
  void roundTripCrudAndPersistence() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("test.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    const auto opened = store.open();
    QVERIFY2(opened.hasValue(), qPrintable(opened.message()));

    SeismicSectionObject sec1;
    sec1.id = QStringLiteral("sec-a");
    sec1.name = QStringLiteral("Inline 120");
    sec1.profile.kind = SectionKind::Inline;
    sec1.profile.lineIndex = 120;
    sec1.planar.polyline = {{100.0, 200.0}, {1100.0, 200.0}};
    sec1.planar.recomputeMetrics();

    SectionStratumAttribute st;
    st.id = QStringLiteral("st-a");
    st.name = QStringLiteral("E1f");
    st.lithology = QStringLiteral("泥岩");
    sec1.strata.append(st);

    SectionPointMarker mk;
    mk.id = QStringLiteral("mk-a");
    mk.name = QStringLiteral("亮点 P1");
    mk.traceFrac = 0.4;
    mk.twtMs = 950.0;
    sec1.markers.append(mk);

    const auto saved1 = store.saveSection(sec1);
    QVERIFY2(saved1.hasValue(), qPrintable(saved1.message()));

    SeismicSectionObject sec2;
    sec2.id = QStringLiteral("sec-b");
    sec2.name = QStringLiteral("Xline 45");
    sec2.profile.kind = SectionKind::Crossline;
    sec2.profile.lineIndex = 45;
    sec2.planar.polyline = {{300.0, 0.0}, {300.0, 800.0}};
    sec2.planar.recomputeMetrics();
    const auto saved2 = store.saveSection(sec2);
    QVERIFY2(saved2.hasValue(), qPrintable(saved2.message()));

    metadata::SeismicSectionObjectStore reader(dbPath, nullptr);
    const auto readerOpen = reader.open();
    QVERIFY2(readerOpen.hasValue(), qPrintable(readerOpen.message()));
    const auto loadedRes = reader.loadAll();
    QVERIFY2(loadedRes.hasValue(), qPrintable(loadedRes.message()));
    const auto &loaded = loadedRes.value();
    QCOMPARE(loaded.sections.size(), 2);
    const auto *got = loaded.findById(QStringLiteral("sec-a"));
    QVERIFY(got != nullptr);
    QCOMPARE(got->strata.size(), 1);
    QCOMPARE(got->markers.size(), 1);
    QCOMPARE(got->planar.totalLengthM, 1000.0);

    const auto removed = store.removeSection(QStringLiteral("sec-b"));
    QVERIFY2(removed.hasValue(), qPrintable(removed.message()));
    const auto loadedRes2 = reader.loadAll();
    QVERIFY2(loadedRes2.hasValue(), qPrintable(loadedRes2.message()));
    QCOMPARE(loadedRes2.value().sections.size(), 1);
    QCOMPARE(loadedRes2.value().sections.first().id, QStringLiteral("sec-a"));
  }

  void readOnlyBlocksMutations() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("ro.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    const auto opened = store.open();
    QVERIFY2(opened.hasValue(), qPrintable(opened.message()));

    store.setReadOnly(true);
    SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-ro");
    sec.name = QStringLiteral("ReadOnly");
    const auto saveRes = store.saveSection(sec);
    QVERIFY(!saveRes.hasValue());
    QCOMPARE(saveRes.code(), QStringLiteral("seismic.store.read_only"));
    QVERIFY(!saveRes.message().isEmpty());
    const auto removeRes = store.removeSection(QStringLiteral("sec-ro"));
    QVERIFY(!removeRes.hasValue());
    QCOMPARE(removeRes.code(), QStringLiteral("seismic.store.read_only"));
  }
};

QTEST_MAIN(TstSeismicSectionObjectStore)
#include "tst_seismicsectionobjectstore.moc"
