// 层：视图
#include "datapreviewtabs.h"
#include "../mapoutputtitle_internal.h"
#include "domain/mapproductcaption.h"

#include "../paleotheme.h" // DESIGN.md token 出口（颜色/字阶/活体样式共用）
#include "../paleoicons.h" // 角落最大化/还原自绘图标

#include "../../catalog/datacatalog.h"
#include "../../domain/seismic/nicestep.h"
#include "../../domain/wellrecords.h"     // WellTopRecord/TimeDepthTable（domain 纯数据）
#include "../../domain/sectiontrace.h"    // SegyTrace/SegySectionGrid（domain 纯数据）
#include "../../io/lasdoc.h"              // LasCurve（白名单：数据模型）
#include "../../services/previewdoc.h"    // 唯一数据门面——解析/解码/SHA/PDF 编排全经它（W1）
#include "../../services/seismictaskservice.h" // 瓦片渐进时间片信号（timeSliceTileReady 路由）
#include "../../services/sectiondoc.h"   // SectionDoc 完整定义（方向 59 拆细头；onSectionReady 触碰成员）
#include "../../services/welllogset.h"    // 井曲线并集（综合柱状图；只读 ~C 头）
#include "../../services/paleotaskservice.h" // PaleoTask 进度/取消（地震转码区）
#include "../seismic3d/seismic3dviewpanel.h"
#include "../seismicsection/seismicsectioncanvas.h"
#include "../wellcomposite/wellcompositepanel.h"

#include "../decorations/paleodecorations.h"
#include "previewhistogramwidget.h"
#include "previewmappage.h"
#include "previewmapstates.h"
#include "previewprofilepanel.h"
#include "previewtocpanel.h"
#include "../../qgis/factorcontour.h"
#include "../../qgis/previewrasteranalysis.h"
#include "../../qgis/projectmapreference.h"
#include <qgsmapcanvas.h>
#include <qgslayertreemapcanvasbridge.h>
#include <qgslayertree.h>
#include <qgsmaptoolpan.h>
#include <qgsproject.h>
#include <qgsrasterbandstats.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsrastershader.h>
#include <qgscolorrampshader.h>
#include <qgscolorrampimpl.h>
#include <qgssinglebandpseudocolorrenderer.h>
#include <qgsrubberband.h>
#include <qgsexpression.h>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>
#include <qgsfields.h>
#include <qgscategorizedsymbolrenderer.h>
#include <qgssinglesymbolrenderer.h>
#include <qgssymbol.h>
#include <qgsfillsymbol.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgslinesymbol.h>
#include <qgspallabeling.h>
#include <qgsvectorlayerlabeling.h>
#include <qgstextbuffersettings.h>
#include <QButtonGroup>
#include <QTimer>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFileInfo>
#include <QHeaderView>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QToolButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>
#include <limits>

// ---------------------------------------------------------------------------
// §4 状态文案与九类资产面板。DESIGN.md dock 面板 tokens：
// surface #FFFFFF、border #DFE5EC、text #24303E、text-muted #5D6E80、8pt captions；
// 数值列 JetBrains Mono 9pt 右对齐；语义色 #F29900(警告)/#E53935(失败)。
// ---------------------------------------------------------------------------
#include "datapreviewtabs_internal.h"
#include "../workspacedockdocuments.h" // W4：接上文档类后预览页进中央标签
// 匿名命名空间已抽成内部头（方向20 轮4）——用 using 引入，避免给 300+ 处
// 调用点逐个加限定（那会把纯机械改动铺满 diff，掩盖真正的结构变更）。
using namespace paleo::datapreview_detail;

// T27 中文化：coordinate_status 枚举 → §4 计划文案。untransformed 用与
// 状态栏/PDF 页脚同一句「工程坐标 · 米 · 未投影」；invalid/missing 用
// 「坐标无效」「没有坐标」，仍 text-muted（#5D6E80）。
QString DataPreviewTabs::coordinateStatusText(const QString &status)
{
  if (status == QLatin1String("ok"))
    return tr("坐标有效");
  if (status == QLatin1String("untransformed"))
    return tr("工程坐标 · 米 · 未投影");
  if (status == QLatin1String("invalid"))
    return tr("坐标无效");
  return tr("没有坐标"); // missing / 空 / 未知
}

void DataPreviewTabs::setHorizonOnMap(const QString &layerId, bool on)
{
  // T29 双向同步：所有绑到该 layerId 的「在地图上显示」按钮跟随图层可见性。
  auto buttons = findChildren<QPushButton *>(QStringLiteral("showOnMapBtn"));
  if (m_detailsHost)
    buttons.append(m_detailsHost->findChildren<QPushButton *>(QStringLiteral("showOnMapBtn")));
  for (QPushButton *btn : buttons)
    if (btn->property("layerId").toString() == layerId)
    {
      btn->setProperty("onMap", on);
      btn->setText(on ? tr("已在地图上") : tr("在地图上显示"));
    }
}

