// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

namespace paleo::editing
{

enum class AvoidIntersectionsMode
{
  Allow,
  CurrentLayer,
  AdvancedLayers
};

struct TopologyLayerChoice
{
  QString layerId;
  QString name;
  bool selected = false;
  bool isCompanion = false;
};

enum class TopologyIssueKind
{
  InvalidGeometry,
  SelfIntersection,
  UnclosedRing,
  DuplicateVertex,
  Overlap,
  Sliver
};

struct TopologyIssue
{
  QString layerId;
  QString layerName;
  qint64 featureId = -1;
  double mapX = 0.0;
  double mapY = 0.0;
  TopologyIssueKind kind = TopologyIssueKind::InvalidGeometry;
  QString message;
};

} // namespace paleo::editing

// 拓扑约束与几何质检封装服务（头文件不暴露任何底层地图引擎类型）。
// 管理工程级避让重叠策略、拓扑编辑开关及单层拓扑问题扫描。
class PALEO_DATA_GIS_GUI_EXPORT QgisTopologyGuard : public QObject
{
  Q_OBJECT
public:
  explicit QgisTopologyGuard(QObject *parent = nullptr);
  ~QgisTopologyGuard() override;

  void bindProject(QObject *projectObj);

  paleo::editing::AvoidIntersectionsMode avoidIntersectionsMode() const;
  void setAvoidIntersectionsMode(paleo::editing::AvoidIntersectionsMode mode);

  QStringList avoidIntersectionsLayerIds() const;
  void setAvoidIntersectionsLayerIds(const QStringList &layerIds);
  void setAvoidIntersectionsLayerSelected(const QString &layerId, bool selected);

  QList<paleo::editing::TopologyLayerChoice> polygonLayerChoices() const;

  bool topologicalEditing() const;
  void setTopologicalEditing(bool enabled);

  QList<paleo::editing::TopologyIssue> inspectLayerById(
      const QString &layerId, double sliverAreaThreshold = 1e-4) const;
  QList<paleo::editing::TopologyIssue> runLayerTopologyCheck(
      const QString &layerId, double sliverAreaThreshold = 1e-4);

signals:
  void avoidIntersectionsChanged();
  void topologicalEditingChanged(bool enabled);
  void layersChanged();
  void topologyCheckCompleted(const QString &layerId,
                              const QList<paleo::editing::TopologyIssue> &issues);

private:
  QPointer<QObject> m_project;
};
