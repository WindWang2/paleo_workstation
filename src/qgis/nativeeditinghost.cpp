// 层：QGIS 封装
#include "nativeeditinghost.h"
#include "nativelayertools.h"
#include "qgiseditingservice.h"
#include "faciespartitioneditor.h"
#include "qgisapp.h"

#include "vertextool/qgsvertexeditor.h"

#include <qgsadvanceddigitizingdockwidget.h>
#include <qgsmapcanvas.h>
#include <qgssettingsentryimpl.h>
#include <qgsmessagebar.h>
#include <qgsmessagebaritem.h>
#include <qgsproject.h>
#include <qgsstatusbar.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerutils.h>

#include <QHBoxLayout>
#include <QLineEdit>
#include <QWidget>

// ---------------------------------------------------------------------------
// QgisApp shim implementation (declared in vendor/qgis_editing/qgisapp.h).
// The instance is created and owned by QgisNativeEditingHost; it is null in
// processes that never create a host, and the vendored tools null-check it.
// ---------------------------------------------------------------------------

static QPointer<QgisApp> sInstance;

struct QgisApp::Impl
{
  QgisNativeEditingHost *host = nullptr;
};

QgisApp::QgisApp(QObject *parent) : QObject(parent), m(new Impl) {}
QgisApp::~QgisApp() { delete m; }

QgisApp *QgisApp::instance() { return sInstance; }

QgsMessageBar *QgisApp::messageBar() { return m->host ? m->host->messageBar() : nullptr; }
QgsAdvancedDigitizingDockWidget *QgisApp::cadDockWidget()
{
  return m->host ? m->host->cadDockWidgetForShim() : nullptr;
}
QgsStatusBar *QgisApp::statusBarIface() { return m->host ? m->host->statusBar() : nullptr; }
QgsVectorLayerTools *QgisApp::vectorLayerTools() { return m->host ? m->host->vectorLayerTools() : nullptr; }
QgsVertexEditor *QgisApp::vertexEditor() { return m->host ? m->host->vertexEditorDock() : nullptr; }
QgsMapCanvas *QgisApp::mapCanvas() { return m->host ? m->host->mapCanvas() : nullptr; }
void QgisApp::addUserInputWidget(QWidget *widget) { if (m->host) m->host->addUserInputWidgetForShim(widget); }

