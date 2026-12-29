// 层：QGIS 封装
// qgiscanvasnavigation — 视图层上下文工具条所需的画布导航薄封装（PR-0.3）：
// 漫游/放大/缩小/识别工具的创建与激活、当前矢量图层 id 判定。视图层只拿 QAction，
// 不直接 include qgsmapcanvas.h / qgsvectorlayer.h，也不出现 Qgs 前缀符号。
#pragma once

#include "domain/paleoexport.h"

#include <QString>

class QAction;
class QgisCanvasController;
class IdentifyPresenter;

namespace paleo::qgis::canvasnav
{

enum class Tool
{
  Pan,
  ZoomIn,
  ZoomOut,
  Identify,
};

// 在 controller 的画布上创建导航工具（随画布存活），并 tool->setAction(action)
// 让工具与动作的勾选态互相同步；工具指针以 QObject 属性挂在 action 上，
// 供 activateAttachedTool 取回。Identify 需要 presenter，其余忽略该参数。
PALEO_DATA_GIS_GUI_EXPORT void attachTool(QgisCanvasController *controller, QAction *action, Tool tool,
                                      IdentifyPresenter *presenter = nullptr);

// 激活先前 attachTool 挂到 action 上的工具，并把焦点交给画布（与原 UI 行为一致）。
PALEO_DATA_GIS_GUI_EXPORT void activateAttachedTool(QgisCanvasController *controller, QAction *action);

// 画布当前图层是矢量图层时，写出其 paleoLayerId 自定义属性（为空则取图层 id）并返回 true；
// 否则返回 false 且不改 *layerId。会触发画布惰性创建，与原 UI 直连行为一致。
PALEO_DATA_GIS_GUI_EXPORT bool currentVectorLayerId(QgisCanvasController *controller, QString *layerId);

} // namespace paleo::qgis::canvasnav
