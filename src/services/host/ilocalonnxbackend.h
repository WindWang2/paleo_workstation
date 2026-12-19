// 层：数据
#pragma once

#include <QString>
#include <QStringList>

class QObject;

namespace paleo::host {

// Pure runtime backend interface registered by paleo_plugin_onnx (when vendored ORT
// is enabled) so consumers query runtime availability instead of #if PALEO_HAVE_ORT.
class ILocalOnnxBackend {
public:
  virtual ~ILocalOnnxBackend() = default;

  virtual bool isRuntimeAvailable() const = 0;
  virtual QString runtimeVersion() const = 0;
  virtual QString runtimeRootDir() const = 0;
  virtual QStringList availableModels() const = 0;
  virtual void setModelRoot(const QString &dir) = 0;
  virtual QObject *onnxServiceObject() = 0;
};

} // namespace paleo::host