DataPreviewTabs::DataPreviewTabs(QWidget *parent)
  : QWidget(parent)
{
  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  m_tabs = new QTabWidget(this);
  m_tabs->setObjectName(QStringLiteral("dataPreviewTabs"));
  m_tabs->setTabsClosable(true);
  m_tabs->setUsesScrollButtons(true); // T32：标签超宽滚动，不挤压
  m_tabs->setAccessibleName(tr("预览"));
  // dock 面板样式（DESIGN.md）：无工作流蓝下划线，安静边框；活体跟随主题。
  PaleoTheme::applyThemedStyleSheet(m_tabs, [] {
    const PaleoTheme::ThemeTokens &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
        "QTabWidget::pane { border: 1px solid %1; background: %2; top: -1px; }"
        "QTabBar::tab { padding: {spacing.xs}px {spacing.md}px; color: %3; border: 1px solid %1;"
        " border-bottom: none; background: %2; }"
        "QTabBar::tab:selected { color: %4; font-weight: 600; }"))
        .arg(qssHex(t.border), qssHex(t.surface), qssHex(t.textMuted), qssHex(t.text));
  });
  connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
    const QString assetId = assetIdAt(index);
    if (!assetId.isEmpty())
      closeAssetTab(assetId);
    else if (auto *page = m_tabs->widget(index); page && page->property("paleo.workspacePage").toBool()) {
      m_tabs->removeTab(index); page->hide(); page->setParent(this);
      if (!m_tabs->count()) { m_tabs->hide(); m_emptyLabel->show(); }
    }
  });
  connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
    const QString key = assetIdAt(index);
    QWidget *page = m_tabs->widget(index);
    if (index >= 0)
      focusWellIfNeeded(key, page);
    syncDetails();
    emitActivePreviewContext(key, page);
    emit activePreviewCaptionChanged(page && page->property("workspaceCaption").isValid()
        ? page->property("workspaceCaption").toString() : m_tabs->tabText(index),
        page ? page->property("workspaceCaptionDetail").toString() : QString());
  });
  m_tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_tabs->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
    const int index = m_tabs->tabBar()->tabAt(point);
    showGraphContextMenu(assetIdAt(index), m_tabs->tabBar()->mapToGlobal(point));
  });
  // D7 最大化 affordance：右上角 checkable 钮，切换时只发意图信号——实际
  // 分栏尺寸由 shell 决定。空态时 tabs 隐藏，按钮随之隐藏。
  auto *maxBtn = new QToolButton(m_tabs);
  maxBtn->setObjectName(QStringLiteral("previewMaxButton"));
  maxBtn->setCheckable(true);
  maxBtn->setText(tr("最大化预览"));
  maxBtn->setAccessibleName(tr("最大化预览"));
  maxBtn->setToolTip(tr("暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）"));
  // QGIS 主题没有最大化/还原语义——PaleoIcons 自绘，随勾选态切换。
  maxBtn->setIcon(PaleoIcons::maximize());
  maxBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  connect(maxBtn, &QToolButton::toggled, this, [this, maxBtn](bool on) {
    maxBtn->setText(on ? tr("还原预览") : tr("最大化预览"));
    maxBtn->setIcon(on ? PaleoIcons::restore() : PaleoIcons::maximize());
    maxBtn->setToolTip(on ? tr("恢复最大化前的面板布局") : tr("暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）"));
    emit previewMaximizeToggled(on);
  });
  m_tabs->setCornerWidget(maxBtn, Qt::TopRightCorner);
  lay->addWidget(m_tabs);

  m_emptyLabel = stateLabel(tr("还没有打开的预览 — 从顶部导入数据，再在左侧列表选择一条数据"), this);
  m_emptyLabel->setObjectName(QStringLiteral("previewEmptyLabel"));
  lay->addWidget(m_emptyLabel);
  m_tabs->setVisible(false);
}

void DataPreviewTabs::releaseDocRequestKeys()
{
  if (!m_doc)
    return;
  // 请求按资产键控且只会从已开页/在途请求产生；两者并集覆盖完成态缓存句柄。
  // release* 带 this consumer，共享门面下不会收口其他消费者的同资产请求。
  QSet<QString> requestKeys;
  for (const QString &assetId : m_pageOfAsset.keys())
    requestKeys.insert(assetId);
  for (const QString &assetId : m_pendingSection.keys())
    requestKeys.insert(assetId);
  for (const QString &assetId : m_pendingLas.keys())
    requestKeys.insert(assetId);
  for (const QString &assetId : requestKeys)
  {
    m_doc->releaseSection(assetId, this);
    m_doc->releaseLas(assetId, this);
  }
  m_pendingSection.clear();
  m_pendingLas.clear();
}

DataPreviewTabs::~DataPreviewTabs()
{
  releaseDocRequestKeys(); // #973 批5：共享门面下视图析构只收口本消费者请求键
}

void DataPreviewTabs::setDetailsHost(QWidget *host)
{
  m_detailsHost = host;
  syncDetails();
}

