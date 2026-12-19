// 层：测试壳
// #1084 / #1085：PaleoMainWindow::attachFaciesMapping 生产入口装配井相柱，
// 同步兜底走 run()，startJob 失败解锁面板，异步收口接 jobCompleted。
#include "helpers/workflowfixture.h"

#include "../src/app/appcontext.h"
#include "../src/catalog/datacatalog.h"
#include "../src/metadata/constraintstore.h"
#include "../src/io/dataimportservice.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/qgis/wellattributestore.h"
#include "../src/services/jobrunner.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/toolavailability.h"
#include "../src/linkage/selectioncontext.h"
#include "../src/workflow/faciesmappinginputs.h"
#include "../src/ui/faciesmapping/faciesmappingpanel.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/workflow/faciesmappingworkflow.h"
#include "../src/workflow/workflows.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QToolButton>
#include <QtTest>

#include <memory>

using paleo::tests::initFixture;
using paleo::tests::WorkflowFixture;

namespace
{

CatalogEntity wellEntity(const QString &id, double x, double y)
{
  CatalogEntity well;
  well.id = id;
  well.name = id;
  well.entityType = QStringLiteral("well");
  well.hasSurface = true;
  well.surfaceX = x;
  well.surfaceY = y;
  well.coordinateStatus = QStringLiteral("untransformed");
  return well;
}

QVariantMap formationRow(const QString &wellId, const QString &horizon, int code, double xUnused = 0)
{
  Q_UNUSED(xUnused);
  return QVariantMap{{QStringLiteral("well_id"), wellId},
                     {QStringLiteral("formation"), horizon},
                     {QStringLiteral("top_md"), 1000.0},
                     {QStringLiteral("base_md"), 1100.0},
                     {QStringLiteral("facies_code"), code},
                     {QStringLiteral("coverage"), 1.0}};
}

bool seedWellsAndFormations(DataCatalog *catalog, const QString &dir, QgisLayerService *layers,
                            QString *error)
{
  if (!catalog->addEntity(wellEntity(QStringLiteral("W1"), 2, 5), error) ||
      !catalog->addEntity(wellEntity(QStringLiteral("W2"), 8, 5), error))
    return false;
  return WellAttributeStore::mergeFormations(
      catalog, dir, layers,
      {formationRow(QStringLiteral("W1"), QStringLiteral("T1"), 10),
       formationRow(QStringLiteral("W2"), QStringLiteral("T1"), 20)},
      error);
}

bool seedZones(ConstraintStore *store, QString *error)
{
  if (!store)
  {
    if (error)
      *error = QStringLiteral("约束库未绑定");
    return false;
  }
  if (!store->ensureSchema(error))
    return false;
  return store->append(QStringLiteral("T1"), QStringLiteral("zone_west"),
                       QStringLiteral("POLYGON((0 0,5 0,5 10,0 10,0 0))"),
                       QStringLiteral("polygon"), 10, error) &&
         store->append(QStringLiteral("T1"), QStringLiteral("zone_east"),
                       QStringLiteral("POLYGON((5 0,10 0,10 10,5 10,5 0))"),
                       QStringLiteral("polygon"), 20, error);
}

void setPanelHorizon(FaciesMappingPanel *panel, const QString &horizon)
{
  auto *edit = panel->findChild<QLineEdit *>(QStringLiteral("faciesHorizonEdit"));
  QVERIFY(edit);
  edit->setText(horizon);
}

QString panelStatus(FaciesMappingPanel *panel)
{
  auto *status = panel->findChild<QLabel *>(QStringLiteral("faciesStatus"));
  return status ? status->text() : QString();
}

void clickGenerate(FaciesMappingPanel *panel)
{
  auto *btn = panel->findChild<QToolButton *>(QStringLiteral("faciesGenerateButton"));
  QVERIFY(btn);
  btn->click();
}

} // namespace

class TestFaciesMappingAttach : public QObject
{
  Q_OBJECT
public:
  explicit TestFaciesMappingAttach(AppContext *ctx) : m_ctx(ctx) {}

private slots:
  void assembleWellColumnsFromFormations();
  void assembleWellColumnsReportsMissing();
  void generateWithoutWellColumnsShowsPrecondition();
  void syncFallbackProducesDraftAndQa();
  void startJobFailureUnlocksPanel();
  void asyncFinishHooksJobCompletedOnOwnerThread();

private:
  AppContext *m_ctx = nullptr;

  struct ProjectGuard
  {
    AppContext *ctx = nullptr;
    QTemporaryDir dir;
    ~ProjectGuard()
    {
      if (ctx)
        ctx->closeProject();
    }
  };

  bool openTempProject(ProjectGuard *guard, QString *error)
  {
    if (!guard->dir.isValid())
    {
      if (error)
        *error = QStringLiteral("临时目录无效");
      return false;
    }
    guard->ctx = m_ctx;
    if (!m_ctx->projectSvc()->createProject(
            guard->dir.filePath(QStringLiteral("facies.qgz"))))
    {
      if (error)
        *error = QStringLiteral("createProject 失败");
      return false;
    }
    QApplication::processEvents();
    return true;
  }

