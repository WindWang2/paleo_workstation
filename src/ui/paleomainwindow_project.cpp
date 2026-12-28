// 层：视图
// paleomainwindow_project — 工程打开/导入编排入口域（方向 83 拆 TU）：
// openPath（#282 脏状态三选一 + ProjectOpenWorkflow）、文件夹导入确认表
// （T22/§3：目录拾取 + 对话框 exec + 视图出口回调）、注入编排器接线。工程打开
// 后的壳落地（onProjectOpened）留在本体（生命周期域）。自本体移入，逐行保持。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "../qgis/qgiseditingservice.h"
#include "uienv_internal.h"

#include "datapreview/datapreviewtabs.h" // m_previewTabs->openAsset 需完整类型
#include "dialogs/folderconfirm.h" // PaleoFolderConfirm（T22 确认表）
#include "dialogs/importsourcedialog.h"
#include "notifications/paleonotify.h"
#include "pages/pagepanels.h" // DataPage（未解析过滤入口）
#include "../workflow/folderimport.h"
#include "../workflow/projectopen.h"
#include "../qgis/qgisprojectservice.h"

#include <QDialog>
#include "paleofiledialog.h"
#include <QMetaObject>
#include <QStatusBar>
#include <QTimer>
#include <QVariantMap>
#include <memory>
#include "paleonotify.h"

using paleo::ui_detail::isOffscreen;

namespace {
auto importProjectGuard(PaleoMainWindow *owner, QgisProjectService *service, quint64 session)
{
  return [window = QPointer<PaleoMainWindow>(owner), project = QPointer<QgisProjectService>(service), session] {
    return window && project && project->sessionId() == session && !project->projectPath().isEmpty() &&
           !window->isProjectReadOnly() && !project->isReadOnly() && !project->isOpening();
  };
}
}

// ---------------------------------------------------------------------------
// T22 文件夹导入确认表：类型下拉从分类器词表构建（label↔type 稳定映射，
// type 存 Qt::UserRole——不靠显示文本反推）；HZ28-6-1 行锁定为参考；
// 「参考资料」目录内井类/未判内容默认显示「参考」（可改，成 override 送达
// 后端）；覆盖只收「合法且不同于分类器原类型」的行；Failed 行给「重试」。
// T22/§3 契约句：工区导入统一展示的 CRS 说明（文件夹确认表 + 单文件
// 导入确认都只读挂这句）。状态栏短句另行，与 PDF 页脚同一文案。
// ---------------------------------------------------------------------------

void PaleoMainWindow::runFolderImport(DataImportService *svc)
{
  if (!svc)
    return;
  const QString dir =
      PaleoFileDialog::getExistingDirectory(this, tr("导入工区文件夹"));
  if (dir.isEmpty())
    return;
  runFolderImportAt(svc, dir);
}

FolderImportWorkflow *PaleoMainWindow::folderImportWorkflow()
{
  return m_impl->m_folderImportWf;
}

void PaleoMainWindow::setFolderImportWorkflow(FolderImportWorkflow *workflow)
{
  // #973 project-open 批：编排在组装根构造；壳接线只在本 setter 打一次。
  if (m_impl->m_folderImportWf == workflow)
    return;
  if (m_impl->m_folderImportWf)
    m_impl->m_folderImportWf->disconnect(this);
  m_impl->m_folderImportWf = workflow;
  if (!m_impl->m_folderImportWf)
    return;
  connect(m_impl->m_folderImportWf, &FolderImportWorkflow::importActiveChanged, this,
          [this](bool active) { m_impl->m_folderImportActive = active; });
}

void PaleoMainWindow::setDerivationWorkflow(DerivationWorkflow *workflow)
{
  m_impl->m_derivationWf = workflow;
  if (m_impl->m_dataPage)
    m_impl->m_dataPage->setDerivationWorkflow(workflow);
}

void PaleoMainWindow::setGraphWorkflows(DataGraphWorkflow *graphWorkflow, DerivationWorkflow *derivationWorkflow)
{
  m_impl->m_dataGraphWf = graphWorkflow; m_impl->m_derivationWf = derivationWorkflow;
  if (m_impl->m_dataPage)
    m_impl->m_dataPage->setGraphWorkflows(graphWorkflow, derivationWorkflow);
}

