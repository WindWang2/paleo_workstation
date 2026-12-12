// 层：视图
#include "vdbconfirm.h"

#include "../notifications/paleonotify.h"

namespace paleo::vdb {

VdbConfirm vdbModalConfirm(QWidget *parent) {
  return [parent](const QString &title, const QString &text) {
    return PaleoNotify::ask(parent, title, text, PaleoNotify::AskButtons::OkCancel,
                            PaleoNotify::AskDefault::Reject, PaleoNotify::AskIcon::Warning);
  };
}

} // namespace paleo::vdb
