// 层：QGIS 封装
#include "nativeedittools.h"
#include "nativelayertools.h"
#include "qgisapp.h"
#include "qgiseditingservice.h"
#include "faciespartitioneditor.h"

#include "vertextool/qgsvertextool.h"
#include "qgsmaptoolmovefeature.h"
#include "qgsmaptoolrotatefeature.h"
#include "qgsmaptoolscalefeature.h"
#include "qgsmaptoolsimplify.h"
#include "qgsmaptoolreshape.h"
#include "qgsmaptooloffsetcurve.h"
#include "qgsmaptoolreverseline.h"
#include "qgsmaptooltrimextendfeature.h"
#include "qgsmaptoolsplitfeatures.h"
#include "qgsmaptoolsplitparts.h"
#include "qgsmaptooladdring.h"
#include "qgsmaptoolfillring.h"
#include "qgsmaptooldeletering.h"
#include "qgsmaptooladdpart.h"
#include "qgsmaptooldeletepart.h"
#include "qgsmergeattributesdialog.h"

#include "maptools/qgsmaptoolshapecircle2points.h"
#include "maptools/qgsmaptoolshapecircle2tangentspoint.h"
#include "maptools/qgsmaptoolshapecircle3points.h"
#include "maptools/qgsmaptoolshapecircle3tangents.h"
#include "maptools/qgsmaptoolshapecirclecenterpoint.h"
#include "maptools/qgsmaptoolshapecircularstringradius.h"
#include "maptools/qgsmaptoolshapeellipsecenter2points.h"
#include "maptools/qgsmaptoolshapeellipsecenterpoint.h"
#include "maptools/qgsmaptoolshapeellipseextent.h"
#include "maptools/qgsmaptoolshapeellipsefoci.h"
#include "maptools/qgsmaptoolshaperectangle3points.h"
#include "maptools/qgsmaptoolshaperectanglecenter.h"
#include "maptools/qgsmaptoolshaperectangleextent.h"
#include "maptools/qgsmaptoolshaperegularpolygon2points.h"
#include "maptools/qgsmaptoolshaperegularpolygoncentercorner.h"
#include "maptools/qgsmaptoolshaperegularpolygoncenterpoint.h"

#include <QCoreApplication>
#include <QPointer>
#include <qgsclipboard.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsgeometrycollection.h>
#include <qgsfeaturerequest.h>
#include <qgsgui.h>
#include <qgsmapcanvas.h>
#include <qgsmaptoolshaperegistry.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayereditutils.h>
#include <qgsvectorlayerutils.h>
#include <qgswkbtypes.h>

