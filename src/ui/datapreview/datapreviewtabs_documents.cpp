// 层：视图
// W4：预览页进中央标签（docs/planning/VIEW_DOCUMENT_TABS_W4_PLAN.md §4.2）。
// 接上 WorkspaceDockDocuments 后，每个预览页登记为 preview:<页键>，自带 QTabWidget 不再用；
// 不接文档类（独立测试环境）时各入口仍是页内标签。资料页归中央区所有、关闭即销毁，
// 销毁后由 documentClosed 收口登记；工作区页（资料图谱）不归文档类所有，关闭只摘标签。
#include "datapreviewtabs.h"
#include "../pages/datagraphpage.h"
#include "../wellcomposite/wellcompositepanel.h"
#include "../workspacedockdocuments.h"

#include <QMenu>
#include <QMetaMethod>
#include <QRegularExpression>
#include <QTabWidget>

#include "datapreviewtabs_internal.h"

using namespace paleo::datapreview_detail;

QString DataPreviewTabs::documentIdPrefix()
{
  return QStringLiteral("preview:");
}

QString DataPreviewTabs::documentIdForAsset(const QString &key)
{
  return documentIdPrefix() + key;
}

QString DataPreviewTabs::assetKeyForDocument(const QString &id)
{
  const QString prefix = documentIdPrefix();
  return id.startsWith(prefix) ? id.mid(prefix.size()) : QString();
}

void DataPreviewTabs::setWorkspaceDocuments(WorkspaceDockDocuments *documents)
{
  if (m_documents == documents)
    return;
  if (m_documents)
    disconnect(m_documents, nullptr, this, nullptr);
  m_documents = documents;
  if (!documents)
    return;
  connect(documents, &WorkspaceDockDocuments::currentChanged, this,
          &DataPreviewTabs::onDocumentCurrentChanged);
  connect(documents, &WorkspaceDockDocuments::documentContextMenuRequested, this,
          [this, documents](const QString &id, const QPoint &globalPos) {
            if (!documents->dockHost())
              showGraphContextMenu(assetKeyForDocument(id), globalPos);
          });
  documents->setTabContextMenuExtender([this](const QString &id, QMenu *menu) {
    const QString key = assetKeyForDocument(id);
    if (key.isEmpty() || key == QLatin1String("project_dashboard") ||
        key == QLatin1String("survey_area") || key == QLatin1String("graph") ||
        key.startsWith(QLatin1String("model-well:"))) {
      return;
    }
    QWidget *page = m_pageOfAsset.value(key);
    const QString version = page ? page->property("previewVersionId").toString() : QString();
    QAction *graph = menu->addAction(tr("查看资料关联图谱"));
    connect(graph, &QAction::triggered, this, [this, key, version] {
      emit graphRequested(key, version);
    });
  });
  connect(documents, &WorkspaceDockDocuments::documentClosed, this, [this](const QString &id) {
    const QString key = assetKeyForDocument(id);
    if (key.isEmpty())
      return;
    if (QWidget *page = m_workspacePages.take(key)) {
      page->hide();
      page->setParent(this); // 工作区页归 DataPage 所有：收回名下，下次 openWorkspace 复用
      return;
    }
    disposeAsset(key); // 资料页已被文档类销毁
  });
}

bool DataPreviewTabs::canRestoreDocumentById(const QString &id) const
{
  const QString key = assetKeyForDocument(id);
  if (key.isEmpty())
    return false;
  if (key == QLatin1String("project_dashboard") || key == QLatin1String("survey_area"))
    return true;
  if (key == QLatin1String("graph"))
    return m_workspacePages.contains(key) ||
           isSignalConnected(QMetaMethod::fromSignal(&DataPreviewTabs::graphRequested));
  if (key.startsWith(QLatin1String("model-well:"))) {
    const QString number = key.mid(11);
    static const QRegularExpression canonical(QStringLiteral("^[1-9][0-9]*$"));
    if (!canonical.match(number).hasMatch())
      return false;
    bool ok = false;
    const qlonglong modelWellId = number.toLongLong(&ok);
    if (!ok || modelWellId <= 0 || QString::number(modelWellId) != number)
      return false;
    return m_doc && !m_doc->entityIdForModelWell(modelWellId).isEmpty();
  }
  if (!m_doc)
    return false;
  CatalogQuery catalog = m_doc->catalogQuery();
  return catalog && catalog->isOpen() && !catalog->assetById(key).id.isEmpty() &&
         !catalog->currentVersion(key).id.isEmpty();
}

