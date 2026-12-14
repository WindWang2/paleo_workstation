// 层：数据（测试壳位于 tests/，被测对象为 ui 装配缝 + services 任务面）
// #276 装配缝回归：连井面板井集是资产 id（ast-N，refreshCorrelationWells 从
// catalog well_log 资产灌入），编排须映射成井实体 id（well-N）再
// resolveWellLas，成果曲线按映射键并回同一行井。修前每次计算恒报
// 「井实体不存在」，整条测井计算链在生产中不可达。本套件经真实
// PaleoMainWindow + attachWorkflows + PaleoTaskService 驱动端到端形状；
// #973：批任务服务由组装根创建并注入（生产为 AppContext，这里测试自建）。
#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QScopeGuard>
#include <QStatusBar>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTextStream>

#include <functional>

#include "../src/catalog/datacatalog.h"
#include "../src/io/dataimportservice.h"
#include "../src/linkage/selectioncontext.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/petrophyscomputeservice.h"
#include "../src/services/previewdoc.h"
#include "../src/ui/correlation/curvebrowser.h"
#include "../src/ui/correlation/petrophyspanel.h"
#include "../src/ui/correlationpanel.h"
#include "../src/ui/pages/datapage.h"
#include "../src/ui/pages/validatepage.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/workflow/workflows.h"

using paleo::petrophys::PetroPhysTaskService;
using Formula = PetroPhysTaskService::Formula;

namespace {
// Vsh（GR 线性）产物的派生资产 id（按公式 + 助记符 + 井实体命名）。
const QString kDerivedAssetId = QStringLiteral("petrophys_vsh_lin_vsh_well-R1");
} // namespace

class TestPetrophysAssembly : public QObject
{
  Q_OBJECT

private:
  // 手工 LAS（DEPT + GR，tst_correlation 同格式；GR 线性上升供 VSH 断言）。
  static bool writeGrLas(const QString &path)
  {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
      return false;
    QTextStream ts(&f);
    ts << "~VERSION INFORMATION\n"
          "VERS.  2.0   : CWLS LOG ASCII STANDARD - VERSION 2.0\n"
          "WRAP.  NO    : ONE LINE PER DEPTH STEP\n"
          "~WELL INFORMATION\n"
          "STRT.M 1000.0 : START DEPTH\n"
          "STOP.M 1004.0 : STOP DEPTH\n"
          "STEP.M 1.0    : STEP\n"
          "NULL.  -999.25 : NULL VALUE\n"
          "~CURVE INFORMATION\n"
          "DEPT.M   : DEPTH\n"
          "GR.GAPI  : GAMMA RAY\n"
          "~A  DEPTH       GR\n"
          "1000 20.0\n"
          "1001 28.0\n"
          "1002 36.0\n"
          "1003 44.0\n"
          "1004 52.0\n";
    return true;
  }

  static bool waitFor(const std::function<bool()> &pred, int timeoutMs = 60000)
  {
    QElapsedTimer clock;
    clock.start();
    while (!pred())
    {
      if (clock.elapsed() > timeoutMs)
        return false;
      QTest::qWait(10);
    }
    return true;
  }

