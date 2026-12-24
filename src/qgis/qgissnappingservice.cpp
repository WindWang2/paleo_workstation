// 层：QGIS 封装
#include "qgissnappingservice.h"

#include <QAction>
#include <QSettings>
#include <algorithm>
#include <cmath>

#include <qgis.h>
#include <qgsmapcanvas.h>
#include <qgsmapcanvastracer.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgsvectorlayer.h>

namespace
{

const QString kPropSnapEnabled = QStringLiteral("paleo.snapEnabled");
const QString kPropCompanion = QStringLiteral("paleo.companionLayer");
const QString kPropAuxOverlay = QStringLiteral("paleo.auxiliaryOverlay");
const QString kPropPaleoId = QStringLiteral("paleoLayerId");

const QString kKeyEnabled = QStringLiteral("editing/snapEnabled");
const QString kKeyScope = QStringLiteral("editing/snapScope");
const QString kKeyTypes = QStringLiteral("editing/snapTypes");
const QString kKeyTolerancePx = QStringLiteral("editing/snapTolerancePx");
const QString kKeyToleranceLayer = QStringLiteral("editing/snapToleranceLayer");
const QString kKeyUnit = QStringLiteral("editing/snapUnit");
const QString kKeyIntersection = QStringLiteral("editing/snapIntersection");
const QString kKeySelf = QStringLiteral("editing/snapSelf");
const QString kKeyTracing = QStringLiteral("editing/tracingEnabled");

using namespace paleo::editing;

Qgis::SnappingMode toQgisMode(SnappingScope scope)
{
  switch (scope)
  {
    case SnappingScope::ActiveLayer:
      return Qgis::SnappingMode::ActiveLayer;
    case SnappingScope::Advanced:
      return Qgis::SnappingMode::AdvancedConfiguration;
    case SnappingScope::AllLayers:
    default:
      return Qgis::SnappingMode::AllLayers;
  }
}

SnappingScope fromQgisMode(Qgis::SnappingMode mode)
{
  switch (mode)
  {
    case Qgis::SnappingMode::ActiveLayer:
      return SnappingScope::ActiveLayer;
    case Qgis::SnappingMode::AdvancedConfiguration:
      return SnappingScope::Advanced;
    case Qgis::SnappingMode::AllLayers:
    default:
      return SnappingScope::AllLayers;
  }
}

Qgis::SnappingTypes toQgisTypes(SnappingTypes types)
{
  Qgis::SnappingTypes out = Qgis::SnappingType::NoSnap;
  if (types.testFlag(SnapVertex)) out |= Qgis::SnappingType::Vertex;
  if (types.testFlag(SnapSegment)) out |= Qgis::SnappingType::Segment;
  if (types.testFlag(SnapArea)) out |= Qgis::SnappingType::Area;
  if (types.testFlag(SnapCentroid)) out |= Qgis::SnappingType::Centroid;
  if (types.testFlag(SnapMiddleOfSegment)) out |= Qgis::SnappingType::MiddleOfSegment;
  if (types.testFlag(SnapLineEndpoint)) out |= Qgis::SnappingType::LineEndpoint;
  return out;
}

SnappingTypes fromQgisTypes(Qgis::SnappingTypes types)
{
  SnappingTypes out = SnapNone;
  if (types.testFlag(Qgis::SnappingType::Vertex)) out |= SnapVertex;
  if (types.testFlag(Qgis::SnappingType::Segment)) out |= SnapSegment;
  if (types.testFlag(Qgis::SnappingType::Area)) out |= SnapArea;
  if (types.testFlag(Qgis::SnappingType::Centroid)) out |= SnapCentroid;
  if (types.testFlag(Qgis::SnappingType::MiddleOfSegment)) out |= SnapMiddleOfSegment;
  if (types.testFlag(Qgis::SnappingType::LineEndpoint)) out |= SnapLineEndpoint;
  return out;
}

Qgis::MapToolUnit toQgisUnit(SnappingUnit unit)
{
  return unit == SnappingUnit::LayerUnits ? Qgis::MapToolUnit::Layer
                                          : Qgis::MapToolUnit::Pixels;
}

SnappingUnit fromQgisUnit(Qgis::MapToolUnit unit)
{
  return unit == Qgis::MapToolUnit::Pixels ? SnappingUnit::Pixels
                                           : SnappingUnit::LayerUnits;
}

double clampedTolerance(double value, SnappingUnit unit)
{
  if (!std::isfinite(value))
    return unit == SnappingUnit::Pixels ? 10.0 : 5.0;
  return std::clamp(value, 0.5, unit == SnappingUnit::Pixels ? 100.0 : 100000.0);
}

QgsVectorLayer *resolveVectorLayer(QgsProject *project, const QString &layerId)
{
  if (!project || layerId.isEmpty())
    return nullptr;
  if (auto *direct = qobject_cast<QgsVectorLayer *>(project->mapLayer(layerId)))
    return direct;
  const auto layers = project->layers<QgsVectorLayer *>();
  for (QgsVectorLayer *vl : layers)
  {
    if (vl && vl->customProperty(kPropPaleoId).toString() == layerId)
      return vl;
  }
  return nullptr;
}

bool layerDefaultSnapEnabled(const QgsVectorLayer *vl)
{
  if (!vl || !vl->isSpatial())
    return false;
  const QVariant prop = vl->customProperty(kPropSnapEnabled);
  return prop.isValid() ? prop.toBool() : true;
}

QgsSnappingConfig buildQgisConfig(QgsProject *project, const SnappingState &state)
{
  QgsSnappingConfig cfg = project ? project->snappingConfig() : QgsSnappingConfig(nullptr);
  if (project && cfg.project() != project)
    cfg.setProject(project);
  cfg.setEnabled(state.enabled);
  cfg.setMode(toQgisMode(state.scope));
  const Qgis::SnappingTypes qTypes = toQgisTypes(state.types);
  cfg.setTypeFlag(qTypes);
  const Qgis::MapToolUnit qUnit = toQgisUnit(state.unit);
  cfg.setTolerance(clampedTolerance(state.tolerance, state.unit));
  cfg.setUnits(qUnit);
  cfg.setIntersectionSnapping(state.intersectionSnapping);
  cfg.setSelfSnapping(state.selfSnapping);

  if (project && state.scope == SnappingScope::Advanced)
  {
    const auto vectors = project->layers<QgsVectorLayer *>();
    for (QgsVectorLayer *vl : vectors)
    {
      if (!vl || !vl->isSpatial())
        continue;
      const bool en = layerDefaultSnapEnabled(vl);
      QgsSnappingConfig::IndividualLayerSettings ils = cfg.individualLayerSettings(vl);
      if (!ils.valid())
      {
        ils = QgsSnappingConfig::IndividualLayerSettings(
            en, qTypes, clampedTolerance(state.tolerance, state.unit), qUnit);
      }
      else
      {
        ils.setEnabled(en);
        ils.setTypeFlag(qTypes);
        ils.setTolerance(clampedTolerance(state.tolerance, state.unit));
        ils.setUnits(qUnit);
      }
      cfg.setIndividualLayerSettings(vl, ils);
    }
  }
  return cfg;
}

} // namespace

