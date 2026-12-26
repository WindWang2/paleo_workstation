// 层：QGIS 封装
#include "qgistopologyguard.h"

#include <cmath>
#include <utility>

#include <qgis.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsgeometry.h>
#include <qgsgeometryvalidator.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgsspatialindex.h>
#include <qgsvectorlayer.h>

namespace
{

constexpr int kMaxIssues = 200;
const QString kPropCompanion = QStringLiteral("paleo.companionLayer");
const QString kPropPaleoId = QStringLiteral("paleoLayerId");

using namespace paleo::editing;

Qgis::AvoidIntersectionsMode toQgisAvoidMode(AvoidIntersectionsMode mode)
{
  switch (mode)
  {
    case AvoidIntersectionsMode::CurrentLayer:
      return Qgis::AvoidIntersectionsMode::AvoidIntersectionsCurrentLayer;
    case AvoidIntersectionsMode::AdvancedLayers:
      return Qgis::AvoidIntersectionsMode::AvoidIntersectionsLayers;
    case AvoidIntersectionsMode::Allow:
    default:
      return Qgis::AvoidIntersectionsMode::AllowIntersections;
  }
}

AvoidIntersectionsMode fromQgisAvoidMode(Qgis::AvoidIntersectionsMode mode)
{
  switch (mode)
  {
    case Qgis::AvoidIntersectionsMode::AvoidIntersectionsCurrentLayer:
      return AvoidIntersectionsMode::CurrentLayer;
    case Qgis::AvoidIntersectionsMode::AvoidIntersectionsLayers:
      return AvoidIntersectionsMode::AdvancedLayers;
    case Qgis::AvoidIntersectionsMode::AllowIntersections:
    default:
      return AvoidIntersectionsMode::Allow;
  }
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

TopologyIssueKind classifyValidationError(const QString &msg)
{
  const QString lower = msg.toLower();
  if (lower.contains(QStringLiteral("self")) || lower.contains(QStringLiteral("intersect")) ||
      msg.contains(QStringLiteral("自相交")))
    return TopologyIssueKind::SelfIntersection;
  if (lower.contains(QStringLiteral("closed")) || msg.contains(QStringLiteral("未闭合")))
    return TopologyIssueKind::UnclosedRing;
  if (lower.contains(QStringLiteral("duplicate")) || msg.contains(QStringLiteral("重复")))
    return TopologyIssueKind::DuplicateVertex;
  return TopologyIssueKind::InvalidGeometry;
}

QgsPointXY issueAnchor(const QgsGeometry::Error &err, const QgsGeometry &geom)
{
  const QgsPointXY w = err.where();
  if (std::isfinite(w.x()) && std::isfinite(w.y()))
    return w;
  const QgsGeometry pt = geom.pointOnSurface();
  if (!pt.isEmpty())
    return pt.asPoint();
  return geom.boundingBox().center();
}

void collectOverlapIssues(QgsVectorLayer *vl,
                          const QHash<QgsFeatureId, QgsGeometry> &geoms,
                          double sliverAreaThreshold,
                          QList<TopologyIssue> &issues)
{
  if (vl->geometryType() != Qgis::GeometryType::Polygon || issues.size() >= kMaxIssues)
    return;

  QgsSpatialIndex index;
  for (auto it = geoms.cbegin(); it != geoms.cend(); ++it)
  {
    if (it.value().isNull() || it.value().isEmpty())
      continue;
    QgsFeature f;
    f.setId(it.key());
    f.setGeometry(it.value());
    index.addFeature(f);
  }

  for (auto it = geoms.cbegin(); it != geoms.cend() && issues.size() < kMaxIssues; ++it)
  {
    const QgsFeatureId fid = it.key();
    const QgsGeometry &g = it.value();
    if (g.isNull() || g.isEmpty())
      continue;
    const QList<QgsFeatureId> candidates = index.intersects(g.boundingBox());
    for (QgsFeatureId otherFid : candidates)
    {
      if (otherFid <= fid || issues.size() >= kMaxIssues)
        continue;
      const auto otherIt = geoms.constFind(otherFid);
      if (otherIt == geoms.cend() || otherIt.value().isNull() || otherIt.value().isEmpty())
        continue;
      if (!g.intersects(otherIt.value()))
        continue;
      const QgsGeometry inter = g.intersection(otherIt.value());
      if (inter.isNull() || inter.isEmpty())
        continue;
      QVector<QgsGeometry> polyParts;
      auto collectPolygons = [&polyParts](const QgsGeometry &geom, auto &&self) -> void {
        if (geom.isNull() || geom.isEmpty())
          return;
        if (geom.type() == Qgis::GeometryType::Polygon)
        {
          polyParts.append(geom);
          return;
        }
        const QVector<QgsGeometry> parts = geom.asGeometryCollection();
        if (parts.size() > 1 || (parts.size() == 1 && parts.first().type() == Qgis::GeometryType::Polygon))
        {
          for (const QgsGeometry &part : parts)
            self(part, self);
        }
      };
      collectPolygons(inter, collectPolygons);
      if (polyParts.isEmpty())
        continue;
      double area = 0.0;
      double maxPartArea = -1.0;
      QgsGeometry anchorGeom = polyParts.first();
      for (const QgsGeometry &part : std::as_const(polyParts))
      {
        const double pa = part.area();
        if (pa > 0.0)
          area += pa;
        if (pa > maxPartArea)
        {
          maxPartArea = pa;
          anchorGeom = part;
        }
      }
      if (area <= sliverAreaThreshold)
        continue;
      const QgsGeometry surfPt = anchorGeom.pointOnSurface();
      const QgsPointXY anchor = surfPt.isEmpty()
          ? anchorGeom.boundingBox().center()
          : surfPt.asPoint();
      TopologyIssue issue;
      issue.layerId = vl->id();
      issue.layerName = vl->name();
      issue.featureId = fid;
      issue.mapX = anchor.x();
      issue.mapY = anchor.y();
      issue.kind = TopologyIssueKind::Overlap;
      issue.message = QObject::tr("要素 #%1 与 #%2 存在面重叠（面积 %3）")
                          .arg(fid)
                          .arg(otherFid)
                          .arg(area, 0, 'f', 2);
      issues.append(issue);
    }
  }
}

} // namespace

QgisTopologyGuard::QgisTopologyGuard(QObject *parent)
  : QObject(parent)
{
}

QgisTopologyGuard::~QgisTopologyGuard() = default;

void QgisTopologyGuard::bindProject(QObject *projectObj)
{
  auto *nextProj = qobject_cast<QgsProject *>(projectObj);
  if (m_project == nextProj)
    return;
  if (auto *oldProj = qobject_cast<QgsProject *>(m_project.data()))
    disconnect(oldProj, nullptr, this, nullptr);

  m_project = nextProj;
  if (!nextProj)
    return;

  connect(nextProj, &QgsProject::avoidIntersectionsModeChanged, this,
          &QgisTopologyGuard::avoidIntersectionsChanged);
  connect(nextProj, &QgsProject::avoidIntersectionsLayersChanged, this,
          &QgisTopologyGuard::avoidIntersectionsChanged);
  connect(nextProj, &QgsProject::topologicalEditingChanged, this,
          [this] { emit topologicalEditingChanged(topologicalEditing()); });
  connect(nextProj, &QgsProject::layersAdded, this,
          [this](const QList<QgsMapLayer *> &) { emit layersChanged(); });
  connect(nextProj, qOverload<const QStringList &>(&QgsProject::layersRemoved), this,
          [this](const QStringList &) { emit layersChanged(); });
  connect(nextProj, &QgsProject::cleared, this, [this] { emit layersChanged(); });

  emit avoidIntersectionsChanged();
  emit layersChanged();
}

AvoidIntersectionsMode QgisTopologyGuard::avoidIntersectionsMode() const
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return AvoidIntersectionsMode::Allow;
  return fromQgisAvoidMode(project->avoidIntersectionsMode());
}

