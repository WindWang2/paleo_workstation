// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include <QObject>
#include <QPointer>
#include <qgspointxy.h>

class QgsMapCanvas;
class QgsMapTool;
class PaleoNativeCoordinateMapTool;

class PALEO_DATA_GIS_GUI_EXPORT PaleoCoordinateMapTool : public QObject
{
  Q_OBJECT
public:
  explicit PaleoCoordinateMapTool(QgsMapCanvas *canvas);

  QgsMapTool *nativeTool() const;
  operator QgsMapTool *() const { return nativeTool(); }
  static PaleoCoordinateMapTool *fromMapTool(QgsMapTool *tool);
  // 工具是否仍是画布当前 mapTool（未完成拾取、未被别的工具顶掉）——
  // 顶替方据此决定是否补发 cancelled；已完成的工具 native 已自清必为假。
  bool isActiveOnCanvas() const;

  // #989：程序化顶替的取消补偿收归工具自身——仅当工具仍挂在画布上时
  // 由所有者发出 cancelled（外部不再伪发）；调用方随后自行 deleteLater。
  // 不 unset 画布工具、不终结 native——顶替语义与历史行为逐字一致。
  void cancelIfActive();

signals:
  void pointPicked(const QgsPointXY &point);
  void cancelled();

private:
  QPointer<PaleoNativeCoordinateMapTool> m_native;
};