void PaleoMainWindow::runFolderImportAt(DataImportService *svc,
                                        const QString &dir, const QString &kind)
{
  if (!svc || (kind.isEmpty() && isOffscreen()))
    return;
  auto *wf = folderImportWorkflow();
  if (!wf) {
    paleo::ui::PaleoNotify::statusHint(this, tr("文件夹导入编排未注入，无法导入"), 8000);
    return;
  }
  const auto session = m_impl->m_projectSvc ? m_impl->m_projectSvc->sessionId() : 0;
  const auto current = importProjectGuard(this, m_impl->m_projectSvc, session);
  wf->previewFolderAsync(dir, [this, wf, dir, kind, current](const QVector<FolderPreviewRow> &preview,
                                             const QString &error) {
    if (!current()) {
      PaleoNotify::warning(this, tr("导入工区文件夹"), tr("工程已变化，请重新选择资料。"));
      return;
    }
    if (preview.isEmpty()) {
      PaleoNotify::warning(this, tr("导入工区文件夹"),
          error.isEmpty() ? tr("目录里没有可导入的文件") : error);
      return;
    }
    QDialog dlg(this);
    connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, &dlg, &QDialog::reject);
    PaleoFolderConfirm::Hooks hooks;
    auto cancelImport = std::make_shared<FolderImportWorkflow::CancelImport>();
    hooks.cancelImport = [cancelImport] { if (*cancelImport) (*cancelImport)(); };
    hooks.importRowWithWell = [wf, current, dlgPtr = &dlg](const QString &path, const QString &force, const QString &target,
                                      const QString &expectedHash) {
      if (!current()) {
        FolderRowResult row;
        row.path = path;
        row.outcome = FolderRowResult::Outcome::Failed;
        row.message = tr("工程已变化，请重新选择资料。");
        return row;
      }
      return wf->importFolderRow(path, force, nullptr, target, expectedHash,
                              !PaleoFolderConfirm::folderImportCopyIntoProject(dlgPtr),
                              PaleoFolderConfirm::folderImportNameOverrides(dlgPtr).value(path));
    };
    hooks.importAllWithWells = [wf, dir, cancelImport, dlgPtr = &dlg, current](const QMap<QString, QString> &overrides,
                                        const QStringList &forcePaths,
                                        const QMap<QString, QString> &wellTargets,
                                        const QMap<QString, QString> &expectedHashes,
                                        const QStringList &skippedPaths,
                                        const QStringList &previewedPaths,
                                        FolderImportWorkflow::ImportDone done) {
      if (!current()) {
        if (done) done({}, tr("工程已变化，请重新选择资料。"), false);
        return;
      }
      // 方向 D1：确认动作在对话框内经本出口发起——此刻读「复制进工程」勾选：
      // 不勾选（默认）只建索引；勾选恢复旧受管复制。
      const bool linkExternal = !PaleoFolderConfirm::folderImportCopyIntoProject(dlgPtr);
      // 确认表「显示名」列：编辑过的行（≠原文件 basename）随批透传后端。
      *cancelImport = wf->importFolder(dir, overrides, forcePaths, std::move(done), wellTargets, expectedHashes, skippedPaths, previewedPaths,
                                       PaleoFolderConfirm::folderImportNameOverrides(dlgPtr), current, linkExternal);
    };
    hooks.importedWellHead = [wf](const QString &rowPath) {
      return wf->importedWellHeadAsset(rowPath);
    };
    hooks.showUnresolved = [this] {
      showPage(QStringLiteral("data"));
      if (auto *page = findChild<DataPage *>())
        page->setUnresolvedFilter(true);
    };
    // 保持旧语义：井口入库的预览标签排队到对话框信号处理完成后开。
    hooks.previewAsset = [this, current](const QString &assetId) {
      QMetaObject::invokeMethod(
          this,
          [this, assetId, current] {
            if (current() && m_impl->m_previewTabs)
              m_impl->m_previewTabs->openAsset(assetId);
          },
          Qt::QueuedConnection);
    };
    hooks.stampSourceArea = [this, dir, current](const QVariantMap &stats) {
      if (current()) stampSourceArea(dir, stats);
    };
    auto rows = preview;
    for (auto &row : rows) {
      const auto preferred = ImportSourceDialog::preferredType(kind, row.path, row.displayType);
      if (row.typeEditable && !preferred.isEmpty() && row.typeVocab.contains(preferred)) row.displayType = preferred;
    }
    PaleoFolderConfirm::buildFolderConfirmDialog(&dlg, dir, rows, hooks);
    dlg.exec();
  });
}

