// 层：QGIS 封装
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"

#include <QObject>
#include <QString>
#include <QVector>

class QgisCanvasController;
class QgisEditingService;

namespace SourceSink
{

// 源汇系统活编辑缓冲会话：直接绑定已加载的 sources / sinks 矢量图层，
// 所有增删改与方位旋转均写入原生编辑缓冲（1 操作 = 1 原生撤销步），零图层销毁重载。
// 源汇图层改为首次写入时才进入编辑（经 QgisEditingService 登记，工具条可无缝接管）。
// 对外头文件不暴露任何 Qgs* / Qgis:: / QtWidgets 符号。
class PALEO_DATA_GIS_GUI_EXPORT SourceSinkNativeSession : public QObject
{
  Q_OBJECT
public:
  explicit SourceSinkNativeSession(QObject *parent = nullptr);
  ~SourceSinkNativeSession() override;

  void setEditingService(QgisEditingService *editingSvc);
  QgisEditingService *editingService() const;

  bool attach(const QString &unitId,
              const QString &sourcesLayerId,
              const QString &sinksLayerId,
              QgisCanvasController *canvasCtl = nullptr,
              bool readOnly = false);
  paleo::VoidResult detach(bool flushBeforeDetach = false);

  bool isAttached() const;
  QString unitId() const;
  QString sourcesLayerId() const;
  QString sinksLayerId() const;

  paleo::VoidResult setReadOnly(bool readOnly);
  bool isReadOnly() const;

  paleo::VoidResult addSourceFeature(const SourceFeature &source);
  paleo::VoidResult updateSourceAzimuth(const QString &sourceId, double azimuthDeg);
  paleo::VoidResult updateSourceAttributes(const SourceFeature &source);
  paleo::VoidResult updateSourceProvenance(const QString &sourceId, const SourceOriginProvenance &origin);
  paleo::VoidResult updateSourceGeometryAndProvenance(const SourceFeature &source);
  paleo::VoidResult addSinkFeature(const SinkFeature &sink);
  paleo::VoidResult updateSinkProvenance(const QString &sinkId, const SinkOriginProvenance &origin);
  paleo::VoidResult removeFeature(const QString &featureId);

  bool hasProvenanceFields() const;
  bool hasSinkProvenanceFields() const;
  bool readLiveFeatures(QVector<SourceFeature> *sourcesOut,
                        QVector<SinkFeature> *sinksOut) const;
  paleo::VoidResult flushToGpkg(bool keepEditable = false);

  bool canUndoSources() const;
  bool canUndoSinks() const;
  bool undoSources();
  bool undoSinks();

  bool setActiveLayerForCapture(bool sinksLayer);

signals:
  void liveFeaturesChanged();

private:
  void notifyLiveFeaturesChanged();
  struct Impl;
  Impl *m_impl = nullptr;
};

} // namespace SourceSink