  // 一口井 + 一份 GR LAS（well_log 主链接），返回面板用的资产 id；任一步登记失败返回空串。
  static QString seedGrWell(DataCatalog *cat, const QString &directory)
  {
    const QString lasPath = QDir(directory).filePath(QStringLiteral("r1.las"));
    if (!writeGrLas(lasPath))
      return QString();
    QString err;
    CatalogEntity e;
    e.id = QStringLiteral("well-R1");
    e.entityType = QStringLiteral("well");
    e.name = QStringLiteral("R1");
    if (!cat->addEntity(e, &err))
      return QString();
    const QString assetId = cat->nextAssetId();
    if (!assetId.startsWith(QStringLiteral("ast-")))
      return QString();
    CatalogAsset a;
    a.id = assetId;
    a.type = QStringLiteral("well_log");
    a.format = QStringLiteral("las");
    a.displayName = QStringLiteral("r1.las");
    if (!cat->addAsset(a, &err))
      return QString();
    CatalogVersion v;
    v.id = cat->nextVersionId();
    v.assetId = assetId;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = false;
    v.path = QFileInfo(lasPath).absoluteFilePath();
    v.fileName = QStringLiteral("r1.las");
    if (!cat->addVersion(v, &err))
      return QString();
    EntityAssetLink l;
    l.entityType = QStringLiteral("well");
    l.entityId = e.id;
    l.assetId = assetId;
    l.role = QStringLiteral("well_log");
    l.isPrimary = true;
    if (!cat->addLink(l, &err))
      return QString();
    return assetId;
  }

  // Vsh（GR 线性，固定基线）批请求，产物落盘并登记。
  static PetroPhysTaskService::BatchRequest vshRequest()
  {
    PetroPhysTaskService::BatchRequest req;
    req.formula = Formula::VshGrLinear;
    req.params.grAutoBaseline = false;
    req.params.grMin = 20.0;
    req.params.grMax = 100.0;
    req.outputMnemonic = QStringLiteral("VSH");
    req.outputUnit = QStringLiteral("v/v");
    req.writeProduct = true;
    return req;
  }

private slots:

  // #276：面板资产 id（ast-N）→ 实体 id 映射 → resolveWellLas → 成果曲线
  // 并回同一行井（面板键 = 资产 id）。
  void petrophysComputeMergesCurvesBackToAssetRow()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    DataCatalog *cat = svc.catalog();
    QVERIFY(cat && cat->isOpen());
    const QString assetId = seedGrWell(cat, dir.path());
    QVERIFY2(!assetId.isEmpty(), "夹具：井 / LAS / 链接登记失败");

    PaleoTaskService taskSvc;
    PetroPhysTaskService petroSvc(&taskSvc, nullptr);
    PreviewDocService previewDoc(&svc); // #973 批5：测试组装点显式持有共享预览门面
    SelectionContext selection;
    PaleoMainWindow win(nullptr, nullptr, nullptr, nullptr, &selection);
    win.setSharedServices(&previewDoc, nullptr, &petroSvc, nullptr, nullptr); // 本例不用剖面两库
    win.attachWorkflows(nullptr, nullptr, nullptr, nullptr, &svc, nullptr, nullptr, nullptr,
                        nullptr, nullptr, &taskSvc);

    // 生产路径：井集由 refreshCorrelationWells 从 catalog 的 well_log 资产灌入
    //（默认不同步加载 LAS，列占位即可承载计算曲线回填）。
    win.refreshCorrelationWells();
    auto *corrPanel = win.findChild<WellCorrelationPanel *>(QStringLiteral("correlationPanel"));
    auto *petroPanel =
        win.findChild<paleo::petrophys::PetroPhysPanel *>(QStringLiteral("petrophysPanel"));
    QVERIFY(corrPanel && petroPanel);
    QCOMPARE(corrPanel->docService(), &previewDoc); // #973 批5：连井与预览共用测试组装门面
    QVERIFY2(!win.findChild<PreviewDocService *>(),
             "预览门面不得挂窗下（视图不持有业务对象）");
    QCOMPARE(corrPanel->wellCount(), 1);
    QCOMPARE(corrPanel->wellAt(0), assetId);

    emit petroPanel->computeRequested(vshRequest());

    auto *browser = corrPanel->findChild<CurveBrowser *>();
    QVERIFY(browser);
    QVERIFY2(waitFor([&] { return browser->mnemonics().contains(QStringLiteral("VSH")); }),
             "计算曲线未并入面板行（超时）");

