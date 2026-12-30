// 层：QGIS 封装
#include "qgislivelayerstylingwidget.h"

#include "qgisnativelayerops.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaMethod>
#include <QPalette>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

#include <functional>

#include <qgslabelingwidget.h>
#include <qgslayertreeview.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmaplayerstylemanagerwidget.h>
#include <qgsmessagebar.h>
#include <qgsmeshlayer.h>
#include <qgspanelwidget.h>
#include <qgspanelwidgetstack.h>
#include <qgspointcloudlayer.h>
#include <qgspointcloudrendererpropertieswidget.h>
#include <qgsrasterlayer.h>
#include <qgsrenderermeshpropertieswidget.h>
#include <qgsrendererpropertiesdialog.h>
#include <qgsrendererrasterpropertieswidget.h>
#include <qgsstyle.h>
#include <qgsvectorlayer.h>

namespace
{

constexpr int kSymbologyTab = 0;
constexpr int kLabelTab = 1;
constexpr int kStyleManagerTab = 2;
constexpr int kDebounceMs = 180;

class VectorRendererPanelHost final : public QgsPanelWidget
{
  public:
    VectorRendererPanelHost(QgsVectorLayer *layer, QgsMapCanvas *canvas,
                            const std::function<void()> &onChanged,
                            QWidget *parent = nullptr)
        : QgsPanelWidget(parent)
    {
      setPanelTitle(QObject::tr("符号化"));
      setDockMode(true);
      auto *lay = new QVBoxLayout(this);
      lay->setContentsMargins(0, 0, 0, 0);
      m_dialog = new QgsRendererPropertiesDialog(layer, QgsStyle::defaultStyle(), true, this);
      m_dialog->setWindowFlags(Qt::Widget);
      m_dialog->setDockMode(true);
      if (canvas)
        m_dialog->setMapCanvas(canvas);
      QObject::connect(m_dialog, &QgsRendererPropertiesDialog::showPanel,
                       this, [this](QgsPanelWidget *panel) {
                         if (panel)
                           openPanel(panel);
                       });
      QObject::connect(m_dialog, &QgsRendererPropertiesDialog::widgetChanged,
                       this, [onChanged] {
                         if (onChanged)
                           onChanged();
                       });
      lay->addWidget(m_dialog);
    }

    QgsRendererPropertiesDialog *dialog() const { return m_dialog; }

  private:
    QgsRendererPropertiesDialog *m_dialog = nullptr;
};

QgsPanelWidget *wrapAsPanel(QgsMapLayerConfigWidget *widget, const QString &title,
                            QWidget *parent)
{
  auto *panel = new QgsPanelWidget(parent);
  panel->setPanelTitle(title);
  panel->setDockMode(true);
  auto *lay = new QVBoxLayout(panel);
  lay->setContentsMargins(0, 0, 0, 0);
  widget->setParent(panel);
  lay->addWidget(widget);
  panel->connectChildPanel(widget);
  return panel;
}

} // namespace

