// 层：测试壳
#include <QtTest>

#include "metadata/seismicsectionobjectstore.h"

#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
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

  void loadsLegacyV1RowAndPersistsV2Fields() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dbPath = tmp.filePath(QStringLiteral("migrate.project.sqlite"));

    metadata::SeismicSectionObjectStore store(dbPath, nullptr);
    QVERIFY2(store.open().hasValue(), "open failed");

    // Insert a hand-crafted legacy v1 JSON row directly into SQLite.
    {
      const QString conn = QStringLiteral("legacy_seed_conn");
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
      db.setDatabaseName(dbPath);
      QVERIFY(db.open());
      QSqlQuery ins(db);
      ins.prepare(QStringLiteral(
          "INSERT INTO seismic_section_objects (id, name, payload, updated_utc) VALUES (?, ?, ?, ?)"));
      ins.addBindValue(QStringLiteral("sec-v1"));
      ins.addBindValue(QStringLiteral("Legacy Line"));
      ins.addBindValue(QStringLiteral(
          R"({"id":"sec-v1","name":"Legacy Line","profile":{"kind":"arbitrary","traceCount":50},"planar":{"crs":"EPSG:32650","polyline":[{"x":0,"y":0},{"x":500,"y":0}]}})"));
      ins.addBindValue(QStringLiteral("2026-12-01T00:00:00Z"));
      QVERIFY(ins.exec());
      db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("legacy_seed_conn"));

    // Save a v2 object alongside it.
    SeismicSectionObject v2;
    v2.id = QStringLiteral("sec-v2");
    v2.name = QStringLiteral("Modern Line");
    v2.lineCode = QStringLiteral("A-A'");
    v2.profile.displayDefaults.colorMapId = QStringLiteral("seismic");
    v2.profile.displayDefaults.gain = 1.8;
    SectionZoneAnnotation z;
    z.id = QStringLiteral("z-1");
    z.name = QStringLiteral("Channel");
    z.startFrac = 0.2;
    z.endFrac = 0.6;
    v2.zones.append(z);
    QVERIFY2(store.saveSection(v2).hasValue(), "save v2 failed");

    const auto loadedRes = store.loadAll();
    QVERIFY2(loadedRes.hasValue(), qPrintable(loadedRes.message()));
    const auto &col = loadedRes.value();
    QCOMPARE(col.sections.size(), 2);

    const auto *legacy = col.findById(QStringLiteral("sec-v1"));
    QVERIFY(legacy != nullptr);
    QCOMPARE(legacy->schemaVersion, 1);
    QVERIFY(legacy->planar.visibleOnMap);
    QCOMPARE(legacy->planar.startLabel, QStringLiteral("A"));
    QVERIFY(legacy->zones.isEmpty());

    const auto *modern = col.findById(QStringLiteral("sec-v2"));
    QVERIFY(modern != nullptr);
    QCOMPARE(modern->schemaVersion, 3);  // P1：点位地层格架字段引入后 schemaVersion 升为 3
    QCOMPARE(modern->lineCode, QStringLiteral("A-A'"));
    QCOMPARE(modern->profile.displayDefaults.gain, 1.8);
    QCOMPARE(modern->zones.size(), 1);
    QCOMPARE(modern->zones.first().name, QStringLiteral("Channel"));
  }
};

QTEST_MAIN(TstSeismicSectionObjectStore)
#include "tst_seismicsectionobjectstore.moc"