bool DataPreviewTabs::openDocumentById(const QString &id)
{
  const QString key = assetKeyForDocument(id);
  if (key.isEmpty())
    return false;
  if (key == QLatin1String("project_dashboard")) {
    openProjectDashboard();
    return m_pageOfAsset.contains(key) &&
           (!m_documents || m_documents->isDocumentOpen(id) || m_tabs->indexOf(m_pageOfAsset.value(key)) >= 0);
  }
  if (key == QLatin1String("survey_area")) {
    openSurveyArea();
    return m_pageOfAsset.contains(key) &&
           (!m_documents || m_documents->isDocumentOpen(id) || m_tabs->indexOf(m_pageOfAsset.value(key)) >= 0);
  }
  if (key == QLatin1String("graph")) {
    if (QWidget *page = m_workspacePages.value(key)) {
      // 关闭后的工作区页仍由 DataPage 持有：重新登记，不能再走 focusPage →
      // openDocument → host opener，否则会递归重入。
      showPageAsDocument(key, page, page->windowTitle().isEmpty() ? tr("资料图谱") : page->windowTitle(), false);
      return !m_documents || m_documents->isDocumentOpen(id) || m_tabs->indexOf(page) >= 0;
    }
    emit graphRequested(QString(), QString());
    QWidget *page = m_workspacePages.value(key);
    return page && (!m_documents || m_documents->isDocumentOpen(id) || m_tabs->indexOf(page) >= 0);
  }
  if (key.startsWith(QLatin1String("model-well:"))) {
    if (!canRestoreDocumentById(id))
      return false;
    const qlonglong modelWellId = key.mid(11).toLongLong();
    const QString entityId = m_doc->entityIdForModelWell(modelWellId);
    const QString name = m_doc->catalogQuery()->entityById(entityId).name;
    openModelWell(modelWellId, name);
    return m_pageOfAsset.contains(key);
  }
  if (!canRestoreDocumentById(id))
    return false;
  openAsset(key);
  return m_pageOfAsset.contains(key);
}

bool DataPreviewTabs::mayCloseDocument(const QString &id)
{
  const QString key = assetKeyForDocument(id);
  if (key.isEmpty())
    return true; // 不是预览文档：不替别人决定
  const QPointer<QWidget> page = m_pageOfAsset.value(key);
  return !page || resolveUnsavedEdits(page);
}

QString DataPreviewTabs::currentAssetKey() const
{
  if (m_documents)
    return assetKeyForDocument(m_documents->currentDocumentId());
  return assetIdAt(m_tabs->currentIndex());
}

bool DataPreviewTabs::activateLastPreview()
{
  if (!m_documents)
    return false;
  const QStringList keys = previewKeys();
  if (keys.isEmpty())
    return false;
  return m_documents->openDocument(documentIdForAsset(keys.last()));
}

QString DataPreviewTabs::currentVersionId() const
{
  QWidget *page = currentPageWidget();
  return page ? page->property("previewVersionId").toString() : QString();
}

QString DataPreviewTabs::previewTitle(const QString &key) const
{
  if (m_documents)
    return m_documents->documentTitle(documentIdForAsset(key));
  QWidget *page = m_pageOfAsset.value(key);
  if (!page)
    page = m_workspacePages.value(key);
  if (!page)
    return QString();
  const int index = m_tabs->indexOf(page);
  return index >= 0 ? m_tabs->tabText(index) : page->windowTitle();
}

QStringList DataPreviewTabs::previewKeys() const
{
  QStringList keys;
  if (!m_documents)
    return keys;
  const QStringList names = m_documents->documentNames();
  for (const QString &name : names) {
    const QString key = assetKeyForDocument(name);
    if (!key.isEmpty())
      keys << key;
  }
  return keys;
}