void QgisApp::pasteFeatures(QgsVectorLayer *pasteVectorLayer, int invalidGeometriesCount, int nTotalFeatures,
                            QgsFeatureList &features, bool duplicateFeature)
{
  // Ported from QgisApp::pasteFeatures (GPL-2.0-or-later, QGIS final-4_2_3,
  // src/app/qgisapp.cpp): the caller has already opened the edit command; this
  // adds the features, ends the command, selects the additions and reports.
  if (!pasteVectorLayer)
    return;
  int nCopiedFeatures = features.count();
  QgsFeatureIds newIds;
  newIds.reserve(features.size());
  QString childrenInfo;
  if (duplicateFeature)
  {
    QgsVectorLayerUtils::QgsDuplicateFeatureContext duplicateFeatureContext;
    QMap<QString, int> duplicateFeatureCount;
    for (const QgsFeature &f : std::as_const(features))
    {
      QgsFeature duplicatedFeature = QgsVectorLayerUtils::duplicateFeature(pasteVectorLayer, f, QgsProject::instance(), duplicateFeatureContext);
      newIds << duplicatedFeature.id();

      const auto duplicateFeatureContextLayers = duplicateFeatureContext.layers();
      for (QgsVectorLayer *chl : duplicateFeatureContextLayers)
      {
        if (duplicateFeatureCount.contains(chl->name()))
          duplicateFeatureCount[chl->name()] += duplicateFeatureContext.duplicatedFeatures(chl).size();
        else
          duplicateFeatureCount[chl->name()] = duplicateFeatureContext.duplicatedFeatures(chl).size();
      }
    }

    for (auto it = duplicateFeatureCount.constBegin(); it != duplicateFeatureCount.constEnd(); ++it)
      childrenInfo += (tr("\n%n children on layer %1 duplicated", nullptr, it.value()).arg(it.key()));
  }
  else
  {
    if (pasteVectorLayer->addFeatures(features))
    {
      for (const QgsFeature &f : std::as_const(features))
        newIds << f.id();
    }
    else
    {
      nCopiedFeatures = 0;
    }
  }
  pasteVectorLayer->selectByIds(newIds);
  pasteVectorLayer->endEditCommand();
  pasteVectorLayer->updateExtents();

  const Qgis::MessageLevel level = (nCopiedFeatures == 0 || invalidGeometriesCount > 0) ? Qgis::MessageLevel::Warning : Qgis::MessageLevel::Info;
  QString message;
  if (nCopiedFeatures == 0)
    message = tr("No features pasted.");
  else if (nCopiedFeatures == nTotalFeatures)
    message = tr("%n feature(s) were pasted.%1", nullptr, nCopiedFeatures).arg(childrenInfo);
  else
    message = tr("%1 of %2 features could be pasted.").arg(nCopiedFeatures).arg(nTotalFeatures);

  if (invalidGeometriesCount > 0)
    message += invalidGeometriesCount == 1 ? tr(" Geometry collapsed due to intersection avoidance.")
                                           : tr("%n geometries collapsed due to intersection avoidance.", nullptr, invalidGeometriesCount);

  if (messageBar())
    messageBar()->pushMessage(tr("Paste features"), message, level);

  pasteVectorLayer->triggerRepaint();
}

QList<QgsVectorLayer *> QgisApp::participatingLayers(const QList<QgsVectorLayer *> &layers)
{
  QList<QgsVectorLayer *> out;
  for (QgsVectorLayer *layer : layers)
    if (!m->host || m->host->participatingLayer(layer))
      out << layer;
  return out;
}

QList<QgsMapLayer *> QgisApp::participatingLayers(const QList<QgsMapLayer *> &layers)
{
  QList<QgsMapLayer *> out;
  for (QgsMapLayer *layer : layers)
  {
    QgsVectorLayer *vlayer = qobject_cast<QgsVectorLayer *>(layer);
    if (!vlayer || !m->host || m->host->participatingLayer(vlayer))
      out << layer;
  }
  return out;
}

// ---------------------------------------------------------------------------
// QgisNativeEditingHost
// ---------------------------------------------------------------------------

struct QgisNativeEditingHost::Impl
{
  QPointer<QgsMapCanvas> canvas;
  QPointer<QgsAdvancedDigitizingDockWidget> cadDock;
  QPointer<QgisEditingService> editingService;
  std::function<bool()> crossLayerEnabled;
  QPointer<QgsMessageBar> messageBar;
  QPointer<QWidget> userInputBar;
  QPointer<QgsStatusBar> statusBar;
  QPointer<QgsVertexEditor> vertexEditor;
  std::unique_ptr<PaleoNativeLayerTools> tools;
  QgisApp *app = nullptr;
};