void PaleoMainWindow::runFilesImportAt(DataImportService *svc, const QStringList &paths, const QString &kind)
{
  // 多选文件导入：复用文件夹确认表（同一分类/改类型/仍导入/重试语义），
  // 数据源换文件清单。台账/标题用首文件所在目录；sourceArea 回写是目录
  // 专属（PROJECT_FILE_DESIGN），文件清单不 stamp。
  if (!svc || paths.isEmpty() || (kind.isEmpty() && isOffscreen()))
    return;
  auto *wf = folderImportWorkflow();
  if (!wf)
    return;
  const auto session = m_impl->m_projectSvc ? m_impl->m_projectSvc->sessionId() : 0;
  const auto current = importProjectGuard(this, m_impl->m_projectSvc, session);
  wf->previewFilesAsync(
      paths,
      [this, paths, kind, session, current](const QVector<FolderPreviewRow> &preview,
                                    const QString &err) {
        if (!current()) {
          PaleoNotify::warning(this, tr("导入文件"), tr("工程已变化，请重新选择资料。"));
          return;
        }
        if (preview.isEmpty())
        {
          PaleoNotify::warning(this, tr("导入文件"),
                               err.isEmpty() ? tr("所选文件里没有可导入项") : err);
          return;
        }
        confirmFileImport(paths, preview, kind, session);
      });
}

void PaleoMainWindow::confirmFileImport(const QStringList &paths, const QVector<FolderPreviewRow> &preview,
                                        const QString &kind, quint64 session, const FileImportReport &report)
{
  auto *wf = folderImportWorkflow();
  if (!wf || !m_impl->m_projectSvc || paths.isEmpty() || preview.isEmpty())
    return;
  const auto current = importProjectGuard(this, m_impl->m_projectSvc, session);
  if (!current())
    return;
  const QString displayDir = QFileInfo(paths.first()).absolutePath() + QStringLiteral("/") +
                            tr("%n 个所选文件", nullptr, paths.size());
  QDialog dlg(this);
  connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, &dlg, &QDialog::reject);
  bool submitted = false;
  PaleoFolderConfirm::Hooks hooks;
  auto cancelImport = std::make_shared<FolderImportWorkflow::CancelImport>();
  hooks.cancelImport = [cancelImport] { if (*cancelImport) (*cancelImport)(); };
  hooks.importRowWithWell = [wf, current, report, &submitted, dlgPtr = &dlg](const QString &path, const QString &force, const QString &target,
                                const QString &expectedHash) {
    FolderRowResult row;
    if (current()) {
      submitted = true;
      row = wf->importFolderRow(path, force, nullptr, target, expectedHash,
                              !PaleoFolderConfirm::folderImportCopyIntoProject(dlgPtr),
                              PaleoFolderConfirm::folderImportNameOverrides(dlgPtr).value(path));
    } else {
      row.path = path;
      row.outcome = FolderRowResult::Outcome::Failed;
      row.message = tr("工程已变化，请重新选择资料。");
    }
    if (report) report({row}, {}, false);
    return row;
  };
  hooks.importAllWithWells =
      [wf, paths, cancelImport, dlgPtr = &dlg, current, report, &submitted](const QMap<QString, QString> &overrides,
                  const QStringList &forceImportPaths,
                  const QMap<QString, QString> &wellTargets,
                  const QMap<QString, QString> &expectedHashes,
                  const QStringList &skippedPaths,
                  const QStringList &previewedPaths,
                  FolderImportWorkflow::ImportDone done) {
        submitted = true;
        const auto finished = [report, done](const QVector<FolderRowResult> &rows, const QString &error, bool cancelled) {
          if (report) report(rows, error, cancelled);
          if (done) done(rows, error, cancelled);
        };
        if (!current()) {
          finished({}, tr("工程已变化，请重新选择资料。"), false);
          return;
        }
        // 方向 D1：与 runFolderImportAt 同口径——确认时读「复制进工程」
        // 勾选；默认（不勾选）只建索引。
        const bool linkExternal = !PaleoFolderConfirm::folderImportCopyIntoProject(dlgPtr);
        // 确认表「显示名」列：与文件夹导入同一贯通口径。
        *cancelImport = wf->importFiles(paths, overrides, forceImportPaths, finished, wellTargets,
            expectedHashes, skippedPaths, previewedPaths, PaleoFolderConfirm::folderImportNameOverrides(dlgPtr),
            {}, current, linkExternal);
      };
  hooks.importedWellHead = [wf](const QString &rowPath) {
    return wf->importedWellHeadAsset(rowPath);
  };
  hooks.showUnresolved = [this] {
    showPage(QStringLiteral("data"));
    if (auto *page = findChild<DataPage *>())
      page->setUnresolvedFilter(true);
  };
  hooks.previewAsset = [this, current](const QString &assetId) {
    QTimer::singleShot(0, this, [this, assetId, current] {
      if (!current()) return;
      showPage(QStringLiteral("data"));
      if (auto *page = findChild<DataPage *>())
        page->selectAsset(assetId);
      if (m_impl->m_previewTabs)
        m_impl->m_previewTabs->openAsset(assetId);
    });
  };
  auto rows = preview;
  for (auto &row : rows) {
    const auto preferred = ImportSourceDialog::preferredType(kind, row.path, row.displayType);
    if (row.typeEditable && !preferred.isEmpty() && row.typeVocab.contains(preferred)) row.displayType = preferred;
  }
  PaleoFolderConfirm::buildFolderConfirmDialog(&dlg, displayDir, rows, hooks);
  if (dlg.exec() == QDialog::Rejected && !submitted && report) {
    QVector<FolderRowResult> cancelled;
    for (const auto &item : preview) {
      FolderRowResult row;
      row.path = item.path;
      row.classifiedType = item.classifiedType;
      row.outcome = FolderRowResult::Outcome::Skipped;
      cancelled.append(row);
    }
    report(cancelled, {}, true);
  }
}