QWidget *DataPreviewTabs::currentPageWidget() const
{
  if (m_documents)
    return m_pageOfAsset.value(currentAssetKey());
  return m_tabs->currentWidget();
}

int DataPreviewTabs::pageOrder(QWidget *page) const
{
  if (!m_documents)
    return m_tabs->indexOf(page);
  const QStringList keys = previewKeys();
  for (auto it = m_pageOfAsset.cbegin(); it != m_pageOfAsset.cend(); ++it)
    if (it.value() == page)
      return keys.indexOf(it.key());
  for (auto it = m_workspacePages.cbegin(); it != m_workspacePages.cend(); ++it)
    if (it.value() == page)
      return keys.indexOf(it.key());
  return -1;
}

void DataPreviewTabs::showPageAsDocument(const QString &key, QWidget *page, const QString &title,
                                         bool owned, const QIcon &icon)
{
  if (m_documents) {
    m_documents->adoptDocument(documentIdForAsset(key), page, title, owned);
    return;
  }
  const int index = icon.isNull() ? m_tabs->addTab(page, title) : m_tabs->addTab(page, icon, title);
  m_tabs->setVisible(true);
  m_emptyLabel->setVisible(false);
  m_tabs->setCurrentIndex(index);
}

void DataPreviewTabs::focusPage(const QString &key, QWidget *page)
{
  if (m_documents) {
    m_documents->openDocument(documentIdForAsset(key));
    return;
  }
  m_tabs->setCurrentIndex(m_tabs->indexOf(page));
}

void DataPreviewTabs::trackWorkspaceContext(QWidget *widget)
{
  auto *graph = qobject_cast<DataGraphPage *>(widget);
  if (!graph || graph->property("paleo.graphContextTracked").toBool())
    return;
  graph->setProperty("paleo.graphContextTracked", true);
  connect(graph, &DataGraphPage::assetFocusRequested, this, [this, graph](const QString &assetId) {
    m_graphContext.insert(QStringLiteral("assetId"), assetId);
    m_graphContext.insert(QStringLiteral("versionId"), QString());
    m_graphContext.insert(QStringLiteral("entityId"), QString());
    graph->setProperty("paleo.graph.assetId", assetId);
    graph->setProperty("paleo.graph.versionId", QString());
    graph->setProperty("paleo.graph.entityId", QString());
  });
  connect(graph, &DataGraphPage::versionFocusRequested, this,
          [this, graph](const QString &assetId, const QString &versionId) {
    m_graphContext.insert(QStringLiteral("assetId"), assetId);
    m_graphContext.insert(QStringLiteral("versionId"), versionId);
    m_graphContext.insert(QStringLiteral("entityId"), QString());
    graph->setProperty("paleo.graph.assetId", assetId);
    graph->setProperty("paleo.graph.versionId", versionId);
    graph->setProperty("paleo.graph.entityId", QString());
  });
  connect(graph, &DataGraphPage::entityFocusRequested, this, [this, graph](const QString &entityId) {
    m_graphContext.insert(QStringLiteral("assetId"), QString());
    m_graphContext.insert(QStringLiteral("versionId"), QString());
    m_graphContext.insert(QStringLiteral("entityId"), entityId);
    graph->setProperty("paleo.graph.assetId", QString());
    graph->setProperty("paleo.graph.versionId", QString());
    graph->setProperty("paleo.graph.entityId", entityId);
  });
}

void DataPreviewTabs::emitActivePreviewContext(const QString &key, QWidget *page)
{
  QVariantMap context;
  context.insert(QStringLiteral("key"), key);
  QString assetId;
  QString versionId;
  QString entityId;
  if (key == QLatin1String("graph")) {
    assetId = m_graphContext.value(QStringLiteral("assetId")).toString();
    versionId = m_graphContext.value(QStringLiteral("versionId")).toString();
    entityId = m_graphContext.value(QStringLiteral("entityId")).toString();
  } else if (!key.isEmpty() && key != QLatin1String("project_dashboard") &&
             key != QLatin1String("survey_area")) {
    if (key.startsWith(QLatin1String("model-well:"))) {
      if (m_doc)
        entityId = m_doc->entityIdForModelWell(key.mid(11).toLongLong());
    } else {
      assetId = key;
      if (m_doc)
        entityId = m_doc->entityIdForAsset(key);
    }
    if (page)
      versionId = page->property("previewVersionId").toString();
  }
  context.insert(QStringLiteral("assetId"), assetId);
  context.insert(QStringLiteral("versionId"), versionId);
  context.insert(QStringLiteral("entityId"), entityId);
  emit activePreviewContextChanged(context);
}

