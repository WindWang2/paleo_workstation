// 层：视图
#pragma once
#include <QString>
#include <QUrl>
#include "../../domain/vdbtypes.h"
namespace paleo::vdb {
QString vdbErrorText(const VdbError &error);
QString vdbStageText(VdbTransferStage stage);
QString vdbEnvironmentName(const QUrl &baseUrl);
}
