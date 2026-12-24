// 层：测试壳
#include <QtTest/QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCoreApplication>
#include <QPointer>
#include <QTimer>

#include <paleo_data/service.h>

#include "io/areamodel.h"
#include "metadata/stratigraphywebstore.h"
#include "services/paleotaskservice.h"
#include "workflow/stratigraphywebworkflow.h"

#include <cmath>

namespace {

struct Fixture {
  QTemporaryDir directory;
  long long first = 0;
  long long second = 0;

  bool create(QString *error) {
    if (!directory.isValid()) {
      *error = directory.errorString();
      return false;
    }
    paleo::data::DataService service;
    std::string detail;
    const QString root = directory.path();
    const auto path = paleo::area_model::directory(root).toStdString();
    if (!service.createProject(path, "SYNTHETIC WEB WORKFLOW", detail)) {
      *error = QStringLiteral("createProject: ") + QString::fromStdString(detail);
      return false;
    }
    for (int index = 0; index < 2; ++index) {
      QFile file(directory.filePath(QString("SYNTH-%1.las").arg(index + 1)));
      if (!file.open(QIODevice::WriteOnly))
        return false;
      QByteArray las = "~Version\nVERS. 2.0\nWRAP. NO\n~Well\nWELL. SYNTH-" +
                       QByteArray::number(index + 1) +
                       "\nNULL. -999.25\n~Curve\nMD.m\nGR.API\nSP.mV\n~Ascii\n";
      for (int depth = 100; depth <= 240; ++depth)
        las += QByteArray::number(depth) + " " +
               QByteArray::number(50 + 20 * std::sin((depth + index * 3) * .3)) + " " +
               QByteArray::number(-20 + 10 * std::cos(depth * .2)) + "\n";
      file.write(las);
      file.close();
      paleo::data::ImportReport report;
      if (!service.importFile(file.fileName().toStdString(), {}, report, detail)) {
        *error = QStringLiteral("importFile: ") + QString::fromStdString(detail);
        return false;
      }
    }
    std::vector<paleo::data::WellSummary> wells;
    if (!service.listWells(wells, detail) || wells.size() != 2) {
      *error = QStringLiteral("listWells: ") + QString::fromStdString(detail);
      return false;
    }
    first = wells[0].id;
    second = wells[1].id;
    paleo::data::CorrelationInputRequest request;
    for (const auto &well : wells) {
      std::vector<paleo::data::DataEntry> curves;
      if (!service.listData("curves", well.id, curves, detail) || curves.empty()) {
        *error = QStringLiteral("listData: ") + QString::fromStdString(detail);
        return false;
      }
      paleo::data::CorrelationWellSelection selection;
      selection.wellId = well.id;
      selection.curveId = curves.front().id;
      request.wells.push_back(selection);
    }
    paleo::data::InterpretationDocument document;
    document.id = "web-workflow-test";
    document.name = "Synthetic Web workflow";
    if (!service.captureCorrelationInputs(request, document.snapshot, detail)) {
      *error = QStringLiteral("capture: ") + QString::fromStdString(detail);
      return false;
    }
    document.projectId = document.snapshot.projectId;
    for (const auto &input : document.snapshot.wells) {
      paleo::data::WellInterpretation well;
      well.wellId = input.wellId;
      well.name = input.well.wellName;
      well.input = input;
      auto add = [&](const char *name, double depth, const char *role) {
        paleo::data::InterpretationBoundary boundary;
        boundary.id = name;
        boundary.name = name;
        boundary.role = role;
        boundary.md = boundary.originalMd = depth;
        boundary.source = "manual";
        boundary.status = "confirmed";
        boundary.locked = true;
        well.boundaries.push_back(std::move(boundary));
      };
      add("T70", 110, "T70");
      add("T72", 140, "T72");
      add("T73", 170, "T73");
      add("T80", 190, "T80");
      add("internal", 125, "cycle");
      paleo::data::InterpretationCycle upper;
      upper.id = "upper";
      upper.name = "Upper";
      upper.segmentId = "E12";
      upper.level = 4;
      upper.direction = 1;
      upper.topBoundaryId = "T70";
      upper.bottomBoundaryId = "internal";
      upper.source = "manual";
      upper.status = "confirmed";
      well.cycles.push_back(upper);
      auto lower = upper;
      lower.id = "lower";
      lower.topBoundaryId = "internal";
      lower.bottomBoundaryId = "T72";
      lower.direction = -1;
      well.cycles.push_back(lower);
      document.wells.push_back(std::move(well));
    }
    paleo::data::InterpretationCommitResult saved;
    if (!service.commitInterpretation(document, {"", "initial"}, saved, detail)) {
      *error = QStringLiteral("commit: ") + QString::fromStdString(detail);
      return false;
    }
    return true;
  }
};

} // namespace

