// P0 停靠库对比探针。只记录原始观测，不下结论；汇总在 summarize.py。
#pragma once

#include <QString>
#include <QVector>

class IDockEngine;
class QWidget;
class QWebEngineView;
class QgsMapCanvas;
namespace seismic { class Seismic3DViewportWidget; }

struct ProbeContext {
  struct View {
    QString id;                 // IDockEngine 的 id
    QWidget *content = nullptr; // addView 传入的同一个控件，objectName 非空且唯一
  };

  QWidget *window = nullptr;
  IDockEngine *engine = nullptr;
  View map, seismic3d, web, well;
  QString leftPanelId;
  QgsMapCanvas *canvas = nullptr;
  seismic::Seismic3DViewportWidget *viewport = nullptr;
  QWebEngineView *webView = nullptr;
  QWidget *titleDragArea = nullptr;   // 标题栏里的空白拖动区
  QWidget *maximizeButton = nullptr;
  bool customFrame = false;           // 是否启用了 QWindowKit
};

// 前置条件：窗口已显示、四个视图都在主标签组、三维体已就绪、网页已加载完成。
// 返回 0 表示走完全程并写出 JSON；中途失败返回非 0，JSON 里带 aborted 原因。
int runProbe(const ProbeContext &ctx, const QString &jsonPath);
