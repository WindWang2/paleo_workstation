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
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));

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

    QVERIFY2(store.saveSection(sec1, &err), qPrintable(err));

    SeismicSectionObject sec2;
    sec2.id = QStringLiteral("sec-b");
    sec2.name = QStringLiteral("Xline 45");
    sec2.profile.kind = SectionKind::Crossline;
    sec2.profile.lineIndex = 45;
    sec2.planar.polyline = {{300.0, 0.0}, {300.0, 800.0}};
    sec2.planar.recomputeMetrics();
    QVERIFY2(store.saveSection(sec2, &err), qPrintable(err));

    metadata::SeismicSectionObjectStore reader(dbPath, nullptr);
    QVERIFY2(reader.open(&err), qPrintable(err));
    SeismicSectionCollection loaded;
    QVERIFY2(reader.loadAll(&loaded, &err), qPrintable(err));
    QCOMPARE(loaded.sections.size(), 2);
    const auto *got = loaded.findById(QStringLiteral("sec-a"));
    QVERIFY(got != nullptr);
    QCOMPARE(got->strata.size(), 1);
    QCOMPARE(got->markers.size(), 1);
    QCOMPARE(got->planar.totalLengthM, 1000.0);

    QVERIFY2(store.removeSection(QStringLiteral("sec-b"), &err), qPrintable(err));
    loaded = {};
    QVERIFY2(reader.loadAll(&loaded, &err), qPrintable(err));
    QCOMPARE(loaded.sections.size(), 1);
    QCOMPARE(loaded.sections.first().id, QStringLiteral("sec-a"));
  }

  void readOnlyBlocksMutations() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("ro.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));

    store.setReadOnly(true);
    SeismicSectionObject sec;
    sec.id = QStringLiteral("sec-ro");
    sec.name = QStringLiteral("ReadOnly");
    QVERIFY(!store.saveSection(sec, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!store.removeSection(QStringLiteral("sec-ro"), &err));
  }
};

QTEST_MAIN(TstSeismicSectionObjectStore)
#include "tst_seismicsectionobjectstore.moc"
