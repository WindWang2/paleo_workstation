// 层：视图
#pragma once
#include <QString>
#include <QVector>
#include <functional>
#include "../../workflow/vdbexchangeworkflow.h"
namespace paleo::vdb {
// 一轮下载结束后的通知（设计 §5.7）。level 为 0 时不弹：只有已取消的，行内已经写明。
// level：1 = 状态栏信息（PaleoNotify::information）；2 = 警告（PaleoNotify::warning）。
struct VdbResultNotice {
  int level = 0;
  QString title;
  QString text;
};
// nameOf 把资源号换成资源名（结果里只带资源号）；查不到或没给时用资源号。
VdbResultNotice vdbResultNotice(const QVector<VdbDownloadResult> &results,
                                const std::function<QString(const QString &resourceId)> &nameOf = {});
}