class TestStratigraphyWebWorkflow : public QObject {
  Q_OBJECT
private slots:
  void rejectsMissingTaskService();
  void rejectsEmptyProject();
  void persistsClusteringRevision();
  void persistsSequenceRevision();
  void persistsCrosswellRevision();
  void cancelsQueuedTask();
  void invalidatesPreviousProject();
  void repeatedRunsCreateDistinctRevisions();
};

void TestStratigraphyWebWorkflow::rejectsMissingTaskService() {
  StratigraphyWebWorkflow workflow(nullptr);
  workflow.setProject("project", "project.sqlite", false);
  QSignalSpy status(&workflow, &StratigraphyWebWorkflow::statusChanged);
  workflow.runClustering({1}, paleo::stratigraphy_web::ClusterMethod::Hybrid, 2, 55);
  QVERIFY(!status.isEmpty());
  QVERIFY(!workflow.isRunning());
}

void TestStratigraphyWebWorkflow::rejectsEmptyProject() {
  StratigraphyWebWorkflow workflow(nullptr);
  workflow.setProject("", "", false);
  QSignalSpy status(&workflow, &StratigraphyWebWorkflow::statusChanged);
  workflow.runCrosswell({1, 2});
  QVERIFY(!status.isEmpty());
  QVERIFY(!workflow.isRunning());
}

void TestStratigraphyWebWorkflow::persistsClusteringRevision() {
  Fixture fixture;
  QString error;
  QVERIFY2(fixture.create(&error), qPrintable(error));
  PaleoTaskService tasks;
  StratigraphyWebWorkflow workflow(&tasks);
  const QString projectPath = fixture.directory.path();
  const QString metaPath = fixture.directory.filePath("artifacts/metadata/project.sqlite");
  workflow.setProject(projectPath, metaPath, false);
  QSignalSpy results(&workflow, &StratigraphyWebWorkflow::resultReady);
  workflow.runClustering({fixture.first, fixture.second},
                         paleo::stratigraphy_web::ClusterMethod::Hybrid, 2, 55);
  QTRY_VERIFY_WITH_TIMEOUT(!workflow.isRunning(), 30000);
  QCOMPARE(results.count(), 1);
  const auto payload = results.first().first().toJsonObject();
  QVERIFY(payload.contains("distanceMatrix"));
  QVERIFY(!payload.value("revision").toString().isEmpty());
  metadata::StratigraphyWebStore store(metaPath);
  QVERIFY2(store.open(), "extension store open failed");
  const auto record = store.load(payload.value("interpretationId").toString(),
                                 payload.value("revision").toString(), &error);
  QVERIFY2(record.valid(), qPrintable(error));
  QCOMPARE(record.payload.value("kind").toString(), QStringLiteral("clustering"));
  const auto recovered = workflow.loadResult(payload.value("interpretationId").toString(),
                                             payload.value("revision").toString(), &error);
  QVERIFY2(recovered.valid(), qPrintable(error));
  QCOMPARE(recovered.payload, record.payload);
}

void TestStratigraphyWebWorkflow::persistsSequenceRevision() {
  Fixture fixture;
  QString error;
  QVERIFY2(fixture.create(&error), qPrintable(error));
  PaleoTaskService tasks;
  StratigraphyWebWorkflow workflow(&tasks);
  const QString metaPath = fixture.directory.filePath("artifacts/metadata/project.sqlite");
  workflow.setProject(fixture.directory.path(), metaPath, false);
  QSignalSpy results(&workflow, &StratigraphyWebWorkflow::resultReady);
  workflow.runSequence({fixture.first, fixture.second}, fixture.first);
  QTRY_VERIFY_WITH_TIMEOUT(!workflow.isRunning(), 30000);
  QCOMPARE(results.count(), 1);
  const auto payload = results.first().first().toJsonObject();
  QCOMPARE(payload.value("kind").toString(), QStringLiteral("sequence"));
  QVERIFY(payload.value("wells").isArray());
  QCOMPARE(payload.value("wells").toArray().size(), 1);
  const auto record = workflow.loadResult(payload.value("interpretationId").toString(),
                                          payload.value("revision").toString(), &error);
  QVERIFY2(record.valid(), qPrintable(error));
  QCOMPARE(record.payload.value("kind").toString(), QStringLiteral("sequence"));
}

void TestStratigraphyWebWorkflow::persistsCrosswellRevision() {
  Fixture fixture;
  QString error;
  QVERIFY2(fixture.create(&error), qPrintable(error));
  PaleoTaskService tasks;
  StratigraphyWebWorkflow workflow(&tasks);
  const QString metaPath = fixture.directory.filePath("artifacts/metadata/project.sqlite");
  workflow.setProject(fixture.directory.path(), metaPath, false);
  QSignalSpy results(&workflow, &StratigraphyWebWorkflow::resultReady);
  workflow.runCrosswell({fixture.first, fixture.second});
  QTRY_VERIFY_WITH_TIMEOUT(!workflow.isRunning(), 30000);
  QCOMPARE(results.count(), 1);
  const auto payload = results.first().first().toJsonObject();
  QCOMPARE(payload.value("kind").toString(), QStringLiteral("crosswell"));
  QVERIFY(payload.contains("matches"));
  QVERIFY(payload.contains("conflicts"));
  const auto record = workflow.loadResult(payload.value("interpretationId").toString(),
                                          payload.value("revision").toString(), &error);
  QVERIFY2(record.valid(), qPrintable(error));
  QCOMPARE(record.payload.value("kind").toString(), QStringLiteral("crosswell"));
}

