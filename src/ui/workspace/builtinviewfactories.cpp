// 层：视图
#include "ui/workspace/builtinviewfactories.h"

#include "ui/host/ipaleoview.h"
#include "ui/host/viewregistry.h"

#include <QCoreApplication>
#include <QLabel>
#include <QWidget>

using namespace paleo::workspace;

namespace {

class PlaceholderHostView final : public IPaleoView {
public:
  PlaceholderHostView(QString instanceId,
                      ViewTypeDescriptor descriptor,
                      DataItemRef item,
                      QWidget *parent)
      : m_instanceId(std::move(instanceId)),
        m_descriptor(std::move(descriptor)),
        m_primaryItem(std::move(item)),
        m_widget(new QWidget(parent)) {
    m_widget->setObjectName(QStringLiteral("viewHostPlaceholder.") + m_descriptor.viewTypeId);
  }
  ~PlaceholderHostView() override {
    if (m_widget && !m_widget->parentWidget()) {
      delete m_widget;
    }
  }

  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override { return m_descriptor.viewTypeId; }
  QWidget *widget() const override { return m_widget; }
  DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<DataItemRef> boundItems() const override {
    return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
  }
  paleo::VoidResult bindPrimary(const DataItemRef &item) override {
    m_primaryItem = item;
    return paleo::VoidResult::ok({});
  }
  QString title() const override { return m_descriptor.displayName; }

private:
  QString m_instanceId;
  ViewTypeDescriptor m_descriptor;
  DataItemRef m_primaryItem;
  QWidget *m_widget = nullptr;
};

class BuiltinViewFactory final : public IPaleoViewFactory {
public:
  BuiltinViewFactory(ViewTypeDescriptor descriptor, BuiltinViewCallbacks callbacks)
      : m_descriptor(std::move(descriptor)), m_callbacks(std::move(callbacks)) {}

  const ViewTypeDescriptor &descriptor() const override { return m_descriptor; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request, QWidget *parent) override {
    if (m_callbacks.openInHost) {
      ViewOpenRequest routed = request;
      if (routed.preferredViewTypeId.isEmpty()) {
        routed.preferredViewTypeId = m_descriptor.viewTypeId;
      }
      if (!m_callbacks.openInHost(routed)) {
        return paleo::Result<IPaleoView *>::error(
            QStringLiteral("view.host_open_failed"),
            QStringLiteral("Host declined to open view: %1").arg(m_descriptor.viewTypeId));
      }
    }
    const QString suffix = request.primaryItem.isValid()
                               ? request.primaryItem.toCanonicalKey()
                               : QStringLiteral("default");
    return paleo::Result<IPaleoView *>::ok(new PlaceholderHostView(
        m_descriptor.viewTypeId + QLatin1Char(':') + suffix,
        m_descriptor,
        request.primaryItem,
        parent));
  }

private:
  ViewTypeDescriptor m_descriptor;
  BuiltinViewCallbacks m_callbacks;
};

void addIfMissing(ViewRegistry *registry, ViewTypeDescriptor desc, const BuiltinViewCallbacks &cb) {
  if (!registry || registry->contains(desc.viewTypeId)) {
    return;
  }
  (void)registry->registerFactory(std::make_shared<BuiltinViewFactory>(std::move(desc), cb));
}

void appendMap2DOverlayBindings(ViewTypeDescriptor &d, const QString &kAsset) {
  static const QStringList kOverlayAssetTypes = {
      QStringLiteral("source_sink_system"),   QStringLiteral("paleogeographic_map"),
      QStringLiteral("existing_paleomap"),    QStringLiteral("facies_polygons"),
      QStringLiteral("edited_facies"),        QStringLiteral("composed_facies"),
      QStringLiteral("single_factor_raster"), QStringLiteral("contour_lines"),
      QStringLiteral("seismic_prediction"),   QStringLiteral("facies_fusion_raster"),
      QStringLiteral("horizon"),              QStringLiteral("horizon_grid"),
      QStringLiteral("boundary"),             QStringLiteral("fault_set"),
      QStringLiteral("fault"),                QStringLiteral("fault_polygons"),
      QStringLiteral("well_head"),            QStringLiteral("geojson"),
      QStringLiteral("vector"),               QStringLiteral("raster"),
      QStringLiteral("shapefile")};
  for (const QString &t : kOverlayAssetTypes) {
    d.bindings.append(
        {kAsset, t, ViewBindingRole::Overlay, t == QLatin1String("source_sink_system") ? 15 : 10});
  }
}

QList<ViewTypeDescriptor> buildBuiltinDescriptors() {
  const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);
  const QString kModelWell = QString::fromLatin1(DataItemKinds::kModelWell);
  const QString kSeismicVol = QString::fromLatin1(DataItemKinds::kSeismicVolume);
  const QString kSectionObj = QString::fromLatin1(DataItemKinds::kSeismicSectionObject);
  const QString kQgisLayer = QString::fromLatin1(DataItemKinds::kQgisLayer);
  const QString kMapVersion = QString::fromLatin1(DataItemKinds::kFaciesMapVersion);
  const QString kStratProj = QString::fromLatin1(DataItemKinds::kStratigraphyProject);
  const QString kWellSection = QString::fromLatin1(DataItemKinds::kWellSection);
  const QString kTable = QString::fromLatin1(DataItemKinds::kTabularDataset);
  const QString kDoc = QString::fromLatin1(DataItemKinds::kDocument);