QgisLiveLayerStylingWidget::QgisLiveLayerStylingWidget(QWidget *parent)
    : QWidget(parent)
{
  setObjectName(QStringLiteral("qgisLiveLayerStylingWidget"));
  setMinimumWidth(240);

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // ---- 顶部标题栏 ----
  auto *header = new QFrame(this);
  header->setObjectName(QStringLiteral("liveStylingHeader"));
  auto *hl = new QHBoxLayout(header);
  hl->setContentsMargins(8, 4, 8, 4);
  hl->setSpacing(4);
  m_layerLabel = new QLabel(header);
  m_layerLabel->setObjectName(QStringLiteral("liveStylingLayerLabel"));
  QFont lf = m_layerLabel->font();
  lf.setBold(true);
  m_layerLabel->setFont(lf);
  m_layerLabel->setWordWrap(false);
  hl->addWidget(m_layerLabel, 1);

  m_fullPropsBtn = new QPushButton(tr("属性…"), header);
  m_fullPropsBtn->setObjectName(QStringLiteral("liveStylingFullPropsBtn"));
  m_fullPropsBtn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_fullPropsBtn->setToolTip(tr("打开完整的 QGIS 原生图层属性对话框"));
  connect(m_fullPropsBtn, &QPushButton::clicked, this,
          &QgisLiveLayerStylingWidget::openFullProperties);
  hl->addWidget(m_fullPropsBtn);

  m_closeBtn = new QPushButton(tr("收起"), header);
  m_closeBtn->setObjectName(QStringLiteral("liveStylingCloseBtn"));
  m_closeBtn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_closeBtn->setToolTip(tr("折叠实时图层样式面板 (F7)"));
  connect(m_closeBtn, &QPushButton::clicked, this,
          &QgisLiveLayerStylingWidget::closeRequested);
  hl->addWidget(m_closeBtn);
  root->addWidget(header);

  // ---- 空态指引 ----
  m_emptyLabel = new QLabel(tr("未选中图层 — 请在图层列表选择图层"), this);
  m_emptyLabel->setObjectName(QStringLiteral("liveStylingEmptyLabel"));
  m_emptyLabel->setAlignment(Qt::AlignCenter);
  m_emptyLabel->setWordWrap(true);
  m_emptyLabel->setForegroundRole(QPalette::PlaceholderText);
  root->addWidget(m_emptyLabel, 1);

  // ---- 主选项卡 ----
  m_tabs = new QTabWidget(this);
  m_tabs->setObjectName(QStringLiteral("liveStylingTabs"));
  m_tabs->setDocumentMode(true);

  m_symbologyStack = new QgsPanelWidgetStack(m_tabs);
  m_symbologyStack->setObjectName(QStringLiteral("liveStylingSymbologyStack"));
  m_tabs->addTab(m_symbologyStack, tr("符号化"));

  m_labelStack = new QgsPanelWidgetStack(m_tabs);
  m_labelStack->setObjectName(QStringLiteral("liveStylingLabelStack"));
  m_tabs->addTab(m_labelStack, tr("标注"));

  m_styleMgrContainer = new QWidget(m_tabs);
  m_styleMgrContainer->setObjectName(QStringLiteral("liveStylingStyleManagerTab"));
  m_styleMgrLay = new QVBoxLayout(m_styleMgrContainer);
  m_styleMgrLay->setContentsMargins(0, 0, 0, 0);
  m_tabs->addTab(m_styleMgrContainer, tr("样式管理"));

  root->addWidget(m_tabs, 1);

  // ---- 底部控制条 ----
  auto *footer = new QFrame(this);
  footer->setObjectName(QStringLiteral("liveStylingFooter"));
  auto *fl = new QHBoxLayout(footer);
  fl->setContentsMargins(8, 4, 8, 4);
  fl->setSpacing(8);
  m_liveCheck = new QCheckBox(tr("实时更新"), footer);
  m_liveCheck->setObjectName(QStringLiteral("liveStylingLiveCheck"));
  m_liveCheck->setChecked(true);
  m_liveCheck->setToolTip(tr("修改符号或标注参数后自动应用并刷新地图"));
  fl->addWidget(m_liveCheck);
  fl->addStretch(1);

  m_applyBtn = new QPushButton(tr("应用"), footer);
  m_applyBtn->setObjectName(QStringLiteral("liveStylingApplyBtn"));
  m_applyBtn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_applyBtn->setToolTip(tr("立即将当前样式修改应用到图层并刷新画布"));
  connect(m_applyBtn, &QPushButton::clicked, this, &QgisLiveLayerStylingWidget::apply);
  fl->addWidget(m_applyBtn);
  root->addWidget(footer);

  m_debounceTimer.setSingleShot(true);
  m_debounceTimer.setInterval(kDebounceMs);
  connect(&m_debounceTimer, &QTimer::timeout, this, &QgisLiveLayerStylingWidget::apply);

  rebuildForLayer(nullptr);
}

QgisLiveLayerStylingWidget::~QgisLiveLayerStylingWidget()
{
  clearPanels();
}

void QgisLiveLayerStylingWidget::setCanvasWidget(QWidget *canvasWidget)
{
  m_canvas = qobject_cast<QgsMapCanvas *>(canvasWidget);
  if (QgsMapLayer *l = currentLayer())
    rebuildForLayer(l);
}

void QgisLiveLayerStylingWidget::setMessageBar(QWidget *bar)
{
  m_messageBar = qobject_cast<QgsMessageBar *>(bar);
}

