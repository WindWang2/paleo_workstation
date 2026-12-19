// 层：数据
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "domain/workspace/dataitemref.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <Qt>

#include <memory>

namespace paleo::workspace {

// Serializable binary split tree describing single or composite multi-view tab layouts.
struct PALEO_CORE_SDK_EXPORT ViewLayoutNode {
  enum class NodeKind {
    Leaf,
    Split,
  };

  NodeKind kind = NodeKind::Leaf;

  // Leaf properties.
  QString viewInstanceId;
  QString viewTypeId;
  DataItemRef primaryItem;
  QList<DataItemRef> overlayItems;
  LinkageChannel linkageChannel = LinkageChannel::None;
  QVariantMap viewState;

  // Split properties.
  Qt::Orientation orientation = Qt::Horizontal;
  double ratio = 0.5;
  std::shared_ptr<ViewLayoutNode> first;
  std::shared_ptr<ViewLayoutNode> second;

  static ViewLayoutNode makeLeaf(const QString &instanceId,
                                 const QString &typeId,
                                 const DataItemRef &item = {},
                                 LinkageChannel channel = LinkageChannel::None,
                                 const QList<DataItemRef> &overlays = {},
                                 const QVariantMap &state = {});
  static ViewLayoutNode makeSplit(Qt::Orientation splitOrientation,
                                  double splitRatio,
                                  ViewLayoutNode firstNode,
                                  ViewLayoutNode secondNode);

  bool isValid() const;
  int leafCount() const;
  QStringList leafInstanceIds() const;
  const ViewLayoutNode *findLeaf(const QString &instanceId) const;
  ViewLayoutNode *findLeaf(const QString &instanceId);

  bool splitLeaf(const QString &targetInstanceId,
                 Qt::Orientation splitOrientation,
                 bool insertBefore,
                 ViewLayoutNode newLeaf,
                 double splitRatio = 0.5);
  bool removeLeaf(const QString &targetInstanceId);
  bool swapLeaves(const QString &instanceA, const QString &instanceB);

  QVariantMap toVariantMap() const;
  static paleo::Result<ViewLayoutNode> fromVariantMap(const QVariantMap &map);
};

} // namespace paleo::workspace
