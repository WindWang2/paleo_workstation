// 层：QGIS 封装
#include "map2dviewhost.h"

#include "coordinateformat.h"
#include "previewidentify.h"
#include "previewmaptools.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"
#include "qgisnativelayerops.h"
#include "qgisprojectservice.h"

#include <QAction>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHash>
#include <QMenu>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QVBoxLayout>

#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmapsettings.h>
#include <qgspointxy.h>
#include <qgsmessagebar.h>
#include <qgsproject.h>
#include <qgsrectangle.h>
#include <qgsvectorlayer.h>

#include <cmath>

namespace {

bool isOffscreenPlatform() {
  return QGuiApplication::platformName() == QLatin1String("offscreen");
}

QgsMapLayer *resolveProjectLayer(QgisProjectService *projectSvc, const QString &layerId) {
  if (layerId.isEmpty())
    return nullptr;
  QgsProject *proj = projectSvc ? projectSvc->project() : QgsProject::instance();
  if (!proj)
    return nullptr;
  const auto layers = proj->mapLayers();
  for (auto it = layers.cbegin(); it != layers.cend(); ++it) {
    if (it.value() && it.value()->customProperty(QStringLiteral("paleoLayerId")).toString() == layerId)
      return it.value();
  }
  for (auto it = layers.cbegin(); it != layers.cend(); ++it) {
    if (it.value() && it.value()->id() == layerId)
      return it.value();
  }
  return nullptr;
}

QString formatIdentifyResults(const QVector<PreviewIdentifyResult> &hits) {
  if (hits.isEmpty())
    return QObject::tr("未命中任何要素或栅格像元。");
  QStringList blocks;
  for (const PreviewIdentifyResult &h : hits) {
    QStringList lines;
    const QString name = h.layerName.isEmpty() ? (h.layer ? h.layer->name() : QObject::tr("图层")) : h.layerName;
    if (h.isRaster) {
      if (h.rasterValid) {
        lines.append(QObject::tr("[%1] 波段 %2：最近邻 %3，双线性 %4")
                         .arg(name)
                         .arg(h.rasterBand)
                         .arg(QString::number(h.rasterValueNearest, 'g', 8),
                              QString::number(h.rasterValueBilinear, 'g', 8)));
      } else {
        lines.append(QObject::tr("[%1] 波段 %2：无有效值").arg(name).arg(h.rasterBand));
      }
    } else {
      lines.append(QObject::tr("[%1] 要素 ID %2").arg(name).arg(h.featureId));
      for (auto it = h.attributes.cbegin(); it != h.attributes.cend(); ++it) {
        lines.append(QStringLiteral("  %1: %2").arg(it.key(), it.value().toString()));
      }
    }
    blocks.append(lines.join(QLatin1Char('\n')));
  }
  return blocks.join(QStringLiteral("\n\n"));
}

} // namespace

void Map2DViewHost::setupMapToolsAndContextMenu() {
  if (!m_canvas)
    return;
  m_tools = new PreviewMapToolManager(m_canvas, m_canvas);
  m_identifyCore = new PreviewIdentifyCore(this);

  connect(m_tools, &PreviewMapToolManager::toolActivated, this, [this](const QString &id) {
    if (!m_teardown)
      emit activeToolChanged(id);
  });
  connect(m_tools, &PreviewMapToolManager::measurementChanged, this,
          [this](const QVector<QgsPointXY> &, double length, double area, bool finished) {
            if (m_teardown || !m_tools)
              return;
            QString text;
            if (m_tools->activeToolId() == PreviewMapToolManager::kMeasureArea) {
              text = tr("周长 %1 · 面积 %2%3")
                         .arg(PreviewMapFormat::length(length),
                              PreviewMapFormat::area(area),
                              finished ? tr(" · 完成") : QString());
            } else {
              text = tr("长度 %1%2")
                         .arg(PreviewMapFormat::length(length),
                              finished ? tr(" · 完成") : QString());
            }
            emit measurementTextChanged(text);
          });
  connect(m_tools, &PreviewMapToolManager::measurementCleared, this, [this] {
    if (!m_teardown)
      emit measurementTextChanged(QString());
  });
  connect(m_tools, &PreviewMapToolManager::identifyPointRequested, this,
          [this](const QgsPointXY &pt) { runIdentifyAtPoint(pt.x(), pt.y()); });
  connect(m_tools, &PreviewMapToolManager::identifyRectRequested, this,
          [this](const QgsRectangle &r) {
            runIdentifyInRect(r.xMinimum(), r.yMinimum(), r.xMaximum(), r.yMaximum());
          });

  m_canvas->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_canvas, &QWidget::customContextMenuRequested, this,
          [this](const QPoint &pos) { showCanvasContextMenu(pos); });

  m_messageBar = QgisNativeLayerOps::attachCanvasMessageBar(
      m_canvas, QStringLiteral("map2dMessageBar"));

  m_tools->activate(PreviewMapToolManager::kPan);
}

