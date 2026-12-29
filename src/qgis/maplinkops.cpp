// 层：QGIS 封装
#include "maplinkops.h"
#include "maplinkiface.h"

#include "catalog/datacatalog.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"

#include <QColor>
#include <QPointer>

#include <qgscoordinatereferencesystem.h>
#include <qgsmapcanvas.h>
#include <qgspointxy.h>
#include <qgsvertexmarker.h>

#include <cmath>
#include <memory>

namespace paleo::maplink
{
namespace
{
// PW-064（缓解）：悬停/点击每次 fromWkt 解析本地测网 CRS 代价高——按 WKT 文本
// 缓存（GUI 线程调用；thread_local 保证跨线程也安全）。
QgsCoordinateReferenceSystem cachedLocalGridCrs()
{
  thread_local QString wkt;
  thread_local QgsCoordinateReferenceSystem crs;
  const QString now = DataCatalog::localGridCrsWkt();
  if (now != wkt || !crs.isValid())
  {
    wkt = now;
    crs = QgsCoordinateReferenceSystem::fromWkt(now);
  }
  return crs;
}

QgsCoordinateReferenceSystem resolveSourceCrs(const QString &sourceCrs)
{
  return sourceCrs.isEmpty() ? cachedLocalGridCrs() : QgsCoordinateReferenceSystem(sourceCrs);
}

class CanvasCursorBackendImpl final : public CanvasCursorBackend
{
public:
  explicit CanvasCursorBackendImpl(QObject *rawCanvas)
    : m_canvas(qobject_cast<QgsMapCanvas *>(rawCanvas))
  {
    if (m_canvas)
    {
      m_destroyConn = QObject::connect(m_canvas.data(), &QObject::destroyed,
                                       [this]() { m_cursorMarker = nullptr; });
    }
  }

  ~CanvasCursorBackendImpl() override
  {
    if (m_destroyConn)
      QObject::disconnect(m_destroyConn);
    if (m_canvas)
      delete m_cursorMarker;
  }

  bool hasCanvas() const override { return m_canvas != nullptr; }

  void hide() override
  {
    if (m_cursorMarker)
      m_cursorMarker->hide();
  }

  void showAt(double mapX, double mapY, const QString &sourceCrs) override
  {
    if (!m_canvas)
      return;
    if (!std::isfinite(mapX) || !std::isfinite(mapY))
    {
      hide();
      return;
    }
    if (!m_cursorMarker)
    {
      m_cursorMarker = new QgsVertexMarker(m_canvas);
      m_cursorMarker->setIconType(QgsVertexMarker::ICON_CROSS);
      m_cursorMarker->setColor(QColor(QStringLiteral("#1B73D0")));
      m_cursorMarker->setIconSize(14);
      m_cursorMarker->setPenWidth(2);
    }
    QgsPointXY mapped(mapX, mapY);
    const auto destCrs = m_canvas->mapSettings().destinationCrs();
    if (destCrs.isValid() &&
        !paleo::mapreference::transformPoint(m_canvas, QgsPointXY(mapX, mapY),
                                             resolveSourceCrs(sourceCrs), destCrs, &mapped))
    {
      m_cursorMarker->hide();
      return;
    }
    m_cursorMarker->setCenter(mapped);
    m_cursorMarker->show();
  }

  void centerAt(double mapX, double mapY, const QString &sourceCrs) override
  {
    if (!m_canvas || !std::isfinite(mapX) || !std::isfinite(mapY))
      return;
    QgsPointXY mapped(mapX, mapY);
    const auto destCrs = m_canvas->mapSettings().destinationCrs();
    if (destCrs.isValid() &&
        !paleo::mapreference::transformPoint(m_canvas, QgsPointXY(mapX, mapY),
                                             resolveSourceCrs(sourceCrs), destCrs, &mapped))
      return;
    m_canvas->setCenter(mapped);
    m_canvas->refresh();
  }

  bool transformCanvasPointsToSource(const QVector<QPointF> &canvasPoints,
                                     const QString &sourceCrs,
                                     QVector<QPointF> *outLocal) const override
  {
    if (!m_canvas || !outLocal)
      return false;
    outLocal->clear();
    outLocal->reserve(canvasPoints.size());
    const auto destCrs = m_canvas->mapSettings().destinationCrs();
    const auto srcCrs = resolveSourceCrs(sourceCrs);
    for (const QPointF &pt : canvasPoints)
    {
      QgsPointXY transformed;
      if (!paleo::mapreference::transformPoint(m_canvas, QgsPointXY(pt.x(), pt.y()),
                                               destCrs, srcCrs, &transformed))
        return false;
      outLocal->append(QPointF(transformed.x(), transformed.y()));
    }
    return true;
  }

private:
  QPointer<QgsMapCanvas> m_canvas;
  QgsVertexMarker *m_cursorMarker = nullptr;
  QMetaObject::Connection m_destroyConn;
};

std::unique_ptr<CanvasCursorBackend> createGuiCursorBackend(QObject *canvas)
{
  return std::make_unique<CanvasCursorBackendImpl>(canvas);
}

} // namespace

void registerMapLinkGuiBackend()
{
  installCanvasCursorFactory(&createGuiCursorBackend);
}

QObject *canvasAsObject(QgsMapCanvas *canvas)
{
  registerMapLinkGuiBackend();
  return canvas;
}

} // namespace paleo::maplink