QgisSnappingService::QgisSnappingService(QObject *parent)
  : QObject(parent)
  , m_tracerSnapAction(new QAction(this))
  , m_tracerTraceAction(new QAction(this))
{
  m_tracerSnapAction->setCheckable(true);
  m_tracerTraceAction->setCheckable(true);
  loadSettings();
  syncTracerActions();
}

QgisSnappingService::~QgisSnappingService()
{
  detachTracer();
}

void QgisSnappingService::detachTracer()
{
  if (auto *tracer = qobject_cast<QgsMapCanvasTracer *>(m_tracer.data()))
  {
    tracer->setActionEnableSnapping(nullptr);
    tracer->setActionEnableTracing(nullptr);
    if (m_ownsTracer)
      delete tracer;
  }
  m_tracer = nullptr;
  m_ownsTracer = false;
}

void QgisSnappingService::bindProject(QObject *projectObj)
{
  auto *nextProj = qobject_cast<QgsProject *>(projectObj);
  if (m_project == nextProj)
    return;
  if (auto *oldProj = qobject_cast<QgsProject *>(m_project.data()))
    disconnect(oldProj, nullptr, this, nullptr);

  m_project = nextProj;
  if (!nextProj)
    return;

  connect(nextProj, &QgsProject::snappingConfigChanged, this, [this] {
    if (!m_applying)
      syncFromProject();
  });
  connect(nextProj, &QgsProject::layersAdded, this, [this](const QList<QgsMapLayer *> &) {
    if (m_state.scope == SnappingScope::Advanced)
      applyToTargets();
    emit layersChanged();
  });
  connect(nextProj, qOverload<const QStringList &>(&QgsProject::layersRemoved), this,
          [this](const QStringList &) { emit layersChanged(); });
  connect(nextProj, &QgsProject::cleared, this, [this] { emit layersChanged(); });

  applyToTargets();
  emit layersChanged();
}

