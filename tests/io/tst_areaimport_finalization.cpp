#include "../support/paleo_qtest_batch.h"
#include "io/areamodel.h"
#include <paleo_data/service.h>
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cmath>

class TestAreaImportFinalization : public QObject {
  Q_OBJECT
private slots:
  void batchBuildsOneRevisionAndCancellationKeepsTheHead() {
    QTemporaryDir temp; const auto project = temp.filePath("project");
    const auto seed = temp.filePath("seed.txt");
    QFile file(seed); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("synthetic"); file.close();
    paleo::data::DataService service; std::string detail;
    QVERIFY2(service.createProject(paleo::area_model::directory(project).toStdString(), "test", detail), detail.c_str());
    paleo::data::ParsedFile parsed; parsed.kind = "synthetic"; parsed.status = "parsed";
    for (int i = 0; i < 2; ++i) {
      paleo::data::SeismicHorizon horizon; horizon.horizonName = i ? "T2" : "T1";
      horizon.coordinateSystem = "EPSG:32650"; horizon.coordinateUnit = "m";
      horizon.timeUnit = "ms"; horizon.timeType = "TWT"; horizon.timeReference = "fixture";
      horizon.points.push_back({100, 200, 500000, 4000000, 1000. + 100. * i});
      parsed.horizons.push_back(horizon);
    }
    long long sourceId = 0;
    const auto source = seed.toStdString();
    const auto sha = QCryptographicHash::hash("synthetic", QCryptographicHash::Sha256).toHex().toStdString();
    QVERIFY2(service.importPreparedFile(source, source, source, sha, parsed, sourceId, detail), detail.c_str());
    service.closeProject();
    QString error;
    for (int i = 0; i < 2; ++i) {
      const auto path = temp.filePath(QString("W%1.las").arg(i)); QFile log(path);
      QVERIFY(log.open(QIODevice::WriteOnly));
      log.write(QString("~Version\nVERS. 2.0 :\n~Well\nWELL. W%1 :\n~Curve\nDEPT.M :\nGR.API :\n~A\n1000 10\n1001 20\n").arg(i).toUtf8()); log.close();
      paleo::data::ImportReport report;
      QVERIFY2(paleo::area_model::importFileWithCrs(project, path, report, &error, {}, {}, {}, {},
          paleo::area_model::ImportFinalization::Deferred), qPrintable(error));
      QCOMPARE(report.imported, 1);
    }
    QVERIFY(service.openProject(paleo::area_model::directory(project).toStdString(), detail));
    std::vector<paleo::data::StratigraphicSchemeSummary> schemes;
    QVERIFY(service.listStratigraphicSchemes(schemes, detail)); QVERIFY(schemes.empty()); service.closeProject();
    QVERIFY2(paleo::area_model::finalizeImport(project, &error), qPrintable(error));
    QVERIFY(service.openProject(paleo::area_model::directory(project).toStdString(), detail));
    QVERIFY(service.listStratigraphicSchemes(schemes, detail)); QCOMPARE(schemes.size(), size_t(1));
    const auto id = schemes.front().id;
    std::vector<paleo::data::StratigraphicSchemeRevisionSummary> revisions;
    QVERIFY(service.listStratigraphicSchemeRevisions(id, revisions, detail)); QCOMPARE(revisions.size(), size_t(1));
    paleo::data::ModelChangeHead before; QVERIFY(service.readModelChangeHead(before, detail)); service.closeProject();
    QVERIFY(!paleo::area_model::finalizeImport(project, &error, [] { return true; }));
    QVERIFY(!error.isEmpty());
    QVERIFY(service.openProject(paleo::area_model::directory(project).toStdString(), detail));
    paleo::data::ModelChangeHead after; QVERIFY(service.readModelChangeHead(after, detail));
    QCOMPARE(after.sequence, before.sequence);
    QVERIFY(service.listStratigraphicSchemeRevisions(id, revisions, detail)); QCOMPARE(revisions.size(), size_t(1));
    service.closeProject();
    // The ordinary single-input API still completes derived work immediately.
    paleo::data::ImportReport report;
    QVERIFY2(paleo::area_model::importFileWithCrs(project, temp.filePath("W0.las"), report, &error, {}, {}, {}, {}), qPrintable(error));
    QCOMPARE(report.cached, 1);
    QVERIFY(service.openProjectReadOnly(paleo::area_model::directory(project).toStdString(), detail));
    QVERIFY(service.listStratigraphicSchemeRevisions(id, revisions, detail)); QCOMPARE(revisions.size(), size_t(2));
  }
  // 每批导入收尾都重建井震框架。此前同井同方案的生成道只增不减：每收尾一次就给每口井
  // 重复添加生成道与标志层对象，井道图上同名道叠着画。现在只物化完整层位道，且未被修改的
  // 生成道原地刷新——道与标志层对象 id 不变，方案修订照常推进。
  void laterBatchesRefreshGeneratedTracksInPlace() {
    QTemporaryDir temp; const auto project = temp.filePath("project");
    paleo::data::DataService service; std::string detail;
    QVERIFY2(service.createProject(paleo::area_model::directory(project).toStdString(), "refresh", detail), detail.c_str());
    const auto seed = temp.filePath("seed.txt"); const QByteArray bytes("refresh-fixture");
    { QFile file(seed); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(bytes); file.close(); }
    paleo::data::ParsedFile parsed; parsed.kind = "synthetic"; parsed.status = "parsed";
    for (const auto& [name, twt] : {std::pair{"TA", 1000.0}, std::pair{"TB", 1100.0}}) {
      paleo::data::SeismicHorizon horizon; horizon.horizonName = name;
      horizon.coordinateSystem = "EPSG:32650"; horizon.coordinateUnit = "m";
      horizon.timeUnit = "ms"; horizon.timeType = "TWT"; horizon.timeReference = "fixture";
      horizon.points.push_back({100, 200, 500000.0, 4000000.0, twt});
      parsed.horizons.push_back(horizon);
    }
    paleo::data::WellDataset well; well.wellInfo.wellName = "TD1"; well.wellInfo.wellheadX = 500000; well.wellInfo.wellheadY = 4000000;
    well.wellInfo.coordinateSystem = "EPSG:32650"; well.wellInfo.coordinateUnit = "m";
    well.defaultDepthInfo.depthType = "MD"; well.defaultDepthInfo.depthUnit = "m"; well.defaultDepthInfo.mdReference = "KB";
    paleo::data::TimeDepthTable td; td.relationName = "td"; td.depthInfo = well.defaultDepthInfo;
    td.timeUnit = "ms"; td.timeType = "TWT"; td.timeReference = "fixture";
    td.depthTimePairs = {{0, 0}, {2000, 2000}}; // 1 m/ms → TA 1000 m、TB 1100 m
    well.timeDepthRelations.push_back(td); parsed.wells.push_back(well);
    long long sourceId = 0;
    QVERIFY2(service.importPreparedFile(seed.toStdString(), seed.toStdString(), seed.toStdString(),
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString(), parsed, sourceId, detail), detail.c_str());
    service.closeProject();
    QString error;
    std::vector<long long> trackIds, markerIds;
    for (int batch = 0; batch < 2; ++batch) {
      const auto path = temp.filePath(QString("W%1.las").arg(batch)); QFile log(path);
      QVERIFY(log.open(QIODevice::WriteOnly));
      log.write(QString("~Version\nVERS. 2.0 :\n~Well\nWELL. W%1 :\n~Curve\nDEPT.M :\nGR.API :\n~A\n1000 10\n1001 20\n").arg(batch).toUtf8()); log.close();
      paleo::data::ImportReport report;
      QVERIFY2(paleo::area_model::importFileWithCrs(project, path, report, &error, {}, {}, {}, {}), qPrintable(error));
      QCOMPARE(report.imported, 1);
      QVERIFY2(service.openProjectReadOnly(paleo::area_model::directory(project).toStdString(), detail), detail.c_str());
      std::vector<paleo::data::WellSummary> wells; QVERIFY(service.listWells(wells, detail));
      const auto td1 = std::find_if(wells.begin(), wells.end(), [](const auto& w) { return w.name == "TD1"; });
      QVERIFY(td1 != wells.end());
      std::vector<paleo::data::DataEntry> tracks, markers;
      QVERIFY(service.listData("intervals", td1->id, tracks, detail)); QVERIFY(service.listData("markers", td1->id, markers, detail));
      std::sort(tracks.begin(), tracks.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
      QCOMPARE(tracks.size(), size_t(1)); QCOMPARE(markers.size(), size_t(1));
      QCOMPARE(tracks[0].name, QStringLiteral("地震层位"));
      paleo::data::WellPlotData plot; QVERIFY(service.readWellPlotData(td1->id, {}, plot, detail));
      bool top = false, bottom = false;
      for (const auto& group : plot.markers)
        for (const auto& marker : group.value.markers) {
          top |= marker.markerName == "TA" && std::abs(marker.depthValue - 1000.0) < 1e-6;
          bottom |= marker.markerName == "TB" && std::abs(marker.depthValue - 1100.0) < 1e-6;
        }
      QVERIFY(top && bottom);
      if (batch == 0) { trackIds = {tracks[0].id}; markerIds = {markers[0].id}; }
      else {
        QCOMPARE(tracks[0].id, trackIds[0]); QCOMPARE(markers[0].id, markerIds[0]);
      }
      std::vector<paleo::data::StratigraphicSchemeRevisionSummary> revisions;
      QVERIFY(service.listStratigraphicSchemeRevisions("default", revisions, detail)); QCOMPARE(revisions.size(), size_t(batch + 1));
      service.closeProject();
    }
  }
};
PALEO_QTEST_GUILESS_MAIN( TestAreaImportFinalization )
#include "tst_areaimport_finalization.moc"