void Map2DViewHost::activateTool(const QString &toolId) {
  if (!m_tools)
    return;
  const QString id = toolId.isEmpty() ? PreviewMapToolManager::kPan : toolId;
  m_tools->activate(id);
}

QString Map2DViewHost::activeToolId() const {
  return m_tools ? m_tools->activeToolId() : QString();
}

void Map2DViewHost::openNativeLayerProperties(const QString &layerId) {
  QgsMapLayer *layer = resolveProjectLayer(m_projectSvc, layerId);
  if (!layer)
    return;
  (void)QgisNativeLayerOps::openNativePropertiesDialog(
      layer, m_canvas, this, qobject_cast<QgsMessageBar *>(m_messageBar));
}

void Map2DViewHost::runIdentifyAtPoint(double x, double y) {
  if (!m_canvas || !m_identifyCore)
    return;
  const double mupp = m_canvas->mapUnitsPerPixel();
  const double tol = (mupp > 0.0 && std::isfinite(mupp)) ? 8.0 * mupp : 20.0;
  const auto hits = m_identifyCore->identifyPoint(
      m_canvas->layers(), QgsPointXY(x, y), tol, 10,
      m_canvas->mapSettings().destinationCrs(),
      m_canvas->mapSettings().transformContext());
  QHash<QgsVectorLayer *, QgsFeatureIds> toFlash;
  for (const auto &h : hits) {
    if (!h.isRaster && h.featureId >= 0) {
      if (auto *vl = qobject_cast<QgsVectorLayer *>(h.layer.data()))
        toFlash[vl].insert(h.featureId);
    }
  }
  for (auto it = toFlash.cbegin(); it != toFlash.cend(); ++it)
    m_canvas->flashFeatureIds(it.key(), it.value());
  presentIdentifyResults(formatIdentifyResults(hits));
}

void Map2DViewHost::runIdentifyInRect(double minX, double minY, double maxX, double maxY) {
  if (!m_canvas || !m_identifyCore)
    return;
  const QgsRectangle rect(minX, minY, maxX, maxY);
  const auto hits = m_identifyCore->identifyRect(
      m_canvas->layers(), rect, 30,
      m_canvas->mapSettings().destinationCrs(),
      m_canvas->mapSettings().transformContext());
  QHash<QgsVectorLayer *, QgsFeatureIds> toFlash;
  for (const auto &h : hits) {
    if (!h.isRaster && h.featureId >= 0) {
      if (auto *vl = qobject_cast<QgsVectorLayer *>(h.layer.data()))
        toFlash[vl].insert(h.featureId);
    }
  }
  for (auto it = toFlash.cbegin(); it != toFlash.cend(); ++it)
    m_canvas->flashFeatureIds(it.key(), it.value());
  presentIdentifyResults(formatIdentifyResults(hits));
}

void Map2DViewHost::presentIdentifyResults(const QString &summary) {
  emit identifySummaryReady(summary);
  if (isOffscreenPlatform())
    return;
  if (!m_identifyDialog) {
    auto *dlg = new QDialog(this);
    dlg->setObjectName(QStringLiteral("map2dIdentifyResultDialog"));
    dlg->setWindowTitle(tr("要素识别结果"));
    dlg->resize(420, 320);
    auto *lay = new QVBoxLayout(dlg);
    lay->setContentsMargins(16, 16, 16, 16);
    lay->setSpacing(8);
    auto *edit = new QPlainTextEdit(dlg);
    edit->setObjectName(QStringLiteral("map2dIdentifyResultText"));
    edit->setReadOnly(true);
    lay->addWidget(edit, 1);
    auto *btns = new QDialogButtonBox(QDialogButtonBox::Close, dlg);
    connect(btns, &QDialogButtonBox::rejected, dlg, &QDialog::close);
    lay->addWidget(btns);
    m_identifyDialog = dlg;
  }
  if (auto *edit = m_identifyDialog->findChild<QPlainTextEdit *>(QStringLiteral("map2dIdentifyResultText")))
    edit->setPlainText(summary);
  m_identifyDialog->show();
  m_identifyDialog->raise();
}

