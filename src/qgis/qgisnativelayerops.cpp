// 层：QGIS 封装
#include "qgisnativelayerops.h"
#include "qgiseditingservice.h"
#include "qgislivelayerstylingwidget.h"

#include <QAction>
#include <QClipboard>
#include <QCoreApplication>
#include <QDialog>
#include <QDomDocument>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMenu>
#include <QMessageBox>
#include <QModelIndex>
#include <QSaveFile>

#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgslayerpropertiesdialog.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgslayertreemodel.h>
#include <qgslayertreeview.h>
#include <qgslayertreeviewdefaultactions.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmessagebar.h>
#include <qgsmeshlayer.h>
#include <qgsmeshlayerproperties.h>
#include <qgspointcloudlayer.h>
#include <qgspointcloudlayerproperties.h>
#include <qgsproject.h>
#include <qgsprojectionselectiondialog.h>
#include <qgsquerybuilder.h>
#include <qgsrasterlayer.h>
#include <qgsrasterlayerproperties.h>
#include <qgsreadwritecontext.h>
#include <qgstiledscenelayer.h>
#include <qgstiledscenelayerproperties.h>
#include <qgsvectorfilewriter.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayerproperties.h>
#include <qgsvectortilelayer.h>
#include <qgsvectortilelayerproperties.h>

namespace
{

bool isOffscreenPlatform()
{
  return QGuiApplication::platformName() == QLatin1String("offscreen");
}

QString &copiedStyleXmlCache()
{
  static QString s_cache;
  return s_cache;
}

bool looksLikeQgisStyleXml(const QString &xml)
{
  const QString trimmed = xml.trimmed();
  return trimmed.startsWith(QLatin1String("<!DOCTYPE qgis")) ||
         trimmed.startsWith(QLatin1String("<qgis"));
}

QString trOps(const char *source)
{
  return QCoreApplication::translate("QgisNativeLayerOps", source);
}

void reportFeedback(const std::function<void(const QString &)> &cb,
                    QWidget *parent,
                    const QString &title,
                    const QString &message,
                    bool isError = true)
{
  if (cb)
    cb(message);
  else if (!isOffscreenPlatform() && isError && !message.isEmpty())
    QMessageBox::warning(parent, title, message);
}

QString driverForSuffix(const QString &suffix)
{
  const QString low = suffix.toLower();
  if (low == QLatin1String("geojson") || low == QLatin1String("json"))
    return QStringLiteral("GeoJSON");
  if (low == QLatin1String("shp"))
    return QStringLiteral("ESRI Shapefile");
  if (low == QLatin1String("csv"))
    return QStringLiteral("CSV");
  return QStringLiteral("GPKG");
}

} // namespace

QWidget *QgisNativeLayerOps::attachCanvasMessageBar(QWidget *canvasWidget,
                                                    const QString &objectName)
{
  auto *canvas = qobject_cast<QgsMapCanvas *>(canvasWidget);
  if (!canvas)
    return nullptr;
  auto *bar = new QgsMessageBar(canvas);
  bar->setObjectName(objectName);
  bar->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  canvas->addOverlayWidget(bar, Qt::TopEdge);
  return bar;
}

bool QgisNativeLayerOps::supportsNativeProperties(const QgsMapLayer *layer,
                                                  const QgsMapCanvas *canvas)
{
  if (!layer)
    return false;
  if (qobject_cast<const QgsVectorLayer *>(layer) ||
      qobject_cast<const QgsRasterLayer *>(layer))
    return true;
  if (!canvas || !layer->isValid())
    return false;
  return qobject_cast<const QgsMeshLayer *>(layer) ||
         qobject_cast<const QgsPointCloudLayer *>(layer) ||
         qobject_cast<const QgsVectorTileLayer *>(layer) ||
         qobject_cast<const QgsTiledSceneLayer *>(layer);
}