    // 曲线并回同一行井——面板键是资产 id，不是井实体 id。
    QCOMPARE(browser->wellId(), assetId);
    const QString summary =
        petroPanel->findChild<QLabel *>(QStringLiteral("petrophysStatus"))->text();
    QVERIFY2(!summary.contains(QStringLiteral("井实体不存在")), qPrintable(summary));
    QVERIFY2(summary.contains(QStringLiteral("1/1")), qPrintable(summary));

    // 产物落盘 + catalog DERIVED 登记（资产 id 按公式+助记符+井实体命名）。
    QVERIFY(!cat->assetById(kDerivedAssetId).id.isEmpty());
    bool derived = false;
    for (const CatalogVersion &dv : cat->versionsForAsset(kDerivedAssetId))
      if (dv.stage == QStringLiteral("DERIVED") && !dv.sha256.isEmpty() &&
          !dv.parentVersionIds.isEmpty())
        derived = true;
    QVERIFY2(derived, "测井产物应登记 DERIVED 版本（父版本 = 源 RAW 版本）");
  }

  // #973 批5：预览门面未注入但给了导入服务时，窗口不得回到旧 UI 兜底构造；
  // 导入门禁用并给出装配原因，程序式 importRequested 也在状态栏明确失败。
  void missingPreviewDocLeavesImportExplicitlyDisabled()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    PaleoTaskService taskSvc;
    SelectionContext selection;
    ValidationWorkflow validationWf(nullptr, nullptr);
    PaleoMainWindow win(nullptr, nullptr, nullptr, nullptr, &selection);
    win.attachWorkflows(nullptr, nullptr, nullptr, &validationWf, &svc, nullptr, nullptr,
                        nullptr, nullptr, nullptr, &taskSvc);

    auto *dataPage = win.findChild<DataPage *>();
    auto *corrPanel = win.findChild<WellCorrelationPanel *>(QStringLiteral("correlationPanel"));
    QVERIFY(dataPage);
    QVERIFY(corrPanel);
    QVERIFY(corrPanel->docService() == nullptr);
    QVERIFY2(!win.findChild<PreviewDocService *>(),
             "未注入触发后视图仍不得自建预览门面");
    auto *importFiles = dataPage->findChild<QPushButton *>(QStringLiteral("importFiles"));
    QVERIFY(importFiles);
    QVERIFY2(!importFiles->isEnabled(), "预览门面未注入时导入口必须禁用");
    QVERIFY2(importFiles->toolTip().contains(QStringLiteral("预览数据服务未注入")),
             qPrintable(importFiles->toolTip()));
    // 编图输出也登记在同一中央工程/数据门：即使小环境没有 ToolAvailabilityService，
    // 预览门面缺席这类装配硬约束仍不得被当成「无全局门 = 放开」。
    for (const char *name : {"saveVersionButton", "exportPdfButton", "openDesignerButton"})
    {
      auto *button = win.findChild<QPushButton *>(QString::fromLatin1(name));
      QVERIFY2(button, name);
      QVERIFY2(!button->isEnabled(),
               qPrintable(QStringLiteral("%1 必须随预览门面缺席禁用").arg(QLatin1String(name))));
      QVERIFY2(button->toolTip().contains(QStringLiteral("预览数据服务未注入")),
               qPrintable(button->toolTip()));
    }

    win.statusBar()->clearMessage();
    emit dataPage->importRequested(QStringLiteral("well_log"));
    QVERIFY2(win.statusBar()->currentMessage().contains(QStringLiteral("预览数据服务未注入")),
             qPrintable(win.statusBar()->currentMessage()));

    // 古地理导入与验证页剖面定位是同一条装配缺陷的另两个程序式入口：
    // 不得因绕过普通 importRequested 分支而静默返回。
    win.statusBar()->clearMessage();
    emit dataPage->importRequested(QStringLiteral("paleomap"));
    QVERIFY2(win.statusBar()->currentMessage().contains(QStringLiteral("预览数据服务未注入")),
             qPrintable(win.statusBar()->currentMessage()));

    auto *validatePage = win.findChild<ValidatePage *>();
    QVERIFY(validatePage);
    win.statusBar()->clearMessage();
    emit validatePage->seismicSectionRequested({{QStringLiteral("inline"), 100}});
    QVERIFY2(win.statusBar()->currentMessage().contains(QStringLiteral("预览数据服务未注入")),
             qPrintable(win.statusBar()->currentMessage()));
  }

  // #973：窗口不再自建批任务服务——给了任务服务但没注入批任务服务时，测井计算
  // 面板如实禁用（修前此处会自建服务，面板静默可用）。
  void missingInjectionLeavesComputePanelDisabled()
  {
    PaleoTaskService taskSvc;
    SelectionContext selection;
    PaleoMainWindow win(nullptr, nullptr, nullptr, nullptr, &selection);
    win.attachWorkflows(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                        nullptr, nullptr, &taskSvc);
    auto *petroPanel =
        win.findChild<paleo::petrophys::PetroPhysPanel *>(QStringLiteral("petrophysPanel"));
    QVERIFY(petroPanel);
    QVERIFY2(!petroPanel->isEnabled(), "未注入批任务服务时测井计算面板必须如实禁用");
  }

  // #973：批任务服务由组装根持有、可比主窗长寿。窗口在批任务完成前销毁时，服务侧
  // 的产物登记照常完成，完成回调不得触达已销毁的窗口/面板（后半句没有 sanitizer
  // 的构建只能以不崩溃体现）。
  void windowDestroyedBeforeBatchCompletesIsNotCalledBack()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataImportService svc(nullptr, nullptr);
    svc.setProjectDir(dir.path());
    DataCatalog *cat = svc.catalog();
    QVERIFY(cat && cat->isOpen());
    QVERIFY2(!seedGrWell(cat, dir.path()).isEmpty(), "夹具：井 / LAS / 链接登记失败");

    PaleoTaskService taskSvc;
    taskSvc.workerPool()->setMaxThreadCount(1);
    // 唯一的 worker 先被闸门任务占住：批任务留在队列里，窗口销毁后才开跑。
    QSemaphore gate;
    taskSvc.start(QStringLiteral("blocker"), [&gate](PaleoTask *) {
      gate.acquire();
      return QString();
    });
    const auto openGate = qScopeGuard([&gate] { gate.release(); }); // 断言失败提前返回时也放行 worker
    PetroPhysTaskService petroSvc(&taskSvc, nullptr);
    {
      SelectionContext selection;
      PreviewDocService previewDoc(&svc); // #973 批5：测试组装点显式持有共享预览门面
      PaleoMainWindow win(nullptr, nullptr, nullptr, nullptr, &selection);
      win.setSharedServices(&previewDoc, nullptr, &petroSvc, nullptr, nullptr); // 本例不用剖面两库
      win.attachWorkflows(nullptr, nullptr, nullptr, nullptr, &svc, nullptr, nullptr, nullptr,
                          nullptr, nullptr, &taskSvc);
      win.refreshCorrelationWells();
      auto *petroPanel =
          win.findChild<paleo::petrophys::PetroPhysPanel *>(QStringLiteral("petrophysPanel"));
      QVERIFY(petroPanel && petroPanel->isEnabled());
      emit petroPanel->computeRequested(vshRequest());
    } // 窗口销毁：批任务仍在队列里
    gate.release();
    QVERIFY2(waitFor([&] { return !cat->assetById(kDerivedAssetId).id.isEmpty(); }),
             "窗口销毁后批任务的服务侧登记没有完成（超时）");
    // 登记与 onFinished 在服务同一个 finished 槽内先后执行：上面 waitFor 返回时回调
    // 已经跑过，无需再等。守卫缺失时的悬空访问只有带 sanitizer 的构建才会可靠报出。
  }
};

int main(int argc, char *argv[])
{
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  TestPetrophysAssembly tc;
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_petrophys_assembly.moc"