void DataPreviewTabs::clearDetails(const QString &assetId)
{
  if (auto old = m_detailsOfAsset.take(assetId)) {
    old->hide();
    old->setParent(nullptr);
    old->deleteLater();
  }
  syncDetails();
}

void DataPreviewTabs::syncDetails()
{
  const QString active = currentAssetKey();
  bool any = false;
  for (auto it = m_detailsOfAsset.cbegin(); it != m_detailsOfAsset.cend(); ++it)
    if (it.value()) {
      const bool show = it.key() == active;
      it.value()->setVisible(show);
      any |= show;
    }
  if (m_detailsHost)
    m_detailsHost->setVisible(any);
}


void DataPreviewTabs::setDocService(PreviewDocService *doc)
{
  // #973 批5：门面只能由组装根/测试组装点显式持有后注入；本组件不自建。
  attachDoc(doc);
}

// 瓦片渐进时间片路由：服务信号是广播的，按「画布 → (工作区, 采样号, 世代号)」
// 登记表逐项匹配，只贴都对上的那一块画布。工作区或原生 SEG-Y 路径用于区分资产，
// 世代号用于拒绝同一采样号重新请求前的迟到瓦片。
void DataPreviewTabs::connectTiledTileRoute(seismic::SeismicTaskService *tileService)
{
  if (!tileService || m_tiledSignalService == tileService)
    return; // 每服务只接一次；门面重挂（换服务实例）时自动重接
  m_tiledSignalService = tileService;
  connect(tileService, &seismic::SeismicTaskService::timeSliceTileReady, this,
          [this](const seismic::SeismicTimeTile &tile) {
            if (!tile.image)
              return;
            for (const TiledTarget &t : m_tiledTargets)
            {
              if (!t.canvas || t.workspace != tile.datasetPath ||
                  t.sampleIndex != tile.sampleIndex || t.generation != tile.generation)
                continue;
              auto *canvas = qobject_cast<seismic::SeismicSectionCanvas *>(t.canvas.data());
              if (canvas)
                canvas->appendTimeSliceTile(*tile.image, tile.x, tile.y);
              break; // 同一画布只会登记一条世代表
            }
          });
}

// 登记本次瓦片请求的画布身份：同画布的新请求顶替旧登记，不同画布（另一地震
// 标签页）各登记一条；已销毁画布的登记顺手回收（迟到瓦片不会误贴）。
void DataPreviewTabs::registerTiledTarget(QWidget *canvas, const QString &workspace,
                                          int sampleIndex, quint64 generation)
{
  bool registered = false;
  for (TiledTarget &t : m_tiledTargets)
  {
    if (!t.canvas)
      continue;
    if (t.canvas == canvas)
    {
      t.workspace = workspace;
      t.sampleIndex = sampleIndex;
      t.generation = generation;
      registered = true;
    }
  }
  if (!registered)
    m_tiledTargets.append({canvas, workspace, sampleIndex, generation});
  for (int i = m_tiledTargets.size() - 1; i >= 0; --i)
    if (!m_tiledTargets[i].canvas)
      m_tiledTargets.removeAt(i);
}

void DataPreviewTabs::unregisterTiledTarget(QWidget *canvas)
{
  for (int i = m_tiledTargets.size() - 1; i >= 0; --i)
    if (!m_tiledTargets[i].canvas || m_tiledTargets[i].canvas == canvas)
      m_tiledTargets.removeAt(i);
}

