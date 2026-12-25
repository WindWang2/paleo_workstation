// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QObject>

#include <memory>

class QAbstractButton;
class QWidget;

namespace paleo::chrome {

// Pimpl wrapper around QWindowKit (Windows-only per D3).
// All QWindowKit headers and symbols stay strictly inside windowframebridge.cpp.
class PALEO_UI_KIT_EXPORT WindowFrameBridge final : public QObject {
  Q_OBJECT
public:
  explicit WindowFrameBridge(QWidget *hostWindow, QObject *parent = nullptr);
  ~WindowFrameBridge() override;

  bool attachTitleBar(QWidget *titleBar,
                      QAbstractButton *minBtn,
                      QAbstractButton *maxBtn,
                      QAbstractButton *closeBtn);
  void setHitTestVisible(QWidget *widget, bool visible);
  void refreshInteractiveWidgets();
  void setDarkMode(bool dark);
  bool isCustomFrameActive() const;

  static bool isPlatformSupported();

private:
  struct Impl;
  std::unique_ptr<Impl> d;
};

} // namespace paleo::chrome
