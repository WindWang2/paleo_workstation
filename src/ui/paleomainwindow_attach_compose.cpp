// 层：视图
// paleomainwindow_attach_compose — 综合编图页接线（W4 拆分段）
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../services/previewdoc.h"
#include "../linkage/unitselectionbridge.h"

#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgislayerprofile.h"
#include "../qgis/qgislayoutservice.h"
#include "../linkage/selectioncontext.h"
#include "../catalog/catalog_ids.h"
#include "../workflow/workflows.h"
#include "../workflow/horizonbatchexport.h"
#include "pages/pagepanels.h"
#include "layoutdesignershell.h"
#include "workspacedockdocuments.h"
#include "edittools/editingtoolbar.h"
#include "edittools/undogrouprouter.h"
#include "layout/layoutundostack.h"

#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsmaplayer.h>
#include <qgsvectorlayer.h>
#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgslayout.h>
#include <qgslayoutitemmap.h>
#include <qgsprintlayout.h>
#include <qgsmessagelog.h>

#include <QCoreApplication>
#include "common/layouthelpers.h"
#include "paleodialog.h"
#include <QComboBox>
#include <QSpinBox>
#include <QFormLayout>
#include "paleofiledialog.h"
#include <QDir>
#include <QDateTime>
#include <QUuid>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include "notifications/paleonotify.h"
#include <QProgressDialog>
#include <QPointer>
#include <QStatusBar>
#include "paleonotify.h"


// ---------------------------------------------------------------------------
// 编图页接线：因子融合 + 相面多边形化（W4 拆分段）
// ---------------------------------------------------------------------------