void QgisTopologyGuard::setAvoidIntersectionsMode(AvoidIntersectionsMode mode)
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return;
  const Qgis::AvoidIntersectionsMode qMode = toQgisAvoidMode(mode);
  if (project->avoidIntersectionsMode() == qMode)
    return;
  project->setAvoidIntersectionsMode(qMode);
}

QStringList QgisTopologyGuard::avoidIntersectionsLayerIds() const
{
  QStringList ids;
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return ids;
  for (QgsVectorLayer *vl : project->avoidIntersectionsLayers())
  {
    if (vl)
      ids.append(vl->id());
  }
  return ids;
}

void QgisTopologyGuard::setAvoidIntersectionsLayerIds(const QStringList &layerIds)
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return;
  QList<QgsVectorLayer *> resolved;
  for (const QString &id : layerIds)
  {
    if (QgsVectorLayer *vl = resolveVectorLayer(project, id))
      resolved.append(vl);
  }
  project->setAvoidIntersectionsLayers(resolved);
}

void QgisTopologyGuard::setAvoidIntersectionsLayerSelected(const QString &layerId, bool selected)
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return;
  QgsVectorLayer *target = resolveVectorLayer(project, layerId);
  if (!target)
    return;
  QList<QgsVectorLayer *> current = project->avoidIntersectionsLayers();
  if (selected)
  {
    if (!current.contains(target))
      current.append(target);
  }
  else
  {
    current.removeAll(target);
  }
  project->setAvoidIntersectionsLayers(current);
}