void DataPreviewTabs::attachDoc(PreviewDocService *doc)
{
  if (m_doc == doc)
    return;
  if (m_doc)
  {
    disconnect(m_doc, nullptr, this, nullptr); // 先摘旧接线：换绑取消不再回报本视图
    // #973 批5：换绑不再靠销毁私有兜底实例隐式收尾。共享门面场景下只收口
    // 本消费者在旧实例上的请求键；其他消费者的同资产请求不受影响。
    releaseDocRequestKeys();
  }
  if (m_catalogForTitles)
    disconnect(m_catalogForTitles.get(), nullptr, this, nullptr);
  m_catalogForTitles.clear();
  m_doc = doc;
  if (!m_doc)
    return;
  if (m_taskSvc && !m_doc->taskService())
    m_doc->setTaskService(m_taskSvc); // 接线顺序无关：只在门面未配置时补齐；共享执行器不被消费者覆盖/清空
  // 测线解码结果（D1/T23）：陈旧结果已在服务内按世代号丢弃。A-W2：共享
  // 门面的结果信号尾带 consumer 标签——只认领本标签页的请求；匿名（0）
  // 或其他消费者的回包都不串收（别的视图读同资产另一条线互不影响）。
  const quint64 self = PreviewDocService::consumerTag(this);
  const auto ownResult = [self](quint64 consumer) { return consumer == self; };
  connect(m_doc, &PreviewDocService::seismicSectionReady, this,
          [this, ownResult](const QString &assetId,
                            const PreviewDocService::SectionDoc &doc,
                            quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onSectionReady(assetId, doc);
          });
  connect(m_doc, &PreviewDocService::seismicSectionImageReady, this,
          [this, ownResult](const QString &assetId,
                            const PreviewDocService::SectionDoc &doc,
                            quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onSectionReady(assetId, doc);
          });
  connect(m_doc, &PreviewDocService::seismicSectionFailed, this,
          [this, ownResult](const QString &assetId, const QString &reason,
                            quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onSectionFailed(assetId, reason);
          });
  connect(m_doc, &PreviewDocService::seismicSectionCancelled, this,
          [this, ownResult](const QString &assetId, quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onSectionFailed(assetId, tr("已取消"));
          });
  // F1（goal/perf-systematize 簇2）：LAS 数据行异步填充结果（key=assetId；
  // 陈旧结果已在服务内按世代号丢弃）。consumer 标签同上（A-W2）。
  connect(m_doc, &PreviewDocService::lasReady, this,
          [this, ownResult](const QString &key, const QStringList &names,
                            const QList<LasCurve> &curves, quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onLasReady(key, names, curves);
          });
  connect(m_doc, &PreviewDocService::lasFailed, this,
          [this, ownResult](const QString &key, const QString &reason,
                            quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onLasFailed(key, reason);
          });
  connect(m_doc, &PreviewDocService::lasCancelled, this,
          [this, ownResult](const QString &key, quint64 consumer) {
            if (!ownResult(consumer))
              return;
            onLasFailed(key, tr("已取消"));
          });
  // B 包 staleness-lite：stale 标记可能来自其它标签的 sha 复验或上游版本
  // 取代——catalog 任一变更后重算已开标签的「过时」徽标（GUI 线程直连，
  // 不必重建标签）。换绑服务时先断旧 catalog（上面已断）。
  m_catalogForTitles = m_doc->catalogQuery();
  if (m_catalogForTitles)
    connect(m_catalogForTitles.get(), &DataCatalog::changed, this, [this]() {
      for (auto it = m_pageOfAsset.constBegin(); it != m_pageOfAsset.constEnd(); ++it)
        updateTabTitle(it.key());
    });
  // I4：typed 导航回执路由（门面重挂时随上面的 disconnect 一并重接）。
  wireNavigationOutcomeRoutes();
}

void DataPreviewTabs::setTaskService(PaleoTaskService *svc)
{
  m_taskSvc = svc;
  if (m_doc && svc && !m_doc->taskService())
    m_doc->setTaskService(svc); // 共享门面执行器归组装点配置：消费者只补空缺，不覆盖/清空
}

void DataPreviewTabs::setProject(QgsProject *project)
{
  m_project = project;
  // 测区页可能早于工程落成（无工程/打开途中测区节点仍可双击）——工程落地
  // 后已开页补一次重建，否则永久停在降级态（0 井、默认 10×10 范围、无底图
  // 克隆）。延迟到本轮 projectOpened 槽链跑完（catalog 由 AppContext 槽先行
  // 打开）；激活式重建会切当前页，恢复回原选中避免工程打开顺带抢焦。
  if (project && m_pageOfAsset.contains(QStringLiteral("survey_area")))
    QTimer::singleShot(0, this, [this] {
      // QPointer：当前页若就是被重建的测区页会随删除自动置空——
      // 跳过恢复，新页保持当前；其他页则指针仍有效，可安全恢复。
      const QPointer<QWidget> keep = currentPageWidget();
      const QString keepKey = currentAssetKey();
      openSurveyArea();
      if (keep)
        focusPage(keepKey, keep);
    });
}

int DataPreviewTabs::tabCount() const
{
  return m_documents ? previewKeys().size() : m_tabs->count();
}

void DataPreviewTabs::openWorkspace(QWidget *widget, const QString &title)
{
  if (!widget) return;
  widget->setProperty("paleo.workspacePage", true);
  if (m_documents) { // 资料图谱：控件归 DataPage 所有，只借挂进中央区
    trackWorkspaceContext(widget);
    m_graphContext = QVariantMap{{QStringLiteral("assetId"), widget->property("paleo.graph.assetId")},
                                 {QStringLiteral("versionId"), widget->property("paleo.graph.versionId")},
                                 {QStringLiteral("entityId"), widget->property("paleo.graph.entityId")}};
    m_workspacePages.insert(QStringLiteral("graph"), widget);
    showPageAsDocument(QStringLiteral("graph"), widget, title, false);
    return;
  }
  int index = m_tabs->indexOf(widget);
  if (index < 0) index = m_tabs->addTab(widget, title);
  m_emptyLabel->hide(); m_tabs->show(); m_tabs->setCurrentIndex(index); widget->show();
}

QString DataPreviewTabs::assetIdAt(int index) const
{
  if (m_documents)
    return previewKeys().value(index, QString());
  QWidget *w = m_tabs->widget(index);
  if (!w)
    return QString();
  for (auto it = m_pageOfAsset.constBegin(); it != m_pageOfAsset.constEnd(); ++it)
    if (it.value() == w)
      return it.key();
  return QString();
}

