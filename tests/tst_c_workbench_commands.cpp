// 层：测试壳
// C｜工作台命令资格、页面反馈与绑定生命周期（codex/paleo-c-workbench-commands-20261120）。
// 覆盖：
//   - C-W1 单份动作目录：表完整性、knownActions 派生一致性、与页内动作不相交、
//     每条动作被其声明族受理（运行可证伪：空工程上逐条分派，断言不落
//     「未被其声明处理族受理」兜底——import 的文件对话框由定时器关闭）。
//   - C-W2 统一准入：只读工程拒绝全部 Mutating、放行全部 Read；工程切换中
//     一律拒绝；必需依赖缺失给具体原因（无 bad_function_call、不静默成功）。
//   - C-W4 跨模态生命周期：删除确认框接受/拒绝两条路径；确认期间切只读 →
//     返回后按只读拒绝，不执行删除（真实域 oracle：图件仍在）。
//   - C-W5 当前页解析：currentWorkbenchPage 按可见页签解析，非工作台页为空。
//   - C-W6 镜像生命周期：重绑断旧源、checkable 完整复位、源销毁禁用可诊断、
//     来源缺失禁用、单次激活。
//   - C-W7 重复 attach 幂等：页/控制器数量不变。
//   - C-W3 局部撤销门：DataListPanel 只读门覆盖按钮/直调/快捷键；router
//     setWritable(false) 复用验证。
#include <QtTest>

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QDeadlineTimer>
#include <QVector>
#include <gdal.h>
#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsgui.h>
#include <qgseditorwidgetregistry.h>

#include "../src/catalog/datacatalog.h"
#include "../src/io/dataimportservice.h"
#include "../src/linkage/selectioncontext.h"
#include "../src/metadata/layermanifest.h"
#include "../src/metadata/paleoprojectstore.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprocessingservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/services/previewdoc.h"
#include "../src/ui/commandactionbinder.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/actionmirror.h"
#include "../src/ui/edittools/undogrouprouter.h"
#include "../src/ui/pages/constraintpage.h"
#include "../src/ui/pages/datalist.h"
#include "../src/ui/pages/mappingworkbenchpage.h"
#include "../src/ui/workbench/mappingworkbenchcommandcontroller.h"
#include "../src/ui/workbenchcommandregistry.h"
#include "../src/ui/workbench/workbenchactioncatalog.h"
#include "../src/ui/workbench/workbenchadmission.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/workflow/dataopscommandservice.h"
#include "../src/workflow/mappingworkbench.h"
#include "../src/workflow/workflows.h"
#include "../src/workflow/storagegovernancecontroller.h"
#include "mockremotepredictionservice.h"

using namespace paleo::workbenchcmd;
using paleo::workbench::MappingWorkbenchCommandController;

