// 层：视图
// W4：预览页进中央标签（docs/planning/VIEW_DOCUMENT_TABS_W4_PLAN.md §4.2）。
// 接上 WorkspaceDockDocuments 后，每个预览页登记为 preview:<页键>，自带 QTabWidget 不再用；
// 不接文档类（独立测试环境）时各入口仍是页内标签。资料页归中央区所有、关闭即销毁，
// 销毁后由 documentClosed 收口登记；工作区页（资料图谱）不归文档类所有，关闭只摘标签。
#include "datapreviewtabs.h"
#include "../wellcomposite/wellcompositepanel.h"
#include "../workspacedockdocuments.h"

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
  m_documents = documents;
  if (!documents)
    return;
  connect(documents, &WorkspaceDockDocuments::currentChanged, this,
          &DataPreviewTabs::onDocumentCurrentChanged);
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

bool DataPreviewTabs::openDocumentById(const QString &id)
{
  const QString key = assetKeyForDocument(id);
  if (key.isEmpty())
    return false; // 不是预览文档
  if (key == QLatin1String("project_dashboard")) {
    openProjectDashboard();
    return true;
  }
  if (key == QLatin1String("survey_area")) {
    openSurveyArea();
    return true;
  }
  openAsset(key); // 资料页：没有目录或资产不存在时开不出来
  return m_pageOfAsset.contains(key);
}

bool DataPreviewTabs::mayCloseDocument(const QString &id)
{
  const QString key = assetKeyForDocument(id);
  if (key.isEmpty())
    return true; // 不是预览文档：不替别人决定
  QWidget *page = m_pageOfAsset.value(key);
  return !page || resolveUnsavedEdits(page);
}

QString DataPreviewTabs::currentAssetKey() const
{
  if (m_documents)
    return assetKeyForDocument(m_documents->currentDocumentId());
  return assetIdAt(m_tabs->currentIndex());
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

void DataPreviewTabs::onDocumentCurrentChanged(const QString &id)
{
  const QString key = assetKeyForDocument(id);
  QWidget *page = m_pageOfAsset.value(key);
  if (!page)
    return; // 工作区页（资料图谱）没有井高亮和版本上下文
  focusWellIfNeeded(key, page);
  syncDetails();
  const QString versionId = page->property("previewVersionId").toString();
  if (!versionId.isEmpty())
    emit versionContextChanged(key, versionId); // 数据列表跟随当前预览的版本（原页内标签接线）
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
    m_doc->releaseSection(assetId, this);
    m_doc->releaseLas(assetId, this);
  }
  m_pendingSection.remove(assetId);
  m_pendingLas.remove(assetId);
}
