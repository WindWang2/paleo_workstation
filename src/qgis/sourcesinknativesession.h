// 层：QGIS 封装
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"
#include "sourcesinkbridge.h"

#include <QObject>
#include <QString>
#include <functional>
#include <QVector>

class QgisCanvasController;
class QgisEditingService;

namespace SourceSink
{

// 源汇系统活编辑缓冲会话：直接绑定已加载的 sources / sinks 矢量图层，
// 所有增删改与方位旋转均写入原生编辑缓冲（1 操作 = 1 原生撤销步），零图层销毁重载。
// 源汇图层改为首次写入时才进入编辑（经 QgisEditingService 登记，工具条可无缝接管）。
// 对外头文件不暴露任何 Qgs* / Qgis:: / QtWidgets 符号。
class PALEO_DATA_GIS_GUI_EXPORT SourceSinkNativeSession : public SourceSinkSessionBridge
{
  Q_OBJECT
public:
  explicit SourceSinkNativeSession(QObject *parent = nullptr);
  ~SourceSinkNativeSession() override;

  void setEditingService(QgisEditingService *editingSvc) override;
  QgisEditingService *editingService() const override;
  void setManagedEditStarter(std::function<bool(const QString &layerId)> starter) override;

  bool attach(const QString &unitId,
              const QString &sourcesLayerId,
              const QString &sinksLayerId,
              QgisCanvasController *canvasCtl = nullptr,
              bool readOnly = false);
  bool attachObject(const QString &unitId,
                    const QString &sourcesLayerId,
                    const QString &sinksLayerId,
                    QObject *canvasCtl = nullptr,
                    bool readOnly = false) override;
  paleo::VoidResult detach(bool flushBeforeDetach = false) override;

  bool isAttached() const override;
  QString unitId() const override;
  QString sourcesLayerId() const override;
  QString sinksLayerId() const override;

  paleo::VoidResult setReadOnly(bool readOnly) override;
  bool isReadOnly() const override;

  paleo::VoidResult addSourceFeature(const SourceFeature &source) override;
  paleo::VoidResult updateSourceAzimuth(const QString &sourceId, double azimuthDeg) override;
  paleo::VoidResult updateSourceAttributes(const SourceFeature &source) override;
  paleo::VoidResult updateSourceProvenance(const QString &sourceId, const SourceOriginProvenance &origin) override;
  paleo::VoidResult updateSourceGeometryAndProvenance(const SourceFeature &source) override;
  paleo::VoidResult addSinkFeature(const SinkFeature &sink) override;
  paleo::VoidResult updateSinkProvenance(const QString &sinkId, const SinkOriginProvenance &origin) override;
  paleo::VoidResult removeFeature(const QString &featureId) override;

  bool hasProvenanceFields() const override;
  bool hasSinkProvenanceFields() const override;
  bool readLiveFeatures(QVector<SourceFeature> *sourcesOut,
                        QVector<SinkFeature> *sinksOut) const override;
  paleo::VoidResult flushToGpkg(bool keepEditable = false) override;

  bool canUndoSources() const override;
  bool canUndoSinks() const override;
  bool undoSources() override;
  bool undoSinks() override;

  bool setActiveLayerForCapture(bool sinksLayer) override;

private:
  void notifyLiveFeaturesChanged();
  void notifyLiveFeaturesRolledBack();
  struct Impl;
  Impl *m_impl = nullptr;
};

} // namespace SourceSink
