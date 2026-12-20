// 层：测试壳
// 窄依赖测试：#978 批 5 编辑版本保存/恢复组件契约。验证组件边界、
// EditSaveJournal token 两阶段恢复、重入互斥、工程重绑与未发布状态聚合；
// 宿主图层/版本登记/井属性同步全部经 hook 伪造，不启动 QGIS、不实例化地图图层。
#include "../src/workflow/mappingeditingversionservice.h"
#include "../src/catalog/datacatalog.h"
#include "../src/metadata/editsavejournal.h"

#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

#ifndef PALEO_SOURCE_DIR
#define PALEO_SOURCE_DIR "."
#endif

namespace {

QString repoFile(const char *relativePath) {
  QFile file(QString::fromUtf8(PALEO_SOURCE_DIR) + QLatin1Char('/') +
             QString::fromUtf8(relativePath));
  if (!file.open(QIODevice::ReadOnly))
    return {};
  return QString::fromUtf8(file.readAll());
}

bool openProject(QTemporaryDir &dir, DataCatalog &catalog, QString *error) {
  return catalog.open(dir.path(), error);
}

QString testDraft() { return QStringLiteral("draft.editing-service"); }

QString workingPath(const QString &projectDir, const QString &draftId) {
  return QDir(projectDir).filePath(QStringLiteral("artifacts/working/%1").arg(draftId));
}

QString journalPath(const QString &projectDir, const QString &draftId) {
  return QDir(workingPath(projectDir, draftId)).filePath(QStringLiteral("pending-save"));
}

bool makeWorkingCopy(const QString &projectDir, const QString &draftId) {
  return QDir().mkpath(workingPath(projectDir, draftId));
}

struct EditingHookState {
  QString draftId = testDraft();
  QString projectDir;
  QString horizon = QStringLiteral("D61");
  CatalogVersion version;

  bool readyResult = true;
  QString readyError = QStringLiteral("horizon not ready");
  bool registerResult = true;
  QString registerError = QStringLiteral("register failed by test");
  bool syncResult = true;
  QString syncError = QStringLiteral("sync failed by test");
  QString committedRevision = QStringLiteral("rev-1");
  bool pendingAdoption = false;
  MappingEditingVersionService::WorkingLayerState layerState;

  int readyCalls = 0;
  int registerCalls = 0;
  int syncCalls = 0;
  int committedRevisionCalls = 0;
  int pendingAdoptionCalls = 0;
  int layerStateCalls = 0;
  QString registeredToken;
  QString syncedToken;
  QString syncedVersionId;

  bool reenterOnRegister = false;
  bool nestedSaveResult = true;
  QString nestedSaveError;
  bool tamperJournalOnSync = false;
  MappingEditingVersionService *service = nullptr;
};

CatalogVersion initialVersion() {
  CatalogVersion version;
  version.id = QStringLiteral("version.saved");
  version.assetId = QStringLiteral("asset.edited");
  version.versionNumber = 7;
  version.extra.insert(QStringLiteral("edit_revision"), QStringLiteral("rev-1"));
  return version;
}

MappingEditingVersionService::Hooks basicHooks(const std::shared_ptr<EditingHookState> &state) {
  state->version = initialVersion();
  MappingEditingVersionService::Hooks hooks;
  hooks.ready = [state](const QString &horizon, QString *error) {
    ++state->readyCalls;
    if (state->readyResult && horizon == state->horizon)
      return true;
    if (error)
      *error = state->readyError;
    return false;
  };
  hooks.horizon = [state](const QString &) { return state->horizon; };
  hooks.versionForLayer = [state](const QString &) { return state->version; };
  hooks.registerVersion = [state](const QString &draftId, const QString &token,
                                  QString *error) {
    ++state->registerCalls;
    if (state->reenterOnRegister) {
      state->reenterOnRegister = false;
      QString nestedError;
      state->nestedSaveResult = state->service->saveEditingVersion(draftId, &nestedError);
      state->nestedSaveError = nestedError;
    }
    if (!state->registerResult) {
      if (error)
        *error = state->registerError;
      return false;
    }
    state->registeredToken = token;
    state->version.extra.insert(QStringLiteral("edit_save_token"), token);
    state->version.extra.insert(QStringLiteral("edit_revision"), state->committedRevision);
    return true;
  };
  hooks.syncWellAttributes = [state](const CatalogVersion &version, QString *error) {
    ++state->syncCalls;
    state->syncedVersionId = version.id;
    state->syncedToken = version.extra.value(QStringLiteral("edit_save_token")).toString();
    if (state->tamperJournalOnSync) {
      // 模拟外部干扰/崩溃窗口内 journal 被换成另一枚合法 token：合法但不再
      // 钉住本版本，最终 clear 必须失败闭合而不是误删恢复线索。
      QString replacement = state->registeredToken;
      if (!replacement.isEmpty())
        replacement[0] = replacement.at(0) == QLatin1Char('0') ? QLatin1Char('1') : QLatin1Char('0');
      QFile journal(journalPath(state->projectDir, state->draftId));
      if (journal.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        journal.write(replacement.toLatin1());
        journal.close();
      }
    }
    if (!state->syncResult) {
      if (error)
        *error = state->syncError;
      return false;
    }
    return true;
  };
  hooks.committedWorkingRevision = [state](const QString &) {
    ++state->committedRevisionCalls;
    return state->committedRevision;
  };
  hooks.hasPendingExplanationAdoption = [state](const QString &) {
    ++state->pendingAdoptionCalls;
    return state->pendingAdoption;
  };
  hooks.workingLayerState = [state](const QString &) {
    ++state->layerStateCalls;
    return state->layerState;
  };
  return hooks;
}

bool bindEditingFixture(MappingEditingVersionService *service, QTemporaryDir &dir,
                        DataCatalog &catalog,
                        const std::shared_ptr<EditingHookState> &state,
                        QString *error) {
  if (!openProject(dir, catalog, error))
    return false;
  state->projectDir = dir.path();
  state->service = service;
  service->setHooks(basicHooks(state));
  service->bind(&catalog, dir.path());
  return makeWorkingCopy(dir.path(), state->draftId);
}

} // namespace