void DataPreviewTabs::showGraphContextMenu(const QString &key, const QPoint &globalPos)
{
  if (key.isEmpty() || key == QLatin1String("project_dashboard") ||
      key == QLatin1String("survey_area") || key == QLatin1String("graph") ||
      key.startsWith(QLatin1String("model-well:")))
    return;
  QWidget *page = m_pageOfAsset.value(key);
  const QString version = page ? page->property("previewVersionId").toString() : QString();
  QMenu menu(this);
  auto *graph = menu.addAction(tr("查看资料关联图谱"));
  if (menu.exec(globalPos) == graph)
    emit graphRequested(key, version);
}

void DataPreviewTabs::onDocumentCurrentChanged(const QString &id)
{
  syncDetails();
  const QString key = assetKeyForDocument(id);
  if (key.isEmpty()) {
    emitActivePreviewContext(key, nullptr);
    return;
  }
  QWidget *page = m_pageOfAsset.value(key);
  if (key == QLatin1String("graph")) {
    page = m_workspacePages.value(key);
    if (page) {
      page->setProperty("paleo.graph.assetId", m_graphContext.value(QStringLiteral("assetId")));
      page->setProperty("paleo.graph.versionId", m_graphContext.value(QStringLiteral("versionId")));
      page->setProperty("paleo.graph.entityId", m_graphContext.value(QStringLiteral("entityId")));
    }
  } else if (page) {
    focusWellIfNeeded(key, page);
  }
  emitActivePreviewContext(key, page);
  const QString versionId = page ? page->property("previewVersionId").toString() : QString();
  if (!versionId.isEmpty() && key != QLatin1String("graph"))
    emit versionContextChanged(key, versionId);
}

bool DataPreviewTabs::resolveUnsavedEdits(QWidget *page)
{
  if (auto *self = qobject_cast<WellComposite::WellCompositePanel *>(page))
    if (!self->resolveUnsavedEdits())
      return false;
  const auto panels = page->findChildren<WellComposite::WellCompositePanel *>();
  for (auto *panel : panels)
    if (!panel->resolveUnsavedEdits())
      return false;
  return true;
}

void DataPreviewTabs::disposeAsset(const QString &assetId)
{
  if (!m_pageOfAsset.contains(assetId))
    return;
  const QString chosenVersionId = m_chosenVersionOfAsset.value(assetId);
  // I4：typed 导航挂起回执随页关闭收口（cancelled——晚到的解码结果无人等待，不产生第二终态）。
  dropNavigationWatch(assetId, QStringLiteral("cancelled"), tr("预览页面已关闭"));
  m_pageOfAsset.remove(assetId);
  clearDetails(assetId);
  m_wellEntityOfAsset.remove(assetId);
  m_titleSuffixOfAsset.remove(assetId);
  m_chosenVersionOfAsset.remove(assetId);
  forgetWellDisplay(assetId); // K2：视图代次作废，旧句柄不再可解析
  // D1：标签关掉即释放该资产的索引缓存（持有文件句柄级状态）与世代号；进行中的解码任务请求取消。
  if (m_doc) {
    // 外链 SHA 失配负缓存与正向已验缓存同口径：关标签即清，重开按当前源文件重新复验
    // （否则源文件恢复原字节后重开仍被旧失配短路，见 externalShaGateError）。
    CatalogQuery catalog = m_doc->catalogQuery();
    if (catalog)
      m_shaFailedOfVersion.remove(catalog->currentVersion(assetId).id);
    m_doc->releaseSection(assetId, this);
    m_doc->releaseLas(assetId, this);
  }
  if (!chosenVersionId.isEmpty())
    m_shaFailedOfVersion.remove(chosenVersionId);
  m_pendingSection.remove(assetId);
  m_pendingLas.remove(assetId);
}
