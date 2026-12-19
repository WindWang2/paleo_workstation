// 层：视图
#pragma once

#include <QString>

namespace paleo::host {

// View-layer bridge implemented by data-preview plugins to expose data-page actions
// (such as locating an imported asset) without cross-plugin header dependencies.
class IDataPageHost {
public:
  virtual ~IDataPageHost() = default;
  virtual void selectAsset(const QString &assetId) = 0;
};

} // namespace paleo::host
