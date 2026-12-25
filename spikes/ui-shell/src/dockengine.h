// P0 验证用：两个停靠库和一个 QTabWidget 对照组共用的最小接口。
// 全部调用在界面线程同步执行；探针只经这里驱动布局，不碰任何停靠库类型。
#pragma once

#include <QByteArray>
#include <QIcon>
#include <QRect>
#include <QString>
#include <Qt>

#include <functional>
#include <memory>

class QWidget;

class IDockEngine {
public:
  enum class Side { Left, Right, Bottom };

  virtual ~IDockEngine() = default;

  virtual QString name() const = 0;    // 例 "ads 5.1.1"
  virtual QWidget *root() const = 0;   // 嵌在活动栏右侧、情境工具行下方

  // 视图进中央标签组；面板停在一侧。两者都用 id 寻址，id 同时是布局存档的键。
  virtual void addView(const QString &id, const QString &title, const QIcon &icon, QWidget *content) = 0;
  virtual void addPanel(const QString &id, const QString &title, QWidget *content, Side side, int extent) = 0;

  virtual void activate(const QString &id) = 0;
  virtual bool isCurrent(const QString &id) const = 0;  // 是所在标签组的前置页
  virtual bool isFloating(const QString &id) const = 0;

  virtual void floatView(const QString &id, const QRect &globalGeometry) = 0;
  virtual void splitView(const QString &id, const QString &referenceId, Qt::Edge edge) = 0;
  virtual void dockToCenter(const QString &id) = 0;     // 从浮动或分屏回到主标签组，并成为前置页

  virtual void setPanelVisible(const QString &id, bool visible) = 0;
  virtual bool isPanelVisible(const QString &id) const = 0;

  virtual QByteArray saveLayout() const = 0;
  virtual bool restoreLayout(const QByteArray &state) = 0;

  // 前置视图变化（含用户点击标签）。
  std::function<void(const QString &id)> onCurrentViewChanged;
};

// name: "ads" | "kddw" | "tabs"（对照组：QMainWindow + QTabWidget + QDockWidget）。
std::unique_ptr<IDockEngine> createDockEngine(const QString &name, QWidget *parent);