class TestMappingEditingVersionService : public QObject {
  Q_OBJECT
private slots:
  void componentBoundaryKeepsHeavyHostsOut() {
    const QString header = repoFile("src/workflow/mappingeditingversionservice.h");
    const QString implementation = repoFile("src/workflow/mappingeditingversionservice.cpp");
    QVERIFY2(!header.isEmpty() && !implementation.isEmpty(), "component sources unreadable");
    for (const QString &text : {header, implementation}) {
      QVERIFY(!text.contains(QStringLiteral("#include \"mappingworkbench.h\"")));
      QVERIFY(!text.contains(QStringLiteral("../qgis/qgislayerservice.h")));
      QVERIFY(!text.contains(QStringLiteral("../qgis/qgisprojectservice.h")));
      QVERIFY(!text.contains(QStringLiteral("QtWidgets")));
      QVERIFY(!text.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
      QVERIFY(!text.contains(QStringLiteral("Qgis::")));
    }
    QVERIFY(implementation.contains(QStringLiteral("m_savingDrafts")));
    QVERIFY(implementation.contains(QStringLiteral("EditSaveJournal")));

    const QString adapter = repoFile("src/workflow/mappingeditsave.cpp");
    QVERIFY(adapter.contains(QStringLiteral("void MappingWorkbench::wireEditingVersionService")));
    QVERIFY(adapter.contains(QStringLiteral("hooks.workingLayerState")));
    QVERIFY(adapter.contains(QStringLiteral("m_editingVersionService->saveEditingVersion")));
    QVERIFY(!adapter.contains(QStringLiteral("#include <qgs")));
    QVERIFY(!adapter.contains(QRegularExpression(QStringLiteral("\\bQgs[A-Za-z0-9_]*"))));
    QVERIFY(!adapter.contains(QStringLiteral("Qgis::")));

    const QString wiring = repoFile("src/workflow/mappingworkbench_composeadapter.cpp");
    QVERIFY(wiring.contains(QStringLiteral("wireEditingVersionService();")));

    const QString workbenchHeader = repoFile("src/workflow/mappingworkbench.h");
    QVERIFY(workbenchHeader.contains(QStringLiteral("using EditSaveStage = MappingEditingVersionService::EditSaveStage")));
    QVERIFY(!workbenchHeader.contains(QStringLiteral("m_savingDrafts")));

    const QString adapterTu = repoFile("src/workflow/mappingevidencereview.cpp");
    QVERIFY(adapterTu.contains(QStringLiteral("MappingWorkbench::editingVersionLayerState")));
    QVERIFY(adapterTu.contains(QStringLiteral("paleo::qgis::readEditingVersionLayerState")));
    QVERIFY(!adapterTu.contains(QStringLiteral("#include <qgs")));
    const QString qgisOps = repoFile("src/qgis/mappingevidenceops.cpp");
    QVERIFY(qgisOps.contains(QStringLiteral("Observer::of(layer)")));
  }

  void unboundAndMissingHooksFailClosed() {
    MappingEditingVersionService service;
    QString error;
    QVERIFY(!service.saveEditingVersion(QStringLiteral("product.not-a-draft"), &error));
    QVERIFY(error.contains(QStringLiteral("只有人工编辑副本可以保存编辑版本")));

    error.clear();
    QVERIFY(!service.saveEditingVersion(testDraft(), &error));
    QVERIFY(error.contains(QStringLiteral("编辑版本工作流未绑定")));
    QVERIFY(service.hasUnpublishedEdits(testDraft()));
    QVERIFY(service.hasUnpublishedChanges(testDraft()));

    const auto state = std::make_shared<EditingHookState>();
    service.setHooks(basicHooks(state));
    error.clear();
    QVERIFY(!service.saveEditingVersion(testDraft(), &error));
    QVERIFY(error.contains(QStringLiteral("请先打开可写工程")));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    QVERIFY2(openProject(dir, catalog, &error), qPrintable(error));
    MappingEditingVersionService missingHooks;
    missingHooks.bind(&catalog, dir.path());
    error.clear();
    QVERIFY(!missingHooks.saveEditingVersion(testDraft(), &error));
    QVERIFY(error.contains(QStringLiteral("编辑版本工作流未绑定")));

    state->readyResult = false;
    MappingEditingVersionService readyFailure;
    readyFailure.setHooks(basicHooks(state));
    readyFailure.bind(&catalog, dir.path());
    error.clear();
    QVERIFY(!readyFailure.saveEditingVersion(testDraft(), &error));
    QCOMPARE(error, state->readyError);
    QVERIFY(!QFile::exists(journalPath(dir.path(), state->draftId)));
  }

  void firstSaveReservesRegistersSyncsAndClearsJournal() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));

    QString rollbackToken;
    QVERIFY(service.reserveEditSave(state->draftId, &rollbackToken));
    QVERIFY(!rollbackToken.isEmpty());
    QVERIFY(QFile::exists(journalPath(dir.path(), state->draftId)));
    service.discardEditSaveReservation(state->draftId, rollbackToken);
    QVERIFY(!QFile::exists(journalPath(dir.path(), state->draftId)));

    QString firstToken;
    QVERIFY(service.reserveEditSave(state->draftId, &firstToken));
    QVERIFY(!firstToken.isEmpty());
    QString reusedToken = QStringLiteral("not-empty");
    QVERIFY(service.reserveEditSave(state->draftId, &reusedToken));
    QVERIFY(reusedToken.isEmpty()); // 既有预约崩溃恢复语义：不换新 token。
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Registration);

    QSignalSpy displaySpy(&service, &MappingEditingVersionService::displayChanged);
    QVERIFY2(service.saveEditingVersion(state->draftId, &error), qPrintable(error));
    QCOMPARE(state->registerCalls, 1);
    QCOMPARE(state->syncCalls, 1);
    QCOMPARE(state->registeredToken, firstToken);
    QCOMPARE(state->syncedToken, firstToken);
    QCOMPARE(state->syncedVersionId, QStringLiteral("version.saved"));
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Idle);
    QVERIFY(!QFile::exists(journalPath(dir.path(), state->draftId)));
    QCOMPARE(displaySpy.size(), 1);
    QCOMPARE(displaySpy.first().first().toString(), state->draftId);
  }

  void registerFailureKeepsJournalAndRetryReusesToken() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
    state->registerResult = false;

    QSignalSpy displaySpy(&service, &MappingEditingVersionService::displayChanged);
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    QVERIFY(error.contains(QStringLiteral("成果版本未登记")));
    QVERIFY(error.contains(state->registerError));
    QCOMPARE(state->registerCalls, 1);
    QCOMPARE(state->syncCalls, 0);
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Registration);
    QVERIFY(QFile::exists(journalPath(dir.path(), state->draftId)));
    QCOMPARE(displaySpy.size(), 1);

    state->registerResult = true;
    error.clear();
    QVERIFY2(service.saveEditingVersion(state->draftId, &error), qPrintable(error));
    QCOMPARE(state->registerCalls, 2);
    QCOMPARE(state->syncCalls, 1);
    QVERIFY(!state->registeredToken.isEmpty());
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Idle);
  }

  void syncFailureResumesWellSyncWithoutReregistering() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
    state->syncResult = false;

    QSignalSpy displaySpy(&service, &MappingEditingVersionService::displayChanged);
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    QVERIFY(error.contains(QStringLiteral("井属性尚未同步")));
    QCOMPARE(state->registerCalls, 1);
    QCOMPARE(state->syncCalls, 1);
    QCOMPARE(displaySpy.size(), 1); // 部分失败仍按既有契约刷新显示。
    const QString token = state->registeredToken;
    QVERIFY(!token.isEmpty());
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::WellSync);

    state->syncResult = true;
    error.clear();
    QVERIFY2(service.saveEditingVersion(state->draftId, &error), qPrintable(error));
    QCOMPARE(state->registerCalls, 1); // token 命中已登记版本：断点续跑不重复登记。
    QCOMPARE(state->syncCalls, 2);
    QCOMPARE(state->syncedToken, token);
    QCOMPARE(state->committedRevisionCalls, 1);
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Idle);
    QCOMPARE(displaySpy.size(), 2);
  }

  void syncedResumeRejectsNewerWorkingRevisionAndRenewsJournal() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
    state->syncResult = false;
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    const QString firstToken = state->registeredToken;
    QVERIFY(!firstToken.isEmpty());

    state->syncResult = true;
    state->committedRevision = QStringLiteral("rev-2"); // 已同步版本之后工作副本又有新修订。
    error.clear();
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    QVERIFY(error.contains(QStringLiteral("工作副本还有更新的修订")));
    QCOMPARE(state->syncCalls, 2);
    QCOMPARE(state->registerCalls, 1);

    const auto record = EditSaveJournal(dir.path(), state->draftId).read();
    QCOMPARE(record.state, EditSaveJournal::State::Ready);
    QVERIFY(!record.token.isEmpty());
    QVERIFY(record.token != firstToken); // renew：下一轮登记新修订必须换 token。
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Registration);
  }

  void syncedResumeRejectsPendingExplanationAdoption() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
    state->syncResult = false;
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    const QString firstToken = state->registeredToken;
    QVERIFY(!firstToken.isEmpty());

    state->syncResult = true;
    state->pendingAdoption = true; // 已同步版本之后仍有未采纳解释草稿。
    error.clear();
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    QVERIFY(error.contains(QStringLiteral("工作副本还有更新的修订")));
    QCOMPARE(state->syncCalls, 2);
    QCOMPARE(state->registerCalls, 1);
    QCOMPARE(state->pendingAdoptionCalls, 1);
    const auto record = EditSaveJournal(dir.path(), state->draftId).read();
    QCOMPARE(record.state, EditSaveJournal::State::Ready);
    QVERIFY(!record.token.isEmpty());
    QVERIFY(record.token != firstToken);
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Registration);
  }

  void corruptReadonlyAndReentrantSaveFailClosed() {
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog catalog;
      MappingEditingVersionService service;
      const auto state = std::make_shared<EditingHookState>();
      QString error;
      QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
      QVERIFY(!service.saveEditingVersion(QStringLiteral("draft.bad/path"), &error));
      QVERIFY(error.contains(QStringLiteral("无法定位工作副本保存记录")));
    }
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog catalog;
      MappingEditingVersionService service;
      const auto state = std::make_shared<EditingHookState>();
      QString error;
      QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
      QFile journal(journalPath(dir.path(), state->draftId));
      QVERIFY(journal.open(QIODevice::WriteOnly | QIODevice::Truncate));
      journal.write("not-a-uuid");
      journal.close();
      QVERIFY(!service.saveEditingVersion(state->draftId, &error));
      QVERIFY(error.contains(QStringLiteral("保存记录损坏")));
    }
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog catalog;
      MappingEditingVersionService service;
      const auto state = std::make_shared<EditingHookState>();
      QString error;
      QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
      catalog.setLockedReadOnly(true);
      QVERIFY(!service.saveEditingVersion(state->draftId, &error));
      QVERIFY(error.contains(QStringLiteral("当前工程只读")));
      QVERIFY(!QFile::exists(journalPath(dir.path(), state->draftId)));
    }
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog catalog;
      MappingEditingVersionService service;
      const auto state = std::make_shared<EditingHookState>();
      QString error;
      QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
      state->reenterOnRegister = true;
      QVERIFY2(service.saveEditingVersion(state->draftId, &error), qPrintable(error));
      QVERIFY(!state->nestedSaveResult);
      QVERIFY(state->nestedSaveError.contains(QStringLiteral("正在保存该工作副本")));
      QCOMPARE(state->registerCalls, 1); // 内层在互斥处失败闭合，没有递归登记。
    }
  }

  void editableLayerBlocksSaveAndUnpublishedTruthTableIsConservative() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));

    QVERIFY(!service.hasUnpublishedEdits(state->draftId));
    QVERIFY(!service.hasUnpublishedChanges(state->draftId));

    state->layerState.editable = true;
    QVERIFY(service.hasUnpublishedEdits(state->draftId));
    QVERIFY(!service.hasUnpublishedChanges(state->draftId));
    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    QVERIFY(error.contains(QStringLiteral("请先点击“保存编辑”")));
    QVERIFY(!QFile::exists(journalPath(dir.path(), state->draftId)));

    state->layerState.editable = false;
    state->layerState.modified = true;
    QVERIFY(!service.hasUnpublishedEdits(state->draftId));
    QVERIFY(service.hasUnpublishedChanges(state->draftId));

    state->layerState.modified = false;
    state->layerState.observerUnpublished = true;
    QVERIFY(service.hasUnpublishedEdits(state->draftId));
    QVERIFY(service.hasUnpublishedChanges(state->draftId));

    state->layerState.observerUnpublished = false;
    state->pendingAdoption = true;
    QVERIFY(!service.hasUnpublishedEdits(state->draftId));
    QVERIFY(service.hasUnpublishedChanges(state->draftId));

    state->pendingAdoption = false;
    QString token;
    QVERIFY(service.reserveEditSave(state->draftId, &token));
    QVERIFY(service.hasUnpublishedEdits(state->draftId));
    QVERIFY(service.hasUnpublishedChanges(state->draftId));
  }

  void rebindUsesNewProjectDirectory() {
    QTemporaryDir first;
    QTemporaryDir second;
    QVERIFY(first.isValid() && second.isValid());
    DataCatalog firstCatalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, first, firstCatalog, state, &error), qPrintable(error));
    QString token;
    QVERIFY(service.reserveEditSave(state->draftId, &token));
    QVERIFY(QFile::exists(journalPath(first.path(), state->draftId)));

    DataCatalog secondCatalog;
    QVERIFY2(openProject(second, secondCatalog, &error), qPrintable(error));
    QVERIFY(makeWorkingCopy(second.path(), state->draftId));
    service.bind(&secondCatalog, second.path());
    state->projectDir = second.path();
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Idle);
    QString secondToken;
    QVERIFY(service.reserveEditSave(state->draftId, &secondToken));
    QVERIFY(!secondToken.isEmpty());
    QVERIFY(QFile::exists(journalPath(second.path(), state->draftId)));
    QVERIFY(QFile::exists(journalPath(first.path(), state->draftId))); // 旧 journal 不迁移、不误清。
  }

  void clearFailureLeavesVersionRegisteredButRetryable() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog catalog;
    MappingEditingVersionService service;
    const auto state = std::make_shared<EditingHookState>();
    QString error;
    QVERIFY2(bindEditingFixture(&service, dir, catalog, state, &error), qPrintable(error));
    state->tamperJournalOnSync = true;

    QVERIFY(!service.saveEditingVersion(state->draftId, &error));
    QVERIFY(error.contains(QStringLiteral("保存记录尚未清理，可重试")));
    QCOMPARE(state->registerCalls, 1);
    QCOMPARE(state->syncCalls, 1);
    QVERIFY(!state->registeredToken.isEmpty());
    const auto record = EditSaveJournal(dir.path(), state->draftId).read();
    QCOMPARE(record.state, EditSaveJournal::State::Ready);
    QVERIFY(record.token != state->registeredToken);
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Registration);

    state->tamperJournalOnSync = false;
    error.clear();
    QVERIFY2(service.saveEditingVersion(state->draftId, &error), qPrintable(error));
    QCOMPARE(state->registerCalls, 2); // journal token 已不可证明归属：保守登记新一代后再清理。
    QCOMPARE(state->syncCalls, 2);
    QCOMPARE(service.pendingEditSave(state->draftId),
             MappingEditingVersionService::EditSaveStage::Idle);
    QVERIFY(!QFile::exists(journalPath(dir.path(), state->draftId)));
  }
};

PALEO_QTEST_MAIN(TestMappingEditingVersionService)
#include "tst_mappingeditingversionservice.moc"