namespace {

// 批量出图参数对话框（输出格式 / DPI）——从 attachComposePage 抽出：该函数体
// 规模受 file-budget 冻结值约束（只缩不涨），这段纯模态取值独立成辅函数更稳。
// tr 走 PaleoMainWindow 上下文（静态调用），译文随主窗、不进 QObject 上下文。
bool askHorizonBatchExportOptions(QWidget *parent, PaleoHorizonBatchExport::Format *format,
                                  double *dpi)
{
  PaleoDialog options(parent);
  options.setHeaderTitle(PaleoMainWindow::tr("按层位批量导出"));
  options.setModeBadge(PaleoMainWindow::tr("批量"), PaleoDialog::NoticeKind::Info);
  auto *form = new QFormLayout;
  paleo::ui::configureFormLayout(form);
  options.contentLayout()->addLayout(form);
  auto *formatBox = new QComboBox(&options); // 下拉项过 tr()——用户可见文案，漏翻译即漏扫（同 folderconfirm.cpp:39 口径）
  formatBox->addItem(PaleoMainWindow::tr("PDF"), int(PaleoHorizonBatchExport::Format::Pdf));
  formatBox->addItem(PaleoMainWindow::tr("PNG"), int(PaleoHorizonBatchExport::Format::Png));
  formatBox->addItem(PaleoMainWindow::tr("SVG"), int(PaleoHorizonBatchExport::Format::Svg));
  if (PaleoLayoutExport::formatAvailable(PaleoLayoutExport::Format::Tiff))
    formatBox->addItem(PaleoMainWindow::tr("TIFF"), int(PaleoHorizonBatchExport::Format::Tiff));
  auto *dpiBox = new QSpinBox(&options);
  dpiBox->setRange(72, 1200);
  dpiBox->setValue(300);
  form->addRow(PaleoMainWindow::tr("输出格式"), formatBox);
  form->addRow(PaleoMainWindow::tr("分辨率（DPI）"), dpiBox);
  options.setAcceptButton(PaleoMainWindow::tr("导出"));
  options.setRejectButton(PaleoMainWindow::tr("取消"));
  if (options.exec() != QDialog::Accepted)
    return false;
  *format = PaleoHorizonBatchExport::Format(formatBox->currentData().toInt());
  *dpi = dpiBox->value();
  return true;
}

void runComposeFuse(CompositionWorkflow *compose, ComposePage *composePage,
                    SelectionContext *selection, const QStringList &factorIds)
{
  QString err;
  const auto bind = paleo::strat::bindAnalysis(selection);
  if (!bind.hasUnit || bind.analysisKey.isEmpty())
  {
    err = PaleoMainWindow::tr("编图合成须先在顶部层段选择器选择分析范围");
    QgsMessageLog::logMessage(err, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
    if (composePage)
      composePage->showStatus(err);
    return;
  }
  // 成果归属挂稳定 IntervalId（analysisKey=layerToken）
  if (compose->fuseFactors(bind.analysisKey, factorIds, &err))
    composePage->refreshFactors();
  else
  {
    // 失败原因落地到页面状态行（空清单/未声明/解释性层拒绝等
    // 全在 workflow 的 err 里），不再静默吞掉。
    if (!err.isEmpty())
      QgsMessageLog::logMessage(err, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
    if (composePage)
      composePage->showStatus(err.isEmpty()
                          ? PaleoMainWindow::tr("合成编图失败，请检查所选图层与当前层段")
                          : err);
  }
}

bool runComposePolygonize(CompositionWorkflow *compose, ComposePage *composePage,
                          SelectionContext *selection, QWidget *statusHost,
                          const QString &rasterId, double minArea, double simplify,
                          QString *statusMsg)
{
  QString err;
  const auto bind = paleo::strat::bindAnalysis(selection);
  if (!bind.hasUnit || bind.analysisKey.isEmpty())
  {
    err = PaleoMainWindow::tr("相多边形须先在顶部层段选择器选择分析范围");
    QgsMessageLog::logMessage(err, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
    if (statusMsg)
      *statusMsg = err;
    return false;
  }
  QVariantMap params = bind.enrich({{QStringLiteral("constraintHorizon"), bind.constraintHorizon}});
  params.insert(QStringLiteral("MIN_AREA"), minArea);
  params.insert(QStringLiteral("SIMPLIFY"), simplify);
  // facies-ux 1：转换进任务中心后台执行（未注入任务服务时同步）；
  // 完成经 faciesPolygonsReady 收尾，失败经 faciesPolygonsFailed。
  if (!compose->startDeriveFaciesPolygons(bind.analysisKey, rasterId, params, &err))
  {
    if (!err.isEmpty())
    {
      QgsMessageLog::logMessage(err, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
      if (statusMsg)
        *statusMsg = err;
    }
    return false;
  }
  if (compose->faciesPolygonsBusy())
  {
    if (statusMsg)
      *statusMsg = PaleoMainWindow::tr("相栅格转相多边形已在后台执行，进度见底栏任务中心。");
    return true;
  }
  composePage->refreshFactors();
  Q_UNUSED(statusHost);
  return true;
}

// 参考图勾选在发信号前已经改过。没有图层却勾上，或图层还在却没能从树上拿掉时，拨回勾选。
void rejectReferenceVisibility(ComposePage *page, const QString &layerId, bool visible,
                               bool haveLayer, const QString &msg)
{
  if (!page || msg.isEmpty())
    return;
  const bool revert = visible ? !haveLayer : haveLayer;
  if (revert)
  {
    if (auto *refs = page->findChild<QListWidget *>(QStringLiteral("referenceList")))
    {
      const QSignalBlocker block(refs);
      for (int i = 0; i < refs->count(); ++i)
      {
        QListWidgetItem *item = refs->item(i);
        if (!item || item->data(Qt::UserRole).toString() != layerId)
          continue;
        item->setCheckState(visible ? Qt::Unchecked : Qt::Checked);
        break;
      }
    }
  }
  QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
  page->showStatus(msg);
}

void noteLayoutOpenFailed(QWidget *host, ComposePage *page, const QString &msg, bool critical)
{
  QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"),
                            critical ? Qgis::MessageLevel::Critical : Qgis::MessageLevel::Warning);
  if (page)
    page->showStatus(msg);
  PaleoNotify::warning(host, PaleoMainWindow::tr("图件设计"), msg);
}

} // namespace

void PaleoMainWindow::attachComposePage(ComposePage *composePage,
                                        CompositionWorkflow *compose,
                                        QgisLayoutService *layoutSvc)
{
  if (compose && composePage)
  {
    connect(composePage, &ComposePage::fuseRequested, this,
            [this, compose, composePage](const QStringList &factorIds) {
              runComposeFuse(compose, composePage, m_impl->m_selection, factorIds);
            });
    connect(composePage, &ComposePage::polygonizeRequested, this,
            [this, compose, composePage](const QString &rasterId, double minArea, double simplify) {
              QString msg;
              runComposePolygonize(compose, composePage, m_impl->m_selection, this, rasterId, minArea,
                                   simplify, &msg);
              if (!msg.isEmpty())
                paleo::ui::PaleoNotify::statusHint(this, msg, 10000);
            });
    connect(compose, &CompositionWorkflow::faciesPolygonsFailed, this,
            [this](const QString &, const QString &error) {
              if (!error.isEmpty())
                paleo::ui::PaleoNotify::statusHint(this, tr("相多边形转换未完成：%1").arg(error), 10000);
            });

    // ---- m2(C): 矢量化成功 → 自动进入相界编辑态（z3 PaleoVertexTool）------
    // 拿 facies.<horizon> 矢量层 instantiate → 编辑条选层 + 触发顶点工具
    // （QgsVertexTool 是 app-only，顶点编辑走 PaleoVertexTool；snapping 在
    // 画布控制器侧已开，拓扑编辑由编辑条「拓扑」开关驱动——默认关）。派生
    // gpkg 按 T26 纪律只读——进编辑前先铺
    // 可编辑工作副本（prepareFaciesForEditing）。编辑条缺席（无画布环境）
    // → 降级为选中层 + 状态文案提示手动进入编辑。
    connect(compose, &CompositionWorkflow::compositionDone, this,
            [this](const QString &, const QString &layerId) {
              revealDeclaredLayer(layerId, true);
            });
    if (m_impl->m_selection)
    {
      composePage->setProperty("paleo.selection", QVariant::fromValue(static_cast<QObject *>(m_impl->m_selection)));
      connect(m_impl->m_selection, &SelectionContext::analysisHorizonIdentitiesChanged, composePage, &ComposePage::refreshFactors);
      composePage->setComposeHorizon(m_impl->m_selection->activeHorizon());
      connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, composePage,
              &ComposePage::setComposeHorizon);
    }
    connect(compose, &CompositionWorkflow::faciesPolygonsReady, this,
            [this, compose, composePage](const QString &h, const QString &layerId) {
              composePage->refreshFactors();
              // 跨层位完成（作业在飞时用户切了 chip）：不接管目标层、不自动
              // 进编辑、不替它点亮非当前层位的图层——否则「保存相属性/边界
              // 核查」和顶点编辑都落在非当前层位的图层上。刷新清单后切回该
              // 层位即可见，这里只留状态行交代。空 active（工程新建、尚未
              // 选过层位 chip）不拦——否则老路径里随完成即 prepare 的可编辑
              // 工作副本不再就位，后续 saveFaciesAttributes 会走「只读派生件
              // → 重铺工作副本 → 重实例化」，外部手持的旧图层指针随之悬垂。
              const QString active =
                  m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
              if (!active.isEmpty() && h != active)
              {
                if (composePage)
                  composePage->showStatus(tr("相界已生成：%1（当前层位 %2，未进入编辑）")
                                      .arg(layerId, active));
                return;
              }
              composePage->setFaciesEditTarget(layerId);
              if (!m_impl->m_layerSvc)
                return;
              QString target = layerId;
              QString prepErr;
              const QString prepared = compose->prepareFaciesForEditing(layerId, &prepErr);
              if (prepared.isEmpty())
              {
                // 铺设被拒（如约束层有未保存编辑）或失败：只读原件不可编辑，
                // 不自动进编辑（否则编辑条会对只读层/他层会话做出意外动作），
                // 原因上状态栏而不只进日志。
                QgsMessageLog::logMessage(
                    tr("相界工作副本铺设失败：%1").arg(prepErr), QStringLiteral("Paleo"),
                    Qgis::MessageLevel::Warning);
                revealDeclaredLayer(layerId, true);
                if (composePage)
                  composePage->showStatus(tr("相界已生成，但未进入编辑：%1").arg(prepErr));
                return;
              }
              target = prepared;
              revealDeclaredLayer(target, true);
              QgsMapLayer *l = m_impl->m_layerSvc->instantiate(target);
              auto *vl = qobject_cast<QgsVectorLayer *>(l);
              auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
              if (vl && editTb && m_impl->m_canvasCtl)
              {
                editTb->refreshFromProject(); // 新层入列（instantiate 已挂工程）
                editTb->setCurrentLayer(vl);
                editTb->actionVertexEdit()->trigger(); // 自动开编辑（走编辑服务纪律）+ 装顶点工具
                if (editTb->isEditing() && editTb->currentLayer() == vl)
                {
                  if (composePage)
                    composePage->showStatus(tr("相界就绪，已进入编辑：%1（顶点工具 — 选中要素改属性）")
                                        .arg(layerId));
                  return;
                }
              }
              // 降级：选中层 + 文案提示手动进入编辑（如实报告，不假装在编辑）。
              if (vl && m_impl->m_canvasCtl)
                m_impl->m_canvasCtl->canvas()->setCurrentLayer(vl);
              if (composePage)
                composePage->showStatus(tr("相界就绪：%1 — 请在「要素编辑」组手动进入编辑")
                                    .arg(layerId));
            });

    // ---- m2(C): 相属性保存 → edit buffer 回写 ------------------------------
    connect(composePage, &ComposePage::faciesAttributesSaveRequested, this,
            [this, compose, composePage](const QString &layerId, const QVariantMap &attrs) {
              if (!compose)
                return;
              QString err;
              if (compose->saveFaciesAttributes(layerId, attrs, &err))
              {
                if (composePage)
                  composePage->showStatus(tr("相属性已写入编辑缓冲：%1（随「保存编辑」提交）")
                                      .arg(layerId));
              }
              else
              {
                if (composePage)
                  composePage->showStatus(err.isEmpty() ? tr("相属性保存失败") : err);
                if (!err.isEmpty())
                  QgsMessageLog::logMessage(err, QStringLiteral("Paleo"),
                                            Qgis::MessageLevel::Warning);
              }
            });

    // ---- 方向 39: 相界边界核查 → faciesqa 引擎（只接不重写）----------------
    connect(composePage, &ComposePage::boundaryQaRequested, this,
            [this, compose, composePage](const QString &layerId) {
              if (!compose)
                return;
              QString err;
              const QVariantList issues = compose->runFaciesBoundaryQa(layerId, &err);
              if (!err.isEmpty())
              {
                if (composePage)
                  composePage->showStatus(err);
                QgsMessageLog::logMessage(err, QStringLiteral("Paleo"),
                                          Qgis::MessageLevel::Warning);
                return;
              }
              if (issues.isEmpty())
              {
                if (composePage)
                  composePage->showStatus(tr("边界核查通过：%1 无核查项").arg(layerId));
                return;
              }
              // 报告有名有因：状态栏给条数 + 首条，全量逐条进消息日志。
              QStringList lines;
              for (const QVariant &v : issues)
              {
                const QVariantMap row = v.toMap();
                lines << tr("【%1】要素 %2：%3")
                             .arg(row.value(QStringLiteral("name")).toString(),
                                  row.value(QStringLiteral("regionIds")).toStringList()
                                      .join(QStringLiteral(",")),
                                  row.value(QStringLiteral("reason")).toString());
              }
              for (const QString &line : lines)
                QgsMessageLog::logMessage(
                    tr("边界核查 %1：%2").arg(layerId, line), QStringLiteral("Paleo"),
                    Qgis::MessageLevel::Warning);
              if (composePage)
                composePage->showStatus(tr("边界核查：%1 项核查项（%2；全部见消息日志）")
                                    .arg(QString::number(issues.size()), lines.first()));
            });

    // ---- m2(C): 参考图勾选 → instantiate + 图层树节点勾选/取消 ------------
    connect(composePage, &ComposePage::referenceVisibilityRequested, this,
            [this, composePage](const QString &layerId, bool visible) {
              QgsMapLayer *l = nullptr;
              if (m_impl->m_layerSvc && !layerId.isEmpty())
                l = visible ? m_impl->m_layerSvc->instantiate(layerId) : m_impl->m_layerSvc->layer(layerId);
              QgsProject *proj = m_impl->m_projectSvc ? m_impl->m_projectSvc->project() : nullptr;
              QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
              const QString why = !m_impl->m_layerSvc ? tr("图层服务未就绪") : (layerId.isEmpty() ? tr("未指定图层")
                                  : (!l ? layerId : tr("工程图层树不可用")));
              if (!l || !root)
                return rejectReferenceVisibility(composePage, layerId, visible, l != nullptr,
                                                 !visible && !l ? QString() : tr("参考图无法切换：%1").arg(why));
              for (QgsLayerTreeLayer *node : root->findLayers())
                if (node->layer() == l)
                {
                  if (visible)
                    node->setItemVisibilityCheckedParentRecursive(true);
                  else
                    node->setItemVisibilityChecked(false);
                }
              // 回写页主题：切页按 page:* 主题回放树态，程序化拨勾选后不
              // 回写会被旧主题回滚（对齐预测页「显示结果」的既有回写）。
              if (m_impl->m_profileSvc)
                m_impl->m_profileSvc->captureCurrentAsTheme(
                    QgisLayerProfileService::pageThemeName(currentPage()));
            });

    // ---- m2(C): 在布局设计器中打开（layoutdesignershell 公共入口）---------
    // 打开（或新建）本层位的版面：优先复用导出同名布局 "<h>_map"；新空布局
    // 没有地图项时主题钉定自然跳过（设计器里由模板/手工补地图项）。
    // 方向 25 M6：openLayoutDesigner(name) 同时服务版面库的按名打开。
    const auto openLayoutDesigner = [this, layoutSvc, composePage](const QString &name) {
      if (!layoutSvc)
      {
        noteLayoutOpenFailed(this, composePage, tr("布局服务未接入 — 无法打开图件设计器"),
                             false);
        return;
      }
      if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      {
        noteLayoutOpenFailed(this, composePage, tr("无打开工程 — 无法打开图件设计器"),
                             false);
        return;
      }
      QString err;
      QgsLayout *layout = layoutSvc->layout(name);
      if (!layout)
        layout = layoutSvc->createLayout(name, &err);
      if (!layout)
      {
        noteLayoutOpenFailed(
            this, composePage,
            err.isEmpty() ? tr("创建布局失败：%1").arg(name) : err, true);
        return;
      }
      // 版面地图项钉本页主题（m1 setLayoutMapTheme 接缝）。
      if (QgsLayoutItemMap *mapItem =
              qobject_cast<QgsLayoutItemMap *>(layout->itemById(QStringLiteral("map"))))
        pinLayoutTheme(mapItem, QStringLiteral("compose"));
      auto *shell = newLayoutShell(layout); // #85 任务池 + #748 撤销组作用域
      presentLayoutShell(shell);
    };
    connect(composePage, &ComposePage::layoutDesignerRequested, this,
            [this, openLayoutDesigner]() {
              const QString h = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
              openLayoutDesigner(h.isEmpty() ? tr("编图布局")
                                             : QStringLiteral("%1_map").arg(h));
            });

    // ---- 方向 25 M6：版面库（打开/删除/批量出图）----------------------------
    const auto refreshLayoutNames = [composePage, layoutSvc]() {
      composePage->setLayoutNames(layoutSvc ? layoutSvc->layoutNames() : QStringList());
    };
    refreshLayoutNames();
    if (layoutSvc)
    {
      connect(layoutSvc, &QgisLayoutService::layoutAdded, composePage, refreshLayoutNames);
      connect(layoutSvc, &QgisLayoutService::layoutRemoved, composePage, refreshLayoutNames);
    }
    connect(composePage, &ComposePage::layoutOpenRequested, this,
            [openLayoutDesigner](const QString &name) { openLayoutDesigner(name); });
    connect(composePage, &ComposePage::layoutDeleteRequested, this,
            [this, composePage, layoutSvc, refreshLayoutNames](const QString &name) {
              if (!layoutSvc || name.isEmpty())
                return;
              if (!PaleoNotify::ask(
                      this, tr("删除版面"),
                      tr("删除版面「%1」？随工程保存的布局将一并移除。").arg(name),
                      PaleoNotify::AskButtons::OkCancel, PaleoNotify::AskDefault::Reject))
                return;
              if (!layoutSvc->removeLayout(name))
                PaleoNotify::warning(this, tr("删除失败"), tr("无法删除版面「%1」。").arg(name));
              refreshLayoutNames();
            });
    connect(composePage, &ComposePage::batchFigureExportRequested, this,
            [this, composePage, layoutSvc]() {
              // 骨架版面：活动层位版面优先，退第一个现存版面；都没有 → 提示。
              const QString h = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
              QString skeletonName = h.isEmpty() ? QString()
                                                 : QStringLiteral("%1_map").arg(h);
              QgsPrintLayout *skeleton = skeletonName.isEmpty()
                                             ? nullptr
                                             : qobject_cast<QgsPrintLayout *>(
                                                   layoutSvc ? layoutSvc->layout(skeletonName)
                                                             : nullptr);
              if (!skeleton && layoutSvc)
              {
                const QStringList names = layoutSvc->layoutNames();
                if (!names.isEmpty())
                {
                  skeletonName = names.first();
                  skeleton =
                      qobject_cast<QgsPrintLayout *>(layoutSvc->layout(skeletonName));
                }
              }
              if (!skeleton)
              {
                PaleoNotify::information(
                    this, tr("批量出图"),
                    tr("先在设计器里准备一个版面（作为批量出图的骨架）。"));
                return;
              }
              if (!m_impl->m_layerSvc)
                return;
              DataCatalog *catalog = m_impl->m_previewDoc ? m_impl->m_previewDoc->catalog() : nullptr;
              const QString projectDir =
                  m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty()
                      ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath()
                      : QString();
              if (!catalog || projectDir.isEmpty())
              {
                PaleoNotify::warning(this, tr("批量出图"),
                                     tr("需要打开工程（catalog 受管区）再批量出图。"));
                return;
              }

              PaleoHorizonBatchExport::Request request;
              request.layout = skeleton;
              request.projectName = QFileInfo(projectDir).fileName();
              request.horizonLayers =
                  PaleoHorizonBatchExport::resolveHorizonLayers(m_impl->m_layerSvc);
              request.catalog = catalog;
              request.projectDir = projectDir;
              PaleoHorizonBatchExport::Format format = PaleoHorizonBatchExport::Format::Pdf;
              double dpi = 300.0;
              if (!askHorizonBatchExportOptions(this, &format, &dpi))
                return;
              const auto destination = PaleoFileDialog::getExistingDirectory(this, tr("选择批量图件导出父目录"));
              if (destination.isEmpty()) return;
              request.format = format;
              request.dpi = dpi;
              request.outputDirectory = QDir(destination).filePath("paleo_horizons_" +
                  QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + "_" + QUuid::createUuid().toString(QUuid::Id128).left(8));


              // D.24：done 由 receiver 为 PaleoTaskService（AppContext 持有、
              // 比窗口活得久）的连接调用，窗口在出图任务在飞时被销毁即解引用
              // 已释放的 this——按 geologicalexport/mapexport/paleomaplibrary
              // 同族口径用 QPointer 守窗口本体（startAsync 不接收 context 对象，
              // 守卫只能落在 report 内）。
              const QPointer<PaleoMainWindow> self(this);
              const QPointer<ComposePage> page(composePage);
              const auto report = [self, page](const PaleoHorizonBatchExport::Result &result,
                                               bool cancelled) {
                QStringList lines{result.summary()};
                if (!result.directory.isEmpty()) lines << tr("导出目录：%1").arg(result.directory);
                if (cancelled)
                  lines << tr("（已取消或工程已切换，未出图层位已入账为失败；版面已复原）");
                for (const auto &outcome : result.horizons)
                  lines << (outcome.ok ? tr("· %1 → %2").arg(outcome.horizon, outcome.file)
                                       : tr("· %1 失败：%2").arg(outcome.horizon, outcome.error));
                if (self)
                  PaleoNotify::report(self, tr("批量出图"), lines.join(QLatin1Char('\n')));
                if (page)
                  page->showStatus(result.summary());
              };
              // UIS-03：任务中心驱动（逐层位出图，层位间界面可响应、可取消）；
              // 无任务服务时保留同步旧路径。
              if (m_impl->m_taskSvc) {
                QString error;
                if (!PaleoHorizonBatchExport::startAsync(request, m_impl->m_taskSvc, report, &error))
                  PaleoNotify::warning(this, tr("批量出图"), error);
                else
                  paleo::ui::PaleoNotify::statusHint(this,
                      tr("批量出图已在后台按层位执行，进度见底栏任务中心；期间请勿编辑该版面。"), 10000);
                return;
              }
              PaleoNotify::warning(this, tr("批量出图"), tr("任务中心未连接，无法启动后台批量导出"));
              return;

            });
    // ---- 方向 25 M6 end ----
  }
}

// #748：新建版式设计壳并登记撤销组作用域（Qgs 符号留在已入基线的本 TU，免新增散布）。
PaleoLayoutDesignerShell *PaleoMainWindow::newLayoutShell(QgsLayout *layout)
{
  auto *shell = new PaleoLayoutDesignerShell(layout, this);
  shell->setTaskService(m_impl->m_taskSvc); // #85：导出走任务池 worker
  if (PaleoLayoutUndoStack *undo = shell->undoStack(); undo && undo->stack())
  {
    undo->setReadOnly(m_impl->m_isProjectReadOnly);
    undoRouter()->registerScope(shell, undo->stack());
  }
  return shell;
}

void PaleoMainWindow::presentLayoutShell(PaleoLayoutDesignerShell *shell)
{
  if (!shell) return;
  if (m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->isNativeDockMode())
  {
    const QString rawName = shell->masterLayout() ? shell->masterLayout()->name().trimmed() : QString();
    const QString docId = rawName.isEmpty()
        ? QStringLiteral("layout_designer:%1").arg(reinterpret_cast<quintptr>(shell->layout()), 0, 16)
        : QStringLiteral("layout_designer:") + rawName;
    if (m_impl->m_workspaceDocuments->isDocumentOpen(docId))
    {
      shell->deleteLater();
      m_impl->m_workspaceDocuments->openDocument(docId);
      return;
    }
    shell->setEmbeddedMode(true);
    shell->setProperty("paleo.layoutDesignerDocId", docId);
    const QString title = shell->windowTitle().isEmpty() ? tr("图件设计器") : shell->windowTitle();
    const QPointer<PaleoLayoutDesignerShell> guardedShell(shell);
    if (!m_impl->m_workspaceDocuments->adoptDocument(docId, shell, title, true))
    {
      if (!guardedShell) return;
      // 接管失败时回退为独立非模态对话框，避免隐藏的壳泄漏。
      shell->setProperty("paleo.layoutDesignerDocId", QVariant());
      shell->setEmbeddedMode(false);
      shell->setParent(this, Qt::Dialog);
    }
    else
    {
      connect(shell, &PaleoLayoutDesignerShell::embeddedCloseRequested, this, [this, docId] {
        if (m_impl->m_workspaceDocuments)
          m_impl->m_workspaceDocuments->closeDocument(docId, false);
      });
      return;
    }
  }
  shell->setAttribute(Qt::WA_DeleteOnClose);
  shell->setModal(false);
  shell->show();
}

PaleoLayoutDesignerShell *PaleoMainWindow::openLayoutDesigner(QgsLayout *layout)
{
  auto *shell = newLayoutShell(layout);
  presentLayoutShell(shell);
  return shell;
}
