// 层：视图
// paleomainwindow_unsaved — 未保存编辑的收口询问：切工程 / 关闭前依次结算簇补丁
// 草稿、相图草稿、井预览 TOP 编辑与地震解释会话（由 paleomainwindow.cpp 的保存
// 守卫逐项调用）。四个 resolve* 函数逐字平移自 paleomainwindow_workbench.cpp，
// 行为守恒——#1185 接入簇补丁检查器后该文件到 1002 行，超 ui_size 闸 1000 行
// 上限。这段不碰画布，故不随 workbench 的 Qgs 直连入册。私有成员访问经
// paleomainwindow.h 的成员函数声明（同 #473 拆分段先例）。
#include "paleomainwindow.h"
#include "ui/docking/shellwidgetregistry.h"

#include "notifications/paleonotify.h"
#include "pages/mappingworkbenchpage.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "host/ipaleoview.h"
#include "wellcomposite/wellcompositepanel.h"
#include "wellsection/wellsectionview.h"
#include "workbench/clusterpatchinspector.h"
#include "workspace/compositeviewtab.h"
#include "workspacedockdocuments.h"

bool PaleoMainWindow::resolveClusterDrafts() {
  auto *panel = findChild<ClusterPatchInspector *>();
  return !panel || panel->resolveDrafts();
}

bool PaleoMainWindow::resolveFaciesDrafts() {
  const auto pages = findChildren<MappingWorkbenchPage *>();
  for (auto *page : pages)
    if (page && !page->resolveFaciesDrafts())
      return false;
  return true;
}

bool PaleoMainWindow::resolveCompositeEdits() {
  QList<WellComposite::WellCompositePanel *> dirty;
  for (auto *panel : paleo::docking::ShellWidgetRegistry::findAllIn<WellComposite::WellCompositePanel>(
           this, QStringLiteral("wellCompositePanel")))
    if (panel && panel->hasUnsavedDerivedEdits())
      dirty << panel;
  if (dirty.isEmpty())
    return true;
  const auto choice = PaleoNotify::askSaveDiscard(
      this, PaleoNotify::AskIcon::Question, tr("TOP 编辑尚未保存"),
      tr("有 %1 个井预览包含未保存的 TOP 编辑。").arg(dirty.size()),
      tr("保存派生"), tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  if (choice == PaleoNotify::SaveChoice::Save)
    for (auto *panel : dirty)
      if (!panel->saveDerived())
        return false;
  return true;
}

bool PaleoMainWindow::resolveInterpretationEdits() {
  auto *dock = m_seismicSectionDock;
  if (!dock || !dock->hasUnsavedInterpretation())
    return true;
  const auto choice = PaleoNotify::askSaveDiscard(
      this, PaleoNotify::AskIcon::Warning, tr("地震解释尚未保存"),
      tr("剖面拾取未能写入磁盘。关闭或切换工程前是否重试保存？"),
      tr("保存"), tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  if (choice == PaleoNotify::SaveChoice::Save) {
    QString err;
    if (!dock->saveInterpretationSession(&err)) {
      PaleoNotify::warning(this, tr("会话保存失败"),
                           err.isEmpty() ? tr("解释拾取仍未写入。") : err);
      return false;
    }
  }
  return true;
}

bool PaleoMainWindow::resolveCompositePaneClose(const QString & /*paneId*/, QWidget *content) {
  if (!content)
    return true;
  QList<WellSectionView *> wsViews;
  if (auto *selfWs = qobject_cast<WellSectionView *>(content))
    wsViews << selfWs;
  else
    wsViews = content->findChildren<WellSectionView *>();
  for (WellSectionView *wsView : wsViews) {
    if (!wsView || !wsView->isDirty())
      continue;
    const auto choice =
        m_wellSectionSaveAsk
            ? m_wellSectionSaveAsk(
                  tr("连井剖面尚未保存"),
                  tr("井序、连线改接或深度域未能写入磁盘。关闭或切换工程前是否重试保存？"))
            : PaleoNotify::askSaveDiscard(
                  this, PaleoNotify::AskIcon::Warning, tr("连井剖面尚未保存"),
                  tr("井序、连线改接或深度域未能写入磁盘。关闭或切换工程前是否重试保存？"),
                  tr("保存"), tr("放弃"), tr("取消"));
    if (choice == PaleoNotify::SaveChoice::Cancel)
      return false;
    if (choice == PaleoNotify::SaveChoice::Save) {
      const QString sid =
          wsView->boundSectionId().isEmpty() ? QStringLiteral("default") : wsView->boundSectionId();
      QString err;
      if (!writeWellSectionEdits(wsView->panel(), sid, &err))
        return false;
      wsView->setEditsDirty(false);
    }
  }
  if (auto *view = dynamic_cast<paleo::workspace::IPaleoView *>(content)) {
    if (!qobject_cast<WellSectionView *>(content) && !view->mayClose())
      return false;
    return true;
  }
  for (auto *panel : content->findChildren<WellComposite::WellCompositePanel *>())
    if (panel && !panel->resolveUnsavedEdits())
      return false;
  return true;
}

bool PaleoMainWindow::resolveCompositeTabClose(const QString &docId) {
  const QString prefix = QStringLiteral("composite:");
  if (!docId.startsWith(prefix) || !m_workspaceDocuments)
    return true;
  auto *tab = qobject_cast<CompositeViewTab *>(m_workspaceDocuments->documentContent(docId));
  return !tab || tab->canCloseAllPanes();
}

void PaleoMainWindow::wireExtraDocumentHosts(WorkspaceDockDocuments::Host &host) {
  const auto close0 = host.mayClose;
  host.mayClose = [this, close0](const QString &id) {
    if (id.startsWith(QLatin1String("composite:")))
      return resolveCompositeTabClose(id);
    return close0 ? close0(id) : true;
  };
}