namespace
{
// 与 tst_mappingworkbench::Fixture 同型的最小生产栈（空目录/空目录表——
// 业务调用失败但不弹模态），供准入与分派覆盖矩阵使用。
struct Fixture
{
  QTemporaryDir dir;
  DataCatalog catalog;
  QgisProjectService project;
  PaleoProjectStore store;
  LayerManifest manifest{dir.filePath("project.sqlite")};
  QgisLayerService layers{&project, &manifest};
  QgisProcessingService processing{&store};
  ConstraintWorkflow constraints{&processing, &layers};
  MappingWorkbench work{&layers, &processing, &project, &constraints};
  MockRemotePredictionService prediction;
  bool init()
  {
    work.setPredictionService(&prediction);
    if (!catalog.open(dir.path()) ||
        !project.createProject(dir.filePath("project.qgz")) || !manifest.open())
      return false;
    store.setProjectPaths(project.projectPath(), dir.filePath("project.gpkg"),
                          dir.filePath("project.sqlite"));
    constraints.setStore(&store);
    constraints.setCatalog(&catalog, dir.path());
    work.bindCatalog(&catalog, dir.path());
    return true;
  }
};

// 模态关闭器：进嵌套事件循环后按角色关闭最上层目标对话框，并记录是否见到。
// 真实平台上对话框可见时机晚于首个事件循环迭代——短周期重试直到命中。
struct ModalCloser : public QObject
{
  bool sawDialog = false;
  bool accept = false;
  QTimer *timer = nullptr;
  QDeadlineTimer deadline{QDeadlineTimer::Forever};
  explicit ModalCloser(QObject *parent = nullptr) : QObject(parent) {}
  ~ModalCloser() override
  {
    if (timer)
      timer->stop(); // timer 是子对象，随本对象析构自动释放
  }
  void arm()
  {
    // 10ms 轮询：必须先于 PaleoNotify::ask 的 offscreen 无头守卫（50ms 自动
    // 按默认键关闭，见 paleonotify.cpp B-05）命中对话框，点击意图才是测试
    // 自己的 accept/accept=false，而不是与守卫竞速。
    deadline.setDeadline(10000);
    timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] {
      closeOne();
      if (sawDialog || deadline.hasExpired())
        timer->stop();
    });
    timer->start(10);
    QTimer::singleShot(0, this, [this] { closeOne(); });
  }
  // 后续模态看护：真实平台上被拒后 PaleoNotify::warning 还会弹一个模态框
  //（offscreen 有 B-05 守卫，xcb 没有）——继续以 reject 关闭后续框。
  // startDelayMs：确认框由 closeOne（10ms 拍）负责，看护延迟启动，不抢先把
  // 确认框当后续 warning 关掉（否则 ask 被拒 → 空消息路径）。
  void watchFollowUps(int milliseconds, int startDelayMs)
  {
    // QPointer 捕获：看护提前自灭（无可见对话框一拍）后，到期的停止器
    // 不再触碰已析构对象。
    // 不自灭：xcb 上前一个确认框可能未被 WM 标记 visible（同 closeOne 的
    // isModal 口径），第一拍看不到框不能说明看护结束——链上后续 warning 可能
    // 稍后出现。只靠到期停止器收尾。
    QPointer<QTimer> watch(new QTimer(this));
    connect(watch, &QTimer::timeout, this, [this, watch] {
      for (QWidget *w : QApplication::topLevelWidgets())
        if (qobject_cast<QMessageBox *>(w) && (w->isVisible() || w->isModal()))
        {
          auto *box = qobject_cast<QMessageBox *>(w);
          for (auto *b : box->buttons())
            if (box->buttonRole(b) == QMessageBox::RejectRole)
            {
              b->click();
              return;
            }
          box->reject();
          return;
        }
    });
    QTimer::singleShot(startDelayMs, this, [this, watch, milliseconds] {
      if (!watch)
        return;
      watch->start(50);
      QTimer::singleShot(milliseconds, this, [watch] {
        if (watch)
        {
          watch->stop();
          watch->deleteLater();
        }
      });
    });
  }
  void closeOne()
  {
    // 匹配条件含 isModal()：真实平台（xcb）上 exec 早期的对话框可能尚未被
    // 窗口管理器标记 visible，但模态标志在构造时即生效；点击不可见模态框
    // 的按钮同样有效。offscreen 下两者皆真，行为不变。
    QWidget *target = nullptr;
    for (QWidget *w : QApplication::topLevelWidgets())
      if ((qobject_cast<QFileDialog *>(w) || qobject_cast<QMessageBox *>(w)) &&
          (w->isVisible() || w->isModal()))
        target = w;
    if (!target)
      return; // 没弹框（如空工程删除早退）——sawDialog 保持 false
    sawDialog = true;
    if (auto *file = qobject_cast<QFileDialog *>(target))
    {
      file->reject(); // 文件选择统一走取消路径（路径空 = 用户取消）
      return;
    }
    auto *box = qobject_cast<QMessageBox *>(target);
    const auto buttons = box->buttons();
    QAbstractButton *choice = nullptr;
    for (auto *b : buttons)
    {
      const auto role = box->buttonRole(b);
      if (accept ? role == QMessageBox::AcceptRole : role == QMessageBox::RejectRole)
        choice = b;
    }
    if (choice)
      choice->click();
    else
      box->reject();
  }
};

class PageFeedback
{
  public:
    explicit PageFeedback(MappingWorkbenchPage *page) : m_page(page) {}
    QString message() const
    {
      if (!m_page)
        return QString();
      if (auto *label = m_page->findChild<QLabel *>(QStringLiteral("workbenchMessage")))
        return label->text();
      return QString();
    }
    void clear()
    {
      if (m_page)
        m_page->showMessage(QString());
    }
  private:
    QPointer<MappingWorkbenchPage> m_page;
};
} // namespace

class TestCWorkbenchCommands : public QObject
{
  Q_OBJECT
  struct WindowFixture
  {
    Fixture f;
    QgisCanvasController canvasCtl;
    SelectionContext selection;
    std::unique_ptr<PaleoMainWindow> window;
    bool init(bool attach = true)
    {
      if (!f.init())
        return false;
      selection.setActiveHorizon(QStringLiteral("D61"));
      window = std::make_unique<PaleoMainWindow>(&canvasCtl, &f.project, &f.layers,
                                                  nullptr, &selection);
      if (!attach)
        return true;
      window->attachWorkbench(&f.work);
      return !window->findChildren<MappingWorkbenchPage *>().isEmpty();
    }
    MappingWorkbenchCommandController *controllerFor(MappingWorkbenchPage *page) const
    {
      return page->findChild<MappingWorkbenchCommandController *>(
          QString(), Qt::FindDirectChildrenOnly);
    }
    QList<MappingWorkbenchCommandController *> controllers() const
    {
      QList<MappingWorkbenchCommandController *> out;
      for (auto *page : window->findChildren<MappingWorkbenchPage *>())
        if (auto *c = controllerFor(page))
          out.append(c);
      return out;
    }
  };