void QgisLiveLayerStylingWidget::bindLayerTreeView(QWidget *treeViewWidget)
{
  if (m_treeConn)
  {
    QObject::disconnect(m_treeConn);
    m_treeConn = {};
  }
  auto *tv = qobject_cast<QgsLayerTreeView *>(treeViewWidget);
  m_treeView = tv;
  if (!tv)
    return;
  m_treeConn = connect(tv, &QgsLayerTreeView::currentLayerChanged, this,
                       [this](QgsMapLayer *layer) { setLayer(layer); });
  setLayer(tv->currentLayer());
}

void QgisLiveLayerStylingWidget::setLayer(QgsMapLayer *layer)
{
  if (currentLayer() == layer && m_tabs && m_tabs->isVisible() == (layer != nullptr))
    return;
  if (m_layerDestroyConn)
  {
    QObject::disconnect(m_layerDestroyConn);
    m_layerDestroyConn = {};
  }
  m_layer = layer;
  if (m_layer)
  {
    m_layerDestroyConn = connect(m_layer, &QObject::destroyed, this, [this] {
      m_layer = nullptr;
      rebuildForLayer(nullptr);
    });
  }
  rebuildForLayer(layer);
}

QgsMapLayer *QgisLiveLayerStylingWidget::currentLayer() const
{
  return qobject_cast<QgsMapLayer *>(m_layer);
}

bool QgisLiveLayerStylingWidget::isLiveUpdate() const
{
  return m_liveCheck && m_liveCheck->isChecked();
}

void QgisLiveLayerStylingWidget::setLiveUpdate(bool enabled)
{
  if (m_liveCheck)
    m_liveCheck->setChecked(enabled);
}

void QgisLiveLayerStylingWidget::setShowCloseButton(bool show)
{
  if (m_closeBtn)
    m_closeBtn->setVisible(show);
}

void QgisLiveLayerStylingWidget::clearPanels()
{
  m_debounceTimer.stop();
  m_dirty = false;
  m_vectorRenderer = nullptr;
  m_rasterRenderer = nullptr;
  m_meshRenderer = nullptr;
  m_pcRenderer = nullptr;
  m_labelingWidget = nullptr;
  m_styleManagerWidget = nullptr;

  if (m_symbologyStack)
  {
    m_symbologyStack->acceptAllPanels();
    delete m_symbologyStack->takeMainPanel();
  }
  if (m_labelStack)
  {
    m_labelStack->acceptAllPanels();
    delete m_labelStack->takeMainPanel();
  }
  if (m_styleMgrLay)
  {
    while (QLayoutItem *item = m_styleMgrLay->takeAt(0))
    {
      delete item->widget();
      delete item;
    }
  }
}