QgisNativeEditingHost::QgisNativeEditingHost(QgsMapCanvas *canvas, QgsAdvancedDigitizingDockWidget *cadDock, QObject *parent)
  : QObject(parent), m(new Impl)
{
  m->canvas = canvas;
  m->cadDock = cadDock;

  m->messageBar = new QgsMessageBar(nullptr);
  m->messageBar->hide();
  connect(m->messageBar, &QgsMessageBar::widgetAdded, this, [this](QgsMessageBarItem *item) {
    if (item)
      emit messagePushed(item->title(), item->text(), static_cast<int>(item->level()));
  });

  // 用户输入条：addUserInputWidget 的容器 + 工具提示状态条。两者皆空时隐藏。
  m->userInputBar = new QWidget(nullptr, Qt::ToolTip);
  m->userInputBar->setFocusPolicy(Qt::NoFocus);
  m->userInputBar->setAttribute(Qt::WA_ShowWithoutActivating, true);
  auto *layout = new QHBoxLayout(m->userInputBar);
  layout->setContentsMargins(4, 0, 4, 0);
  layout->setSpacing(6);
  m->statusBar = new QgsStatusBar(m->userInputBar);
  layout->addWidget(m->statusBar, 1);
  m->userInputBar->hide();

  // 工具提示可见性：QgsStatusBar 没有消息变化信号，但其文本落在内部
  // QLineEdit 上；监听 textChanged，提示出现即显示输入条，清空且无输入控件时隐藏。
  if (QLineEdit *hintEdit = m->statusBar->findChild<QLineEdit *>())
  {
    connect(hintEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
      if (!m->userInputBar)
        return;
      if (!text.isEmpty())
        m->userInputBar->show();
      else
        updateUserInputBarVisibility();
    });
  }

  PaleoNativeLayerTools::Routing routing;
  routing.startEditing = [this](QgsVectorLayer *layer) { return startEditing(layer); };
  routing.stopEditing = [this](QgsVectorLayer *layer, bool allowCancel) { return stopEditing(layer, allowCancel); };
  routing.saveEdits = [this](QgsVectorLayer *layer) { return saveEdits(layer); };
  routing.addFeature = [this](QgsVectorLayer *layer, const QgsAttributeMap &attributes, const QgsGeometry &geometry, QWidget *) {
    // 编辑工具的 addFeature 走编辑命令直接入库；要素表单交互由调用方决定。
    if (!layer) return QgsFeature();
    if (!layer->isEditable() && !startEditing(layer)) return QgsFeature();
    QgsFeature feature(layer->fields());
    QgsAttributes attrs(layer->fields().count());
    for (auto it = attributes.constBegin(); it != attributes.constEnd(); ++it)
      if (it.key() >= 0 && it.key() < attrs.count()) attrs[it.key()] = it.value();
    feature.setAttributes(attrs);
    if (!geometry.isEmpty()) feature.setGeometry(geometry);
    QgsFeature result;
    layer->beginEditCommand(tr("添加要素"));
    const bool ok = layer->addFeature(feature);
    if (ok) { layer->endEditCommand(); result = feature; }
    else layer->destroyEditCommand();
    return result;
  };
  m->tools = std::make_unique<PaleoNativeLayerTools>(routing);

  m->app = new QgisApp(this);
  m->app->m->host = this;
  sInstance = m->app;

  // 节点表自动弹出默认关闭（上游默认 true），但不覆盖用户之后的选择：
  // 仅在键从未写入时补一次 false。
  if (!QgsVertexEditor::settingAutoPopupVertexEditorDock->exists())
    QgsVertexEditor::settingAutoPopupVertexEditorDock->setValue(false);
}

QgisNativeEditingHost::~QgisNativeEditingHost()
{
  if (sInstance == m->app)
    sInstance = nullptr;
  // 输入条与消息条默认无父（外壳可另行 reparent 接管所有权）；
  // 仍无父时由宿主销毁，有父时交给父控件。
  if (m->userInputBar && !m->userInputBar->parentWidget())
    delete m->userInputBar;
  if (m->messageBar && !m->messageBar->parentWidget())
    delete m->messageBar;
}

void QgisNativeEditingHost::setEditingService(QgisEditingService *service) { m->editingService = service; }
QgisEditingService *QgisNativeEditingHost::editingService() const { return m->editingService; }

void QgisNativeEditingHost::setCrossLayerEnabled(std::function<bool()> enabled) { m->crossLayerEnabled = std::move(enabled); }