bool DataPreviewTabs::closeAssetTab(const QString &assetId, bool promptEdits)
{
  QWidget *page = m_pageOfAsset.value(assetId);
  if (!page)
    return false;
  if (promptEdits && !resolveUnsavedEdits(page))
    return false;
  if (m_documents)
    return m_documents->closeDocument(documentIdForAsset(assetId), false); // 销毁后经 documentClosed 收口
  const int idx = m_tabs->indexOf(page);
  if (idx >= 0)
    m_tabs->removeTab(idx);
  disposeAsset(assetId);
  page->setParent(nullptr); // 摘出子树再推迟删除，关闭后 findChild 不再命中
  page->deleteLater();
  if (m_tabs->count() == 0)
  {
    m_tabs->setVisible(false);
    m_emptyLabel->setVisible(true);
  }
  return true;
}

void DataPreviewTabs::closeAllTabs()
{
  const QStringList ids = m_pageOfAsset.keys();
  for (const QString &id : ids)
    closeAssetTab(id, false);
  if (m_documents)
    m_documents->closeDocument(documentIdForAsset(QStringLiteral("graph")), false); // 资料图谱不在 m_pageOfAsset 里
  // 不在 m_pageOfAsset 里登记的页（理论上没有）一并摘掉，确保空态。
  while (m_tabs->count() > 0)
  {
    QWidget *w = m_tabs->widget(0);
    m_tabs->removeTab(0);
    if (w)
    {
      if (w->property("paleo.workspacePage").toBool()) { w->hide(); w->setParent(this); continue; }
      w->setParent(nullptr);
      w->deleteLater();
    }
  }
  m_pendingSection.clear();
  m_pendingLas.clear();
  m_tiledTargets.clear();
  m_shaFailedOfVersion.clear();
  m_wellDisplayPages.clear(); // K2：工程切换，全部井曲线视图代次作废
  m_wellDisplayOpenSerial.clear();
  m_tabs->setVisible(false);
  m_emptyLabel->setVisible(true);
}

bool DataPreviewTabs::isMissingSourceState(const QString &assetId) const
{
  QWidget *page = m_pageOfAsset.value(assetId);
  if (!page)
    return false;
  auto *lbl = page->findChild<QLabel *>(QStringLiteral("stateText"));
  return lbl && lbl->text().contains(tr("找不到源文件"));
}

bool DataPreviewTabs::relocateMissingSourceWith(const QString &assetId,
                                                const QString &versionId,
                                                const QString &pickedPath)
{
  // wave4：把死胡同接到 relocateVersionSource——内容一致才重接（服务层拒解
  // SHA 不一致的候选文件，不静默换源）。失败保留「找不到源文件」状态与按钮，
  // 错误就地可见，可换文件再试；成功清掉本会话的 SHA 已验缓存（新路径要在
  // 重建时重新过 §3 校验门）并重建标签加载真预览。
  if (!m_doc || assetId.isEmpty())
    return false;
  if (m_sourceRelocation)
  {
    const QPointer<DataPreviewTabs> self(this);
    const QPointer<QWidget> originalPage(m_pageOfAsset.value(assetId));
    m_sourceRelocation(versionId, pickedPath,
        [self, originalPage, assetId, versionId](const QString &newVersion, const QString &error) {
          if (!self || !originalPage || self->m_pageOfAsset.value(assetId) != originalPage) return;
          if (newVersion.isEmpty()) {
            if (auto *label = originalPage->findChild<QLabel *>(QStringLiteral("stateText")))
              label->setText(tr("找不到源文件\n重新定位失败：%1").arg(error));
            return;
          }
          if (self->m_doc) self->m_doc->resetSha(assetId);
          self->m_shaFailedOfVersion.remove(versionId);
          self->rebuildAssetTab(assetId);
        });
    return true; // Accepted; publication and UI completion are asynchronous.
  }
  QString err;
  const QString newVer = m_doc->relocateVersionSource(versionId, pickedPath, &err);
  if (newVer.isEmpty())
  {
    QWidget *page = m_pageOfAsset.value(assetId);
    if (auto *lbl = page ? page->findChild<QLabel *>(QStringLiteral("stateText")) : nullptr)
      lbl->setText(tr("找不到源文件\n重新定位失败：%1").arg(err));
    return false;
  }
  if (m_doc)
    m_doc->resetSha(assetId);
  // 重新定位后旧指纹失配态作废——新源文件重新复验（后台任务回来后才会
  // 再次回填，绝不拿上一次的失败原因钉死这一版）。
  m_shaFailedOfVersion.remove(versionId);
  rebuildAssetTab(assetId);
  return true;
}

QLabel *DataPreviewTabs::loadingLabel(const QString &fileName, QWidget *parent)
{
  // §4 读取中态：「正在读取」+文件名。读取仍是同步的——标签先就位并立即
  // 重绘，文件读完后隐藏（钩子存在，但不引入线程）。
  auto *l = stateLabel(tr("正在读取\n%1").arg(fileName), parent);
  l->setObjectName(QStringLiteral("loadingText"));
  return l;
}

