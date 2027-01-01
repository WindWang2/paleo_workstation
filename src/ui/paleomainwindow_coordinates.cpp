// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "commandactionbinder.h"

#include "paleoicons.h"
#include "paleotheme_tokens.h"
#include "pages/pageshared.h"
#include "qgis/coordinateeditor.h"
#include "qgis/coordinateformat.h"
#include "qgis/coordinatemaptool.h"
#include "qgis/coordinatetoolsdialog.h"
#include "qgis/crsselector.h"
#include "qgis/qgiscanvascontroller.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointF>
#include <QStatusBar>
#include <QToolButton>
#include "actionguard.h"
#include "paleonotify.h"

void PaleoMainWindow::buildCoordinateTools(QLabel *coordLabel)
{
  auto *button = new QToolButton(this);
  button->setObjectName(QStringLiteral("statusCoordinateToolsButton"));
  auto *menu = new QMenu(button);
  QIcon coordIcon = PaleoIcons::shellIcon(QStringLiteral("navigation/crosshair"), 14);
  if (coordIcon.isNull())
    coordIcon = PaleoIcons::qgisTheme(QStringLiteral("mActionMapSettings.svg"));
  auto *toolsAction = menu->addAction(coordIcon, tr("坐标定位与转换…"));
  toolsAction->setObjectName(QStringLiteral("statusCoordinateToolsAction"));
  // U1：本动作即实现；文件菜单「QGIS 坐标工具…」经命令 project.coordinateTools 调它。
  commandBinder()->bindNative(toolsAction, QStringLiteral("project.coordinateTools"));
  auto *copyMapAction = menu->addAction(
      PaleoIcons::qgisTheme(QStringLiteral("mActionEditCopy.svg")), tr("复制地图坐标"));
  copyMapAction->setObjectName(QStringLiteral("statusCopyMapCoordinates"));
  auto *copyWgsAction = menu->addAction(
      PaleoIcons::qgisTheme(QStringLiteral("mActionEditCopy.svg")), tr("复制 WGS84 坐标"));
  copyWgsAction->setObjectName(QStringLiteral("statusCopyWgs84Coordinates"));
  button->setDefaultAction(toolsAction);
  button->setMenu(menu);
  button->setPopupMode(QToolButton::MenuButtonPopup);
  button->setText(tr("坐标"));
  button->setIcon(coordIcon);
  button->setIconSize(QSize(14, 14));
  button->setFixedHeight(20);
  button->setAutoRaise(true);
  button->setCursor(Qt::PointingHandCursor);
  button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  button->setToolTip(tr("QGIS 坐标定位、格式转换、基准操作与坐标复制"));
  statusBar()->addPermanentWidget(button);
  coordLabel->setToolTip(tr("地图坐标由 QGIS 格式化；使用右侧“坐标”菜单定位、转换或复制。"));

  const auto copy = [this, coordLabel](bool geographic) {
    if (!paleo::ui::ActionGuard::requireAll(
            this, {{[coordLabel, this] { return coordLabel->property("mapX").isValid() && m_impl->m_canvasCtl; },
                    tr("请先把鼠标移入地图，再复制坐标。")}}))
    {
      paleo::ui::PaleoNotify::statusHint(this, tr("请先把鼠标移入地图，再复制坐标。"), 5000);
      return;
    }
    QString error;
    const QString text = m_impl->m_canvasCtl->coordinateClipboardText(
        QPointF(coordLabel->property("mapX").toDouble(), coordLabel->property("mapY").toDouble()),
        geographic, &error);
    if (!error.isEmpty())
    {
      paleo::ui::PaleoNotify::statusHint(this, error, 8000);
      return;
    }
    QApplication::clipboard()->setText(text);
    paleo::ui::PaleoNotify::statusHint(this, geographic ? tr("已复制 WGS84 经纬度。")
                                       : tr("已复制当前地图坐标系坐标。"), 5000);
  };
  connect(copyMapAction, &QAction::triggered, this, [copy] { copy(false); });
  connect(copyWgsAction, &QAction::triggered, this, [copy] { copy(true); });
  connect(toolsAction, &QAction::triggered, this, [this, coordLabel] {
    if (!m_impl->m_canvasCtl) return;
    auto *canvas = m_impl->m_canvasCtl->canvas();
    auto *dialog = new PaleoCoordinateToolsDialog(canvas, this);
    dialog->dialog()->setAttribute(Qt::WA_DeleteOnClose);
    // WA_DeleteOnClose 只删内层 QDialog——QObject 包装是主窗子对象会长期
    // 存活并带着悬垂的 m_editor/m_dialog；随内层销毁一起回收（预览宿主同款）。
    connect(dialog->dialog(), &QObject::destroyed, dialog, &QObject::deleteLater);
    paleo::pagesinternal::markPrimaryButton(dialog->convertButton());
    dialog->editor()->xEdit()->setFont(PaleoTheme::monoFont());
    dialog->editor()->yEdit()->setFont(PaleoTheme::monoFont());
    if (auto *result = dialog->dialog()->findChild<QLineEdit *>(QStringLiteral("coordinateResult")))
      result->setFont(PaleoTheme::monoFont());
    if (coordLabel->property("mapX").isValid())
      dialog->setSourcePoint(paleo::coordinates::point(coordLabel->property("mapX").toDouble(),
                                                        coordLabel->property("mapY").toDouble()));
    connect(dialog, &PaleoCoordinateToolsDialog::mapCenterChanged, this, [this] {
      paleo::ui::PaleoNotify::statusHint(this, tr("已按工程转换上下文定位到结果点。"), 5000);
    });
    connect(dialog->editor(), &PaleoCoordinateEditor::mapPickRequested, this,
            [this, canvas, dialog](PaleoCoordinateEditor *editor) {
              // 顶替旧工具前由其自身补发 cancelled（#989：信号所有权在
              // 工具，cancelIfActive 内部判活——外部不再伪发）：另一个入口
              //（布井辅助地图布点）共用 m_sitingPickTool，只 deleteLater
              // 不发取消会把本对话框的 restore 回调孤儿化——对话框永久隐藏
              // 且无提示。已完成的 native 已自清，cancelIfActive 判活为假
              // 不再补发（再发会把早已关闭的对话框重新拉起）。
              if (m_impl->m_sitingPickTool) {
                m_impl->m_sitingPickTool->cancelIfActive();
                m_impl->m_sitingPickTool->deleteLater();
              }
              auto *tool = new PaleoCoordinateMapTool(canvas);
              m_impl->m_sitingPickTool = tool;
              const auto restore = [guard = QPointer<PaleoCoordinateToolsDialog>(dialog)] {
                // dialog() 判空：内层已毁、包装待删的窗口内保持结构安全
                //（R2-D3 硬化——把正确性从时序论证变成显式守卫）。
                if (guard && guard->dialog())
                  guard->dialog()->open();
              };
              connect(tool, &PaleoCoordinateMapTool::pointPicked, dialog,
                      [editor, restore](const auto &point) {
                        editor->showMapPoint(point);
                        restore();
                      });
              connect(tool, &PaleoCoordinateMapTool::cancelled, dialog, [restore] { restore(); });
              m_impl->m_canvasCtl->setMapTool(tool->nativeTool());
              dialog->dialog()->hide();
              paleo::ui::PaleoNotify::statusHint(this, tr("在地图上单击回填坐标；Esc 或右键取消。"), 8000);
            });
    dialog->dialog()->open();
  });
}