  private slots:
    // ---- C-W1：单份目录 ----
    void catalogIsCompleteAndDerived()
    {
      QVERIFY2(catalogIntegrity().isEmpty(),
               qPrintable(catalogIntegrity().join('\n')));
      QVERIFY(catalog().size() >= 40);
      // knownActions 与目录一一对应（登记表由目录派生，不再平行维护）。
      QSet<QString> ids;
      for (const auto &spec : catalog())
        ids.insert(QString::fromLatin1(spec.id));
      QCOMPARE(ids, knownActions());
      // 页内动作不经 commandRequested 外发，不得混进目录。
      for (const auto &local : pageLocalActions())
        QVERIFY2(!ids.contains(local), qPrintable(local));
      // 副作用与结果策略的枚举域内取值（防未初始化枚举）。
      for (const auto &spec : catalog())
      {
        QVERIFY(spec.effect == Effect::Read || spec.effect == Effect::Mutating);
        QVERIFY(spec.outcome == Outcome::Standard || spec.outcome == Outcome::Queued ||
                spec.outcome == Outcome::Detailed || spec.outcome == Outcome::Removal ||
                spec.outcome == Outcome::FlowOwned);
        QVERIFY(spec.family == Family::EditFlow || spec.family == Family::Query ||
                spec.family == Family::Edit || spec.family == Family::Lifecycle);
      }
      // 查询族 ≠ 只读：会产结果的查询族动作必须记 Mutating（族名不推断策略）。
      QVERIFY(find(QStringLiteral("predict"))->effect == Effect::Mutating);
      QVERIFY(find(QStringLiteral("recompute"))->effect == Effect::Mutating);
      QVERIFY(find(QStringLiteral("cancel"))->effect == Effect::Read);
      QVERIFY(find(QStringLiteral("show"))->effect == Effect::Read);
      QVERIFY(find(QStringLiteral("exportVector"))->effect == Effect::Read);
      // #983：静态成功文案在目录上；运行时动作留空，由 successMessage 按事实生成。
      const auto *show = find(QStringLiteral("show"));
      QVERIFY(show && show->success);
      QCOMPARE(QString::fromUtf8(show->success), QStringLiteral("已在画布显示并定位选中图件。"));
      QVERIFY(find(QStringLiteral("save"))->success == nullptr);
      QVERIFY(find(QStringLiteral("captureEditEvidence"))->success == nullptr);
      SuccessFacts facts;
      facts.ok = true;
      facts.versionNumber = 7;
      QCOMPARE(successMessage(*find(QStringLiteral("save")), facts),
               QStringLiteral("画布编辑已保存，当前成果版本为 v7。"));
      facts = {};
      facts.ok = true;
      QCOMPARE(successMessage(*find(QStringLiteral("newMap")), facts),
               QStringLiteral("操作完成，图件与版本已更新。"));
      facts.paintFacies = true;
      QCOMPARE(successMessage(*find(QStringLiteral("copy")), facts),
               QStringLiteral("左键逐点绘制相面，右键闭合。未选目标微相时，闭合后选择。"));
    }

    void workbenchAttachFlagIsMemberNotProperty()
    {
      WindowFixture w;
      QVERIFY(w.init(false));
      QVERIFY(!w.window->isWorkbenchAttached());
      w.window->attachWorkbench(nullptr);
      QVERIFY(!w.window->isWorkbenchAttached());
      QVERIFY(!w.window->property("workbenchAttached").toBool());
      w.window->attachWorkbench(&w.f.work);
      QVERIFY(w.window->isWorkbenchAttached());
      QVERIFY(!w.window->property("workbenchAttached").toBool());
      const int pages = w.window->findChildren<MappingWorkbenchPage *>().size();
      QVERIFY(pages > 0);
      w.window->attachWorkbench(&w.f.work);
      QCOMPARE(w.window->findChildren<MappingWorkbenchPage *>().size(), pages);
    }

    void everyActionIsClaimedByItsDeclaredFamily()
    {
      WindowFixture w;
      QVERIFY(w.init());
      auto *page = w.window->findChildren<MappingWorkbenchPage *>().first();
      auto *handler = w.controllerFor(page);
      QVERIFY(handler);
      PageFeedback feedback(page);
      const auto run = [&feedback, handler](const QString &action) {
        feedback.clear();
        handler->handleCommand(action, {});
        return feedback.message();
      };
      for (const auto &spec : catalog())
      {
        const QString action = QString::fromLatin1(spec.id);
        // 逐条挂模态关闭器：import 必弹文件对话框；其余动作在空工程上不应
        // 弹框（若弹出则被取消——用户取消分支，同样证明族已受理）。
        ModalCloser closer;
        closer.arm();
        const QString message = run(action);
        if (action == QLatin1String("import"))
        {
          QVERIFY2(closer.sawDialog, "import 应弹出文件选择对话框（声明族已受理）");
          QVERIFY(message.isEmpty()); // 用户取消：不发成功也不发失败文案
          continue;
        }
        QVERIFY2(!closer.sawDialog,
                 qPrintable(action + " 不应弹出模态对话框: " + message));
        QVERIFY2(!message.contains(QStringLiteral("未被其声明处理族受理")),
                 qPrintable(action + " -> " + message));
        QVERIFY2(!message.contains(QStringLiteral("未知操作")),
                 qPrintable(action + " -> " + message));
      }
      // 未知动作仍然显式失败（H1 回归保持）。
      const QString unknown = run(QStringLiteral("noSuchWorkbenchAction"));
      QVERIFY(unknown.contains(QStringLiteral("未知操作")));
    }

    void drawCommandClaimsWhenConstraintPagePresent()
    {
      // WindowFixture 未接 attachWorkflows（约束页缺席），draw 在那里被依赖位
      // 拒绝——这里补一个带真实 ConstraintPage 的最小上下文，验证 draw 的
      // 声明族（Lifecycle）确实受理它并给出绘制指引文案。
      Fixture f;
      QVERIFY(f.init());
      QWidget host;
      QStatusBar status;
      MappingWorkbenchPage page(QStringLiteral("constraint"), &f.work, &host);
      ConstraintPage constraint(&f.constraints, &host);
      MappingWorkbenchCommandController::Context ctx;
      ctx.workbench = &f.work;
      ctx.page = &page;
      ctx.dialogParent = &host;
      ctx.statusBar = &status;
      ctx.constraint = &constraint;
      MappingWorkbenchCommandController controller(ctx, &page);
      PageFeedback feedback(&page);
      controller.handleCommand(QStringLiteral("draw"), {});
      QVERIFY2(feedback.message().contains(QStringLiteral("绘制约束线")),
               qPrintable(feedback.message()));
    }

