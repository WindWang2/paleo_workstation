// 层：视图
#pragma once
#include <QString>
#include <QUrl>
#include "../../domain/vdbtypes.h"
namespace paleo::vdb {
QString vdbErrorText(const VdbError &error);
QString vdbStageText(VdbTransferStage stage);
QString vdbEnvironmentName(const QUrl &baseUrl);
// 上传页上五类数据集的名字（井头、分层、井斜、时深、测井）。左栏优先用平台目录里的名称，这里是目录里
// 没有时的叫法；确认框里的“数据集分布”和清单说明都用它。不认识的编号原样返回。
QString vdbUploadDatasetName(const QString &typeCode);
}
