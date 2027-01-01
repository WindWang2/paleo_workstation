// 层：视图
#pragma once

#include "domain/result.h"
#include "domain/workspace/dataitemref.h"
#include "domain/workspace/viewlinkageevent.h"
#include "services/workspace/viewdescriptor.h"

#include <QList>
#include <QString>
#include <QVariantMap>

class QAbstractItemModel;
class QWidget;

namespace paleo::workspace {

enum class ViewEditState {
  ReadOnly,
  Inspect,
  Editing,
  Saving,
};

struct ViewStatusReadout {
  QString cursorText;
  QString primaryMetrics;
  QString modeBadge;
  QString undoTargetLabel;
};

// Per-view edit and undo contract bridged to the shell UndoRouter and dirty indicators.
class IViewEditSession {
public:
  virtual ~IViewEditSession() = default;

  virtual ViewEditState editState() const = 0;
  virtual bool isDirty() const = 0;
  virtual bool canUndo() const = 0;
  virtual bool canRedo() const = 0;
  virtual QString undoDescription() const = 0;
  virtual QString redoDescription() const = 0;
  virtual bool undo() = 0;
  virtual bool redo() = 0;
  virtual paleo::VoidResult save() = 0;
  virtual void discardChanges() = 0;
  virtual void setReadOnly(bool readOnly) = 0;
};

// Unified contract implemented by every single-view tab and composite-tab pane.
class IPaleoView {
public:
  virtual ~IPaleoView() = default;

  // Identity and data binding.
  virtual QString viewInstanceId() const = 0;
  virtual QString viewTypeId() const = 0;
  virtual QWidget *widget() const = 0;
  virtual DataItemRef primaryItem() const = 0;
  virtual QList<DataItemRef> boundItems() const = 0;
  virtual paleo::VoidResult bindPrimary(const DataItemRef &item) = 0;
  virtual paleo::VoidResult addOverlayItem(const DataItemRef &) {
    return paleo::VoidResult::error(
        QStringLiteral("view.overlay_unsupported"),
        QStringLiteral("Overlay items are not supported by this view"));
  }
  virtual bool removeOverlayItem(const DataItemRef &) { return false; }

  // Title, dirty state, and edit session.
  virtual QString title() const = 0;
  virtual QString statusBadge() const { return {}; }
  virtual bool isDirty() const {
    const IViewEditSession *session = editSession();
    return session && session->isDirty();
  }
  virtual bool mayClose() { return !isDirty(); }
  virtual IViewEditSession *editSession() const { return nullptr; }

  // Contextual UI contributions consumed by the shared Row 3 bar, left outline, right inspector, and status bar.
  virtual QWidget *createContextToolWidget(QWidget *) { return nullptr; }
  virtual QWidget *createInspectorWidget(QWidget *) { return nullptr; }
  virtual QAbstractItemModel *outlineModel() const { return nullptr; }
  virtual ViewStatusReadout statusReadout() const { return {}; }

  // Multi-view linkage channel integration.
  virtual LinkageChannel linkageChannel() const { return LinkageChannel::None; }
  virtual void setLinkageChannel(LinkageChannel) {}
  virtual void onLinkageEvent(const ViewLinkageEvent &) {}

  // Lifecycle and session persistence.
  virtual void onViewActivated() {}
  virtual void onViewDeactivated() {}
  virtual void prepareForReparent(bool toFloating) { Q_UNUSED(toFloating); }
  virtual void finishReparent(bool isFloating) { Q_UNUSED(isFloating); }
  virtual QVariantMap saveViewState() const { return {}; }
  virtual paleo::VoidResult restoreViewState(const QVariantMap &) {
    return paleo::VoidResult::ok({});
  }
};

// Factory interface registered into ViewRegistry by built-in modules and feature plugins.
class IPaleoViewFactory {
public:
  virtual ~IPaleoViewFactory() = default;

  virtual const ViewTypeDescriptor &descriptor() const = 0;
  virtual paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                                 QWidget *parent) = 0;
};

} // namespace paleo::workspace