namespace paleo::nativeedit {

namespace {
QString tr(const char *sourceText) { return QCoreApplication::translate("nativeedit", sourceText); }

qint64 &presetChoice() { static qint64 id = -1; return id; }

bool isConstraint(const QgsVectorLayer *layer) { return QgisEditingService::isConstraintLayer(layer); }
bool isPartition(const QgsVectorLayer *layer) { return FaciesPartitionEditor::isPartition(layer); }

struct Caps
{
  bool changeGeometry = false;
  bool addFeatures = false;
  bool deleteFeatures = false;
  bool changeAttributes = false;
};

Caps capsOf(const QgsVectorLayer *layer)
{
  Caps c;
  const auto caps = layer->dataProvider() ? layer->dataProvider()->capabilities() : Qgis::VectorProviderCapabilities();
  c.changeGeometry = layer->isSpatial() && caps.testFlag(Qgis::VectorProviderCapability::ChangeGeometries);
  c.addFeatures = caps.testFlag(Qgis::VectorProviderCapability::AddFeatures);
  c.deleteFeatures = caps.testFlag(Qgis::VectorProviderCapability::DeleteFeatures);
  c.changeAttributes = caps.testFlag(Qgis::VectorProviderCapability::ChangeAttributeValues);
  return c;
}

enum class Shape
{
  Any,
  LineOrPolygon,
  LineOnly,
  PolygonOnly
};

// Ported enable rules from QgisApp::activateDeactivateLayerRelatedActions
// (GPL-2.0-or-later, QGIS final-4_2_3), with the isEditable factor removed per
// the plan: the toolbar starts the edit session, so not-yet-editing is not a
// reason.
QString capabilityReason(Tool tool, const QgsVectorLayer *layer)
{
  const Caps caps = capsOf(layer);
  const Qgis::GeometryType type = layer->geometryType();
  const QString geomKey = type == Qgis::GeometryType::Line ? tr("线")
    : type == Qgis::GeometryType::Polygon ? tr("面") : tr("点");

  auto needGeometryType = [&](Shape shape) -> QString {
    switch (shape)
    {
      case Shape::Any:
        return QString();
      case Shape::LineOrPolygon:
        if (type != Qgis::GeometryType::Line && type != Qgis::GeometryType::Polygon)
          return tr("此工具只适用于线或面图层，图层「%1」是%2图层").arg(layer->name(), geomKey);
        return QString();
      case Shape::LineOnly:
        if (type != Qgis::GeometryType::Line)
          return tr("此工具只适用于线图层，图层「%1」是%2图层").arg(layer->name(), geomKey);
        return QString();
      case Shape::PolygonOnly:
        if (type != Qgis::GeometryType::Polygon)
          return tr("此工具只适用于面图层，图层「%1」是%2图层").arg(layer->name(), geomKey);
    }
    return QString();
  };

  const bool multi = QgsWkbTypes::isMultiType(layer->wkbType());
  auto needGeometry = [&](Shape shape, bool needChangeGeometry = true, bool needAdd = false, bool needChangeAttr = false, bool needMulti = false) -> QString {
    if (type == Qgis::GeometryType::Null) return tr("图层「%1」没有几何列").arg(layer->name());
    const QString shapeReason = needGeometryType(shape);
    if (!shapeReason.isEmpty()) return shapeReason;
    if (needChangeGeometry && !caps.changeGeometry)
      return tr("图层「%1」的数据源不支持修改几何").arg(layer->name());
    if (needAdd && !caps.addFeatures)
      return tr("图层「%1」的数据源不支持新增要素").arg(layer->name());
    if (needChangeAttr && !caps.changeAttributes)
      return tr("图层「%1」的数据源不支持修改属性").arg(layer->name());
    if (needMulti && !multi)
      return tr("图层「%1」不是多部件几何，没有可拆分的部件").arg(layer->name());
    return QString();
  };

  switch (tool)
  {
    case Tool::VertexActiveLayer:
    case Tool::VertexAllLayers:
      return needGeometry(Shape::Any);
    case Tool::Move:
    case Tool::CopyMove:
    case Tool::Rotate:
    case Tool::Scale:
      return needGeometry(Shape::Any);
    case Tool::Simplify:
    case Tool::Reshape:
    case Tool::TrimExtend:
      return needGeometry(Shape::LineOrPolygon);
    case Tool::OffsetCurve:
      return needGeometry(Shape::LineOrPolygon, false, true, true);
    case Tool::ReverseLine:
      return needGeometry(Shape::LineOnly);
    case Tool::SplitFeatures:
      return needGeometry(Shape::LineOrPolygon, false, true);
    case Tool::SplitParts:
      return needGeometry(Shape::LineOrPolygon, true, false, false, true);
    case Tool::AddRing:
    case Tool::FillRing:
    case Tool::DeleteRing:
      return needGeometry(Shape::PolygonOnly);
    case Tool::AddPart:
    case Tool::DeletePart:
      return needGeometry(Shape::Any);
  }
  return QString();
}

// Plan §2.4 policy table.
QString policyReason(Tool tool, const QgsVectorLayer *layer)
{
  if (isConstraint(layer))
  {
    switch (tool)
    {
      case Tool::VertexActiveLayer:
      case Tool::Move:
      case Tool::Rotate:
      case Tool::Scale:
      case Tool::Simplify:
      case Tool::Reshape:
      case Tool::ReverseLine:
      case Tool::TrimExtend:
      case Tool::SplitFeatures:
        return QString();
      case Tool::VertexAllLayers:
        return tr("约束图层只能在「当前图层」模式下编辑节点");
      case Tool::CopyMove:
      case Tool::OffsetCurve:
      case Tool::SplitParts:
      case Tool::AddRing:
      case Tool::FillRing:
      case Tool::DeleteRing:
      case Tool::AddPart:
      case Tool::DeletePart:
        return tr("约束图层不支持此操作，请使用约束页入口");
    }
  }
  if (isPartition(layer))
  {
    if (tool == Tool::VertexActiveLayer) return QString();
    if (tool == Tool::VertexAllLayers) return tr("相面图层只能在「当前图层」模式下编辑节点");
    return tr("相面图层的几何由相面操作维护，不支持此工具");
  }
  return QString();
}

QString selectionReason(int count, int needed, const QgsVectorLayer *layer)
{
  if (count < needed)
    return needed >= 2
      ? tr("请先在图层「%1」中选择至少 %2 个要素").arg(layer->name()).arg(needed)
      : tr("请先在图层「%1」中选择要素").arg(layer->name());
  return QString();
}

QString baseReason(const QgsVectorLayer *layer)
{
  if (!layer) return tr("没有活动图层，请先在图层列表中选择图层");
  if (!layer->isSpatial()) return tr("图层「%1」没有几何列").arg(layer->name());
  if (layer->readOnly()) return tr("图层「%1」为只读，请解除只读后再编辑").arg(layer->name());
  return QString();
}

QgsMapCanvas *hostCanvas()
{
  return QgisApp::instance() ? QgisApp::instance()->mapCanvas() : nullptr;
}

QgsAdvancedDigitizingDockWidget *hostCadDock()
{
  return QgisApp::instance() ? QgisApp::instance()->cadDockWidget() : nullptr;
}

// Ported from QgisApp::unionGeometries (GPL-2.0-or-later, QGIS final-4_2_3):
// GEOS-combines the feature geometries, converting to the layer's multiplicity.
// The upstream progress dialog and TIN/PolyhedralSurface special cases are
// dropped; paleo layers are line/polygon only.
QgsGeometry unionGeometries(const QgsVectorLayer *vl, const QgsFeatureList &featureList)
{
  if (!vl || featureList.size() < 2 || !featureList.at(0).hasGeometry())
    return QgsGeometry();

  QgsGeometry unionGeom = featureList.at(0).geometry();
  for (int i = 1; i < featureList.size(); ++i)
  {
    const QgsGeometry currentGeom = featureList.at(i).geometry();
    if (!currentGeom.isNull())
    {
      unionGeom = unionGeom.combine(currentGeom);
      if (unionGeom.isNull())
        return QgsGeometry();
    }
  }

  if (QgsWkbTypes::isMultiType(vl->wkbType()) && !unionGeom.isMultipart())
    unionGeom.convertToMultiType();
  return unionGeom;
}

bool runMergeFeatures(QgsVectorLayer *vl, QWidget *dialogParent, QString *error)
{
  // Ported from QgisApp::mergeSelectedFeatures (GPL-2.0-or-later, QGIS final-4_2_3).
  const QgsFeatureIds featureIds = vl->selectedFeatureIds();
  const QgsFeatureList featureList = vl->selectedFeatures();
  QgsGeometry unionGeom = unionGeometries(vl, featureList);
  if (unionGeom.isNull())
  {
    *error = tr("合并失败：要素几何无法求并");
    return false;
  }
  if (!QgsWkbTypes::isMultiType(vl->wkbType()))
  {
    const QgsGeometryCollection *c = qgsgeometry_cast<const QgsGeometryCollection *>(unionGeom.constGet());
    if ((c && c->partCount() > 1) || !unionGeom.convertToSingleType())
    {
      *error = tr("合并失败：结果是多部件几何，与单部件图层类型不兼容");
      return false;
    }
  }

  QgsFeatureId targetFeatureId;
  QgsAttributes merged;
  const qint64 preset = presetChoice();
  if (preset >= 0)
  {
    // Test seam: take the target feature and its attributes without the dialog.
    targetFeatureId = preset;
    QgsFeature target;
    if (!vl->getFeatures(QgsFeatureRequest(preset)).nextFeature(target))
    {
      *error = tr("合并失败：预设的属性来源要素不存在");
      return false;
    }
    merged = target.attributes();
  }
  else
  {
    QgsMergeAttributesDialog dialog(featureList, vl, hostCanvas(), false, dialogParent);
    dialog.setWindowTitle(tr("合并要素"));
    if (vl->fields().isEmpty())
      dialog.setAllToSkip();
    else if (dialog.exec() == QDialog::Rejected)
      return false;
    targetFeatureId = dialog.targetFeatureId();
    merged = dialog.mergedAttributes();

    const QgsFeatureIds afterIds = vl->selectedFeatureIds();
    if (afterIds.size() < 2)
    {
      *error = tr("合并需要至少两个选中要素");
      return false;
    }
    if (featureIds.size() != afterIds.size())
    {
      unionGeom = unionGeometries(vl, vl->selectedFeatures());
      if (unionGeom.isNull())
      {
        *error = tr("合并失败：要素几何无法求并");
        return false;
      }
      if (!QgsWkbTypes::isMultiType(vl->wkbType()))
      {
        const QgsGeometryCollection *c = qgsgeometry_cast<const QgsGeometryCollection *>(unionGeom.constGet());
        if ((c && c->partCount() > 1) || !unionGeom.convertToSingleType())
        {
          *error = tr("合并失败：结果是多部件几何，与单部件图层类型不兼容");
          return false;
        }
      }
    }
  }

  QString errorMessage;
  QgsVectorLayerEditUtils editUtils(vl);
  const bool success = editUtils.mergeFeatures(targetFeatureId, vl->selectedFeatureIds(), merged, unionGeom, errorMessage);
  if (!success)
  {
    *error = errorMessage.isEmpty() ? tr("合并要素失败") : errorMessage;
    return false;
  }
  vl->triggerRepaint();
  return true;
}

bool runMergeAttributes(QgsVectorLayer *vl, QWidget *dialogParent, QString *error)
{
  // Ported from QgisApp::mergeAttributesOfSelectedFeatures (GPL-2.0-or-later,
  // QGIS final-4_2_3).
  QgsAttributes merged;
  QSet<int> toSkip;
  const qint64 preset = presetChoice();
  if (preset >= 0)
  {
    QgsFeature target;
    if (!vl->getFeatures(QgsFeatureRequest(preset)).nextFeature(target))
    {
      *error = tr("预设的属性来源要素不存在");
      return false;
    }
    merged = target.attributes();
  }
  else
  {
    QgsMergeAttributesDialog dialog(vl->selectedFeatures(), vl, hostCanvas(), true, dialogParent);
    if (dialog.exec() == QDialog::Rejected)
      return false;
    merged = dialog.mergedAttributes();
    toSkip = dialog.skippedAttributeIndexes();
  }

  // 先完成全部字段转换校验，再开启编辑命令——避免单字段失败后其他字段残留。
  QVector<QPair<int, QVariant>> converted;
  converted.reserve(merged.count());
  for (int i = 0; i < merged.count(); ++i)
  {
    if (toSkip.contains(i))
      continue;
    QVariant val = merged.at(i);
    QgsField fld(vl->fields().at(i));
    const bool isDefaultValue = vl->fields().fieldOrigin(i) == Qgis::FieldOrigin::Provider && vl->dataProvider()
      && vl->dataProvider()->defaultValueClause(vl->fields().fieldOriginIndex(i)) == val;
    QString errorMessage;
    if (!isDefaultValue && !fld.convertCompatible(val, &errorMessage))
    {
      if (error)
        *error = tr("无法把值「%1」写入 %2 类型字段：%3").arg(merged.at(i).toString(), fld.typeName(), errorMessage);
      return false;
    }
    converted.append(qMakePair(i, val));
  }

  const QgsFeatureIds constSelectedFeatureIds = vl->selectedFeatureIds();
  vl->beginEditCommand(tr("合并要素属性"));
  for (const QgsFeatureId fid : constSelectedFeatureIds)
  {
    for (const auto &kv : converted)
    {
      if (!vl->changeAttributeValue(fid, kv.first, kv.second))
      {
        vl->destroyEditCommand();
        if (error)
          *error = tr("要素 %1 的字段「%2」属性写入失败").arg(fid).arg(vl->fields().at(kv.first).name());
        return false;
      }
    }
  }
  vl->endEditCommand();
  vl->triggerRepaint();
  return true;
}

} // namespace

QgsMapTool *createTool(Tool tool, QgsMapCanvas *canvas)
{
  switch (tool)
  {
    case Tool::VertexActiveLayer: return new QgsVertexTool(canvas, hostCadDock(), QgsVertexTool::ActiveLayer);
    case Tool::VertexAllLayers: return new QgsVertexTool(canvas, hostCadDock(), QgsVertexTool::AllLayers);
    case Tool::Move: return new QgsMapToolMoveFeature(canvas, QgsMapToolMoveFeature::Move);
    case Tool::CopyMove: return new QgsMapToolMoveFeature(canvas, QgsMapToolMoveFeature::CopyMove);
    case Tool::Rotate: return new QgsMapToolRotateFeature(canvas);
    case Tool::Scale: return new QgsMapToolScaleFeature(canvas);
    case Tool::Simplify: return new QgsMapToolSimplify(canvas);
    case Tool::Reshape: return new QgsMapToolReshape(canvas);
    case Tool::OffsetCurve: return new QgsMapToolOffsetCurve(canvas);
    case Tool::ReverseLine: return new QgsMapToolReverseLine(canvas);
    case Tool::TrimExtend: return new QgsMapToolTrimExtendFeature(canvas);
    case Tool::SplitFeatures: return new QgsMapToolSplitFeatures(canvas);
    case Tool::SplitParts: return new QgsMapToolSplitParts(canvas);
    case Tool::AddRing: return new QgsMapToolAddRing(canvas);
    case Tool::FillRing: return new QgsMapToolFillRing(canvas);
    case Tool::DeleteRing: return new QgsMapToolDeleteRing(canvas);
    case Tool::AddPart: return new QgsMapToolAddPart(canvas);
    case Tool::DeletePart: return new QgsMapToolDeletePart(canvas);
  }
  return nullptr;
}

QString unavailableReason(Tool tool, const QgsVectorLayer *layer)
{
  const QString base = baseReason(layer);
  if (!base.isEmpty()) return base;
  const QString policy = policyReason(tool, layer);
  if (!policy.isEmpty()) return policy;
  return capabilityReason(tool, layer);
}

QString unavailableReason(Operation op, const QgsVectorLayer *layer)
{
  const QString base = baseReason(layer);
  if (!base.isEmpty()) return base;

  const bool constraint = isConstraint(layer);
  const bool partition = isPartition(layer);
  switch (op)
  {
    case Operation::MergeFeatures:
    case Operation::MergeAttributes:
      if (constraint || partition)
        return tr(constraint ? "约束图层不支持合并，请使用约束页入口" : "相面图层的几何由相面操作维护，不支持合并");
      break;
    case Operation::Cut:
    case Operation::Paste:
      if (constraint || partition)
        return tr(constraint ? "约束图层不支持剪切粘贴，请使用约束页入口" : "相面图层的几何由相面操作维护，不支持剪切粘贴");
      break;
    case Operation::Copy:
      if (constraint)
        return tr("约束图层不支持复制，请使用约束页入口");
      break;
    case Operation::DeleteSelected:
      if (partition)
        return tr("相面图层的几何由相面操作维护，不支持删除要素");
      break;
  }

  const Caps caps = capsOf(layer);
  const int selection = static_cast<int>(layer->selectedFeatureCount());
  switch (op)
  {
    case Operation::MergeFeatures:
      if (!caps.deleteFeatures || !caps.addFeatures)
        return tr("图层「%1」的数据源不支持合并所需的新增和删除要素").arg(layer->name());
      if (!caps.changeAttributes)
        return tr("图层「%1」的数据源不支持修改属性").arg(layer->name());
      if (layer->geometryType() == Qgis::GeometryType::Null)
        return tr("图层「%1」没有几何列").arg(layer->name());
      return selectionReason(selection, 2, layer);
    case Operation::MergeAttributes:
      if (!caps.changeAttributes)
        return tr("图层「%1」的数据源不支持修改属性").arg(layer->name());
      if (layer->fields().isEmpty())
        return tr("图层「%1」没有属性字段").arg(layer->name());
      return selectionReason(selection, 2, layer);
    case Operation::Cut:
      if (!caps.deleteFeatures)
        return tr("图层「%1」的数据源不支持删除要素").arg(layer->name());
      return selectionReason(selection, 1, layer);
    case Operation::Copy:
      return selectionReason(selection, 1, layer);
    case Operation::Paste:
      if (!caps.addFeatures)
        return tr("图层「%1」的数据源不支持新增要素").arg(layer->name());
      if (paleoSharedClipboard()->isEmpty())
        return tr("剪贴板为空，请先复制或剪切要素");
      return QString();
    case Operation::DeleteSelected:
      if (!caps.deleteFeatures)
        return tr("图层「%1」的数据源不支持删除要素").arg(layer->name());
      return selectionReason(selection, 1, layer);
  }
  return QString();
}

namespace {

bool runLegacyOperation(Operation op, QgsVectorLayer *layer, QWidget *dialogParent, QString *error)
{
  QString localError;
  if (!error) error = &localError;
  error->clear();
  if (!layer)
  {
    *error = tr("没有活动图层");
    return false;
  }
  if (!layer->isEditable())
  {
    *error = tr("图层「%1」尚未开始编辑").arg(layer->name());
    return false;
  }

  switch (op)
  {
    case Operation::Copy:
      // PaleoAttributeTableHost::copySelectionToClipboard semantics.
      paleoSharedClipboard()->replaceWithCopyOf(layer);
      return true;
    case Operation::Cut:
    {
      paleoSharedClipboard()->replaceWithCopyOf(layer);
      layer->beginEditCommand(tr("剪切所选要素"));
      int deleted = 0;
      if (layer->deleteSelectedFeatures(&deleted))
      {
        layer->endEditCommand();
        return true;
      }
      layer->destroyEditCommand();
      *error = tr("剪切所选要素失败");
      return false;
    }
    case Operation::DeleteSelected:
    {
      // PaleoAttributeTableHost::deleteSelected semantics.
      layer->beginEditCommand(tr("删除所选要素"));
      int deleted = 0;
      if (layer->deleteSelectedFeatures(&deleted))
      {
        layer->endEditCommand();
        return true;
      }
      layer->destroyEditCommand();
      *error = tr("删除所选要素失败");
      return false;
    }
    case Operation::Paste:
    {
      // PaleoAttributeTableHost::pasteFromClipboard semantics, already a single
      // edit command.
      QgsFeatureList features;
      try
      {
        features = QgsVectorLayerUtils::makeFeaturesCompatible(
          paleoSharedClipboard()->transformedCopyOf(layer->crs(), layer->fields()), layer);
      }
      catch (const QgsCsException &e)
      {
        *error = tr("粘贴要素失败：%1").arg(e.what());
        return false;
      }
      if (features.isEmpty())
      {
        *error = tr("剪贴板为空，请先复制或剪切要素");
        return false;
      }
      layer->beginEditCommand(tr("粘贴要素"));
      if (layer->addFeatures(features))
      {
        layer->endEditCommand();
        QgsFeatureIds ids;
        for (const auto &feature : features) ids.insert(feature.id());
        layer->selectByIds(ids);
        return true;
      }
      layer->destroyEditCommand();
      *error = tr("粘贴要素失败");
      return false;
    }
    case Operation::MergeFeatures:
      return runMergeFeatures(layer, dialogParent, error);
    case Operation::MergeAttributes:
      return runMergeAttributes(layer, dialogParent, error);
  }
  return false;
}

} // namespace

paleo::Result<bool> run(Operation op, QgsVectorLayer *layer, QWidget *dialogParent)
{
  QString error;
  const bool completed = runLegacyOperation(op, layer, dialogParent, &error);
  if (!completed && !error.isEmpty())
    return paleo::Result<bool>::error(QStringLiteral("nativeedit.operation_failed"), error);
  return paleo::Result<bool>::ok(completed);
}

void presetMergeAttributesChoice(qint64 sourceFeatureId)
{
  presetChoice() = sourceFeatureId;
}

void registerShapeTools()
{
  static bool registered = false;
  if (registered) return;
  registered = true;
  auto *registry = QgsGui::mapToolShapeRegistry();
  registry->addMapTool(new QgsMapToolShapeCircle2PointsMetadata());
  registry->addMapTool(new QgsMapToolShapeCircle2TangentsPointMetadata());
  registry->addMapTool(new QgsMapToolShapeCircle3PointsMetadata());
  registry->addMapTool(new QgsMapToolShapeCircle3TangentsMetadata());
  registry->addMapTool(new QgsMapToolShapeCircleCenterPointMetadata());
  registry->addMapTool(new QgsMapToolShapeCircularStringRadiusMetadata());
  registry->addMapTool(new QgsMapToolShapeEllipseCenter2PointsMetadata());
  registry->addMapTool(new QgsMapToolShapeEllipseCenterPointMetadata());
  registry->addMapTool(new QgsMapToolShapeEllipseExtentMetadata());
  registry->addMapTool(new QgsMapToolShapeEllipseFociMetadata());
  registry->addMapTool(new QgsMapToolShapeRectangle3PointsMetadata(QgsMapToolShapeRectangle3PointsMetadata::CreateMode::Distance));
  registry->addMapTool(new QgsMapToolShapeRectangle3PointsMetadata(QgsMapToolShapeRectangle3PointsMetadata::CreateMode::Projected));
  registry->addMapTool(new QgsMapToolShapeRectangleCenterMetadata());
  registry->addMapTool(new QgsMapToolShapeRectangleExtentMetadata());
  registry->addMapTool(new QgsMapToolShapeRegularPolygon2PointsMetadata());
  registry->addMapTool(new QgsMapToolShapeRegularPolygonCenterCornerMetadata());
  registry->addMapTool(new QgsMapToolShapeRegularPolygonCenterPointMetadata());
}

} // namespace paleo::nativeedit