    // ---- C-W2：统一准入 ----
    void mutatingActionsRefusedWhenProjectReadOnly()
    {
      WindowFixture w;
      QVERIFY(w.init());
      auto *page = w.window->findChildren<MappingWorkbenchPage *>().first();
      auto *handler = w.controllerFor(page);
      PageFeedback feedback(page);
      w.window->setProjectReadOnly(true);
      for (const auto &spec : catalog())
      {
        feedback.clear();
        handler->handleCommand(QString::fromLatin1(spec.id), {});
        const QString message = feedback.message();
        if (spec.effect == Effect::Mutating)
          QVERIFY2(message.contains(QStringLiteral("只读")),
                   qPrintable(QString("%1 -> %2").arg(spec.id, message)));
        else
          QVERIFY2(!message.contains(QStringLiteral("只读")),
                   qPrintable(QString("%1 -> %2").arg(spec.id, message)));
      }
      w.window->setProjectReadOnly(false);
      // 恢复可写后按真实资格重判（不被自己的拒绝态锁死）。
      feedback.clear();
      handler->handleCommand(QStringLiteral("labels"), {});
      QVERIFY(!feedback.message().contains(QStringLiteral("只读")));
    }

    void missingDependenciesRefuseWithNamedReason()
    {
      // 最小上下文：基础四件在场，其余依赖/回调全部缺席——依赖位声明的动作
      // 必须给出点名原因并拒绝（无 bad_function_call、无 NPE、不伪成功）；
      // 无依赖声明的动作走业务路径（空工程上失败，但不是准入拒绝）。
      Fixture f;
      QVERIFY(f.init());
      QWidget host;
      QStatusBar status;
      MappingWorkbenchPage page(QStringLiteral("predict"), &f.work, &host);
      MappingWorkbenchCommandController::Context ctx;
      ctx.workbench = &f.work;
      ctx.page = &page;
      ctx.dialogParent = &host;
      ctx.statusBar = &status;
      MappingWorkbenchCommandController controller(ctx, &page);
      PageFeedback feedback(&page);
      for (const auto &spec : catalog())
      {
        feedback.clear();
        // 无依赖声明的动作会走到业务分支：import 先弹文件对话框——逐条挂
        // 关闭器（只在真有对话框时起作用），取消路径即「用户取消」分支。
        ModalCloser closer;
        closer.arm();
        controller.handleCommand(QString::fromLatin1(spec.id), {});
        const QString message = feedback.message();
        if (spec.caps != kNone)
        {
          QVERIFY2(message.contains(QStringLiteral("依赖不可用")),
                   qPrintable(QString("%1 -> %2").arg(spec.id, message)));
          // 原因点名具体依赖（不是泛化「不可用」）。
          const unsigned missing =
              paleo::workbench::WorkbenchAdmission::missingCaps(spec, ctx);
          QVERIFY(missing == spec.caps);
          const QString named = missingCapsReason(missing);
          QVERIFY2(!named.isEmpty(), spec.id);
        }
        else
        {
          QVERIFY2(!message.contains(QStringLiteral("依赖不可用")),
                   qPrintable(QString("%1 -> %2").arg(spec.id, message)));
        }
      }
    }

    void switchingProjectRefusesEverything()
    {
      Fixture f;
      QVERIFY(f.init());
      QWidget host;
      QStatusBar status;
      MappingWorkbenchPage page(QStringLiteral("compose"), &f.work, &host);
      MappingWorkbenchCommandController::Context ctx;
      ctx.workbench = &f.work;
      ctx.page = &page;
      ctx.dialogParent = &host;
      ctx.statusBar = &status;
      ctx.projectSwitching = [] { return true; };
      MappingWorkbenchCommandController controller(ctx, &page);
      PageFeedback feedback(&page);
      for (const auto &spec : catalog())
      {
        feedback.clear();
        controller.handleCommand(QString::fromLatin1(spec.id), {});
        QVERIFY2(feedback.message().contains(QStringLiteral("正在打开或切换")),
                 qPrintable(QString("%1 -> %2").arg(spec.id, feedback.message())));
      }
    }

    // ---- C-W4：跨模态生命周期（删除确认）----
    void deleteConfirmRejectedKeepsProduct()
    {
      WindowFixture w;
      QVERIFY(w.init());
      QString error;
      const auto draft = w.f.work.createBlankMap(QStringLiteral("D61"), &error);
      QVERIFY2(!draft.isEmpty(), qPrintable(error));
      auto *page = w.window->findChildren<MappingWorkbenchPage *>().first();
      auto *handler = w.controllerFor(page);
      PageFeedback feedback(page);
      // 创建是异步收尾：等删除产品清单就绪（有界轮询），排空「已生成图件」
      // 类排队消息后再进入删除路径。
      for (int i = 0; i < 100 && w.f.work.removalProducts(draft, nullptr).isEmpty(); ++i)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      QCoreApplication::processEvents();
      feedback.clear();
      ModalCloser closer;
      closer.accept = false; // 用户点「取消」
      closer.arm();
      handler->handleCommand(QStringLiteral("delete"), {{QStringLiteral("layer"), draft}});
      QVERIFY2(closer.sawDialog, "空产品外的真实删除应弹确认框");
      QVERIFY(feedback.message().isEmpty()); // 取消：不发成功文案
      QVERIFY(!w.f.work.declaration(draft).layerId.isEmpty()); // 图件仍在（真实域 oracle）
    }