QWidget *DataPreviewTabs::failureState(const QString &assetId, const QString &reason,
                                       QWidget *parent)
{
  // §4 失败态：「读取失败」+原因+文件名+「重试」。重试 = 重建该标签。
  const QString name =
      m_doc ? m_doc->catalogQuery()->assetById(assetId).displayName : assetId;
  auto *box = new QWidget(parent);
  auto *l = new QVBoxLayout(box);
  l->setContentsMargins(0, 0, 0, 0);
  l->setSpacing(PaleoTheme::tokens().spacingXs);
  l->addStretch(1);
  l->addWidget(stateLabel(tr("读取失败\n%1\n%2").arg(reason, name), box, true));
  auto *btn = new QPushButton(tr("重试"), box);
  btn->setObjectName(QStringLiteral("retryBtn"));
  connect(btn, &QPushButton::clicked, box,
          [this, assetId] { rebuildAssetTab(assetId); });
  l->addWidget(btn, 0, Qt::AlignHCenter);
  l->addStretch(1);
  return box;
}

void DataPreviewTabs::focusWellIfNeeded(const QString &assetId, QWidget *page)
{
  Q_UNUSED(page);
  if (!m_doc || assetId.isEmpty())
    return;
  // §4：well_head 标签的选中井在地图上高亮。多井标签只报该标签已选中的井
  // ——没有选中就不报，绝不拿第一条链接糊弄（m_wellEntityOfAsset 在
  // 唯一已决井/下拉框选择时写入）。
  const CatalogAsset asset = m_doc->catalogQuery()->assetById(assetId);
  if (asset.type != QLatin1String("well_head"))
    return;
  const QString wellId = m_wellEntityOfAsset.value(assetId);
  if (!wellId.isEmpty())
    emit wellSelected(wellId);
}

void DataPreviewTabs::updateTabTitle(const QString &assetId)
{
  // These pages have their own display titles and no backing catalog asset.
  if (assetId == QLatin1String("project_dashboard") || assetId == QLatin1String("survey_area") ||
      assetId.startsWith(QLatin1String("model-well:"))) return;
  QWidget *page = m_pageOfAsset.value(assetId);
  if (!page)
    return;
  const int idx = m_tabs->indexOf(page);
  if (idx < 0 && !m_documents)
    return;
  const CatalogVersion shown = !m_doc ? CatalogVersion()
      : m_chosenVersionOfAsset.value(assetId).isEmpty() ? m_doc->catalogQuery()->currentVersion(assetId)
      : m_doc->versionForPreview(m_chosenVersionOfAsset.value(assetId));
  QString title =
      m_doc ? m_doc->catalogQuery()->assetById(assetId).displayName : assetId;
  const QString mapTitle = paleo::ui_detail::mapOutputTitle(shown);
  if (!mapTitle.isEmpty())
    title = shown.fileName.isEmpty() ? mapTitle : mapTitle + QStringLiteral(" · ") + shown.fileName;
  if (title.isEmpty())
    title = assetId;
  const QString suffix = m_titleSuffixOfAsset.value(assetId);
  if (!suffix.isEmpty())
    title += QStringLiteral(" · ") + suffix;
  // B 包 staleness-lite：实际预览版本被标 stale（上游 sha 失配/被取代）→
  // 标题带「过时」徽标——下游产物过期在数据页如实可见。
  if (shown.extra.value(QStringLiteral("stale")).toBool())
    title += QStringLiteral(" · ") + tr("过时");
  const QString caption = shown.id.isEmpty() ? title : workspaceVersionCaption(title, shown.versionNumber);
  page->setProperty("workspaceCaption", caption);
  page->setProperty("workspaceCaptionDetail", shown.sourceUri);
  if (m_documents) {
    m_documents->renameDocument(documentIdForAsset(assetId), title);
    return;
  }
  m_tabs->setTabText(idx, title);
  if (idx == m_tabs->currentIndex())
    emit activePreviewCaptionChanged(caption, shown.sourceUri);
}

void DataPreviewTabs::drainDeferredRebuilds()
{
  while (!m_rebuildDeferred.isEmpty())
  {
    const QList<QString> ids = m_rebuildDeferred.values();
    m_rebuildDeferred.clear();
    for (const QString &id : ids)
      rebuildAssetTab(id); // m_buildingContent 已复位——正常重建
  }
}

