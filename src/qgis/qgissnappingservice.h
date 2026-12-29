// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QFlags>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

class QAction;

namespace paleo::editing
{

enum class SnappingScope
{
  ActiveLayer,
  AllLayers,
  Advanced
};

enum class SnappingUnit
{
  Pixels,
  LayerUnits
};

enum SnappingTypeBit : unsigned int
{
  SnapNone = 0,
  SnapVertex = 1u << 0,
  SnapSegment = 1u << 1,
  SnapArea = 1u << 2,
  SnapCentroid = 1u << 3,
  SnapMiddleOfSegment = 1u << 4,
  SnapLineEndpoint = 1u << 5
};
Q_DECLARE_FLAGS(SnappingTypes, SnappingTypeBit)
Q_DECLARE_OPERATORS_FOR_FLAGS(SnappingTypes)

struct SnappingLayerItem
{
  QString layerId;
  QString name;
  bool enabled = true;
  bool isCompanion = false;
  bool isReference = false;
};

struct SnappingState
{
  bool enabled = true;
  SnappingScope scope = SnappingScope::AllLayers;
  SnappingTypes types = SnapVertex | SnapSegment;
  double tolerance = 10.0;
  SnappingUnit unit = SnappingUnit::Pixels;
  bool intersectionSnapping = false;
  bool selfSnapping = false;
  bool tracingEnabled = false;
};

} // namespace paleo::editing

// 磁吸捕捉与边缘追踪的统一封装服务（头文件不暴露任何底层地图引擎类型）。
// 双向同步工程捕捉配置、画布捕捉工具、画布追踪器以及 QSettings 偏好。
class PALEO_DATA_GIS_GUI_EXPORT QgisSnappingService : public QObject
{
  Q_OBJECT
public:
  explicit QgisSnappingService(QObject *parent = nullptr);
  ~QgisSnappingService() override;

  void bindProject(QObject *projectObj);
  void bindCanvas(QObject *canvasObj);

  paleo::editing::SnappingState state() const { return m_state; }

  bool isEnabled() const { return m_state.enabled; }
  void setEnabled(bool enabled);
  void toggleEnabled();

  paleo::editing::SnappingScope scope() const { return m_state.scope; }
  void setScope(paleo::editing::SnappingScope scope);

  paleo::editing::SnappingTypes types() const { return m_state.types; }
  void setTypes(paleo::editing::SnappingTypes types);
  void setTypeBit(paleo::editing::SnappingTypeBit bit, bool on);

  double tolerance() const { return m_state.tolerance; }
  void setTolerance(double value);

  paleo::editing::SnappingUnit unit() const { return m_state.unit; }
  void setUnit(paleo::editing::SnappingUnit unit);

  bool intersectionSnapping() const { return m_state.intersectionSnapping; }
  void setIntersectionSnapping(bool on);

  bool selfSnapping() const { return m_state.selfSnapping; }
  void setSelfSnapping(bool on);

  bool isTracingEnabled() const { return m_state.tracingEnabled; }
  void setTracingEnabled(bool enabled);
  void toggleTracing();

  QList<paleo::editing::SnappingLayerItem> layerItems() const;
  void setLayerEnabled(const QString &layerId, bool enabled);
  void applySmartLayerDefaults();
  void syncFromProject();

signals:
  void configChanged();
  void layersChanged();
  void tracingChanged(bool enabled);

private:
  void loadSettings();
  void saveSettings() const;
  void applyToTargets();
  void syncTracerActions();
  void detachTracer();

  paleo::editing::SnappingState m_state;
  QPointer<QObject> m_project;
  QPointer<QObject> m_canvas;
  QPointer<QObject> m_tracer;
  QAction *m_tracerSnapAction = nullptr;
  QAction *m_tracerTraceAction = nullptr;
  bool m_ownsTracer = false;
  bool m_applying = false;
};
