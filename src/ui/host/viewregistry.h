// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "domain/workspace/dataitemref.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/host/ipaleoview.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

#include <memory>
#include <optional>

class QWidget;

namespace paleo::workspace {

// Shell-owned registry mapping data item bindings and viewTypeIds to IPaleoViewFactory instances.
class PALEO_UI_KIT_EXPORT ViewRegistry : public QObject {
  Q_OBJECT
public:
  explicit ViewRegistry(QObject *parent = nullptr);
  ~ViewRegistry() override = default;

  paleo::VoidResult registerFactory(std::shared_ptr<IPaleoViewFactory> factory);
  bool unregisterFactory(const QString &viewTypeId);
  void clear();

  bool contains(const QString &viewTypeId) const;
  int count() const;
  std::shared_ptr<IPaleoViewFactory> factory(const QString &viewTypeId) const;

  QList<ViewTypeDescriptor> allDescriptors() const;
  QList<ViewTypeDescriptor> matchingDescriptors(
      const DataItemRef &item,
      const QString &assetType = {},
      std::optional<ViewBindingRole> roleFilter = std::nullopt) const;
  std::optional<ViewTypeDescriptor> primaryDescriptorFor(
      const DataItemRef &item,
      const QString &assetType = {}) const;
  QList<ViewTypeDescriptor> overlayDescriptorsFor(
      const DataItemRef &item,
      const QString &assetType = {}) const;

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent = nullptr) const;

signals:
  void factoryRegistered(const QString &viewTypeId);
  void factoryUnregistered(const QString &viewTypeId);

private:
  QHash<QString, std::shared_ptr<IPaleoViewFactory>> m_factories;
};

} // namespace paleo::workspace