void QgisLiveLayerStylingWidget::rebuildForLayer(QgsMapLayer *layer)
{
  clearPanels();
  const bool hasLayer = layer != nullptr;
  m_fullPropsBtn->setEnabled(hasLayer);
  m_applyBtn->setEnabled(hasLayer);
  m_emptyLabel->setVisible(!hasLayer);
  m_tabs->setVisible(hasLayer);

  if (!hasLayer)
  {
    m_layerLabel->setText(tr("实时样式"));
    m_layerLabel->setForegroundRole(QPalette::PlaceholderText);
    return;
  }

  m_layerLabel->setText(layer->name().isEmpty() ? layer->id() : layer->name());
  m_layerLabel->setForegroundRole(QPalette::WindowText);

  const auto onChange = [this] { scheduleApply(); };
  bool hasSymbology = false;
  bool hasLabeling = false;

  auto *canvas = qobject_cast<QgsMapCanvas *>(m_canvas);
  auto *msgBar = qobject_cast<QgsMessageBar *>(m_messageBar);
  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer))
  {
    auto *host = new VectorRendererPanelHost(vl, canvas, onChange, m_symbologyStack);
    m_vectorRenderer = host->dialog();
    m_symbologyStack->setMainPanel(host);
    hasSymbology = true;

    m_labelingWidget = new QgsLabelingWidget(vl, canvas, nullptr, msgBar);
    m_labelingWidget->setDockMode(true);
    connect(m_labelingWidget, &QgsPanelWidget::widgetChanged, this, onChange);
    m_labelStack->setMainPanel(m_labelingWidget);
    hasLabeling = true;
  }
  else if (auto *rl = qobject_cast<QgsRasterLayer *>(layer))
  {
    m_rasterRenderer = new QgsRendererRasterPropertiesWidget(rl, canvas, m_symbologyStack);
    connect(m_rasterRenderer, &QgsPanelWidget::widgetChanged, this, onChange);
    m_symbologyStack->setMainPanel(wrapAsPanel(m_rasterRenderer, tr("栅格符号化"), m_symbologyStack));
    hasSymbology = true;
  }
  else if (auto *ml = qobject_cast<QgsMeshLayer *>(layer); ml && ml->isValid())
  {
    m_meshRenderer = new QgsRendererMeshPropertiesWidget(ml, canvas, m_symbologyStack);
    connect(m_meshRenderer, &QgsPanelWidget::widgetChanged, this, onChange);
    m_symbologyStack->setMainPanel(wrapAsPanel(m_meshRenderer, tr("网格符号化"), m_symbologyStack));
    hasSymbology = true;
  }
  else if (auto *pcl = qobject_cast<QgsPointCloudLayer *>(layer); pcl && pcl->isValid())
  {
    m_pcRenderer = new QgsPointCloudRendererPropertiesWidget(pcl, QgsStyle::defaultStyle(), m_symbologyStack);
    connect(m_pcRenderer, &QgsPanelWidget::widgetChanged, this, onChange);
    m_symbologyStack->setMainPanel(wrapAsPanel(m_pcRenderer, tr("点云符号化"), m_symbologyStack));
    hasSymbology = true;
  }

  m_tabs->setTabEnabled(kSymbologyTab, hasSymbology);
  m_tabs->setTabVisible(kLabelTab, hasLabeling);

  const bool hasStyleMgr = layer->styleManager() != nullptr;
  m_tabs->setTabEnabled(kStyleManagerTab, hasStyleMgr);
  if (hasStyleMgr)
  {
    m_styleManagerWidget = new QgsMapLayerStyleManagerWidget(layer, canvas, m_styleMgrContainer);
    m_styleMgrLay->addWidget(m_styleManagerWidget);
  }
  if (hasSymbology)
    m_tabs->setCurrentIndex(kSymbologyTab);
  else if (hasStyleMgr)
    m_tabs->setCurrentIndex(kStyleManagerTab);
}

void QgisLiveLayerStylingWidget::scheduleApply()
{
  if (m_applying || !m_layer)
    return;
  m_dirty = true;
  if (isLiveUpdate())
    m_debounceTimer.start();
}

void QgisLiveLayerStylingWidget::apply()
{
  m_debounceTimer.stop();
  QgsMapLayer *layer = currentLayer();
  if (m_applying || !layer)
    return;
  m_applying = true;
  m_dirty = false;

  if (m_vectorRenderer)
    m_vectorRenderer->apply();
  if (m_rasterRenderer)
    m_rasterRenderer->apply();
  if (m_meshRenderer)
    m_meshRenderer->apply();
  if (m_pcRenderer)
    m_pcRenderer->apply();
  if (m_labelingWidget)
    m_labelingWidget->apply();

  layer->triggerRepaint();
  if (auto *canvas = qobject_cast<QgsMapCanvas *>(m_canvas))
    canvas->refresh();
  m_applying = false;
  emit styleApplied(layer);
}

QString QgisLiveLayerStylingWidget::currentLayerKey() const
{
  QgsMapLayer *layer = currentLayer();
  if (!layer)
    return {};
  const QString paleoId = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
  return paleoId.isEmpty() ? layer->id() : paleoId;
}

void QgisLiveLayerStylingWidget::openFullProperties()
{
  QgsMapLayer *layer = currentLayer();
  if (!layer)
    return;
  if (isSignalConnected(QMetaMethod::fromSignal(&QgisLiveLayerStylingWidget::fullPropertiesRequested)))
  {
    emit fullPropertiesRequested(currentLayerKey());
    return;
  }
  (void)QgisNativeLayerOps::openNativePropertiesDialog(
      layer, qobject_cast<QgsMapCanvas *>(m_canvas), this,
      qobject_cast<QgsMessageBar *>(m_messageBar));
}