    void deleteRefusedWhenReadOnlyFlipsDuringConfirm()
    {
      WindowFixture w;
      QVERIFY(w.init());
      QString error;
      const auto draft = w.f.work.createBlankMap(QStringLiteral("D61"), &error);
      QVERIFY2(!draft.isEmpty(), qPrintable(error));
      auto *page = w.window->findChildren<MappingWorkbenchPage *>().first();
      auto *handler = w.controllerFor(page);
      PageFeedback feedback(page);
      for (int i = 0; i < 100 && w.f.work.removalProducts(draft, nullptr).isEmpty(); ++i)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      QCoreApplication::processEvents();
      feedback.clear();
      // 确认框打开期间切只读：先注册翻只读的定时器，再注册关闭器（接受键）——
      // 两个 0ms 定时器按注册顺序触发，点击前工程已只读。
      ModalCloser closer;
      closer.accept = true;
      QTimer::singleShot(0, [&w] { w.window->setProjectReadOnly(true); });
      closer.arm();
      handler->handleCommand(QStringLiteral("delete"), {{QStringLiteral("layer"), draft}});
      QVERIFY(closer.sawDialog);
      QVERIFY2(feedback.message().contains(QStringLiteral("只读")),
               qPrintable(feedback.message()));
      QVERIFY(!w.f.work.declaration(draft).layerId.isEmpty()); // 未删除
      w.window->setProjectReadOnly(false);
    }

    // ---- C-W5：当前页解析 ----
    void currentWorkbenchPageFollowsVisibleTab()
    {
      WindowFixture w;
      QVERIFY(w.init());
      const auto pages = w.window->findChildren<MappingWorkbenchPage *>();
      QCOMPARE(pages.size(), 3);
      w.window->showPage(QStringLiteral("constraint"));
      auto *constraintPage = w.window->currentWorkbenchPage();
      QVERIFY(constraintPage);
      QCOMPARE(constraintPage->objectName(), QStringLiteral("mappingWorkbench.constraint"));
      w.window->showPage(QStringLiteral("compose"));
      auto *composePage = w.window->currentWorkbenchPage();
      QVERIFY(composePage);
      QCOMPARE(composePage->objectName(), QStringLiteral("mappingWorkbench.compose"));
      QVERIFY(composePage != constraintPage);
      // 非工作台页：无工作台上下文，解析为空（反馈走宿主状态栏/拒绝）。
      w.window->showPage(QStringLiteral("data"));
      QVERIFY(!w.window->currentWorkbenchPage());
    }

    // ---- C-W6：镜像生命周期 ----
    void mirrorRebindDropsOldSourceAndResetsCheckable()
    {
      QWidget host;
      auto *a = new QPushButton(QStringLiteral("A"), &host);
      a->setCheckable(true);
      a->setChecked(true);
      auto *b = new QPushButton(QStringLiteral("B"), &host);
      b->setCheckable(true);
      auto *c = new QPushButton(QStringLiteral("C"), &host); // 普通（不可勾选）
      auto *action = new QAction(QStringLiteral("mirror"), &host);
      PaleoActionMirror::mirror(action, a, true, false);
      QVERIFY(action->isCheckable());
      QVERIFY(action->isChecked());
      // A(可勾选) → B(可勾选)：旧源 toggled 不再影响动作。
      PaleoActionMirror::mirror(action, b, true, false);
      b->setChecked(true);
      a->setChecked(false);
      QVERIFY(action->isChecked()); // 只跟当前源 B
      // B(可勾选) → C(普通)：checkable 完整复位。
      PaleoActionMirror::mirror(action, c, true, false);
      QVERIFY(!action->isCheckable());
      QVERIFY(!action->isChecked());
      QVERIFY(action->isEnabled()); // 普通源照常可用
      b->setChecked(false);          // 旧源继续变化：无影响（已断连）
      QVERIFY(!action->isCheckable());
    }

    void mirrorSourceDestroyedDisablesWithReason()
    {
      QWidget host;
      auto *action = new QAction(QStringLiteral("mirror"), &host);
      {
        auto *button = new QPushButton(QStringLiteral("src"), &host);
        PaleoActionMirror::mirror(action, button, true, false);
        QVERIFY(action->isEnabled());
        delete button;
      }
      QVERIFY(!action->isEnabled());
      QVERIFY2(!action->toolTip().isEmpty(), "源销毁后 tooltip 带可诊断原因");
      QVERIFY(action->toolTip().contains(QStringLiteral("销毁")));
    }

    void mirrorMissingSourceDisablesDiagnosably()
    {
      QWidget host;
      auto *action = new QAction(QStringLiteral("mirror"), &host);
      action->setEnabled(true);
      PaleoActionMirror::mirror(action, nullptr, true, false); // 源缺失（按钮未建/已毁）
      QVERIFY(!action->isEnabled());
      QVERIFY(action->toolTip().contains(QStringLiteral("不可用")));
    }