bool QgisNativeLayerOps::openNativePropertiesDialog(
    QgsMapLayer *layer,
    QgsMapCanvas *canvas,
    QWidget *parent,
    QgsMessageBar *messageBar,
    const std::function<void(QgsLayerPropertiesDialog *)> &customize)
{
  if (!supportsNativeProperties(layer, canvas))
    return false;

  QgsLayerPropertiesDialog *native = nullptr;
  QgsMessageBar *ownedBar = nullptr;
  const auto ensureBar = [&]() -> QgsMessageBar * {
    if (messageBar)
      return messageBar;
    if (!ownedBar)
      ownedBar = new QgsMessageBar();
    return ownedBar;
  };
  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer))
    native = new QgsVectorLayerProperties(canvas, ensureBar(), vl, parent);
  else if (auto *rl = qobject_cast<QgsRasterLayer *>(layer))
    native = new QgsRasterLayerProperties(rl, canvas, parent);
  else if (auto *ml = qobject_cast<QgsMeshLayer *>(layer))
    native = new QgsMeshLayerProperties(ml, canvas, parent);
  else if (auto *pcl = qobject_cast<QgsPointCloudLayer *>(layer))
    native = new QgsPointCloudLayerProperties(pcl, canvas, ensureBar(), parent);
  else if (auto *vtl = qobject_cast<QgsVectorTileLayer *>(layer))
    native = new QgsVectorTileLayerProperties(vtl, canvas, ensureBar(), parent);
  else if (auto *tsl = qobject_cast<QgsTiledSceneLayer *>(layer))
    native = new QgsTiledSceneLayerProperties(tsl, canvas, ensureBar(), parent);

  if (!native)
  {
    delete ownedBar;
    return false;
  }
  if (ownedBar)
    ownedBar->setParent(native);

  native->setObjectName(QStringLiteral("paleoLayerPropertiesDialog"));
  if (customize)
    customize(native);

  if (isOffscreenPlatform())
  {
    native->deleteLater();
    return false;
  }

  const bool accepted = native->exec() == QDialog::Accepted;
  if (accepted && canvas)
    canvas->refresh();
  native->deleteLater();
  return accepted;
}

QgsMapLayer *QgisNativeLayerOps::layerForTreeIndex(QgsLayerTreeView *view,
                                                   const QModelIndex &index)
{
  if (!view || !index.isValid())
    return nullptr;
  QgsLayerTreeNode *node = view->index2node(index);
  return QgsLayerTree::isLayer(node) ? QgsLayerTree::toLayer(node)->layer() : nullptr;
}

paleo::VoidResult QgisNativeLayerOps::copyLayerStyle(QgsMapLayer *layer)
{
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("layer.missing"), trOps("未选中图层。"));
  QDomDocument doc;
  QString styleErr;
  QgsReadWriteContext ctx;
  layer->exportNamedStyle(doc, styleErr, ctx);
  if (!styleErr.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("style.export_failed"), styleErr);
  const QString xml = doc.toString(2);
  copiedStyleXmlCache() = xml;
  if (!isOffscreenPlatform())
  {
    if (QClipboard *cb = QGuiApplication::clipboard())
      cb->setText(xml);
  }
  return paleo::VoidResult::ok({});
}

bool QgisNativeLayerOps::hasCopiedLayerStyle()
{
  if (!copiedStyleXmlCache().isEmpty())
    return true;
  if (!isOffscreenPlatform())
  {
    if (QClipboard *cb = QGuiApplication::clipboard())
      return looksLikeQgisStyleXml(cb->text());
  }
  return false;
}

paleo::VoidResult QgisNativeLayerOps::pasteLayerStyle(QgsMapLayer *layer, QgsMapCanvas *canvas)
{
  if (!layer)
    return paleo::VoidResult::error(QStringLiteral("layer.missing"), trOps("未选中图层。"));
  QString xml;
  if (!isOffscreenPlatform())
  {
    if (QClipboard *cb = QGuiApplication::clipboard())
    {
      const QString clipText = cb->text();
      if (looksLikeQgisStyleXml(clipText))
        xml = clipText;
    }
  }
  if (xml.isEmpty())
    xml = copiedStyleXmlCache();
  if (xml.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("style.clipboard_empty"),
                                    trOps("剪贴板中没有可粘贴的 QGIS 样式。"));
  QDomDocument doc;
  if (!doc.setContent(xml))
    return paleo::VoidResult::error(QStringLiteral("style.invalid_xml"),
                                    trOps("样式内容格式无效。"));
  QString styleErr;
  if (!layer->importNamedStyle(doc, styleErr) || !styleErr.isEmpty())
    return paleo::VoidResult::error(
        QStringLiteral("style.import_failed"),
        styleErr.isEmpty() ? trOps("粘贴样式失败。") : styleErr);
  layer->triggerRepaint();
  if (canvas)
    canvas->refresh();
  return paleo::VoidResult::ok({});
}