  auto trName = [](const char *text) {
    return QCoreApplication::translate("BuiltinViewFactories", text);
  };

  QList<ViewTypeDescriptor> list;

  // 1. 2D Map
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
    d.displayName = trName("2D 地图视图");
    d.iconName = QStringLiteral("mIconPolygonLayer.svg");
    d.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                     ViewCapability::SupportsOverlayDrop | ViewCapability::SupportsCursorSync |
                     ViewCapability::SupportsViewportSync | ViewCapability::SupportsSelectionSync |
                     ViewCapability::SupportsUndoRedo | ViewCapability::SupportsExport |
                     ViewCapability::SupportsStratigraphicContext;
    const QStringList primaryAssetTypes = {
        QStringLiteral("facies_polygons"), QStringLiteral("edited_facies"),
        QStringLiteral("composed_facies"), QStringLiteral("geojson"),
        QStringLiteral("boundary"), QStringLiteral("contour_lines"),
        QStringLiteral("single_factor_raster"), QStringLiteral("seismic_prediction"),
        QStringLiteral("facies_fusion_raster"), QStringLiteral("horizon"),
        QStringLiteral("paleogeographic_map")};
    for (const QString &t : primaryAssetTypes) {
      d.bindings.append({kAsset, t, ViewBindingRole::Primary, 10});
    }
    d.bindings.append({kQgisLayer, {}, ViewBindingRole::Primary, 10});
    d.bindings.append({kMapVersion, {}, ViewBindingRole::Primary, 10});
    appendMap2DOverlayBindings(d, kAsset);
    d.bindings.append({kAsset, QStringLiteral("well_head"), ViewBindingRole::Secondary, 5});
    d.bindings.append({kSectionObj, {}, ViewBindingRole::Overlay, 10});
    d.bindings.append({kSectionObj, {}, ViewBindingRole::Secondary, 5});
    d.bindings.append({kModelWell, {}, ViewBindingRole::Overlay, 10});
    list.append(std::move(d));
  }

  // 2. 3D Seismic
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismic3D);
    d.displayName = trName("三维地震视口");
    d.iconName = QStringLiteral("mIconRasterLayer.svg");
    d.maxActiveInstances = 2;
    d.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsOverlayDrop |
                     ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                     ViewCapability::SupportsStratigraphicContext;
    d.bindings = {
        {kSeismicVol, {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("seismic"), ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("horizon"), ViewBindingRole::Overlay, 10},
        {kAsset, QStringLiteral("fault_set"), ViewBindingRole::Overlay, 10},
        {kAsset, QStringLiteral("fault"), ViewBindingRole::Overlay, 10},
        {kModelWell, {}, ViewBindingRole::Overlay, 10},
        {kSectionObj, {}, ViewBindingRole::Overlay, 10},
    };
    list.append(std::move(d));
  }

  // 3. Seismic Section
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    d.displayName = trName("地震剖面视图");
    d.iconName = QStringLiteral("mActionElevationProfile.svg");
    d.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                     ViewCapability::SupportsOverlayDrop | ViewCapability::SupportsCursorSync |
                     ViewCapability::SupportsDepthTimeSync | ViewCapability::SupportsUndoRedo |
                     ViewCapability::SupportsExport | ViewCapability::SupportsStratigraphicContext;
    d.bindings = {
        {kSectionObj, {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("seismic"), ViewBindingRole::Secondary, 10},
        {kAsset, QStringLiteral("horizon"), ViewBindingRole::Overlay, 10},
        {kAsset, QStringLiteral("fault_set"), ViewBindingRole::Overlay, 10},
        {kAsset, QStringLiteral("fault"), ViewBindingRole::Overlay, 10},
        {kAsset, QStringLiteral("well_stratification"), ViewBindingRole::Overlay, 10},
        {kModelWell, {}, ViewBindingRole::Overlay, 10},
    };
    list.append(std::move(d));
  }

  // 4. Well Composite
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kWellComposite);
    d.displayName = trName("单井柱状图");
    d.iconName = QStringLiteral("mIconPointLayer.svg");
    d.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                     ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                     ViewCapability::SupportsSelectionSync | ViewCapability::SupportsUndoRedo |
                     ViewCapability::SupportsStratigraphicContext;
    d.bindings = {
        {kModelWell, {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("well_log"), ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("well_stratification"), ViewBindingRole::Secondary, 8},
        {kAsset, QStringLiteral("time_depth"), ViewBindingRole::Secondary, 8},
    };
    list.append(std::move(d));
  }

  // 5. Well Section
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kWellSection);
    d.displayName = trName("连井剖面");
    d.iconName = QStringLiteral("mActionJoinLines.svg");
    d.capabilities = ViewCapability::Editable | ViewCapability::SupportsOverlayDrop |
                     ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                     ViewCapability::SupportsUndoRedo | ViewCapability::SupportsStratigraphicContext;
    d.bindings = {
        {kWellSection, {}, ViewBindingRole::Primary, 20},
        {kModelWell, {}, ViewBindingRole::Overlay, 10},
        {kAsset, QStringLiteral("seismic"), ViewBindingRole::Overlay, 10},
    };
    list.append(std::move(d));
  }

  // 6. Stratigraphy Correlation
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kStratigraphyCorr);
    d.displayName = trName("地层对比");
    d.iconName = QStringLiteral("mActionSplitParts.svg");
    d.capabilities = ViewCapability::Editable | ViewCapability::SupportsUndoRedo |
                     ViewCapability::SupportsExport | ViewCapability::SupportsStratigraphicContext;
    d.bindings = {{kStratProj, {}, ViewBindingRole::Primary, 20}};
    list.append(std::move(d));
  }

  // 7. Tabular / Attribute Table
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kTable);
    d.displayName = trName("数据与属性表");
    d.iconName = QStringLiteral("mActionOpenTable.svg");
    d.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsSelectionSync |
                     ViewCapability::SupportsExport;
    d.bindings = {
        {kTable, {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("well_head"), ViewBindingRole::Primary, 15},
        {kAsset, QStringLiteral("well_stratification"), ViewBindingRole::Primary, 15},
        {kAsset, QStringLiteral("time_depth"), ViewBindingRole::Primary, 15},
        {kAsset, QStringLiteral("well_log"), ViewBindingRole::Secondary, 5},
        {kAsset, QStringLiteral("facies_polygons"), ViewBindingRole::Secondary, 5},
        {kAsset, QStringLiteral("geojson"), ViewBindingRole::Secondary, 5},
        {kAsset, QStringLiteral("outsource_workbook"), ViewBindingRole::Secondary, 5},
    };
    list.append(std::move(d));
  }

  // 8. Office / Document
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kOffice);
    d.displayName = trName("Office 与文档视图");
    d.iconName = QStringLiteral("mActionFileNew.svg");
    d.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                     ViewCapability::SupportsExport;
    d.bindings = {
        {kDoc, {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("document"), ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("outsource_workbook"), ViewBindingRole::Primary, 20},
    };
    list.append(std::move(d));
  }

  // 9. Image Reference / Georeference
  {
    ViewTypeDescriptor d;
    d.viewTypeId = QString::fromLatin1(ViewTypeIds::kImageGeoref);
    d.displayName = trName("图像参考视图");
    d.iconName = QStringLiteral("mActionAddRasterLayer.svg");
    d.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsExport;
    d.bindings = {{kAsset, QStringLiteral("image_reference"), ViewBindingRole::Primary, 20}};
    list.append(std::move(d));
  }

  return list;
}

} // namespace

void registerBuiltinViewFactories(ViewRegistry *registry, BuiltinViewCallbacks callbacks) {
  if (!registry) {
    return;
  }
  for (ViewTypeDescriptor &desc : buildBuiltinDescriptors()) {
    addIfMissing(registry, std::move(desc), callbacks);
  }
}