void DataPreviewTabs::rebuildAssetTab(const QString &assetId)
{
  if (!m_doc)
    return; // #973 批5：未注入失败态可重试但不得崩溃；注入恢复后重试才重建
  QWidget *page = m_pageOfAsset.value(assetId);
  if (!page)
    return;
  if (m_buildingContent)
  {
    // 嵌套重建（转换失败信号在 ensure* 内同步发射所致）：外层
    // buildContent 继续走完会看到服务层已写就的最终态，这里只记顺延。
    m_rebuildDeferred.insert(assetId);
    return;
  }
  auto *pageLay = qobject_cast<QVBoxLayout *>(page->layout());
  if (!pageLay)
    return;
  forgetWellDisplay(assetId); // K2：重建得新代次（新正文登记时再分配）
  clearDetails(assetId);
  while (QLayoutItem *it = pageLay->takeAt(0))
  {
    if (QWidget *w = it->widget())
    {
      // 信号发送者（如「重试」钮）可能就在被清的子树里——不能就地 delete，
      // 但先摘出父子树，deleteLater 后 findChild 不再碰到陈旧控件。
      w->setParent(nullptr);
      w->deleteLater();
    }
    delete it;
  }
  const QString name = m_doc->catalogQuery()->assetById(assetId).displayName;
  QLabel *loading = loadingLabel(name.isEmpty() ? assetId : name, page);
  pageLay->addWidget(loading, 1);
  loading->repaint(); // 「正在读取」先可见，随后同步读
  m_buildingContent = true;
  QWidget *content = attachOnlineBasemap(buildContent(assetId, page));
  m_buildingContent = false;
  loading->setVisible(false); // 保留在树里，便于测试/诊断读取中态
  pageLay->addWidget(content ? content : stateLabel(tr("无法生成预览"), page, true), 1);
  updateTabTitle(assetId);
  drainDeferredRebuilds();
}

void DataPreviewTabs::openAsset(const QString &assetId)
{
  if (assetId.isEmpty())
    return;
  if (QWidget *existing = m_pageOfAsset.value(assetId))
  {
    focusPage(assetId, existing); // 重选聚焦（§4）：已开历史版本优先于 catalog 当前版本
    focusWellIfNeeded(assetId, existing);
    return;
  }
  if (!m_doc)
  {
    // #973 批5：未注入不再静默空转/隐式自建——打开可重试的失败态，文案点名装配缺陷。
    QWidget *page = new QWidget(this);
    auto *pageLay = new QVBoxLayout(page);
    pageLay->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm,
                                PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm);
    m_pageOfAsset.insert(assetId, page);
    showPageAsDocument(assetId, page, assetId);
    pageLay->addWidget(failureState(assetId, tr("预览数据服务未注入"), page), 1);
    updateTabTitle(assetId);
    return;
  }
  CatalogQuery catalog = m_doc->catalogQuery();
  if (!catalog || !catalog->isOpen() || catalog->assetById(assetId).id.isEmpty() ||
      catalog->currentVersion(assetId).id.isEmpty())
    return;

  const QString displayName = catalog->assetById(assetId).displayName;
  QWidget *page = new QWidget(this);
  auto *pageLay = new QVBoxLayout(page);
  pageLay->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm);

  QLabel *loading = loadingLabel(displayName.isEmpty() ? assetId : displayName, page);
  pageLay->addWidget(loading, 1);

  m_pageOfAsset.insert(assetId, page);
  showPageAsDocument(assetId, page, displayName.isEmpty() ? assetId : displayName);
  loading->repaint(); // 「正在读取」+文件名在同步读取前先可见（§4）

  m_buildingContent = true;
  QWidget *content = attachOnlineBasemap(buildContent(assetId, page));
  m_buildingContent = false;
  loading->setVisible(false); // 读取完成；隐藏但保留节点便于测试断言该状态
  pageLay->addWidget(content ? content : stateLabel(tr("无法生成预览"), page, true), 1);
  updateTabTitle(assetId);
  focusWellIfNeeded(assetId, page);
  drainDeferredRebuilds();
}

QString DataPreviewTabs::versionIdAt(int index) const
{
  QWidget *page = m_documents ? m_pageOfAsset.value(previewKeys().value(index))
                              : index >= 0 && index < m_tabs->count() ? m_tabs->widget(index) : nullptr;
  return page ? page->property("previewVersionId").toString() : QString();
}

void DataPreviewTabs::openVersion(const QString &versionId)
{
  if (!m_doc) return;
  const CatalogVersion v = m_doc->versionForPreview(versionId);
  if (v.id.isEmpty()) return;
  const bool existing = m_pageOfAsset.contains(v.assetId);
  // 解码与 SHA 留底缓存按资产键控；换版本必须取消旧世代并释放旧句柄。
  if (m_chosenVersionOfAsset.value(v.assetId) != v.id)
  {
    m_doc->releaseSection(v.assetId, this); // A-W2：consumer 口径释放
    m_doc->releaseLas(v.assetId, this);
    m_pendingSection.remove(v.assetId); m_pendingLas.remove(v.assetId);
  }
  m_chosenVersionOfAsset[v.assetId] = v.id;
  // 页签切换时壳不先覆盖图内选中态，最终 versionContextChanged 统一定位。
  setProperty("paleo.versionNavigation", true);
  openAsset(v.assetId);
  if (existing) rebuildAssetTab(v.assetId);
  setProperty("paleo.versionNavigation", false);
  emit versionContextChanged(v.assetId, v.id);
}

