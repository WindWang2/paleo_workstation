// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <memory>

class SelectionContext;
namespace paleo::maplink { class LayerSelectionLink; }

// linkage/ — WellMapLink keeps map-canvas selection and well-panel selection
// in sync for a well point layer (§31 well–map linkage; seismic analog is
// SeismicMapLink, same pattern, added with seismic ingestion).
// Direction A: canvas select -> SelectionContext (origin "well_map").
// Direction B: SelectionContext (origin != "well_map") -> highlight on layer.
class PALEO_DOMAIN_SERVICES_EXPORT WellMapLink : public QObject
{
  Q_OBJECT
  public:
    WellMapLink(QObject *canvas, SelectionContext *ctx, QObject *parent = nullptr);
    ~WellMapLink() override;

    void setWellLayer(QObject *layer, const QString &idField = QStringLiteral("id"));
    QObject *wellLayer() const;
    // I4：井层原生选中集计数（Agent 井选择回读事实；-1 = 层未绑定）。
    // ui 侧经此只读出口取数，不直连 qgs* 头（qgs-audit/qgis-spread 闸）。
    int selectedWellFeatureCount() const;

  private slots:
    void onContextSelection(const QStringList &ids, const QString &origin);

  private:
    QPointer<QObject> m_canvas;
    QPointer<SelectionContext> m_ctx;
    std::unique_ptr<paleo::maplink::LayerSelectionLink> m_layerLink;
};
