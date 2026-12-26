// 层：数据
#include "domain/workspace/dataitemref.h"
#include "domain/workspace/spatialcompanionfootprint.h"
#include "domain/workspace/viewlayoutnode.h"
#include "domain/workspace/viewlinkageevent.h"

#include <QByteArray>
#include <QSet>
#include <QVariantList>

#include <algorithm>
#include <utility>

namespace paleo::workspace {

namespace {

constexpr double kMinSplitRatio = 0.1;
constexpr double kMaxSplitRatio = 0.9;

double clampRatio(double ratio) {
  return std::clamp(ratio, kMinSplitRatio, kMaxSplitRatio);
}

QString encodeSegment(const QString &value) {
  return QString::fromLatin1(value.toUtf8().toPercentEncoding(QByteArray(), QByteArray(":@#%")));
}

bool decodeSegment(const QString &encoded, QString *out) {
  const QByteArray raw = encoded.toLatin1();
  for (int i = 0; i < raw.size(); ++i) {
    if (raw.at(i) == '%') {
      if (i + 2 >= raw.size()) {
        return false;
      }
      auto isHex = [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
      };
      if (!isHex(raw.at(i + 1)) || !isHex(raw.at(i + 2))) {
        return false;
      }
      i += 2;
    }
  }
  *out = QString::fromUtf8(QByteArray::fromPercentEncoding(raw));
  return true;
}

void collectLeafIds(const ViewLayoutNode &node, QStringList *out) {
  if (node.kind == ViewLayoutNode::NodeKind::Leaf) {
    out->append(node.viewInstanceId);
    return;
  }
  if (node.first) {
    collectLeafIds(*node.first, out);
  }
  if (node.second) {
    collectLeafIds(*node.second, out);
  }
}

bool validateNodeRecursive(const ViewLayoutNode &node, QSet<QString> *seenLeafIds) {
  if (node.kind == ViewLayoutNode::NodeKind::Leaf) {
    if (node.viewInstanceId.trimmed().isEmpty() || node.viewTypeId.trimmed().isEmpty()) {
      return false;
    }
    if (seenLeafIds->contains(node.viewInstanceId)) {
      return false;
    }
    seenLeafIds->insert(node.viewInstanceId);
    return true;
  }
  if (node.kind == ViewLayoutNode::NodeKind::Split) {
    if (node.ratio < kMinSplitRatio || node.ratio > kMaxSplitRatio) {
      return false;
    }
    if (!node.first || !node.second) {
      return false;
    }
    return validateNodeRecursive(*node.first, seenLeafIds) &&
           validateNodeRecursive(*node.second, seenLeafIds);
  }
  return false;
}

void swapLeafPayload(ViewLayoutNode *a, ViewLayoutNode *b) {
  std::swap(a->viewInstanceId, b->viewInstanceId);
  std::swap(a->viewTypeId, b->viewTypeId);
  std::swap(a->primaryItem, b->primaryItem);
  std::swap(a->overlayItems, b->overlayItems);
  std::swap(a->linkageChannel, b->linkageChannel);
  std::swap(a->viewState, b->viewState);
}

bool removeLeafRecursive(std::shared_ptr<ViewLayoutNode> *slot, const QString &targetId) {
  if (!slot || !(*slot)) {
    return false;
  }
  ViewLayoutNode &node = **slot;
  if (node.kind != ViewLayoutNode::NodeKind::Split) {
    return false;
  }
  if (node.first && node.first->kind == ViewLayoutNode::NodeKind::Leaf &&
      node.first->viewInstanceId == targetId) {
    *slot = node.second;
    return true;
  }
  if (node.second && node.second->kind == ViewLayoutNode::NodeKind::Leaf &&
      node.second->viewInstanceId == targetId) {
    *slot = node.first;
    return true;
  }
  return removeLeafRecursive(&node.first, targetId) || removeLeafRecursive(&node.second, targetId);
}

} // namespace

bool DataItemRef::isValid() const {
  return !kind.trimmed().isEmpty() && !id.trimmed().isEmpty();
}

QString DataItemRef::toCanonicalKey() const {
  if (!isValid()) {
    return {};
  }
  QString out = encodeSegment(kind) + QLatin1Char(':') + encodeSegment(id);
  if (!versionId.isEmpty()) {
    out += QLatin1Char('@') + encodeSegment(versionId);
  }
  if (!subTarget.isEmpty()) {
    out += QLatin1Char('#') + encodeSegment(subTarget);
  }
  return out;
}

paleo::Result<DataItemRef> DataItemRef::fromCanonicalKey(const QString &key) {
  if (key.trimmed().isEmpty()) {
    return paleo::Result<DataItemRef>::error(
        QStringLiteral("data_item.empty_key"),
        QStringLiteral("DataItemRef canonical key must not be empty"));
  }
  const qsizetype colonPos = key.indexOf(QLatin1Char(':'));
  if (colonPos <= 0 || colonPos + 1 >= key.size()) {
    return paleo::Result<DataItemRef>::error(
        QStringLiteral("data_item.invalid_format"),
        QStringLiteral("DataItemRef canonical key must contain non-empty kind:id"));
  }

  const QString kindEncoded = key.left(colonPos);
  QString remainder = key.mid(colonPos + 1);
  QString subEncoded;
  const qsizetype hashPos = remainder.indexOf(QLatin1Char('#'));
  if (hashPos >= 0) {
    subEncoded = remainder.mid(hashPos + 1);
    if (subEncoded.isEmpty() || subEncoded.contains(QLatin1Char('#'))) {
      return paleo::Result<DataItemRef>::error(
          QStringLiteral("data_item.invalid_format"),
          QStringLiteral("DataItemRef canonical key contains invalid subTarget segment"));
    }
    remainder = remainder.left(hashPos);
  }

  QString versionEncoded;
  const qsizetype atPos = remainder.indexOf(QLatin1Char('@'));
  if (atPos >= 0) {
    versionEncoded = remainder.mid(atPos + 1);
    if (versionEncoded.isEmpty() || versionEncoded.contains(QLatin1Char('@'))) {
      return paleo::Result<DataItemRef>::error(
          QStringLiteral("data_item.invalid_format"),
          QStringLiteral("DataItemRef canonical key contains invalid versionId segment"));
    }
    remainder = remainder.left(atPos);
  }

  if (remainder.isEmpty() || remainder.contains(QLatin1Char(':'))) {
    return paleo::Result<DataItemRef>::error(
        QStringLiteral("data_item.invalid_format"),
        QStringLiteral("DataItemRef canonical key contains invalid id segment"));
  }

  DataItemRef ref;
  if (!decodeSegment(kindEncoded, &ref.kind) ||
      !decodeSegment(remainder, &ref.id) ||
      (!versionEncoded.isEmpty() && !decodeSegment(versionEncoded, &ref.versionId)) ||
      (!subEncoded.isEmpty() && !decodeSegment(subEncoded, &ref.subTarget))) {
    return paleo::Result<DataItemRef>::error(
        QStringLiteral("data_item.invalid_format"),
        QStringLiteral("DataItemRef canonical key contains malformed percent-encoding"));
  }

  if (!ref.isValid()) {
    return paleo::Result<DataItemRef>::error(
        QStringLiteral("data_item.invalid_format"),
        QStringLiteral("Decoded DataItemRef kind or id is empty"));
  }
  return paleo::Result<DataItemRef>::ok(ref);
}

QVariantMap DataItemRef::toVariantMap() const {
  QVariantMap map;
  map.insert(QStringLiteral("kind"), kind);
  map.insert(QStringLiteral("id"), id);
  if (!versionId.isEmpty()) {
    map.insert(QStringLiteral("versionId"), versionId);
  }
  if (!subTarget.isEmpty()) {
    map.insert(QStringLiteral("subTarget"), subTarget);
  }
  return map;
}

paleo::Result<DataItemRef> DataItemRef::fromVariantMap(const QVariantMap &map) {
  DataItemRef ref;
  ref.kind = map.value(QStringLiteral("kind")).toString();
  ref.id = map.value(QStringLiteral("id")).toString();
  ref.versionId = map.value(QStringLiteral("versionId")).toString();
  ref.subTarget = map.value(QStringLiteral("subTarget")).toString();
  if (!ref.isValid()) {
    return paleo::Result<DataItemRef>::error(
        QStringLiteral("data_item.invalid_format"),
        QStringLiteral("DataItemRef map requires non-empty kind and id"));
  }
  return paleo::Result<DataItemRef>::ok(ref);
}

std::size_t qHash(const DataItemRef &ref, std::size_t seed) noexcept {
  return qHashMulti(seed, ref.kind, ref.id, ref.versionId, ref.subTarget);
}

QString linkageChannelId(LinkageChannel ch) {
  switch (ch) {
  case LinkageChannel::A:
    return QStringLiteral("A");
  case LinkageChannel::B:
    return QStringLiteral("B");
  case LinkageChannel::C:
    return QStringLiteral("C");
  case LinkageChannel::None:
    return QStringLiteral("none");
  }
  return QStringLiteral("none");
}

LinkageChannel linkageChannelFromId(const QString &id) {
  const QString normalized = id.trimmed().toUpper();
  if (normalized == QLatin1String("A")) {
    return LinkageChannel::A;
  }
  if (normalized == QLatin1String("B")) {
    return LinkageChannel::B;
  }
  if (normalized == QLatin1String("C")) {
    return LinkageChannel::C;
  }
  return LinkageChannel::None;
}

ViewLayoutNode ViewLayoutNode::makeLeaf(const QString &instanceId,
                                        const QString &typeId,
                                        const DataItemRef &item,
                                        LinkageChannel channel,
                                        const QList<DataItemRef> &overlays,
                                        const QVariantMap &state) {
  ViewLayoutNode leaf;
  leaf.kind = NodeKind::Leaf;
  leaf.viewInstanceId = instanceId;
  leaf.viewTypeId = typeId;
  leaf.primaryItem = item;
  leaf.linkageChannel = channel;
  leaf.overlayItems = overlays;
  leaf.viewState = state;
  return leaf;
}

ViewLayoutNode ViewLayoutNode::makeSplit(Qt::Orientation splitOrientation,
                                         double splitRatio,
                                         ViewLayoutNode firstNode,
                                         ViewLayoutNode secondNode) {
  ViewLayoutNode split;
  split.kind = NodeKind::Split;
  split.orientation = splitOrientation;
  split.ratio = clampRatio(splitRatio);
  split.first = std::make_shared<ViewLayoutNode>(std::move(firstNode));
  split.second = std::make_shared<ViewLayoutNode>(std::move(secondNode));
  return split;
}

bool ViewLayoutNode::isValid() const {
  QSet<QString> seen;
  return validateNodeRecursive(*this, &seen);
}

int ViewLayoutNode::leafCount() const {
  if (kind == NodeKind::Leaf) {
    return 1;
  }
  int count = 0;
  if (first) {
    count += first->leafCount();
  }
  if (second) {
    count += second->leafCount();
  }
  return count;
}

QStringList ViewLayoutNode::leafInstanceIds() const {
  QStringList ids;
  collectLeafIds(*this, &ids);
  return ids;
}

const ViewLayoutNode *ViewLayoutNode::findLeaf(const QString &instanceId) const {
  if (kind == NodeKind::Leaf) {
    return viewInstanceId == instanceId ? this : nullptr;
  }
  if (first) {
    if (const ViewLayoutNode *found = first->findLeaf(instanceId)) {
      return found;
    }
  }
  if (second) {
    return second->findLeaf(instanceId);
  }
  return nullptr;
}

ViewLayoutNode *ViewLayoutNode::findLeaf(const QString &instanceId) {
  return const_cast<ViewLayoutNode *>(std::as_const(*this).findLeaf(instanceId));
}

bool ViewLayoutNode::splitLeaf(const QString &targetInstanceId,
                               Qt::Orientation splitOrientation,
                               bool insertBefore,
                               ViewLayoutNode newLeaf,
                               double splitRatio) {
  if (newLeaf.kind != NodeKind::Leaf || !newLeaf.isValid()) {
    return false;
  }
  if (findLeaf(newLeaf.viewInstanceId) != nullptr) {
    return false;
  }
  ViewLayoutNode *target = findLeaf(targetInstanceId);
  if (!target) {
    return false;
  }
  ViewLayoutNode existingCopy = *target;
  *target = insertBefore
                ? makeSplit(splitOrientation, splitRatio, std::move(newLeaf), std::move(existingCopy))
                : makeSplit(splitOrientation, splitRatio, std::move(existingCopy), std::move(newLeaf));
  return true;
}

bool ViewLayoutNode::removeLeaf(const QString &targetInstanceId) {
  if (kind == NodeKind::Leaf) {
    return false; // Root leaf cannot be removed leaving an empty layout tree.
  }
  if (first && first->kind == NodeKind::Leaf && first->viewInstanceId == targetInstanceId) {
    if (!second) {
      return false;
    }
    *this = *second;
    return true;
  }
  if (second && second->kind == NodeKind::Leaf && second->viewInstanceId == targetInstanceId) {
    if (!first) {
      return false;
    }
    // 先复制再赋值：直接 *this = *first 会先赋值 first 释放 RHS 唯一引用并销毁
    // 对象，随后读已释放的 rhs.second（UAF）。
    ViewLayoutNode kept = *first;
    *this = std::move(kept);
    return true;
  }
  return removeLeafRecursive(&first, targetInstanceId) ||
         removeLeafRecursive(&second, targetInstanceId);
}

bool ViewLayoutNode::swapLeaves(const QString &instanceA, const QString &instanceB) {
  if (instanceA == instanceB) {
    return findLeaf(instanceA) != nullptr;
  }
  ViewLayoutNode *leafA = findLeaf(instanceA);
  ViewLayoutNode *leafB = findLeaf(instanceB);
  if (!leafA || !leafB) {
    return false;
  }
  swapLeafPayload(leafA, leafB);
  return true;
}

QVariantMap ViewLayoutNode::toVariantMap() const {
  QVariantMap map;
  if (kind == NodeKind::Leaf) {
    map.insert(QStringLiteral("kind"), QStringLiteral("leaf"));
    map.insert(QStringLiteral("viewInstanceId"), viewInstanceId);
    map.insert(QStringLiteral("viewTypeId"), viewTypeId);
    if (primaryItem.isValid()) {
      map.insert(QStringLiteral("primaryItem"), primaryItem.toVariantMap());
    }
    if (!overlayItems.isEmpty()) {
      QVariantList overlays;
      overlays.reserve(overlayItems.size());
      for (const DataItemRef &item : overlayItems) {
        if (item.isValid()) {
          overlays.append(item.toVariantMap());
        }
      }
      map.insert(QStringLiteral("overlayItems"), overlays);
    }
    map.insert(QStringLiteral("linkageChannel"), linkageChannelId(linkageChannel));
    if (!viewState.isEmpty()) {
      map.insert(QStringLiteral("viewState"), viewState);
    }
    return map;
  }

  map.insert(QStringLiteral("kind"), QStringLiteral("split"));
  map.insert(QStringLiteral("orientation"),
             orientation == Qt::Vertical ? QStringLiteral("vertical") : QStringLiteral("horizontal"));
  map.insert(QStringLiteral("ratio"), ratio);
  if (first) {
    map.insert(QStringLiteral("first"), first->toVariantMap());
  }
  if (second) {
    map.insert(QStringLiteral("second"), second->toVariantMap());
  }
  return map;
}

paleo::Result<ViewLayoutNode> ViewLayoutNode::fromVariantMap(const QVariantMap &map) {
  const QString kindStr = map.value(QStringLiteral("kind")).toString();
  if (kindStr == QLatin1String("leaf")) {
    const QString instanceId = map.value(QStringLiteral("viewInstanceId")).toString();
    const QString typeId = map.value(QStringLiteral("viewTypeId")).toString();
    if (instanceId.trimmed().isEmpty() || typeId.trimmed().isEmpty()) {
      return paleo::Result<ViewLayoutNode>::error(
          QStringLiteral("layout.invalid_leaf"),
          QStringLiteral("Leaf node requires non-empty viewInstanceId and viewTypeId"));
    }
    DataItemRef primary;
    if (map.contains(QStringLiteral("primaryItem"))) {
      auto parsed = DataItemRef::fromVariantMap(map.value(QStringLiteral("primaryItem")).toMap());
      if (!parsed) {
        return paleo::Result<ViewLayoutNode>::error(parsed.code(), parsed.message(), parsed.context());
      }
      primary = parsed.value();
    }
    QList<DataItemRef> overlays;
    for (const QVariant &entry : map.value(QStringLiteral("overlayItems")).toList()) {
      auto parsed = DataItemRef::fromVariantMap(entry.toMap());
      if (!parsed) {
        return paleo::Result<ViewLayoutNode>::error(parsed.code(), parsed.message(), parsed.context());
      }
      overlays.append(parsed.value());
    }
    const LinkageChannel channel = linkageChannelFromId(map.value(QStringLiteral("linkageChannel")).toString());
    const QVariantMap state = map.value(QStringLiteral("viewState")).toMap();
    return paleo::Result<ViewLayoutNode>::ok(
        makeLeaf(instanceId, typeId, primary, channel, overlays, state));
  }

  if (kindStr == QLatin1String("split")) {
    const QString orientStr = map.value(QStringLiteral("orientation")).toString();
    if (orientStr != QLatin1String("horizontal") && orientStr != QLatin1String("vertical")) {
      return paleo::Result<ViewLayoutNode>::error(
          QStringLiteral("layout.invalid_orientation"),
          QStringLiteral("Split orientation must be horizontal or vertical"));
    }
    bool ratioOk = false;
    const double ratio = map.value(QStringLiteral("ratio")).toDouble(&ratioOk);
    if (!ratioOk || ratio < kMinSplitRatio || ratio > kMaxSplitRatio) {
      return paleo::Result<ViewLayoutNode>::error(
          QStringLiteral("layout.invalid_ratio"),
          QStringLiteral("Split ratio must be between 0.1 and 0.9"));
    }
    if (!map.contains(QStringLiteral("first")) || !map.contains(QStringLiteral("second"))) {
      return paleo::Result<ViewLayoutNode>::error(
          QStringLiteral("layout.missing_child"),
          QStringLiteral("Split node requires both first and second child nodes"));
    }
    auto firstRes = fromVariantMap(map.value(QStringLiteral("first")).toMap());
    if (!firstRes) {
      return firstRes;
    }
    auto secondRes = fromVariantMap(map.value(QStringLiteral("second")).toMap());
    if (!secondRes) {
      return secondRes;
    }
    const Qt::Orientation orient = orientStr == QLatin1String("vertical") ? Qt::Vertical : Qt::Horizontal;
    ViewLayoutNode split = makeSplit(orient, ratio, firstRes.value(), secondRes.value());
    if (!split.isValid()) {
      return paleo::Result<ViewLayoutNode>::error(
          QStringLiteral("layout.duplicate_leaf_id"),
          QStringLiteral("Layout tree contains duplicate viewInstanceId values"));
    }
    return paleo::Result<ViewLayoutNode>::ok(std::move(split));
  }

  return paleo::Result<ViewLayoutNode>::error(
      QStringLiteral("layout.invalid_kind"),
      QStringLiteral("Layout node kind must be leaf or split"));
}

QString companionGeometryKindName(CompanionGeometryKind kind) {
  switch (kind) {
  case CompanionGeometryKind::Point:
    return QStringLiteral("Point");
  case CompanionGeometryKind::Polyline:
    return QStringLiteral("LineString");
  case CompanionGeometryKind::Polygon:
    return QStringLiteral("Polygon");
  }
  return QStringLiteral("LineString");
}

QString companionVisualStateName(CompanionVisualState state) {
  switch (state) {
  case CompanionVisualState::Active:
    return QStringLiteral("active");
  case CompanionVisualState::OpenInactive:
    return QStringLiteral("open_inactive");
  case CompanionVisualState::ReferenceVisible:
    return QStringLiteral("reference_visible");
  }
  return QStringLiteral("active");
}

QString SpatialCompanionFootprint::resolvedObjectKey() const {
  const QString explicitKey = objectKey.trimmed();
  if (!explicitKey.isEmpty()) {
    return explicitKey;
  }
  if (objectRef.isValid()) {
    return objectRef.toCanonicalKey();
  }
  return {};
}

bool SpatialCompanionFootprint::isValid() const {
  if (footprintId.trimmed().isEmpty()) {
    return false;
  }
  return !viewInstanceId.trimmed().isEmpty() || !resolvedObjectKey().isEmpty();
}

QString SpatialCompanionFootprint::canonicalKey() const {
  if (!isValid()) {
    return {};
  }
  const QString objKey = resolvedObjectKey();
  if (!objKey.isEmpty()) {
    return QStringLiteral("companion.obj.%1.%2").arg(objKey, footprintId.trimmed());
  }
  return QStringLiteral("companion.%1.%2")
      .arg(viewInstanceId.trimmed(), footprintId.trimmed());
}

} // namespace paleo::workspace