paleo::VoidResult QgisNativeLayerOps::exportLayerStyleToPath(QgsMapLayer *layer, const QString &path)
{
  if (!layer || path.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("layer.missing"), trOps("没有可导出的图层。"));
  QDomDocument doc;
  QString styleErr;
  QgsReadWriteContext ctx;
  layer->exportNamedStyle(doc, styleErr, ctx);
  if (!styleErr.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("style.export_failed"), styleErr);
  QSaveFile f(path);
  const QByteArray bytes = doc.toByteArray(2);
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
    return paleo::VoidResult::error(QStringLiteral("style.write_failed"), f.errorString());
  return paleo::VoidResult::ok({});
}

paleo::VoidResult QgisNativeLayerOps::importLayerStyleFromPath(QgsMapLayer *layer, const QString &path)
{
  if (!layer || path.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("layer.missing"), trOps("没有可导入样式的图层。"));
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return paleo::VoidResult::error(QStringLiteral("style.read_failed"),
                                    trOps("无法读取文件：%1").arg(path));
  QDomDocument doc;
  if (!doc.setContent(&f))
    return paleo::VoidResult::error(QStringLiteral("style.invalid_xml"),
                                    trOps("不是有效的样式文件。"));
  QString styleErr;
  if (!layer->importNamedStyle(doc, styleErr) || !styleErr.isEmpty())
    return paleo::VoidResult::error(
        QStringLiteral("style.import_failed"),
        styleErr.isEmpty() ? trOps("样式导入失败。") : styleErr);
  return paleo::VoidResult::ok({});
}

paleo::VoidResult QgisNativeLayerOps::exportLayerStyleQml(QgsMapLayer *layer, QWidget *parent)
{
  if (!layer || isOffscreenPlatform())
    return paleo::VoidResult::error(QStringLiteral("style.unavailable"), QString());
  const QString path = QFileDialog::getSaveFileName(
      parent, trOps("导出样式"),
      layer->name() + QStringLiteral(".qml"),
      trOps("QGIS 样式文件 (*.qml)"));
  if (path.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("cancelled"), QString());
  return exportLayerStyleToPath(layer, path);
}

paleo::VoidResult QgisNativeLayerOps::importLayerStyleQml(QgsMapLayer *layer, QgsMapCanvas *canvas,
                                                          QWidget *parent)
{
  if (!layer || isOffscreenPlatform())
    return paleo::VoidResult::error(QStringLiteral("style.unavailable"), QString());
  const QString path = QFileDialog::getOpenFileName(
      parent, trOps("加载样式"), QString(),
      trOps("QGIS 样式文件 (*.qml)"));
  if (path.isEmpty())
    return paleo::VoidResult::error(QStringLiteral("cancelled"), QString());
  const auto res = importLayerStyleFromPath(layer, path);
  if (!res)
    return res;
  layer->triggerRepaint();
  if (canvas)
    canvas->refresh();
  return paleo::VoidResult::ok({});
}

QgsMapLayer *QgisNativeLayerOps::duplicateLayer(QgsProject *project,
                                                QgsLayerTreeView *view,
                                                QgsMapLayer *layer)
{
  if (!project || !layer)
    return nullptr;
  QgsMapLayer *dup = layer->clone();
  if (!dup)
    return nullptr;
  dup->setName(layer->name() + trOps(" 副本"));
  dup->removeCustomProperty(QStringLiteral("paleoLayerId"));
  project->addMapLayer(dup, false);
  QgsLayerTree *root = project->layerTreeRoot();
  if (root)
  {
    QgsLayerTreeGroup *parent = root;
    if (QgsLayerTreeLayer *origNode = root->findLayer(layer->id()))
    {
      if (QgsLayerTreeNode *p = origNode->parent(); p && QgsLayerTree::isGroup(p))
        parent = QgsLayerTree::toGroup(p);
    }
    parent->insertChildNode(-1, new QgsLayerTreeLayer(dup));
  }
  if (view)
    view->setCurrentLayer(dup);
  return dup;
}

bool QgisNativeLayerOps::openFilterDialog(QgsVectorLayer *layer, QgsMapCanvas *canvas,
                                          QWidget *parent, QString *feedback)
{
  if (!layer)
    return false;
  if (layer->isEditable())
  {
    if (feedback)
      *feedback = trOps("图层「%1」正在编辑中，请先保存或放弃编辑再设置过滤条件。").arg(layer->name());
    return false;
  }
  auto *dlg = new QgsQueryBuilder(layer, parent);
  dlg->setObjectName(QStringLiteral("paleoLayerFilterDialog"));
  if (isOffscreenPlatform())
  {
    dlg->deleteLater();
    return false;
  }
  const bool accepted = dlg->exec() == QDialog::Accepted;
  if (accepted)
  {
    if (!layer->setSubsetString(dlg->sql()))
    {
      if (feedback)
        *feedback = trOps("无法应用过滤条件到图层「%1」。").arg(layer->name());
      dlg->deleteLater();
      return false;
    }
    if (canvas)
      canvas->refresh();
  }
  dlg->deleteLater();
  return accepted;
}

