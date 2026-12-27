// 层：QGIS 封装
#include "wellsectionmapband.h"

#include <qgscoordinatetransform.h>
#include <qgsexpression.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfields.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsrubberband.h>
#include <qgsvectorlayer.h>

#include <QColor>
#include <QtGlobal>
#include <cmath>

WellSectionMapBand::WellSectionMapBand(QgsMapCanvas *canvas,
                                       QObject *parent)
    : QObject(parent), m_canvas(canvas)
{
}

WellSectionMapBand::~WellSectionMapBand()
{
  if (m_band)
    m_band->deleteLater();
}

void WellSectionMapBand::setWellLayer(QgsVectorLayer *layer,
                                      const QString &idField)
{
  m_layer = layer;
  m_idField = idField;
}

void WellSectionMapBand::setCompanionLayerMode(bool enabled)
{
  m_companionLayerMode = enabled;
  if (m_companionLayerMode && m_band)
    m_band->hide();
}

void WellSectionMapBand::setSectionPath(
    const QVector<QPair<double, double>> &points)
{
  if (!m_canvas)
    return;
  if (m_companionLayerMode)
  {
    if (m_band)
      m_band->hide();
    return;
  }
  if (points.size() < 2)
  {
    if (m_band)
      m_band->hide();
    return;
  }
  if (!m_band)
  {
    m_band = new QgsRubberBand(m_canvas, Qgis::GeometryType::Line);
    // 主 token 色（chrome 侧联动元素，非纸面图件）。
    m_band->setColor(QColor(QStringLiteral("#1B73D0")));
    m_band->setWidth(2);
    m_band->setLineStyle(Qt::DashLine);
  }
  // 井位层 CRS → 地图目标 CRS（无层时按已是地图坐标处理）。
  const QgsCoordinateReferenceSystem source =
      m_layer ? m_layer->crs() : QgsCoordinateReferenceSystem();
  QgsCoordinateTransform transform;
  if (m_layer && source.isValid())
    transform = QgsCoordinateTransform(
        source, m_canvas->mapSettings().destinationCrs(),
        m_canvas->mapSettings().transformContext()); // PW-068：与画布同一变换上下文
  if(m_layer&&source.isValid()&&!transform.isValid()){m_band->hide();return;}
  QVector<QgsPointXY> projected;
  for (const auto &pt : points)
  {
    if(!std::isfinite(pt.first)||!std::isfinite(pt.second)){m_band->hide();return;}
    QgsPointXY p(pt.first, pt.second);
    if (transform.isValid())
    {
      try
      {
        p = transform.transform(p);
      }
      catch (const QgsCsException &)
      {
        m_band->hide();return; // Never join across an unprojectable vertex.
      }
    }
    if(!std::isfinite(p.x())||!std::isfinite(p.y())){m_band->hide();return;}
    projected.push_back(p);
  }
  m_band->reset(Qgis::GeometryType::Line);
  for(const auto& point:projected)m_band->addPoint(point);
  m_band->show();
}

void WellSectionMapBand::flashWell(const QString &wellId)
{
  if (!m_canvas || !m_layer || wellId.isEmpty())
    return;
  const int idx = m_layer->fields().indexOf(m_idField);
  if (idx < 0)
    return;
  QgsFeatureRequest req;
  // quotedValue 自带引号——外层不能再包一层（轮 2：双重引号永不命中）。
  req.setFilterExpression(QStringLiteral("%1 = %2").arg(
      QgsExpression::quotedColumnRef(m_idField),
      QgsExpression::quotedValue(wellId)));
  req.setSubsetOfAttributes(QgsAttributeList{idx});
  req.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
  QgsFeature f;
  QgsFeatureIterator it = m_layer->getFeatures(req);
  QgsFeatureIds fids;
  while (it.nextFeature(f))
    fids << f.id();
  if (fids.isEmpty())
    return;
  const QColor primary(QStringLiteral("#1B73D0"));
  m_canvas->flashFeatureIds(m_layer, fids, primary,
                            QColor(primary.red(), primary.green(), primary.blue(), 0),
                            3, 500);
}

bool WellSectionMapBand::ensureBoundsVisibleIfOutside(
    double minX, double minY, double maxX, double maxY)
{
  if (!m_canvas || !m_canvas->isVisible() ||
      !std::isfinite(minX) || !std::isfinite(minY) ||
      !std::isfinite(maxX) || !std::isfinite(maxY))
    return false;
  QgsRectangle bbox(qMin(minX, maxX), qMin(minY, maxY),
                    qMax(minX, maxX), qMax(minY, maxY));
  const QgsCoordinateReferenceSystem dstCrs = m_canvas->mapSettings().destinationCrs();
  if (m_layer && m_layer->crs().isValid() && dstCrs.isValid() && m_layer->crs() != dstCrs) {
    try {
      QgsCoordinateTransform xform(m_layer->crs(), dstCrs, m_canvas->mapSettings().transformContext());
      if (!xform.isValid())
        return false;
      bbox = xform.transformBoundingBox(bbox);
    } catch (const QgsCsException &) {
      return false;
    }
  }
  // QGIS 把单轴零跨度的包围盒判为 empty，但正东西/正南北向剖面天然零高/零宽——
  // 下面的 padX/padY 会用 minPad 补足跨度，不能在这里 fail-closed，否则视野外的
  // 正交剖面永远不再自动定位。只有 null/非有限/反向盒才是变换失败后的垃圾。
  if (!bbox.isFinite() || bbox.isNull() || bbox.width() < 0.0 || bbox.height() < 0.0)
    return false;
  const QgsRectangle cur = m_canvas->extent();
  if (!cur.isEmpty() && cur.intersects(bbox))
    return false;
  const double minPad = dstCrs.isGeographic() ? 0.0005 : 50.0;
  const double padX = qMax(bbox.width() * 0.15, minPad);
  const double padY = qMax(bbox.height() * 0.15, minPad);
  m_canvas->setExtent(QgsRectangle(bbox.xMinimum() - padX, bbox.yMinimum() - padY,
                                   bbox.xMaximum() + padX, bbox.yMaximum() + padY));
  m_canvas->refresh();
  return true;
}
