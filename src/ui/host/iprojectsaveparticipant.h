// 层：视图
#pragma once

#include <QString>

namespace paleo::host {

// Optional UI-bridge contract registered by runtime feature plugins that hold
// project-scoped unsaved state or background computations blocking project close/save.
class IProjectSaveParticipant {
public:
  virtual ~IProjectSaveParticipant() = default;

  virtual bool isBusy() const = 0;
  virtual QString busyWarningTitle() const = 0;
  virtual QString busyWarningText() const = 0;
  virtual bool hasUnsavedChanges() const = 0;
  virtual bool savePendingChanges(QString *error) = 0;
};

} // namespace paleo::host