bool QgisNativeLayerOps::openSetCrsDialog(QgsMapLayer *layer, QgsMapCanvas *canvas,
                                          QWidget *parent)
{
  if (!layer)
    return false;
  auto *dlg = new QgsProjectionSelectionDialog(parent);
  dlg->setObjectName(QStringLiteral("paleoLayerCrsDialog"));
  dlg->setCrs(layer->crs());
  if (isOffscreenPlatform())
  {
    dlg->deleteLater();
    return false;
  }
  const bool accepted = dlg->exec() == QDialog::Accepted;
  if (accepted && dlg->crs().isValid())
  {
    layer->setCrs(dlg->crs());
    layer->triggerRepaint();
    if (canvas)
      canvas->refresh();
  }
  dlg->deleteLater();
  return accepted;
}

bool QgisNativeLayerOps::toggleVectorEditing(QgsVectorLayer *layer, QgsMapCanvas *canvas,
                                             QWidget *parent, QString *feedback,
                                             QgisEditingService *editingSvc)
{
  if (!layer)
    return false;
  if (!layer->isEditable())
  {
    if (layer->customProperty(QStringLiteral("paleo.locked")).toBool())
    {
      if (feedback)
        *feedback = trOps("图层「%1」已锁定只读，请先解锁再进入编辑。").arg(layer->name());
      return false;
    }
    if (!layer->supportsEditing())
    {
      if (feedback)
        *feedback = trOps("图层「%1」数据源不支持编辑。").arg(layer->name());
      return false;
    }
    QString err;
    const bool started = editingSvc ? editingSvc->beginEdit(layer, &err) : layer->startEditing();
    if (!started)
    {
      if (feedback)
        *feedback = err.isEmpty() ? trOps("无法开启图层「%1」的编辑会话。").arg(layer->name()) : err;
      return false;
    }
    if (canvas)
      canvas->refresh();
    return true;
  }

  // 服务会话统一走 QgisEditingService（busy 标记/单写队列/信号），无服务时回退裸调用。
  bool ok = true;
  QString err;
  if (layer->isModified() && !isOffscreenPlatform())
  {
    const auto ans = QMessageBox::question(
        parent, trOps("结束编辑"),
        trOps("图层「%1」有未保存的编辑，是否保存修改？").arg(layer->name()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);
    if (ans == QMessageBox::Cancel)
      return false;
    if (ans == QMessageBox::Discard)
      ok = editingSvc ? editingSvc->rollbackEdit(layer) : layer->rollBack();
    else
      ok = editingSvc ? editingSvc->commitEdit(layer, &err) : layer->commitChanges();
  }
  else
  {
    ok = editingSvc ? editingSvc->commitEdit(layer, &err) : layer->commitChanges();
  }
  if (!ok && feedback)
  {
    const QString detail = !err.isEmpty() ? err : layer->commitErrors().join(QLatin1String("; "));
    *feedback = trOps("保存或结束图层「%1」编辑失败：%2").arg(layer->name(), detail);
  }
  if (canvas)
    canvas->refresh();
  return ok;
}

bool QgisNativeLayerOps::exportVectorLayerAs(QgsVectorLayer *layer, QWidget *parent,
                                             QString *feedback)
{
  if (!layer || isOffscreenPlatform())
    return false;
  const QString path = QFileDialog::getSaveFileName(
      parent, trOps("导出 / 另存要素为"),
      layer->name() + QStringLiteral(".gpkg"),
      trOps("GeoPackage (*.gpkg);;GeoJSON (*.geojson);;ESRI Shapefile (*.shp);;CSV (*.csv)"));
  if (path.isEmpty())
    return false;
  QgsVectorFileWriter::SaveVectorOptions opts;
  opts.driverName = driverForSuffix(QFileInfo(path).suffix());
  opts.fileEncoding = QStringLiteral("UTF-8");
  opts.actionOnExistingFile = QgsVectorFileWriter::CreateOrOverwriteFile;
  QString errMsg;
  const auto rc = QgsVectorFileWriter::writeAsVectorFormatV3(
      layer, path, QgsProject::instance()->transformContext(), opts, &errMsg);
  if (rc != QgsVectorFileWriter::NoError)
  {
    if (feedback)
      *feedback = errMsg.isEmpty() ? trOps("导出要素失败。") : errMsg;
    return false;
  }
  return true;
}

QList<QAction *> QgisNativeLayerOps::populateNativeLayerActions(
    QMenu *menu,
    QgsLayerTreeView *view,
    QgsMapCanvas *canvas,
    QgsProject *project,
    QWidget *hostParent,
    bool allowProjectMutations,
    bool includeStyleQml,
    const std::function<void(const QString &)> &feedbackCb,
    const std::function<void()> &openLiveStylingCb,
    QgisEditingService *editingSvc)
{
  QList<QAction *> added;
  if (!menu || !view)
    return added;
  Q_UNUSED(project)

  QgsLayerTreeNode *node = view->currentNode();
  QgsMapLayer *layer = view->currentLayer();
  if (!node && !layer)
    return added;

  added.append(menu->addSeparator());
  auto *acts = view->defaultActions();

  if (node && QgsLayerTree::isGroup(node))
  {
    if (canvas)
    {
      QAction *zoomGrp = acts->actionZoomToGroup(canvas, menu);
      menu->addAction(zoomGrp);
      added.append(zoomGrp);
    }
    if (allowProjectMutations)
    {
      QAction *excl = acts->actionMutuallyExclusiveGroup(menu);
      menu->addAction(excl);
      added.append(excl);
    }
    return added;
  }

  if (!layer)
  {
    menu->removeAction(added.takeLast());
    return added;
  }

  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer))
  {
    if (allowProjectMutations)
    {
      auto *editAct = new QAction(
          QgsApplication::getThemeIcon(QStringLiteral("/mActionToggleEditing.svg")),
          trOps("切换编辑状态"), menu);
      editAct->setObjectName(QStringLiteral("qgisNativeToggleEditingAction"));
      editAct->setCheckable(true);
      editAct->setChecked(vl->isEditable());
      const bool locked = vl->customProperty(QStringLiteral("paleo.locked")).toBool();
      const bool editableSupported = vl->supportsEditing();
      if (!vl->isEditable() && (locked || !editableSupported))
      {
        editAct->setEnabled(false);
        editAct->setToolTip(locked ? trOps("图层已锁定只读") : trOps("数据源不支持编辑"));
      }
      QObject::connect(editAct, &QAction::triggered, menu,
                       [vl, canvas, hostParent, feedbackCb, editingSvc] {
                         QString msg;
                         if (!toggleVectorEditing(vl, canvas, hostParent, &msg, editingSvc) && !msg.isEmpty())
                           reportFeedback(feedbackCb, hostParent, trOps("切换编辑状态"), msg);
                       });
      menu->addAction(editAct);
      added.append(editAct);
    }

    auto *filterAct = new QAction(
        QgsApplication::getThemeIcon(QStringLiteral("/mActionFilter2.svg")),
        trOps("过滤…"), menu);
    filterAct->setObjectName(QStringLiteral("qgisNativeFilterAction"));
    if (vl->isEditable())
    {
      filterAct->setEnabled(false);
      filterAct->setToolTip(trOps("编辑中的图层不能设置过滤条件"));
    }
    QObject::connect(filterAct, &QAction::triggered, menu,
                     [vl, canvas, hostParent, feedbackCb] {
                       QString msg;
                       if (!openFilterDialog(vl, canvas, hostParent, &msg) && !msg.isEmpty())
                         reportFeedback(feedbackCb, hostParent, trOps("过滤要素"), msg);
                     });
    menu->addAction(filterAct);
    added.append(filterAct);

    auto *exportAct = new QAction(
        QgsApplication::getThemeIcon(QStringLiteral("/mActionFileSaveAs.svg")),
        trOps("导出 / 另存要素为…"), menu);
    exportAct->setObjectName(QStringLiteral("qgisNativeExportLayerAction"));
    QObject::connect(exportAct, &QAction::triggered, menu,
                     [vl, hostParent, feedbackCb] {
                       QString msg;
                       if (!exportVectorLayerAs(vl, hostParent, &msg) && !msg.isEmpty())
                         reportFeedback(feedbackCb, hostParent, trOps("导出要素"), msg);
                     });
    menu->addAction(exportAct);
    added.append(exportAct);
  }

  auto *crsAct = new QAction(
      QgsApplication::getThemeIcon(QStringLiteral("/mActionSetProjection.svg")),
      trOps("设置图层坐标系 (CRS)…"), menu);
  crsAct->setObjectName(QStringLiteral("qgisNativeSetCrsAction"));
  QObject::connect(crsAct, &QAction::triggered, menu, [layer, canvas, hostParent] {
    openSetCrsDialog(layer, canvas, hostParent);
  });
  menu->addAction(crsAct);
  added.append(crsAct);

  auto *styleMenu = new QMenu(trOps("样式"), menu);
  styleMenu->setObjectName(QStringLiteral("qgisNativeStyleMenu"));
  if (openLiveStylingCb)
  {
    auto *liveAct = styleMenu->addAction(trOps("实时样式面板 (F7)"));
    liveAct->setObjectName(QStringLiteral("qgisNativeLiveStylingAction"));
    QObject::connect(liveAct, &QAction::triggered, menu,
                     [openLiveStylingCb] { openLiveStylingCb(); });
    styleMenu->addSeparator();
  }
  auto *copyStyleAct = styleMenu->addAction(trOps("复制样式"));
  copyStyleAct->setObjectName(QStringLiteral("qgisNativeCopyStyleAction"));
  QObject::connect(copyStyleAct, &QAction::triggered, menu,
                   [layer, hostParent, feedbackCb] {
                     const auto r = copyLayerStyle(layer);
                     if (!r && !r.message().isEmpty())
                       reportFeedback(feedbackCb, hostParent, trOps("复制样式"), r.message());
                   });
  auto *pasteStyleAct = styleMenu->addAction(trOps("粘贴样式"));
  pasteStyleAct->setObjectName(QStringLiteral("qgisNativePasteStyleAction"));
  const bool canPaste = hasCopiedLayerStyle();
  pasteStyleAct->setEnabled(canPaste);
  if (!canPaste)
    pasteStyleAct->setToolTip(trOps("请先在任意图层上执行「复制样式」"));
  QObject::connect(pasteStyleAct, &QAction::triggered, menu,
                   [layer, canvas, hostParent, feedbackCb] {
                     const auto r = pasteLayerStyle(layer, canvas);
                     if (!r && !r.message().isEmpty())
                       reportFeedback(feedbackCb, hostParent, trOps("粘贴样式"), r.message());
                   });

  if (includeStyleQml)
  {
    styleMenu->addSeparator();
    auto *expQml = styleMenu->addAction(trOps("导出样式 .qml…"));
    expQml->setObjectName(QStringLiteral("qgisNativeExportQmlAction"));
    QObject::connect(expQml, &QAction::triggered, menu,
                     [layer, hostParent, feedbackCb] {
                       const auto r = exportLayerStyleQml(layer, hostParent);
                       if (!r && !r.message().isEmpty())
                         reportFeedback(feedbackCb, hostParent, trOps("导出样式"), r.message());
                     });
    auto *impQml = styleMenu->addAction(trOps("加载样式 .qml…"));
    impQml->setObjectName(QStringLiteral("qgisNativeImportQmlAction"));
    QObject::connect(impQml, &QAction::triggered, menu,
                     [layer, canvas, hostParent, feedbackCb] {
                       const auto r = importLayerStyleQml(layer, canvas, hostParent);
                       if (!r && !r.message().isEmpty())
                         reportFeedback(feedbackCb, hostParent, trOps("加载样式"), r.message());
                     });
  }

  added.append(menu->addMenu(styleMenu));
  return added;
}

QWidget *QgisNativeLayerOps::createLiveLayerStylingWidget(
    QWidget *parent,
    QWidget *canvasWidget,
    QWidget *treeViewWidget,
    QWidget *messageBar,
    const QString &objectName,
    bool showCloseButton,
    const std::function<void(const QString &)> &onFullProperties,
    const std::function<void()> &onClose)
{
  auto *w = new QgisLiveLayerStylingWidget(parent);
  w->setObjectName(objectName);
  w->setShowCloseButton(showCloseButton);
  w->setCanvasWidget(canvasWidget);
  if (messageBar)
    w->setMessageBar(messageBar);
  if (treeViewWidget)
    w->bindLayerTreeView(treeViewWidget);
  if (onFullProperties)
  {
    QObject::connect(w, &QgisLiveLayerStylingWidget::fullPropertiesRequested, w,
                     [onFullProperties](const QString &layerId) { onFullProperties(layerId); });
  }
  if (onClose)
  {
    QObject::connect(w, &QgisLiveLayerStylingWidget::closeRequested, w,
                     [onClose] { onClose(); });
  }
  return w;
}