    void mirrorDispatchActivatesExactlyOnce()
    {
      paleo::command::CommandDispatcher d;
      CommandActionBinder binder(&d);
      QWidget host;
      int clicks = 0;
      auto *button = new QPushButton(QStringLiteral("src"), &host);
      QObject::connect(button, &QPushButton::clicked, [&clicks] { ++clicks; });
      auto *action = new QAction(QStringLiteral("mirror"), &host);
      PaleoActionMirror::mirror(action, button, false, false);
      binder.bindMirror(action, QStringLiteral("constraint.breakLine"));
      QVERIFY(d.trigger(QStringLiteral("constraint.breakLine"), paleo::command::CommandContext{}, {}));
      QCOMPARE(clicks, 1); // dispatcher 唯一激活：恰好一次
      action->trigger();   // ribbon 点击同一条路径（不双触发）
      QCOMPARE(clicks, 2);
    }

    // ---- C-W7：重复 attach 幂等 ----
    void repeatedAttachKeepsSingleAssembly()
    {
      WindowFixture w;
      QVERIFY(w.init());
      const int pages = w.window->findChildren<MappingWorkbenchPage *>().size();
      const int controllers = w.controllers().size();
      const int tabs = w.window->findChildren<QTabWidget *>(
                           QStringLiteral("workbenchTabs.predict")).size() +
                       w.window->findChildren<QTabWidget *>(
                           QStringLiteral("workbenchTabs.constraint")).size() +
                       w.window->findChildren<QTabWidget *>(
                           QStringLiteral("workbenchTabs.compose")).size();
      QVERIFY(pages > 0);
      QCOMPARE(controllers, pages); // 每页恰一个控制器
      QCOMPARE(tabs, 3);
      w.window->attachWorkbench(&w.f.work); // 幂等：不重复包装页面/叠信号
      QCOMPARE(w.window->findChildren<MappingWorkbenchPage *>().size(), pages);
      QCOMPARE(w.controllers().size(), controllers);
    }

