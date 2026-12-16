// 层：组装根
#include "vdbwiring.h"

#include <QDebug>

#include "appcontext.h"
#include "../io/dataimportservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../services/vdbengine.h"
#include "../services/vdbsettings.h"
#include "../services/vdbtransferstore.h"
#include "../ui/paleomainwindow_fwd.h"
#include "../workflow/vdbexchangeworkflow.h"

// app/vdbwiring.cpp — VDB 数据交换的装配（设计 §4.7）。引擎、传输记录存储、编排都是 AppContext
// 的直接子对象，按「引擎 → 存储 → 编排」的次序创建：AppContext 析构时按创建的逆序删子对象，
// 编排先走（它还在用的引擎和存储都活着）。编排只拿引用交给主窗，主窗不拥有它们。

namespace paleo::app {
namespace {

// 工程门面、目录、大地参考、工程坐标系、会话号一起交给编排（开工程与改坐标系共用）。
// 工程坐标系是导入数据存放用的那一个：大地参考是 crs 时的 sourceCrs，与导入器、工程装配、图件
// 导入同一个口径。画布的 mapCrs 只是显示坐标系（新建工程默认 EPSG:3857）：拿它当目标，井位先被
// 换到画布的网格、再被导入器换回工程网格，来回一趟字节对不上，同一份数据会生成新版本。
void bindProject(AppContext *ctx, paleo::vdb::VdbExchangeWorkflow *workflow) {
  auto *catalog = ctx->importSvc() ? ctx->importSvc()->catalog() : nullptr;
  const auto &georeference = ctx->projectSvc()->georeference();
  const QString projectCrs =
      georeference && georeference->kind == QLatin1String("crs") ? georeference->sourceCrs : QString();
  // 大地参考本身也交给编排：井位带不带算好的经纬度，看导入时工程有没有大地参考——先下载进一个还没有
  // 大地参考的工程、之后工程才收养坐标系的井就没有，上传要把 X、Y 正算成经纬度只能靠它。
  workflow->setProject(ctx->projectData(), catalog, georeference && georeference->isComplete(), projectCrs,
                       ctx->projectSvc()->sessionId(), georeference ? &*georeference : nullptr);
}

// 工程开合（设计 §14 U4）：打开工程后打开传输记录存储、把工程门面和目录交给编排；关之前让编排
// 取消传输、等当前作业结束、关存储。信号在 src/qgis/qgisprojectservice.h。
void followProjects(AppContext *ctx, paleo::vdb::VdbExchangeWorkflow *workflow) {
  if (!ctx->projectSvc()) return;
  QObject::connect(ctx->projectSvc(), &QgisProjectService::projectOpened, workflow, [ctx, workflow] {
    // 先开传输记录存储，再把工程交给编排：setProject 会发 projectChanged，面板的接线层在那一刻读
    // 存储里已有的下载记录（VdbTransferStore::open() 自己不发 changed()）。顺序反了，工程一打开
    // 状态列是空的。
    auto *catalog = ctx->importSvc() ? ctx->importSvc()->catalog() : nullptr;
    const paleo::VoidResult opened = catalog ? workflow->store()->open(catalog)
                                             : paleo::VoidResult::ok(paleo::Unit{});
    if (!opened) {
      // 存储开不了，这个工程就不交给编排。上一个工程的记录写不进盘时，存储为了不丢唯一副本仍开在旧
      // 工程上、换不过来；这时要是照样绑定，新工程的下载会记进旧工程的记录文件，旧工程的状态也会显示
      // 在新工程下。面板上它是「没有打开的工程」，下载入口关着；等那份记录写得动了，下一个工程照常。
      qWarning() << "VDB transfers:" << opened.message();
      workflow->projectAboutToClose();
      return;
    }
    bindProject(ctx, workflow);
  });
  // 工程坐标系/大地参考在工程打开后仍可改：同一会话号再 setProject 只算元数据更新，目标坐标系
  // 选项跟着刷新，不取消在途传输。只对已经交给编排的工程做——存储没开成的工程不能从这里绑上。
  QObject::connect(ctx->projectSvc(), &QgisProjectService::mapConfigurationChanged, workflow,
                   [ctx, workflow] {
                     if (workflow->hasProject()) bindProject(ctx, workflow);
                   });
  QObject::connect(ctx->projectSvc(), &QgisProjectService::projectAboutToClose, workflow,
                   [workflow] { workflow->projectAboutToClose(); });
}
} // namespace

void installVdbExchange(AppContext *ctx, PaleoMainWindow *window) {
  if (!ctx || !window) return;
  QObject *owner = ctx;
  auto *engine = owner->findChild<paleo::vdb::VdbEngine *>(QStringLiteral("vdbExchangeEngine"));
  auto *store = owner->findChild<paleo::vdb::VdbTransferStore *>(QStringLiteral("vdbTransferStore"));
  if (!engine) {
    engine = new paleo::vdb::VdbEngine(owner);
    engine->setObjectName(QStringLiteral("vdbExchangeEngine"));
    engine->applySettings(paleo::vdb::loadVdbConnectionSettings());
  }
  if (!store) {
    store = new paleo::vdb::VdbTransferStore(owner);
    store->setObjectName(QStringLiteral("vdbTransferStore"));
  }
  auto *workflow =
      owner->findChild<paleo::vdb::VdbExchangeWorkflow *>(QStringLiteral("vdbExchangeWorkflow"));
  if (!workflow) {
    workflow = new paleo::vdb::VdbExchangeWorkflow(engine, window->folderImportWorkflow(),
                                                   ctx->taskSvc(), store, owner);
    workflow->setObjectName(QStringLiteral("vdbExchangeWorkflow"));
    followProjects(ctx, workflow);
  }
  window->attachVdbExchange(workflow);
  window->attachVdbExchangeRibbonEntry(workflow); // 面板和功能区入口都在这里挂；两个都幂等
}
} // namespace paleo::app