void QgisSnappingService::bindCanvas(QObject *canvasObj)
{
  auto *canvas = qobject_cast<QgsMapCanvas *>(canvasObj);
  if (m_canvas == canvas)
    return;
  if (auto *oldCanvas = qobject_cast<QgsMapCanvas *>(m_canvas.data()))
    disconnect(oldCanvas, &QObject::destroyed, this, &QgisSnappingService::detachTracer);
  detachTracer();
  m_canvas = canvas;
  if (!canvas)
    return;

  connect(canvas, &QObject::destroyed, this, &QgisSnappingService::detachTracer);
  QgsMapCanvasTracer *tracer = QgsMapCanvasTracer::tracerForCanvas(canvas);
  if (!tracer)
  {
    tracer = new QgsMapCanvasTracer(canvas);
    m_ownsTracer = true;
  }
  else
  {
    m_ownsTracer = false;
  }
  tracer->setActionEnableSnapping(m_tracerSnapAction);
  tracer->setActionEnableTracing(m_tracerTraceAction);
  m_tracer = tracer;
  syncTracerActions();
  applyToTargets();
}

void QgisSnappingService::setEnabled(bool enabled)
{
  if (m_state.enabled == enabled)
    return;
  m_state.enabled = enabled;
  syncTracerActions();
  saveSettings();
  applyToTargets();
  emit configChanged();
}

void QgisSnappingService::toggleEnabled()
{
  setEnabled(!m_state.enabled);
}

void QgisSnappingService::setScope(SnappingScope scope)
{
  if (m_state.scope == scope)
    return;
  m_state.scope = scope;
  saveSettings();
  applyToTargets();
  emit configChanged();
  emit layersChanged();
}

void QgisSnappingService::setTypes(SnappingTypes types)
{
  if (m_state.types == types)
    return;
  m_state.types = types;
  saveSettings();
  applyToTargets();
  emit configChanged();
}

void QgisSnappingService::setTypeBit(SnappingTypeBit bit, bool on)
{
  SnappingTypes next = m_state.types;
  if (on)
    next |= bit;
  else
    next &= ~SnappingTypes(bit);
  setTypes(next);
}

void QgisSnappingService::setTolerance(double value)
{
  const double clamped = clampedTolerance(value, m_state.unit);
  if (qFuzzyCompare(m_state.tolerance, clamped))
    return;
  m_state.tolerance = clamped;
  saveSettings();
  applyToTargets();
  emit configChanged();
}

void QgisSnappingService::setUnit(SnappingUnit unit)
{
  if (m_state.unit == unit)
    return;
  m_state.unit = unit;
  QSettings s;
  m_state.tolerance = unit == SnappingUnit::Pixels
      ? clampedTolerance(s.value(kKeyTolerancePx, 10.0).toDouble(), unit)
      : clampedTolerance(s.value(kKeyToleranceLayer, 5.0).toDouble(), unit);
  saveSettings();
  applyToTargets();
  emit configChanged();
}

void QgisSnappingService::setIntersectionSnapping(bool on)
{
  if (m_state.intersectionSnapping == on)
    return;
  m_state.intersectionSnapping = on;
  saveSettings();
  applyToTargets();
  emit configChanged();
}

void QgisSnappingService::setSelfSnapping(bool on)
{
  if (m_state.selfSnapping == on)
    return;
  m_state.selfSnapping = on;
  saveSettings();
  applyToTargets();
  emit configChanged();
}

void QgisSnappingService::setTracingEnabled(bool enabled)
{
  if (m_state.tracingEnabled == enabled)
    return;
  m_state.tracingEnabled = enabled;
  syncTracerActions();
  saveSettings();
  emit tracingChanged(enabled);
  emit configChanged();
}

void QgisSnappingService::toggleTracing()
{
  setTracingEnabled(!m_state.tracingEnabled);
}

QList<SnappingLayerItem> QgisSnappingService::layerItems() const
{
  QList<SnappingLayerItem> items;
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return items;
  const auto vectors = project->layers<QgsVectorLayer *>();
  const QgsSnappingConfig cfg = project->snappingConfig();
  for (QgsVectorLayer *vl : vectors)
  {
    if (!vl || !vl->isSpatial())
      continue;
    SnappingLayerItem item;
    item.layerId = vl->id();
    item.name = vl->name();
    item.isCompanion = vl->customProperty(kPropCompanion).toBool();
    item.isReference = vl->customProperty(kPropAuxOverlay).toBool();
    if (m_state.scope == SnappingScope::Advanced && cfg.individualLayerSettings(vl).valid())
      item.enabled = cfg.individualLayerSettings(vl).enabled();
    else
      item.enabled = layerDefaultSnapEnabled(vl);
    items.append(item);
  }
  return items;
}

void QgisSnappingService::setLayerEnabled(const QString &layerId, bool enabled)
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  QgsVectorLayer *vl = resolveVectorLayer(project, layerId);
  if (!vl)
    return;
  vl->setCustomProperty(kPropSnapEnabled, enabled);
  m_state.scope = SnappingScope::Advanced;
  saveSettings();
  applyToTargets();
  emit configChanged();
  emit layersChanged();
}