void Map2DViewHost::showCanvasContextMenu(const QPoint &pos) {
  if (!m_canvas)
    return;
  QMenu menu(m_canvas);
  auto *fullAct = menu.addAction(tr("缩放到全图"));
  connect(fullAct, &QAction::triggered, this, &Map2DViewHost::zoomToFullExtent);

  const QList<QgsMapLayer *> layers = m_canvas->layers();
  if (!layers.isEmpty()) {
    QMenu *zoomMenu = menu.addMenu(tr("缩放至图层"));
    for (QgsMapLayer *l : layers) {
      if (!l)
        continue;
      QAction *a = zoomMenu->addAction(l->name());
      connect(a, &QAction::triggered, this, [this, l] {
        if (!m_canvas || !l)
          return;
        const QgsRectangle mapped = paleo::mapreference::mapExtent(m_canvas, l->extent(), l->crs());
        if (!mapped.isNull() && !mapped.isEmpty()) {
          m_canvas->setExtent(mapped);
          m_canvas->refresh();
        }
      });
    }
  }

  menu.addSeparator();
  const QgsCoordinateReferenceSystem crs = m_canvas->mapSettings().destinationCrs();
  const QString curCoord = m_hasLastMousePos
                               ? paleo::coordinates::formatPoint(
                                     QgsPointXY(m_lastMouseX, m_lastMouseY), crs,
                                     paleo::coordinates::OrdinateFormat::Decimal, 2)
                               : tr("无光标位置");
  QAction *copyCurAct = menu.addAction(tr("复制坐标（%1）").arg(curCoord));
  copyCurAct->setEnabled(m_hasLastMousePos);
  connect(copyCurAct, &QAction::triggered, this, [this, curCoord] {
    if (QClipboard *cb = QGuiApplication::clipboard(); cb && m_hasLastMousePos)
      cb->setText(curCoord);
  });

  QAction *copyWgsAct = menu.addAction(tr("复制 WGS84 坐标"));
  copyWgsAct->setEnabled(m_hasLastMousePos && crs.isValid());
  connect(copyWgsAct, &QAction::triggered, this, [this, crs] {
    if (!m_canvas || !m_hasLastMousePos)
      return;
    const QgsCoordinateReferenceSystem wgs(QStringLiteral("EPSG:4326"));
    QgsPointXY pt(m_lastMouseX, m_lastMouseY);
    if (crs != wgs) {
      try {
        QgsCoordinateTransform xf(crs, wgs, m_canvas->mapSettings().transformContext());
        if (!xf.isValid())
          return;
        pt = xf.transform(pt);
      } catch (const QgsCsException &) {
        return;
      }
    }
    if (QClipboard *cb = QGuiApplication::clipboard())
      cb->setText(QStringLiteral("%1, %2").arg(QString::number(pt.x(), 'f', 6),
                                               QString::number(pt.y(), 'f', 6)));
  });

  QAction *copyShotAct = menu.addAction(tr("复制画布截图"));
  connect(copyShotAct, &QAction::triggered, this, [this] {
    if (!m_canvas)
      return;
    if (QClipboard *cb = QGuiApplication::clipboard())
      cb->setPixmap(m_canvas->grab());
  });

  menu.addSeparator();
  QgsMapLayer *topLayer = layers.isEmpty() ? nullptr : layers.first();
  if (topLayer) {
    QAction *propsAct = menu.addAction(tr("顶层图层属性（%1）…").arg(topLayer->name()));
    connect(propsAct, &QAction::triggered, this, [this, topLayer] {
      const QString paleoId = topLayer->customProperty(QStringLiteral("paleoLayerId")).toString();
      const QString key = paleoId.isEmpty() ? topLayer->id() : paleoId;
      emit layerPropertiesRequested(key);
    });
  }
  QAction *refreshAct = menu.addAction(tr("刷新画布"));
  connect(refreshAct, &QAction::triggered, this, [this] {
    if (m_canvas)
      m_canvas->refresh();
  });

  menu.exec(m_canvas->mapToGlobal(pos));
}
