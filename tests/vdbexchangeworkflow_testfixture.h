// 层：测试壳
#pragma once
#include "../src/workflow/vdbexchangeworkflow.h"
#include "../src/io/dataimportservice.h"
#include "../src/metadata/paleoprojectstore.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/projectdata.h"
#include "../src/services/vdbtransferstore.h"
#include "../src/services/vdbgateway.h"
#include "../src/workflow/folderimport.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QMetaType>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <atomic>
#include <memory>
using namespace paleo::vdb;
Q_DECLARE_METATYPE(VdbDownloadResult)
namespace {
struct ImportProject {
  QTemporaryDir directory;
  PaleoProjectStore store;
  DataImportService service{&store};
  ImportProject() {
    store.setProjectPaths(directory.filePath("project.qgz"), directory.filePath("project.gpkg"),
                          directory.filePath("metadata/project.sqlite"));
    service.setProjectDir(directory.path());
  }
};
VdbWireRecord record(std::initializer_list<QPair<QString, VdbWireValue>> fields) {
  VdbWireRecord out;
  for (const auto &field : fields) out.set(field.first, field.second);
  return out;
}
QVector<VdbWireRecord> wire(const QString &code, const QString &well) {
  if (code == "VDB_1") return {record({{"Well_Name", VdbWireValue::fromString(well)},
      {"Wellbore_Name", VdbWireValue::fromString("WB1")}, {"X", VdbWireValue::fromNumber(500000)},
      {"Y", VdbWireValue::fromNumber(4100000)}, {"KB", VdbWireValue::fromNumber(30)},
      {"Drilled_MD", VdbWireValue::fromNumber(1200)}})};
  if (code == "VDB_3") return {record({{"Well_Name", VdbWireValue::fromString(well)},
      {"Wellbore_Name", VdbWireValue::fromString("WB1")}, {"Strata_Name", VdbWireValue::fromString("S1")},
      {"MD", VdbWireValue::fromNumber(100)}, {"Bottom_MD", VdbWireValue::fromNumber(200)},
      {"TOP_TVD", VdbWireValue::fromNumber(99)}})};
  if (code == "VDB_4") return {record({{"Well_Name", VdbWireValue::fromString(well)},
      {"MD", VdbWireValue::fromNumber(0)}, {"INCL", VdbWireValue::fromNumber(5)},
      {"AZIM", VdbWireValue::fromNumber(20)}})};
  if (code == "VDB_16") return {record({{"Well_Name", VdbWireValue::fromString(well)},
      {"TWT", VdbWireValue::fromNumber(100)}, {"TVDSS", VdbWireValue::fromNumber(90)},
      {"TVD", VdbWireValue::fromNumber(95)}, {"MD", VdbWireValue::fromNumber(100)}})};
  return {};
}
VdbResource resource(const QString &id, const QString &code) {
  VdbResource out;
  out.resourceId = id; out.typeCode = code; out.typeId = "type-" + code;
  out.resourceName = code == "VDB_5" ? "A1" : id; out.bot = "wellbore";
  return out;
}
VdbDownloadRequest request() {
  return {"package-1", {}, {resource("r1", "VDB_1"), resource("r3", "VDB_3"),
      resource("r4", "VDB_4"), resource("r16", "VDB_16"), resource("r5", "VDB_5")}};
}
QByteArray las() {
  return "~Version Information\nVERS. 2.0:\nWRAP. NO:\n~Well\nWELL. A1 : WELL\n"
         "~Curve\nDEPT.M :\nGR.API :\n~A DEPT GR\n100.0 50.0\n101.0 51.0\n";
}
VdbConnectionSettings validSettings(const QString &software) {
  VdbConnectionSettings settings;
  settings.software = software; settings.softwareVersion = "1.0";
  settings.baseUrl = "http://127.0.0.1:19877/vdb"; settings.developmentHttp = true;
  return settings;
}
class FakeWorkflow : public VdbExchangeWorkflow {
public:
  FakeWorkflow(VdbEngine *engine, FolderImportWorkflow *importer, PaleoTaskService *tasks,
               VdbTransferStore *store)
      : VdbExchangeWorkflow(engine, importer, tasks, store) {
    connect(tasks, &PaleoTaskService::taskAdded, this, [this](PaleoTask *task) { activeTask = task; });
  }
  QHash<QString, QVector<VdbWireRecord>> records;
  QHash<QString, QString> pathResource;
  QString failure;
  VdbError interactiveError, requestError, statusError, downloadError, completionError, catalogError;
  int interactivePosts = 0;
  bool rejectJobs = false;
  bool cancelWithoutRun = false;
  bool rejectInteractive = false;
  bool deferInteractive = false;
  bool deferInteractiveDone = false;
  bool deferTransfer = false;
  QVector<std::function<void()>> deferredInteractiveJobs;
  QVector<VdbEngine::Done> deferredTransfers;
  std::function<void(const QString &)> onDownload;
  bool captureImport = false;
  std::function<bool()> capturedGuard;
  FolderRowResultSink capturedImportDone;
  QStringList capturedPaths; // 攥住导入时收到的文件路径（看暂存表里到底是什么）
  QMap<QString, QVariantMap> capturedMappings; // 攥住交给导入器的表映射（井头表的坐标系）
  QByteArray logBytes;       // 给测井文件换个内容（LAS 头里的井名等）；空 = 夹具默认的那份
  QSet<QString> logResources{QStringLiteral("r5")}; // 哪些资源的文件是 LAS，其余写一段占位内容
  QString lastRequestedCrs;
  QMap<QString, QString> lastRequestedCrsByType;
  QVector<VdbChoice> relatedSoftware{{"rec-1", "REC", "目标软件"}}; // 可直发的目标软件（假平台给的）
  QStringList receivers{"zhang.san", "li.si"};                      // 接收人用户名
  VdbError relatedSoftwareError, receiversError;
  QPointer<PaleoTask> activeTask;
  VdbConnectionSettings gatewaySettings() const { return gateway.settings(); }
  void setGatewaySettings(const VdbConnectionSettings &settings) { gateway.applySettings(settings); }
protected:
  qint64 postJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done) override {
    const qint64 id = ++nextJobId;
    if (lane == VdbLane::Interactive) {
      ++interactivePosts;
      if (rejectInteractive) return 0;
      if (deferInteractive) {
        VdbEngine::Done callback = done;
        std::function<void()> wrapped = [callback] { callback({}); };
        deferredInteractiveJobs.append(wrapped);
      } else {
        VdbJobContext context{[] { return false; }, [](const QString &, qint64, qint64) {}};
        const auto error = job(gateway, context);
        if (deferInteractiveDone) {
          VdbEngine::Done callback = done;
          std::function<void()> wrapped = [callback, error] { callback(error); };
          deferredInteractiveJobs.append(wrapped);
        } else if (done) done(error);
      }
      return id;
    }
    if (rejectJobs) return 0;
    if (cancelWithoutRun) {
      if (done) done({VdbErrorKind::Cancelled, QStringLiteral("cancelled before run")});
      return id;
    }
    VdbJobContext context{[this] { return activeTask && activeTask->cancelRequested(); },
                           [](const QString &, qint64, qint64) {}};
    const auto error = job(gateway, context);
    if (deferTransfer) deferredTransfers.append(done);
    else if (done) done(completionError.has() ? completionError : error);
    return id;
  }
  int transferConcurrency() const override { return 1; }
  VdbError requestDownload(VdbGateway &, const QString &, const QString &, const QStringList &ids,
                           QVector<VdbDownloadLog> *out) override {
    if (requestError.has()) return requestError;
    for (const auto &id : ids) out->append({id, "log:" + id});
    return {};
  }
  VdbError requestDownloadWithCrs(VdbGateway &gateway, const QString &bot, const QString &typeId,
                                  const QVector<VdbResource> &resources, const QString &crs,
                                  QVector<VdbDownloadLog> *out) override {
    lastRequestedCrsByType.insert(typeId, crs);
    if (!crs.isEmpty()) lastRequestedCrs = crs;
    QStringList ids;
    ids.reserve(resources.size());
    for (const auto &r : resources) ids.append(r.resourceId);
    return requestDownload(gateway, bot, typeId, ids, out);
  }
  VdbError statuses(VdbGateway &, const QStringList &logs, QVector<VdbExchangeStatus> *out) override {
    if (statusError.has()) return statusError;
    for (const auto &log : logs) {
      VdbExchangeStatus status;
      status.logId = log; status.resourceId = log.mid(4); status.typeId = "type-" + status.resourceId;
      status.fileId = "file:" + status.resourceId;
      if (status.resourceId == failure) {
        status.state = VdbExchangeState::Fail; status.errorType = "PlatformFailure";
        status.errorMessage = "platform said no";
      } else status.state = VdbExchangeState::Success;
      out->append(status);
    }
    return {};
  }
  VdbError download(VdbGateway &, const QString &fileId, const QString &destination,
                    VdbDownloadReceipt *receipt) override {
    if (downloadError.has()) return downloadError;
    const QString id = fileId.mid(5);
    QFile file(destination);
    if (!file.open(QIODevice::WriteOnly)) return {VdbErrorKind::LocalFile, file.errorString()};
    // 测井资源拿到的是 LAS（夹具默认那份，或 logBytes）；上传测试给第二口井的测井另编了号。
    const QByteArray bytes = logResources.contains(id) ? (logBytes.isEmpty() ? las() : logBytes)
                                                       : QByteArray("payload");
    if (file.write(bytes) != bytes.size()) return {VdbErrorKind::LocalFile, file.errorString()};
    receipt->bytes = bytes.size(); receipt->sha256 = "sha-" + id;
    pathResource.insert(destination, id);
    if (onDownload) onDownload(id);
    return {};
  }
  paleo::VoidResult decodeRecords(const QString &, const QString &path, QVector<VdbWireRecord> *out) override {
    *out = records.value(pathResource.value(path));
    if (!out->isEmpty()) return paleo::VoidResult::ok(paleo::Unit{});
    return paleo::VoidResult::error(QStringLiteral("vdb_unavailable"), QStringLiteral("fixture has no records"),
                                    {{QStringLiteral("operation"), QStringLiteral("decodeRecords")}});
  }
  VdbError catalogIdentity(VdbGateway &, const VdbConnectionSettings &, VdbCatalogSnapshot *snapshot) override {
    snapshot->loginName = "tester";
    return catalogError;
  }
  VdbError catalogPackages(VdbGateway &, int, int, const QString &, const QString &,
                           QVector<VdbPackage> *out, qint64 *total) override {
    out->clear();
    if (total) *total = 0;
    return {};
  }
  VdbError catalogProjects(VdbGateway &, int, int, const QString &,
                           QVector<VdbProject> *out, qint64 *total) override {
    out->clear();
    if (total) *total = 0;
    return {};
  }
  VdbError catalogWorkAreas(VdbGateway &, const QString &, QVector<VdbChoice> *out) override {
    out->clear();
    return {};
  }
  VdbError catalogDatasets(VdbGateway &, bool upload, const QString &, QVector<VdbDataset> *out) override {
    out->clear();
    VdbDataset download; download.bot = "well";
    VdbDataset uploadDataset; uploadDataset.bot = "wellbore";
    *out = upload ? QVector<VdbDataset>{uploadDataset} : QVector<VdbDataset>{download, uploadDataset};
    return {};
  }
  VdbError catalogObjects(VdbGateway &, const QString &bot, QVector<VdbChoice> *out) override {
    VdbChoice choice; choice.id = bot; choice.name = bot;
    *out = {choice};
    return {};
  }
  VdbError catalogCoordinateSystems(VdbGateway &, QVector<VdbCrs> *out) override {
    out->clear();
    return {};
  }
  // 上传页头的两份名单（PR-D Task 4）：可直发的目标软件、接收人用户名。
  VdbError catalogRelatedSoftware(VdbGateway &, QVector<VdbChoice> *out) override {
    *out = relatedSoftware;
    return relatedSoftwareError;
  }
  VdbError catalogReceivers(VdbGateway &, QStringList *out) override {
    *out = receivers;
    return receiversError;
  }
  VdbError catalogDeptTree(VdbGateway &, QVector<VdbDeptNode> *out) override {
    out->clear();
    return receiversError;
  }
  void importFiles(PaleoTask *task, const QStringList &paths, const QMap<QString, QString> &overrides,
                   const QMap<QString, QVariantMap> &tableMappings, const std::function<bool()> &guard,
                   const FolderRowResultSink &done) override {
    if (captureImport) {
      capturedPaths = paths; capturedMappings = tableMappings; capturedGuard = guard; capturedImportDone = done;
      return;
    }
    VdbExchangeWorkflow::importFiles(task, paths, overrides, tableMappings, guard, done);
  }
private:
  VdbGateway gateway;
  qint64 nextJobId = 1000000;
};
// Workflow 是 FakeWorkflow 或它的子类（上传用例在上传测试文件里派生一个带假平台的）。
template <class Workflow = FakeWorkflow>
struct BasicHarness {
  ImportProject project;
  PaleoTaskService tasks;
  VdbEngine engine;
  VdbTransferStore store;
  ProjectDataFacade facade;
  FolderImportWorkflow importer;
  Workflow workflow;
  BasicHarness() : importer(&project.service, &tasks), workflow(&engine, &importer, &tasks, &store) {
    facade.setCatalog(project.service.catalog(), project.directory.path());
    workflow.setProject(&facade, project.service.catalog());
    store.open(project.service.catalog());
  }
};
using Harness = BasicHarness<FakeWorkflow>;
QVector<VdbDownloadResult> run(FakeWorkflow &workflow, const VdbDownloadRequest &request) {
  QSignalSpy finished(&workflow, &VdbExchangeWorkflow::downloadFinished);
  workflow.downloadAndImport(request);
  if (!finished.wait(30000)) return {};
  return qvariant_cast<QVector<VdbDownloadResult>>(finished.first().at(1));
}
} // namespace