void QgisSnappingService::applySmartLayerDefaults()
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return;
  const auto vectors = project->layers<QgsVectorLayer *>();
  for (QgsVectorLayer *vl : vectors)
  {
    if (!vl || !vl->isSpatial())
      continue;
    if (!vl->customProperty(kPropSnapEnabled).isValid())
      vl->setCustomProperty(kPropSnapEnabled, true);
  }
  applyToTargets();
  emit layersChanged();
}

void QgisSnappingService::syncFromProject()
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return;
  const QgsSnappingConfig cfg = project->snappingConfig();
  const SnappingState prev = m_state;
  m_state.enabled = cfg.enabled();
  m_state.scope = fromQgisMode(cfg.mode());
  m_state.types = fromQgisTypes(cfg.typeFlag());
  m_state.unit = fromQgisUnit(cfg.units());
  m_state.tolerance = clampedTolerance(cfg.tolerance(), m_state.unit);
  m_state.intersectionSnapping = cfg.intersectionSnapping();
  m_state.selfSnapping = cfg.selfSnapping();
  syncTracerActions();

  if (auto *canvas = qobject_cast<QgsMapCanvas *>(m_canvas.data()))
  {
    if (canvas->snappingUtils())
      canvas->snappingUtils()->setConfig(cfg);
  }

  const bool changed =
      prev.enabled != m_state.enabled || prev.scope != m_state.scope ||
      prev.types != m_state.types || prev.unit != m_state.unit ||
      !qFuzzyCompare(prev.tolerance, m_state.tolerance) ||
      prev.intersectionSnapping != m_state.intersectionSnapping ||
      prev.selfSnapping != m_state.selfSnapping;
  if (changed)
    emit configChanged();
  if (prev.scope != m_state.scope)
    emit layersChanged();
}

void QgisSnappingService::loadSettings()
{
  QSettings s;
  m_state.enabled = s.value(kKeyEnabled, true).toBool();
  const int scopeVal = s.value(kKeyScope, static_cast<int>(SnappingScope::AllLayers)).toInt();
  m_state.scope = (scopeVal >= 0 && scopeVal <= 2)
      ? static_cast<SnappingScope>(scopeVal)
      : SnappingScope::AllLayers;
  const unsigned int defaultTypes = static_cast<unsigned int>(SnapVertex | SnapSegment);
  m_state.types = SnappingTypes(s.value(kKeyTypes, defaultTypes).toUInt());
  const int unitVal = s.value(kKeyUnit, static_cast<int>(SnappingUnit::Pixels)).toInt();
  m_state.unit = (unitVal == static_cast<int>(SnappingUnit::LayerUnits))
      ? SnappingUnit::LayerUnits
      : SnappingUnit::Pixels;
  m_state.tolerance = m_state.unit == SnappingUnit::Pixels
      ? clampedTolerance(s.value(kKeyTolerancePx, 10.0).toDouble(), m_state.unit)
      : clampedTolerance(s.value(kKeyToleranceLayer, 5.0).toDouble(), m_state.unit);
  m_state.intersectionSnapping = s.value(kKeyIntersection, false).toBool();
  m_state.selfSnapping = s.value(kKeySelf, false).toBool();
  m_state.tracingEnabled = s.value(kKeyTracing, false).toBool();
}

void QgisSnappingService::saveSettings() const
{
  QSettings s;
  s.setValue(kKeyEnabled, m_state.enabled);
  s.setValue(kKeyScope, static_cast<int>(m_state.scope));
  s.setValue(kKeyTypes, static_cast<unsigned int>(m_state.types));
  s.setValue(kKeyUnit, static_cast<int>(m_state.unit));
  if (m_state.unit == SnappingUnit::Pixels)
    s.setValue(kKeyTolerancePx, static_cast<int>(std::lround(m_state.tolerance)));
  else
    s.setValue(kKeyToleranceLayer, m_state.tolerance);
  s.setValue(kKeyIntersection, m_state.intersectionSnapping);
  s.setValue(kKeySelf, m_state.selfSnapping);
  s.setValue(kKeyTracing, m_state.tracingEnabled);
}

void QgisSnappingService::applyToTargets()
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  const QgsSnappingConfig cfg = buildQgisConfig(project, m_state);
  m_applying = true;
  if (project)
    project->setSnappingConfig(cfg);
  if (auto *canvas = qobject_cast<QgsMapCanvas *>(m_canvas.data()))
  {
    if (canvas->snappingUtils())
      canvas->snappingUtils()->setConfig(cfg);
  }
  m_applying = false;
  syncTracerActions();
}

void QgisSnappingService::syncTracerActions()
{
  if (m_tracerSnapAction)
    m_tracerSnapAction->setChecked(m_state.enabled);
  if (m_tracerTraceAction)
    m_tracerTraceAction->setChecked(m_state.tracingEnabled);
}
