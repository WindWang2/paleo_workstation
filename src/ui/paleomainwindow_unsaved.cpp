// 层：视图
// paleomainwindow_unsaved — 未保存编辑的收口询问：切工程 / 关闭前依次结算簇补丁
// 草稿、相图草稿、井预览 TOP 编辑与地震解释会话（由 paleomainwindow.cpp 的保存
// 守卫逐项调用）。四个 resolve* 函数逐字平移自 paleomainwindow_workbench.cpp，
// 行为守恒——#1185 接入簇补丁检查器后该文件到 1002 行，超 ui_size 闸 1000 行
// 上限。这段不碰画布，故不随 workbench 的 Qgs 直连入册。私有成员访问经
// paleomainwindow.h 的成员函数声明（同 #473 拆分段先例）。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ui/docking/shellwidgetregistry.h"

#include "faults/faultmanagerpanel.h"
#include "notifications/paleonotify.h"
#include "pages/mappingworkbenchpage.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "host/ipaleoview.h"
#include "host/viewregistry.h"
#include "services/workspace/viewdescriptor.h"
#include "workflow/seismicsectionobjectcontroller.h"
#include "wellcomposite/wellcompositepanel.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "seismic3d/seismic3dview.h"
#include "workbench/clusterpatchinspector.h"
#include "workspacedockdocuments.h"
#include "seismic3d/seismic3dviewpanel.h"
#include "layout/mapbookpanel.h"
#include "faciesmapping/faciesmappingpanel.h"
#include "propertymodel/propertymodelpanel.h"

#include <QCoreApplication>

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
  auto *dock = m_impl->m_seismicSectionDock;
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
        m_impl->m_wellSectionSaveAsk
            ? m_impl->m_wellSectionSaveAsk(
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
      if (!writeWellSectionEdits(wsView->panel(), sid).hasValue())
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

bool PaleoMainWindow::canRestoreSeismicSectionTab(const QString &sectionId) const {
  const QString sid = sectionId.trimmed();
  if (sid.isEmpty() || !m_impl->m_viewRegistry ||
      !m_impl->m_viewRegistry->contains(QString::fromLatin1(paleo::workspace::ViewTypeIds::kSeismicSection)))
    return false;
  if (auto *ctl = QCoreApplication::instance()
                      ? QCoreApplication::instance()
                            ->findChild<paleo::seismicobj::SeismicSectionObjectController *>()
                      : nullptr) {
    return ctl->sectionById(sid) != nullptr;
  }
  return true;
}

bool PaleoMainWindow::openSeismicSectionTabDocument(const QString &docId) {
  const QString prefix = QStringLiteral("seismic_section:");
  if (!docId.startsWith(prefix) || !m_impl->m_workspaceDocuments)
    return false;
  const QString sid = docId.mid(prefix.size());
  if (!canRestoreSeismicSectionTab(sid))
    return false;
  triggerCommand(QStringLiteral("view.openSeismicSectionTab"),
                 QVariantMap{{QStringLiteral("sectionId"), sid}});
  return m_impl->m_workspaceDocuments->isDocumentOpen(docId);
}

void PaleoMainWindow::wireExtraDocumentHosts(WorkspaceDockDocuments::Host &host) {
  const auto isSeismicDoc = [](const QString &id) {
    return id.startsWith(QLatin1String("seismic_section:"));
  };
  const auto panelDocumentFor = [this](const QString &id) -> QPair<QWidget *, QString> {
    if (id == QLatin1String("seismic3dDock"))
      return {m_impl->m_seismic3dView ? static_cast<QWidget *>(m_impl->m_seismic3dView) : findChild<QWidget *>(QStringLiteral("seismic3dPanel")), tr("三维地震视口 (3D)")};
    if (id == QLatin1String("wellSectionDock"))
      return {m_impl->m_wellSectionView ? static_cast<QWidget *>(m_impl->m_wellSectionView) : static_cast<QWidget *>(m_impl->m_wellSectionPanel), tr("连井剖面")};
    if (id == QLatin1String("seismicSectionDock"))
      return {m_impl->m_seismicSectionDock ? m_impl->m_seismicSectionDock->contentWidget() : nullptr, tr("地震剖面 / 井震综合")};
    if (id == QLatin1String("mapBookDock"))
      return {m_impl->m_mapBookPanel, tr("地图册")};
    if (id == QLatin1String("faciesMappingDock"))
      return {m_impl->m_faciesMappingPanel, tr("相图合成")};
    if (id == QLatin1String("propertyModelDock"))
      return {m_impl->m_propModelPanel ? static_cast<QWidget *>(m_impl->m_propModelPanel) : findChild<QWidget *>(QStringLiteral("propertyModelPanel")), tr("属性建模")};
    if (id == QLatin1String("faultPanelDock"))
      return {m_impl->m_faultPanel, tr("断层解释")};
    if (id == QLatin1String("errorHistoryDock"))
      return {m_impl->m_errorHistoryPanel.data(), tr("错误历史")};
    return {nullptr, {}};
  };
  const auto canOpen0 = host.canOpenDocument;
  const auto open0 = host.openDocument;
  const auto close0 = host.mayClose;
  host.canOpenDocument = [this, isSeismicDoc, panelDocumentFor, canOpen0](const QString &id) {
    if (panelDocumentFor(id).first != nullptr)
      return true;
    if (isSeismicDoc(id))
      return canRestoreSeismicSectionTab(id.mid(QStringLiteral("seismic_section:").size()));
    return canOpen0 ? canOpen0(id) : false;
  };
  host.openDocument = [this, isSeismicDoc, panelDocumentFor, open0](const QString &id) {
    const auto panelDoc = panelDocumentFor(id);
    if (panelDoc.first != nullptr && m_impl->m_workspaceDocuments) {
      const bool ok = m_impl->m_workspaceDocuments->adoptDocument(id, panelDoc.first, panelDoc.second, false);
      if (ok) {
        if (auto *view = dynamic_cast<paleo::workspace::IPaleoView *>(panelDoc.first))
          m_impl->m_workspaceDocuments->setDocumentViewType(id, view->viewTypeId());
        if (m_impl->m_workbenchShell) {
          paleo::workspace_shell::hideEmbeddedViewChrome(panelDoc.first);
          if (auto *dock = m_impl->m_seismicSectionDock; dock && panelDoc.first == dock->contentWidget())
            dock->setEmbeddedStatusBarVisible(false);
        }
      }
      return ok;
    }
    if (isSeismicDoc(id))
      return openSeismicSectionTabDocument(id);
    return open0 ? open0(id) : false;
  };
  host.mayClose = [this, close0](const QString &id) {
    if (close0 && !close0(id))
      return false;
    if (!id.startsWith(QLatin1String("well_section:")) && m_impl->m_workspaceDocuments)
      return resolveCompositePaneClose(id, m_impl->m_workspaceDocuments->documentContent(id));
    return true;
  };
}
