// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QByteArray>
#include <QIcon>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <memory>

namespace paleo::docking {

class ShellWidgetRegistry;

enum class DockSide {
  Center,
  Left,
  Right,
  Top,
  Bottom
};

struct DockViewState {
  bool exists = false;
  bool open = false;
  bool visible = false;
  bool floating = false;
  bool currentInArea = false;
};

// Public Paleo wrapper around the pinned docking backend (ADS v5.1.1).
// All backend types and headers stay strictly inside src/ui/docking/*.cpp.
class PALEO_UI_KIT_EXPORT DockHost final : public QWidget {
  Q_OBJECT
public:
  static constexpr int kLayoutFormatVersion = 1;

  explicit DockHost(QWidget *parent = nullptr);
  ~DockHost() override;

  void applyTheme();
  void setWidgetRegistry(ShellWidgetRegistry *registry);
  ShellWidgetRegistry *widgetRegistry() const;

  void setSingleWidgetTitleBarHidden(bool hidden);
  bool isSingleWidgetTitleBarHidden() const;

  void setCloseVeto(std::function<bool(const QString &id)> mayClose);

  bool addView(const QString &id,
               const QString &title,
               QWidget *content,
               const QIcon &icon = {},
               bool closable = true,
               bool owned = false,
               bool floatable = true,
               bool movable = true);

  bool splitView(const QString &id, const QString &referenceId, DockSide side);
  bool splitNewView(const QString &id,
                    const QString &title,
                    QWidget *content,
                    const QString &referenceId,
                    DockSide side,
                    const QIcon &icon = {},
                    bool closable = true,
                    bool owned = false);
  bool setSplitRatio(const QString &firstId, const QString &secondId, double ratio);

  bool activateView(const QString &id);
  bool floatView(const QString &id, const QRect &globalGeometry = {});
  bool dockViewToCenter(const QString &id);
  bool removeView(const QString &id, QWidget **outContent = nullptr);
  void clearViewsWithoutDeleting();
  bool setViewTitle(const QString &id, const QString &title, const QString &toolTip = {});

  bool addPanel(const QString &id,
                const QString &title,
                QWidget *content,
                DockSide side,
                int initialExtent = 0);
  bool setPanelVisible(const QString &id, bool visible);
  bool isPanelVisible(const QString &id) const;

  bool hasView(const QString &id) const;
  QStringList viewIds() const;
  QString focusedViewId() const;
  QWidget *viewContent(const QString &id) const;
  DockViewState viewState(const QString &id) const;
  QString viewIdForWidget(const QWidget *widget) const;
  bool ownsWidget(const QWidget *widget) const;

  QByteArray saveLayout() const;
  bool restoreLayout(const QByteArray &state);
  void resetLayoutToTabs();

signals:
  void focusedViewChanged(const QString &id);
  void viewCloseRequested(const QString &id);
  void viewClosed(const QString &id);
  void viewVisibilityChanged(const QString &id, bool visible);
  void viewFloatingChanged(const QString &id, bool floating);

protected:
  void changeEvent(QEvent *event) override;

private:
  void notifyViewCloseRequested(const QString &id);
  void notifyViewClosed(const QString &id);
  void notifyViewVisibilityChanged(const QString &id, bool visible);
  void notifyViewFloatingChanged(const QString &id, bool floating);

  struct Impl;
  std::unique_ptr<Impl> d;
};

} // namespace paleo::docking