void PaleoMainWindow::stampSourceArea(const QString &dir,
                                      const QVariantMap &stats)
{
  if (auto *wf = projectOpenWorkflow())
    wf->stampSourceArea(dir, stats);
}

ProjectOpenWorkflow *PaleoMainWindow::projectOpenWorkflow()
{
  return m_impl->m_projectOpenWf;
}

void PaleoMainWindow::setProjectOpenWorkflow(ProjectOpenWorkflow *workflow)
{
  // W2：openPath 编排在 workflow/projectopen（路径判别/新建/sourceArea
  // 回写）；#973 project-open 批改为组装根构造，壳接线只在本 setter 打一次。
  if (m_impl->m_projectOpenWf == workflow)
    return;
  if (m_impl->m_projectOpenWf)
    m_impl->m_projectOpenWf->disconnect(this);
  m_impl->m_projectOpenWf = workflow;
  if (!m_impl->m_projectOpenWf)
    return;
  connect(m_impl->m_projectOpenWf, &ProjectOpenWorkflow::openFailed, this,
          [this](const QString &title, const QString &detail, bool fatal) {
            if (isOffscreen())
              return;
            if (fatal)
              PaleoNotify::critical(this, title, detail);
            else
              PaleoNotify::warning(this, title, detail);
          });
  connect(m_impl->m_projectOpenWf, &ProjectOpenWorkflow::copySourceReviewRequested, this, [this](const QStringList &rows) {
    PaleoNotify::warning(this, tr("工程副本中有旧路径来源"),
      tr("以下来源仍引用原工程中的文件。请在数据页核对并重定位到所需副本（最多列出 20 条）。") + '\n' + rows.join('\n'));
  });
  connect(m_impl->m_projectOpenWf, &ProjectOpenWorkflow::folderImportRequested, this,
          [this](const QString &dir) {
            if (m_impl->m_importSvc)
              runFolderImportAt(m_impl->m_importSvc, dir);
            else if (!isOffscreen())
              PaleoNotify::information(
                  this, tr("从工区文件夹新建"),
                  tr("工程已创建于 %1；导入服务未就绪，请在数据页手动导入该文件夹。")
                      .arg(dir));
          });
}

