// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <vector>
#include <glm/glm.hpp>

#include "domain/surveygridgeometry.h"
Q_MOC_INCLUDE("domain/seismic/sectionwellprojector.h")

class SelectionContext;

namespace paleo::maplink
{
class CanvasCursorBackend;
class LayerSelectionLink;
} // namespace paleo::maplink

namespace seismic {
class SgyVolume;
struct SectionWellInfo;
}

// linkage/ — SeismicMapLink maintains bidirectional linkage between map canvas and seismic views:
//   1. Feature selection sync between seismic line layer and SelectionContext.
//   2. Cross-view cursor tracking: section hover -> map vertex marker; section click -> map recenter.
//   3. Map polyline extraction -> asynchronous arbitrary/well section build.
//   4. Section capture on map: intent signal only (R4/方向 49) — the shell owns
//      SeismicSectionTool (qgis 封装域); this class never includes or holds it.
class PALEO_DOMAIN_SERVICES_EXPORT SeismicMapLink : public QObject
{
  Q_OBJECT
  public:
    SeismicMapLink(QObject *canvas, SelectionContext *ctx, QObject *parent = nullptr);
    ~SeismicMapLink() override;

    void setSeismicLayer(QObject *lineLayer, const QString &idField = QStringLiteral("line_id"));
    QObject *seismicLayer() const;
    // 选择同步的 ID→FID 索引重建次数（缓存命中不再整层扫描）。
    int identityIndexBuilds() const;

    // I4（W3）：可信井来源隔离——井域 origin 的选择载荷只含井业务 ID，不得触发地震线层
    // 的整层扫描/选择/清空：同字串 line_id 不因「选井」被误选。
    static bool isWellSelectionOrigin(const QString &origin);

    void setGridGeometry(const SurveyGridGeometry &geom);
    SurveyGridGeometry gridGeometry() const { return m_gridGeom; }
    void setSourceCrs(const QString &crs) { m_sourceCrs = crs; }
    QString sourceCrs() const { return m_sourceCrs; }

    void setActiveVolume(std::shared_ptr<const seismic::SgyVolume> volume);
    std::shared_ptr<const seismic::SgyVolume> activeVolume() const { return m_volume; }

    void requestSectionCapture();

    // Polyline trigger
    void triggerSectionFromMapPolyline(const QVector<QPointF> &mapPoints,
                                       const QString &title = QString(),
                                       const QStringList &wellIds = {});
    void triggerSectionFromWellRoute(const std::vector<glm::dvec2> &vertices,
                                     const std::vector<seismic::SectionWellInfo> &wells,
                                     const QStringList &wellIds,
                                     const QStringList &vertexWellIds = {});

    void onSectionPathCaptured(const QVector<QPointF> &points,
                               const QStringList &wellIds = {},
                               const QStringList &vertexWellIds = {});

    void onSectionTraceHovered(int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY);
    void onSectionTraceClicked(int traceIndex, double twtMs, double depthM, float amplitude, double mapX, double mapY);

  signals:
    void sectionExtractedFromMap(bool success, const QString &message);
    void snappedWellRouteCaptured(const std::vector<glm::dvec2> &route,
                                  const QStringList &wellIds, const QStringList &vertexWellIds);
    void sectionVolumeChanged(std::shared_ptr<const seismic::SgyVolume> volume);
    void sectionExtractRequested(std::shared_ptr<const seismic::SgyVolume> volume,
                                 std::vector<glm::ivec2> pathPoints, QString title,
                                 std::vector<glm::dvec2> mapPolyline, QStringList wellIds,
                                 const std::vector<seismic::SectionWellInfo> &sectionWells);
    void sectionCaptureCancelled();
    void sectionCaptureRequested();

  private slots:
    void onContextSelection(const QStringList &ids, const QString &origin);

  private:
    void extractMappedRoute(const QVector<QPointF> &mapPoints, const QString &title,
                            const QStringList &wellIds,
                            const std::vector<seismic::SectionWellInfo> &sectionWells);
    SelectionContext *m_ctx = nullptr;
    std::unique_ptr<paleo::maplink::LayerSelectionLink> m_layerLink;
    std::unique_ptr<paleo::maplink::CanvasCursorBackend> m_cursorLink;
    SurveyGridGeometry m_gridGeom;
    QString m_sourceCrs;
    std::shared_ptr<const seismic::SgyVolume> m_volume;
};