void TestStratigraphyWebWorkflow::cancelsQueuedTask() {
  Fixture fixture;
  QString error;
  QVERIFY2(fixture.create(&error), qPrintable(error));
  PaleoTaskService tasks;
  StratigraphyWebWorkflow workflow(&tasks);
  workflow.setProject(fixture.directory.path(),
                      fixture.directory.filePath("artifacts/metadata/project.sqlite"), false);
  QSignalSpy results(&workflow, &StratigraphyWebWorkflow::resultReady);
  QSignalSpy documents(&workflow, &StratigraphyWebWorkflow::documentChanged);
  connect(&tasks, &PaleoTaskService::taskAdded, &workflow,
          [](PaleoTask *task) { task->requestCancel(); });
  workflow.runClustering({fixture.first, fixture.second},
                         paleo::stratigraphy_web::ClusterMethod::Hybrid, 2, 55);
  QTRY_VERIFY_WITH_TIMEOUT(!workflow.isRunning(), 30000);
  QCOMPARE(results.count(), 0);
  QCOMPARE(documents.count(), 0);
  QVERIFY(!tasks.tasks().isEmpty());
  QVERIFY(tasks.tasks().first()->state() == PaleoTask::State::Cancelled);
}

void TestStratigraphyWebWorkflow::invalidatesPreviousProject() {
  Fixture fixture;
  QString error;
  QVERIFY2(fixture.create(&error), qPrintable(error));
  PaleoTaskService tasks;
  StratigraphyWebWorkflow workflow(&tasks);
  workflow.setProject(fixture.directory.path(),
                      fixture.directory.filePath("artifacts/metadata/project.sqlite"), false);
  QSignalSpy results(&workflow, &StratigraphyWebWorkflow::resultReady);
  QSignalSpy documents(&workflow, &StratigraphyWebWorkflow::documentChanged);
  QPointer<PaleoTask> previousTask;
  connect(&tasks, &PaleoTaskService::taskAdded, &workflow, [&](PaleoTask *task) {
    previousTask = task;
    QTimer::singleShot(0, &workflow, [&] {
      workflow.setProject(QStringLiteral("other-project"), QStringLiteral("other.sqlite"), false);
    });
  });
  QList<qlonglong> repeated;
  for (int i = 0; i < 20; ++i)
    repeated.append(fixture.first);
  workflow.runCrosswell(repeated);
  QTRY_VERIFY_WITH_TIMEOUT(!workflow.isRunning(), 30000);
  // setProject 同步清空 d->task 使 isRunning 立即为假，但旧 worker 仍在跑；
  // 等旧任务真正进入终态并泵完事件后再断言，才能守住 generation 竞态。
  QVERIFY(previousTask);
  QTRY_VERIFY_WITH_TIMEOUT(previousTask.isNull() || previousTask->isFinished(), 30000);
  QCoreApplication::processEvents();
  QCOMPARE(results.count(), 0);
  QCOMPARE(documents.count(), 0);
}

void TestStratigraphyWebWorkflow::repeatedRunsCreateDistinctRevisions() {
  Fixture fixture;
  QString error;
  QVERIFY2(fixture.create(&error), qPrintable(error));
  PaleoTaskService tasks;
  StratigraphyWebWorkflow workflow(&tasks);
  workflow.setProject(fixture.directory.path(),
                      fixture.directory.filePath("artifacts/metadata/project.sqlite"), false);
  QSignalSpy results(&workflow, &StratigraphyWebWorkflow::resultReady);
  for (int i = 0; i < 2; ++i) {
    workflow.runClustering({fixture.first, fixture.second},
                           paleo::stratigraphy_web::ClusterMethod::Hybrid, 2, 55);
    QTRY_VERIFY_WITH_TIMEOUT(!workflow.isRunning(), 30000);
  }
  QCOMPARE(results.count(), 2);
  const auto first = results.at(0).first().toJsonObject();
  const auto second = results.at(1).first().toJsonObject();
  QVERIFY(first.value("revision").toString() != second.value("revision").toString());
  QVERIFY(workflow.loadResult(first.value("interpretationId").toString(),
                              first.value("revision").toString(), &error).valid());
  QVERIFY2(workflow.loadResult(second.value("interpretationId").toString(),
                               second.value("revision").toString(), &error).valid(),
           qPrintable(error));
}

QTEST_MAIN(TestStratigraphyWebWorkflow)
#include "tst_stratigraphy_web_workflow.moc"