bool PaleoMainWindow::openPath(const QString &path)
{
  if (path.isEmpty())
    return false;
  // #282：所有走 workflow 的工程切换入口（启动页「从工区文件夹新建」等）
  // 先问当前工程脏状态——取消则原地不动。启动首开（无工程）时为空操作。
  if (!maybeSaveProject())
    return false;
  auto *wf = projectOpenWorkflow();
  if (!wf) {
    paleo::ui::PaleoNotify::statusHint(this, tr("工程打开编排未注入，无法打开工程"), 8000);
    return false;
  }
  return wf->openPath(path);
}

bool PaleoMainWindow::resolveDirtyLayerEdits(QStringList *discardRollback)
{
  if (!m_impl->m_projectSvc || !m_impl->m_projectSvc->project())
    return true;
  if (isOffscreen() && !m_impl->m_projectSaveAsk)
    return true;
  // 枚举/审查细节收在 qgis 封装内——本文件不出现 Qgs 符号（qgis_spread 闸）。
  const auto dirtyEntries = m_impl->m_projectSvc->dirtyEditableVectorLayers();
  QStringList dirtyIds;
  QStringList dirtyNames;
  QHash<QString, QString> paleoIdByLayerId;
  for (const auto &e : dirtyEntries)
  {
    dirtyIds << e.id;
    dirtyNames << e.name;
    paleoIdByLayerId.insert(e.id, e.paleoLayerId);
  }
  if (dirtyIds.isEmpty())
    return true;
  const QString text = tr("以下图层有未保存的编辑：\n%1\n\n继续之前如何处理？")
                           .arg(dirtyNames.join(QLatin1Char('\n')));
  const auto choice =
      m_impl->m_projectSaveAsk
          ? m_impl->m_projectSaveAsk(tr("未保存的编辑"), text)
          : PaleoNotify::askSaveDiscard(this, PaleoNotify::AskIcon::Warning,
                                        tr("未保存的编辑"), text, tr("保存"),
                                        tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  if (choice == PaleoNotify::SaveChoice::Save)
  {
    QStringList saved;
    for (int i = 0; i < dirtyIds.size(); ++i) {
      QString err;
      const auto id = dirtyIds.at(i);
      const bool committed = commitPendingLayer(id, &err);
      if (committed) saved << dirtyNames.at(i);
      if (!committed || needsDraftSaveRetry(paleoIdByLayerId.value(id))) {
        QStringList detail{committed ? statusBar()->currentMessage() : tr("提交失败：%1。%2").arg(dirtyNames.at(i), err)};
        if (!saved.isEmpty()) detail << tr("已提交：%1").arg(saved.join(QStringLiteral("、")));
        if (i + 1 < dirtyIds.size()) detail << tr("尚未提交：%1").arg(dirtyNames.mid(i + 1).join(QStringLiteral("、")));
        PaleoNotify::critical(this, tr("保存编辑失败"), detail.join(QLatin1Char('\n')));
        return false;
      }
    }
  }
  else if (discardRollback) // #1389 放弃只登记不回滚——链全通由 maybeSaveProject 落锤
    *discardRollback = dirtyIds;
  else // 无登记口的直接调用维持就地回滚旧语义
    for (const QString &id : dirtyIds)
    {
      if (m_impl->m_editSvc)
        m_impl->m_editSvc->rollbackEditById(id);
      else
        QgisEditingService::rollbackUnmanagedById(id);
    }
  return true;
}

// #1388/#1389：链全通落锤——图层编辑放弃此刻才回滚（链中取消时几何仍在）。
void PaleoMainWindow::applyLayerEditDiscards(const QStringList &layerIds)
{
  for (const QString &id : layerIds)
  {
    if (m_impl->m_editSvc)
      m_impl->m_editSvc->rollbackEditById(id);
    else
      QgisEditingService::rollbackUnmanagedById(id);
  }
}