bool QgisNativeEditingHost::participatingLayer(QgsVectorLayer *layer) const
{
  if (!layer)
    return false;
  QgsVectorLayer *current = m->canvas ? qobject_cast<QgsVectorLayer *>(m->canvas->currentLayer()) : nullptr;
  if (layer == current)
    return true;
  if (m->crossLayerEnabled && !m->crossLayerEnabled())
    return false;
  if (QgisEditingService::isConstraintLayer(layer) || FaciesPartitionEditor::isPartition(layer))
    return false;
  return true;
}

QWidget *QgisNativeEditingHost::userInputBar() const { return m->userInputBar; }
QgsStatusBar *QgisNativeEditingHost::statusBar() const { return m->statusBar; }

void QgisNativeEditingHost::addUserInputWidgetForShim(QWidget *widget)
{
  if (!widget || !m->userInputBar)
    return;
  auto *layout = qobject_cast<QHBoxLayout *>(m->userInputBar->layout());
  layout->insertWidget(0, widget);
  m->userInputBar->show();
  // 输入控件自行 deleteLater；全部移除且状态条无提示时隐藏输入条。
  // 控件生命周期与宿主解耦（旋转等控件在应用后立即 deleteLater，宿主或
  // 状态条可能先走），全部用 QPointer 防守。
  QPointer<QWidget> bar = m->userInputBar;
  QPointer<QgsStatusBar> statusBar = m->statusBar;
  QPointer<QgisNativeEditingHost> self(this);
  connect(widget, &QObject::destroyed, bar, [self] {
    if (self)
      self->updateUserInputBarVisibility();
  });
}

void QgisNativeEditingHost::updateUserInputBarVisibility()
{
  if (!m->userInputBar)
    return;
  bool anyInput = false;
  const auto children = m->userInputBar->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
  for (QWidget *child : children)
    if (child != m->statusBar) { anyInput = true; break; }
  const bool hasHint = m->statusBar && !m->statusBar->currentMessage().isEmpty();
  if (!anyInput && !hasHint)
    m->userInputBar->hide();
}

QgsVertexEditor *QgisNativeEditingHost::vertexEditorDock()
{
  if (!m->vertexEditor && m->canvas)
  {
    m->vertexEditor = new QgsVertexEditor(m->canvas);
    m->vertexEditor->hide();
  }
  return m->vertexEditor;
}

QgsMapCanvas *QgisNativeEditingHost::mapCanvas() const { return m->canvas; }
QgsMessageBar *QgisNativeEditingHost::messageBar() const { return m->messageBar; }
QgsVectorLayerTools *QgisNativeEditingHost::vectorLayerTools() const { return m->tools.get(); }
QgsClipboard *QgisNativeEditingHost::clipboard() const { return paleoSharedClipboard(); }

QgsAdvancedDigitizingDockWidget *QgisNativeEditingHost::cadDockWidgetForShim() { return m->cadDock; }

bool QgisNativeEditingHost::startEditing(QgsVectorLayer *layer)
{
  if (!layer) return false;
  if (layer->isEditable()) return true;
  QString error;
  return m->editingService ? m->editingService->beginEdit(layer, &error) : layer->startEditing();
}

bool QgisNativeEditingHost::stopEditing(QgsVectorLayer *layer, bool allowCancel)
{
  Q_UNUSED(allowCancel);
  if (!layer || !layer->isEditable()) return true;
  // 绝不在这里丢弃已修改的缓冲：未修改才结束会话，已修改返回 false 由调用方决定。
  if (layer->isModified())
    return false;
  return m->editingService ? m->editingService->rollbackEdit(layer) : layer->rollBack();
}

bool QgisNativeEditingHost::saveEdits(QgsVectorLayer *layer)
{
  if (!layer || !layer->isEditable()) return false;
  QString error;
  return m->editingService ? m->editingService->commitEdit(layer, &error) : layer->commitChanges();
}

void QgisNativeEditingHost::projectChanged() { if (m->app) m->app->notifyNewProject(); }
void QgisNativeEditingHost::projectRead() { if (m->app) m->app->notifyProjectRead(); }