    // ---- C-W3：局部撤销门 ----
    void dataListUndoGateCoversButtonsDirectCallsAndShortcut()
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataImportService importer;
      importer.setProjectDir(dir.path());
      PreviewDocService doc(&importer);
      StorageGovernanceController panelStorage;
      DataListPanel panel(nullptr, &panelStorage);
      panel.setDocService(&doc);
      panel.resize(640, 740);
      panel.show();
      // 先刷新一次让 loadStoresForCatalog 完成目录会话登记（首次路径变化会
      // 清命令栈——生产里用户操作前刷新早已发生）。
      panel.refreshAssetTable();
      // 造一条可撤销历史：把 undo/redo 计数的哑命令推进面板栈。
      static int undone = 0, redone = 0;
      undone = redone = 0;
      class DumbOp : public paleo::dataops::DataOpCommand
      {
        public:
          bool undo() override { ++undone; return true; }
          bool redo() override { ++redone; return true; }
          QString text() const override { return QStringLiteral("哑操作"); }
      };
      panel.pushCommand(new DumbOp());
      undone = redone = 0; // push 已执行一次 redo——归零后再测各入口
      QVERIFY(panel.opStack() && panel.opStack()->canUndo());
      auto *undoBtn = panel.findChild<QPushButton *>(QStringLiteral("dataUndoButton"));
      QVERIFY(undoBtn && undoBtn->isEnabled());
      // 只读门：按钮置灰带原因。
      panel.setUndoReadOnly(true);
      QVERIFY(!undoBtn->isEnabled());
      QVERIFY(undoBtn->toolTip().contains(QStringLiteral("只读")));
      QSignalSpy status(&panel, &DataListPanel::statusMessage);
      // 程序直调：拒绝且不改栈。
      panel.undoOp();
      QCOMPARE(undone, 0);
      QCOMPARE(status.size(), 1);
      QVERIFY(status.first().first().toString().contains(QStringLiteral("只读")));
      // 快捷键（data.list.undo = Ctrl+Z，ShortcutCatalog 键序）：同一条门。
      // 面板取焦点让 WidgetWithChildrenShortcut 语境的匹配可达。
      panel.setFocusPolicy(Qt::StrongFocus);
      panel.activateWindow();
      QVERIFY(QTest::qWaitForWindowActive(&panel));
      panel.setFocus();
      status.clear();
      QTest::keyClick(&panel, Qt::Key_Z, Qt::ControlModifier);
      QCOMPARE(undone, 0);
      QCOMPARE(status.size(), 1);
      QVERIFY(status.first().first().toString().contains(QStringLiteral("只读")));
      // redo 对称。
      panel.redoOp();
      QCOMPARE(redone, 0);
      // 恢复可写：历史仍在，按原契约可用。
      panel.setUndoReadOnly(false);
      QVERIFY(undoBtn->isEnabled());
      panel.undoOp();
      QCOMPARE(undone, 1);
    }

    void undoRouterWritableGateReused()
    {
      // 复用验证：router setWritable(false) → step 拒绝且不消费栈。
      PaleoUndoGroupRouter router;
      QUndoStack stack;
      QWidget scope;
      scope.show();
      PaleoUndoTarget target;
      target.describe = [&stack](bool undo) {
        return PaleoUndoStep{undo ? stack.canUndo() : stack.canRedo(),
                             undo ? stack.undoText() : stack.redoText()};
      };
      target.step = [&stack](bool undo) {
        if (undo)
          stack.undo();
        else
          stack.redo();
        return true;
      };
      router.registerScope(&scope, nullptr, target);
      stack.push(new QUndoCommand(QStringLiteral("x")));
      router.handleFocusChanged(&scope);
      QCOMPARE(stack.index(), 1); // push(x) 已使 index=1（尚未撤销）
      QVERIFY(router.step(true));
      QCOMPARE(stack.index(), 0);
      stack.push(new QUndoCommand(QStringLiteral("y"))); // index=1
      router.setWritable(false);
      QVERIFY(!router.step(true)); // 只读：不消费栈
      QCOMPARE(stack.index(), 1);  // 栈位置未变（真实域 oracle）
      router.setWritable(true);
      QVERIFY(router.step(true));  // 恢复可写：按原契约继续可用
      QCOMPARE(stack.index(), 0);
    }

  private:
    // ---- C-W8：真实 GUI 演示（PALEO_C_GUI_DEMO=1 且非 offscreen 平台才跑）----
    // offscreen 自动化只做状态断言；这里在真实 xcb 窗口上按任务三条路径操作
    // 并截图存证（PALEO_C_SHOT_DIR）。普通 ctest 运行直接跳过。
    bool guiDemoEnabled() const
    {
      if (qEnvironmentVariableIsEmpty("PALEO_C_GUI_DEMO"))
        return false;
      return QGuiApplication::platformName() != QLatin1String("offscreen");
    }
    void shot(QWidget *w, const char *name) const
    {
      const QString dir = qEnvironmentVariable("PALEO_C_SHOT_DIR");
      if (dir.isEmpty() || !w)
        return;
      w->repaint();
      QApplication::processEvents();
      w->grab().save(dir + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
    }

  private slots:
    void guiDemoUndoGateRealWindow()
    {
      if (!guiDemoEnabled())
        QSKIP("PALEO_C_GUI_DEMO 未设置或 offscreen 平台");
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataImportService importer;
      importer.setProjectDir(dir.path());
      PreviewDocService doc(&importer);
      StorageGovernanceController panelStorage;
      DataListPanel panel(nullptr, &panelStorage);
      panel.setDocService(&doc);
      panel.resize(760, 480);
      panel.show();
      panel.activateWindow();
      QVERIFY(QTest::qWaitForWindowActive(&panel));
      panel.refreshAssetTable();
      static int undone = 0;
      undone = 0;
      class DemoOp : public paleo::dataops::DataOpCommand
      {
        public:
          bool undo() override { ++undone; return true; }
          bool redo() override { return true; }
          QString text() const override { return QStringLiteral("演示挂接"); }
      };
      panel.pushCommand(new DemoOp());
      undone = 0;
      shot(&panel, "c8-path1-undo-history");
      panel.setUndoReadOnly(true);
      shot(&panel, "c8-path1-readonly-gate");
      panel.setFocusPolicy(Qt::StrongFocus);
      panel.setFocus();
      QTest::keyClick(&panel, Qt::Key_Z, Qt::ControlModifier); // 真实键盘路径
      QCOMPARE(undone, 0);                                     // 只读：历史未被消费
      QVERIFY(panel.opStack()->canUndo());
      panel.setUndoReadOnly(false);
      panel.undoOp();
      QCOMPARE(undone, 1); // 恢复可写：原历史按契约可用
      shot(&panel, "c8-path1-restored");
    }

    void guiDemoWorkbenchPageFeedbackRealWindow()
    {
      if (!guiDemoEnabled())
        QSKIP("PALEO_C_GUI_DEMO 未设置或 offscreen 平台");
      WindowFixture w;
      QVERIFY(w.init());
      w.window->resize(1440, 900);
      w.window->show();
      w.window->activateWindow();
      QVERIFY(QTest::qWaitForWindowActive(w.window.get()));
      // 同一意图（显示图件）在 predict 与 compose 两个可见上下文间触发：
      // 反馈落在当前页（resolver），不是固定 pages[0]。
      w.window->showPage(QStringLiteral("predict"));
      QTest::qWaitForWindowExposed(w.window.get());
      auto *predictPage = w.window->currentWorkbenchPage();
      QVERIFY(predictPage);
      auto *predictHandler = w.controllerFor(predictPage);
      QVERIFY(predictHandler);
      predictHandler->handleCommand(QStringLiteral("show"), {});
      shot(w.window.get(), "c8-path2-predict-context");
      w.window->showPage(QStringLiteral("compose"));
      auto *composePage = w.window->currentWorkbenchPage();
      QVERIFY(composePage && composePage != predictPage);
      auto *composeHandler = w.controllerFor(composePage);
      composeHandler->handleCommand(QStringLiteral("show"), {});
      shot(w.window.get(), "c8-path2-compose-context");
      // 菜单打开后切页的负例：非工作台页 → 解析为空，反馈不落在隐藏工作台页。
      w.window->showPage(QStringLiteral("data"));
      QVERIFY(!w.window->currentWorkbenchPage());
      shot(w.window.get(), "c8-path2-nonworkbench-null-resolver");
      w.window->showPage(QStringLiteral("constraint"));
      QVERIFY(w.window->currentWorkbenchPage() ==
              w.window->findChild<MappingWorkbenchPage *>(
                  QStringLiteral("mappingWorkbench.constraint")));
    }

    void guiDemoMirrorRebindRealWindow()
    {
      if (!guiDemoEnabled())
        QSKIP("PALEO_C_GUI_DEMO 未设置或 offscreen 平台");
      WindowFixture w;
      QVERIFY(w.init());
      w.window->resize(1440, 900);
      w.window->show();
      w.window->activateWindow();
      QVERIFY(QTest::qWaitForWindowActive(w.window.get()));
      w.window->showPage(QStringLiteral("compose"));
      auto *tabs = w.window->findChild<QTabWidget *>(QStringLiteral("workbenchTabs.compose"));
      QVERIFY(tabs);
      // WindowFixture 未接 attachWorkflows（ribbon 动作未建）：用真实窗口里的
      // 工具条动作 + 生产页面按钮（保存新版本/高级工具同名钮）演示镜像换源。
      auto *page = qobject_cast<MappingWorkbenchPage *>(
          tabs->findChild<MappingWorkbenchPage *>());
      QVERIFY(page);
      // attachWorkflows 未接（高级工具页签是占位页）：用页面上两颗真实生产
      // 命令按钮演示镜像换源（主流程「综合编图」↔「相栅格转相面」）。
      auto *primary = page->commandButton(QStringLiteral("compose"));
      auto *legacy = page->commandButton(QStringLiteral("polygonize"));
      QVERIFY(primary && legacy);
      QToolBar demoBar(w.window.get());
      demoBar.setWindowTitle(QStringLiteral("镜像演示"));
      auto *action = demoBar.addAction(QStringLiteral("保存新版本（镜像）"));
      w.window->addToolBar(Qt::TopToolBarArea, &demoBar);
      PaleoActionMirror::mirror(action, primary, true, false);
      shot(w.window.get(), "c8-path3-mirror-primary");
      PaleoActionMirror::mirror(action, legacy, true, false); // 换源（切高级工具标签同路径）
      shot(w.window.get(), "c8-path3-mirror-legacy");
      PaleoActionMirror::mirror(action, primary, true, false); // 切回；旧源再变化无影响
      legacy->setEnabled(!legacy->isEnabled());
      legacy->setEnabled(!legacy->isEnabled());
      shot(w.window.get(), "c8-path3-mirror-rebound");
      // 源销毁 → 动作禁用 + 可诊断原因（专用演示源，不动页面持有的生产按钮）。
      auto *demoSource = new QPushButton(QStringLiteral("演示源"), w.window.get());
      demoSource->show();
      PaleoActionMirror::mirror(action, demoSource, true, false);
      QVERIFY(action->isEnabled());
      demoSource->deleteLater();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      QVERIFY(!action->isEnabled());
      shot(w.window.get(), "c8-path3-source-destroyed");
      // 恢复镜像到生产源（compose 在空工程本就禁用——断言跟随源的真实业务态）。
      PaleoActionMirror::mirror(action, primary, true, false);
      QCOMPARE(action->isEnabled(), primary->isEnabled());
      // 取消确认/只读负例：删除确认弹出时切只读 → 明确拒绝并保持工程。
      QString error;
      const auto draft = w.f.work.createBlankMap(QStringLiteral("D61"), &error);
      QVERIFY2(!draft.isEmpty(), qPrintable(error));
      for (int i = 0; i < 100 && w.f.work.removalProducts(draft, nullptr).isEmpty(); ++i)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      QCoreApplication::processEvents();
      auto *activePage = w.window->currentWorkbenchPage();
      auto *handler = w.controllerFor(activePage);
      PageFeedback feedback(page);
      feedback.clear();
      ModalCloser closer;
      closer.accept = true;
      QTimer::singleShot(0, [&w] { w.window->setProjectReadOnly(true); });
      closer.arm();
      closer.watchFollowUps(15000, 600); // 确认框（10ms 拍）之后再看护后续 warning
      handler->handleCommand(QStringLiteral("delete"), {{QStringLiteral("layer"), draft}});
      QVERIFY(closer.sawDialog);
      QVERIFY(feedback.message().contains(QStringLiteral("只读")));
      QVERIFY(!w.f.work.declaration(draft).layerId.isEmpty());
      shot(w.window.get(), "c8-path3-readonly-during-confirm");
      w.window->setProjectReadOnly(false);
    }
};

int main(int argc, char **argv)
{
  QTemporaryDir profile;
  if (!profile.isValid())
    return 1;
  QgsApplication app(argc, argv, true, profile.path());
  app.setPrefixPath(qEnvironmentVariable("QGIS_PREFIX_PATH"), true);
  QgsApplication::init(profile.path());
  QCoreApplication::setOrganizationName(QStringLiteral("paleo-tests"));
  QCoreApplication::setApplicationName(QStringLiteral("tst_c_workbench_commands"));
  QString databaseError;
  if (!QgsApplication::createDatabase(&databaseError))
  {
    qCritical().noquote() << databaseError;
    return 1;
  }
  app.initQgis();
  QgsCoordinateReferenceSystem::invalidateCache(true);
  QgsGui::editorWidgetRegistry()->initEditors();
  GDALAllRegister();
  TestCWorkbenchCommands test;
  const int result = QTest::qExec(&test, argc, argv);
  QgsApplication::exitQgis();
  return result;
}

#include "tst_c_workbench_commands.moc"