QList<TopologyLayerChoice> QgisTopologyGuard::polygonLayerChoices() const
{
  QList<TopologyLayerChoice> choices;
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project)
    return choices;
  const QList<QgsVectorLayer *> selected = project->avoidIntersectionsLayers();
  const auto vectors = project->layers<QgsVectorLayer *>();
  for (QgsVectorLayer *vl : vectors)
  {
    if (!vl || !vl->isSpatial() || vl->geometryType() != Qgis::GeometryType::Polygon)
      continue;
    TopologyLayerChoice c;
    c.layerId = vl->id();
    c.name = vl->name();
    c.selected = selected.contains(vl);
    c.isCompanion = vl->customProperty(kPropCompanion).toBool();
    choices.append(c);
  }
  return choices;
}

bool QgisTopologyGuard::topologicalEditing() const
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  return project && project->topologicalEditing();
}

void QgisTopologyGuard::setTopologicalEditing(bool enabled)
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  if (!project || project->topologicalEditing() == enabled)
    return;
  project->setTopologicalEditing(enabled);
}

QList<TopologyIssue> QgisTopologyGuard::inspectLayerById(
    const QString &layerId, double sliverAreaThreshold) const
{
  QList<TopologyIssue> issues;
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  QgsVectorLayer *vl = resolveVectorLayer(project, layerId);
  if (!vl || !vl->isSpatial())
    return issues;

  QHash<QgsFeatureId, QgsGeometry> validGeoms;
  QgsFeatureIterator it = vl->getFeatures();
  QgsFeature feat;
  while (it.nextFeature(feat) && issues.size() < kMaxIssues)
  {
    const QgsGeometry geom = feat.geometry();
    if (geom.isNull() || geom.isEmpty())
    {
      TopologyIssue issue;
      issue.layerId = vl->id();
      issue.layerName = vl->name();
      issue.featureId = feat.id();
      issue.kind = TopologyIssueKind::InvalidGeometry;
      issue.message = tr("要素 #%1 缺少有效几何").arg(feat.id());
      issues.append(issue);
      continue;
    }

    QVector<QgsGeometry::Error> errors;
    QgsGeometryValidator::validateGeometry(geom, errors);
    if (!errors.isEmpty())
    {
      for (const QgsGeometry::Error &err : std::as_const(errors))
      {
        if (issues.size() >= kMaxIssues)
          break;
        const QgsPointXY anchor = issueAnchor(err, geom);
        TopologyIssue issue;
        issue.layerId = vl->id();
        issue.layerName = vl->name();
        issue.featureId = feat.id();
        issue.mapX = anchor.x();
        issue.mapY = anchor.y();
        issue.kind = classifyValidationError(err.what());
        issue.message = tr("要素 #%1：%2").arg(feat.id()).arg(err.what());
        issues.append(issue);
      }
      continue;
    }

    if (vl->geometryType() == Qgis::GeometryType::Polygon)
    {
      const double area = geom.area();
      if (area > 0.0 && area < sliverAreaThreshold)
      {
        const QgsPointXY anchor = geom.pointOnSurface().isEmpty()
            ? geom.boundingBox().center()
            : geom.pointOnSurface().asPoint();
        TopologyIssue issue;
        issue.layerId = vl->id();
        issue.layerName = vl->name();
        issue.featureId = feat.id();
        issue.mapX = anchor.x();
        issue.mapY = anchor.y();
        issue.kind = TopologyIssueKind::Sliver;
        issue.message = tr("要素 #%1 为细碎微面（面积 %2）").arg(feat.id()).arg(area, 0, 'g', 4);
        issues.append(issue);
      }
      validGeoms.insert(feat.id(), geom);
    }
  }

  collectOverlapIssues(vl, validGeoms, sliverAreaThreshold, issues);
  return issues;
}

QList<TopologyIssue> QgisTopologyGuard::runLayerTopologyCheck(
    const QString &layerId, double sliverAreaThreshold)
{
  auto *project = qobject_cast<QgsProject *>(m_project.data());
  QgsVectorLayer *vl = resolveVectorLayer(project, layerId);
  const QString resolvedId = vl ? vl->id() : layerId;
  const QList<TopologyIssue> issues = inspectLayerById(resolvedId, sliverAreaThreshold);
  emit topologyCheckCompleted(resolvedId, issues);
  return issues;
}