void DataPreviewTabs::openAssetForWell(const QString &assetId, const QString &wellId)
{
  if (!m_doc || assetId.isEmpty())
    return;
  if (!wellId.isEmpty())
  {
    m_wellEntityOfAsset[assetId] = wellId;
    if (m_doc->catalogQuery())
      m_titleSuffixOfAsset[assetId] = m_doc->catalogQuery()->entityById(wellId).name;
  }
  openAsset(assetId);
  QWidget *page = m_pageOfAsset.value(assetId);
  if (page)
  {
    if (auto *combo = page->findChild<QComboBox *>(QStringLiteral("wellCombo")))
    {
      const int idx = combo->findData(wellId);
      if (idx >= 0 && combo->currentIndex() != idx)
        combo->setCurrentIndex(idx);
    }
    updateTabTitle(assetId);
    focusWellIfNeeded(assetId, page);
  }
}

void DataPreviewTabs::openSeismicLine(const QString &assetId, const QString &kind,
                                      int line, double timeMs)
{
  openAsset(assetId); // §4 重选语义：已有标签聚焦，否则新开
  QWidget *page = m_pageOfAsset.value(assetId);
  if (!page)
    return;
  auto *mode = page->findChild<QComboBox *>(QStringLiteral("lineMode"));
  auto *no = page->findChild<QSpinBox *>(QStringLiteral("lineSpin"));
  if (!mode || !no)
    return; // 非地震标签（或地震正文未建出来）——不造假测线控件
  const int want = mode->findData(
      kind == QLatin1String("crossline") ? QStringLiteral("crossline")
                                         : QStringLiteral("inline"));
  if (want >= 0 && mode->currentIndex() != want)
    mode->setCurrentIndex(want); // currentIndexChanged → 该控件链路上的 decode
  if (no->value() != line)
    no->setValue(line); // valueChanged → decode 目标测线
  if (auto *modeTabs = page->findChild<QTabWidget *>(QStringLiteral("seismicSubTabs")))
    modeTabs->setCurrentIndex(0); // 聚焦到二维测线剖面页签
  Q_UNUSED(timeMs); // 目标时间的标注由剖面自身的 D61 标定线承担（§4/阶段B）
}

// ---- 测线解码结果应用（PreviewDocService 信号 → 挂起控件组）----
// 陈旧结果与 SHA 标过时都在服务内做完；这里只把最新一代贴上控件。
void DataPreviewTabs::onSectionReady(const QString &assetId,
                                     const PreviewDocService::SectionDoc &doc)
{
  const SectionPending pend = m_pendingSection.value(assetId);
  if (!pend.panel)
    return;
  // A-W2：共享门面的结果按 assetId 广播——只有与本人请求一致的
  // (isInline,lineNo) 才认领；迟到旧线/其他消费者的回包不串收。
  if (doc.isInline != pend.expectedIsInline || doc.lineNo != pend.expectedLineNo)
    return;
  // SectionPanel 是本 cpp 内聚的预览控件——挂起时存的是它。
  auto *sp = static_cast<SectionPanel *>(pend.panel.data());
  if(!doc.horizonsOnly)sp->setTraces(doc.traces, doc.sampleIntervalUs, doc.startTimeMs, doc.readReport.message);
  sp->setHorizons(doc.horizons);
  if (pend.hasTie)
    sp->setTieMarker(pend.tieText, pend.tieMs);
  // 标题后缀：「文件名 · IL1315」/「文件名 · XL4165」（§4）。
  m_titleSuffixOfAsset[assetId] =
      (doc.isInline ? QStringLiteral("IL") : QStringLiteral("XL")) +
      QString::number(doc.lineNo);
  updateTabTitle(assetId);
  if (pend.mode)
  {
    pend.mode->setEnabled(true);
    pend.mode->setToolTip(doc.readReport.message);
  }
  if (pend.spin)
  {
    pend.spin->setEnabled(true);
    pend.spin->setToolTip(doc.readReport.message);
  }
}

void DataPreviewTabs::onSectionFailed(const QString &assetId,
                                      const QString &reason)
{
  const SectionPending pend = m_pendingSection.value(assetId);
  if (auto *sp = static_cast<SectionPanel *>(
          pend.panel ? pend.panel.data() : nullptr))
    sp->setError(reason.isEmpty() ? tr("无法解码测线") : reason); // §4：如实写，不装灰图
  if (pend.mode)
  {
    pend.mode->setEnabled(true);
    pend.mode->setToolTip(QString());
  }
  if (pend.spin)
  {
    pend.spin->setEnabled(true);
    pend.spin->setToolTip(QString());
  }
}

void DataPreviewTabs::refreshAssetAssociations(const QString &assetId) {
  if (!m_pageOfAsset.contains(assetId)) return;
  m_wellEntityOfAsset.remove(assetId);
  m_titleSuffixOfAsset.remove(assetId);
  rebuildAssetTab(assetId);
}