  QString projectDir() const
  {
    return QFileInfo(m_ctx->projectSvc()->projectPath()).absolutePath();
  }

  DataCatalog *catalog() const
  {
    return m_ctx->importSvc() ? m_ctx->importSvc()->catalog() : nullptr;
  }
};

void TestFaciesMappingAttach::assembleWellColumnsFromFormations()
{
  WorkflowFixture f;
  QVERIFY(initFixture(f));
  QString err;
  QVERIFY2(seedWellsAndFormations(&f.catalog, f.projectDir(), &f.layers, &err), qPrintable(err));

  std::vector<paleo::faciesmapping::WellFaciesColumn> columns;
  QVERIFY2(paleo::faciesmapping::assembleWellColumns(f.projectDir(), &f.layers, &f.catalog,
                                                         QStringLiteral("T1"), &columns, &err),
           qPrintable(err));
  QCOMPARE(int(columns.size()), 2);
  QCOMPARE(QString::fromStdString(columns[0].wellId), QStringLiteral("W1"));
  QCOMPARE(columns[0].x, 2.0);
  QCOMPARE(columns[0].y, 5.0);
  QCOMPARE(columns[0].top, 1000.0);
  QCOMPARE(columns[0].bottom, 1100.0);
  QCOMPARE(int(columns[0].intervals.size()), 1);
  QCOMPARE(columns[0].intervals[0].faciesCode, 10);
  QCOMPARE(QString::fromStdString(columns[1].wellId), QStringLiteral("W2"));
  QCOMPARE(columns[1].x, 8.0);
  QCOMPARE(columns[1].intervals[0].faciesCode, 20);
}

void TestFaciesMappingAttach::assembleWellColumnsReportsMissing()
{
  WorkflowFixture f;
  QVERIFY(initFixture(f));
  std::vector<paleo::faciesmapping::WellFaciesColumn> columns;
  QString err;
  QVERIFY(!paleo::faciesmapping::assembleWellColumns(f.projectDir(), &f.layers, &f.catalog,
                                                         QStringLiteral("T1"), &columns, &err));
  QVERIFY(columns.empty());
  QVERIFY(err.contains(QStringLiteral("井相柱")));
}

void TestFaciesMappingAttach::generateWithoutWellColumnsShowsPrecondition()
{
  QVERIFY2(m_ctx->ready(), "AppContext failed to bring up QGIS");
  ProjectGuard guard;
  QString err;
  QVERIFY2(openTempProject(&guard, &err), qPrintable(err));
  QVERIFY2(seedZones(m_ctx->constraintWf() ? m_ctx->constraintWf()->constraintStore() : nullptr,
                     &err),
           qPrintable(err));

  PaleoMainWindow win(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                      m_ctx->toolSvc(), m_ctx->selection());
  win.attachFaciesMapping(m_ctx->faciesMappingWf());
  auto *panel = win.findChild<FaciesMappingPanel *>();
  QVERIFY(panel);
  setPanelHorizon(panel, QStringLiteral("T1"));
  clickGenerate(panel);

  QVERIFY(!panel->isBusy());
  const QString status = panelStatus(panel);
  QVERIFY2(status.contains(QStringLiteral("井相柱")), qPrintable(status));
  QVERIFY(!status.contains(QStringLiteral("no well facies columns supplied")));
  auto *generate = panel->findChild<QToolButton *>(QStringLiteral("faciesGenerateButton"));
  QVERIFY(generate);
  QVERIFY(generate->isEnabled());
  auto *qa = panel->findChild<QTableWidget *>(QStringLiteral("faciesQaTable"));
  QVERIFY(qa);
  QCOMPARE(qa->rowCount(), 0);
}

void TestFaciesMappingAttach::syncFallbackProducesDraftAndQa()
{
  QVERIFY2(m_ctx->ready(), "AppContext failed to bring up QGIS");
  ProjectGuard guard;
  QString err;
  QVERIFY2(openTempProject(&guard, &err), qPrintable(err));
  QVERIFY2(seedWellsAndFormations(catalog(), projectDir(), m_ctx->layerSvc(), &err),
           qPrintable(err));
  QVERIFY2(seedZones(m_ctx->constraintWf() ? m_ctx->constraintWf()->constraintStore() : nullptr,
                     &err),
           qPrintable(err));

  // 不接 attachWorkflows：m_taskSvc 为空，走同步 run() 兜底（#1085）。
  PaleoMainWindow win(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                      m_ctx->toolSvc(), m_ctx->selection());
  FaciesMappingWorkflow *wf = m_ctx->faciesMappingWf();
  QVERIFY(wf);
  QSignalSpy readySpy(wf, &FaciesMappingWorkflow::draftReady);
  win.attachFaciesMapping(wf);
  auto *panel = win.findChild<FaciesMappingPanel *>();
  QVERIFY(panel);
  setPanelHorizon(panel, QStringLiteral("T1"));
  clickGenerate(panel);

  QVERIFY(!panel->isBusy());
  const QString status = panelStatus(panel);
  QVERIFY2(status.contains(QStringLiteral("完成")), qPrintable(status));
  QCOMPARE(readySpy.count(), 1);
  auto *generate = panel->findChild<QToolButton *>(QStringLiteral("faciesGenerateButton"));
  QVERIFY(generate && generate->isEnabled());
}

void TestFaciesMappingAttach::startJobFailureUnlocksPanel()
{
  QVERIFY2(m_ctx->ready(), "AppContext failed to bring up QGIS");
  ProjectGuard guard;
  QString err;
  QVERIFY2(openTempProject(&guard, &err), qPrintable(err));
  QVERIFY2(seedWellsAndFormations(catalog(), projectDir(), m_ctx->layerSvc(), &err),
           qPrintable(err));

  ConstraintStore store(guard.dir.filePath(QStringLiteral("constraints.gpkg")));
  QVERIFY2(seedZones(&store, &err), qPrintable(err));

  // 任务池在，但工作流未绑定 catalog/工程目录 → startJob 的 prepare 失败返回空。
  PaleoTaskService taskSvc(m_ctx->store());
  FaciesMappingWorkflow unbound(nullptr, QString());
  unbound.setConstraintStore(&store);

  PaleoMainWindow win(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                      m_ctx->toolSvc(), m_ctx->selection());
  win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                        m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
  win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                      m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                      m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                      m_ctx->layoutSvc(), &taskSvc);
  win.attachFaciesMapping(&unbound);

  auto *panel = win.findChild<FaciesMappingPanel *>();
  QVERIFY(panel);
  setPanelHorizon(panel, QStringLiteral("T1"));
  clickGenerate(panel);

  QVERIFY(!panel->isBusy());
  const QString status = panelStatus(panel);
  QVERIFY2(status.contains(QStringLiteral("无法启动")), qPrintable(status));
  auto *generate = panel->findChild<QToolButton *>(QStringLiteral("faciesGenerateButton"));
  QVERIFY(generate);
  QVERIFY(generate->isEnabled());
}

void TestFaciesMappingAttach::asyncFinishHooksJobCompletedOnOwnerThread()
{
  QVERIFY2(m_ctx->ready(), "AppContext failed to bring up QGIS");
  ProjectGuard guard;
  QString err;
  QVERIFY2(openTempProject(&guard, &err), qPrintable(err));
  QVERIFY2(seedWellsAndFormations(catalog(), projectDir(), m_ctx->layerSvc(), &err),
           qPrintable(err));
  QVERIFY2(seedZones(m_ctx->constraintWf() ? m_ctx->constraintWf()->constraintStore() : nullptr,
                     &err),
           qPrintable(err));

  PaleoMainWindow win(m_ctx->canvasCtl(), m_ctx->projectSvc(), m_ctx->layerSvc(),
                      m_ctx->toolSvc(), m_ctx->selection());
  win.setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(), m_ctx->petroPhysSvc(),
                        m_ctx->wellSectionStore(), m_ctx->wellSectionFaultStore());
  win.attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(), m_ctx->compositionWf(),
                      m_ctx->validationWf(), m_ctx->importSvc(), m_ctx->seismicLink(),
                      m_ctx->processingSvc(), m_ctx->store(), m_ctx->editingSvc(),
                      m_ctx->layoutSvc(), m_ctx->taskSvc());
  FaciesMappingWorkflow *wf = m_ctx->faciesMappingWf();
  QVERIFY(wf);
  win.attachFaciesMapping(wf);

  auto *panel = win.findChild<FaciesMappingPanel *>();
  QVERIFY(panel);
  setPanelHorizon(panel, QStringLiteral("T1"));
  clickGenerate(panel);

  QThread *completedThread = nullptr;
  bool committed = false;
  int completed = 0;
  QObject wait;
  const auto runners = win.findChildren<paleo::jobs::JobRunnerBase *>();
  QVERIFY(!runners.isEmpty());
  for (paleo::jobs::JobRunnerBase *runner : runners)
  {
    QObject::connect(runner, &paleo::jobs::JobRunnerBase::jobCompleted, &wait,
                     [&](quint64, bool ok) {
                       completedThread = QThread::currentThread();
                       committed = ok;
                       ++completed;
                     });
  }

  QElapsedTimer timer;
  timer.start();
  while (completed == 0 && panel->isBusy() && timer.elapsed() < 30000)
    QApplication::processEvents(QEventLoop::AllEvents, 50);
  while (completed == 0 && timer.elapsed() < 30000)
    QApplication::processEvents(QEventLoop::AllEvents, 50);

  QCOMPARE(completed, 1);
  QVERIFY(committed);
  QCOMPARE(completedThread, QCoreApplication::instance()->thread());
  QVERIFY(!panel->isBusy());
  const QString status = panelStatus(panel);
  QVERIFY2(status.contains(QStringLiteral("完成")), qPrintable(status));
}

int main(int argc, char *argv[])
{
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  AppContext ctx(QStringLiteral("/usr"));
  if (!ctx.ready())
    qFatal("AppContext failed to initialize the QGIS runtime");
  TestFaciesMappingAttach tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_faciesmapping_attach.moc"
