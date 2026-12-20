// 层：视图
#pragma once

#include <functional>

#include "../../workflow/vdbexchangeworkflow.h"

class QObject;

namespace paleo::vdb {

class VdbDownloadPage;
class VdbExchangeDialog;
class VdbExchangeWorkflow;
class VdbTransferRecordsPage;
class VdbUploadPage;

// 宿主要做的事，经回调交出去（主窗接；测试里换成假宿主）。都可以为空。
struct VdbPanelHost {
  std::function<void(const QVector<VdbDownloadResult> &results)> finished; // 一轮下载的结果通知
  std::function<void(const QString &assetId)> locate;                      // 结果行的“定位” → 数据列表
  std::function<void(const VdbLastSelection &last)> remember;              // 记住这轮筛选（设计 §4.6）；为空时经编排写应用设置
  std::function<void(const QVector<VdbUploadResult> &results)> uploaded; // 一趟上传的结果通知（记录页上重试、核对的也算）
};

// 独立三对话框组合（下载 / 上传 / 传输记录），共享同一份目录、连接与传输状态。
struct VdbExchangeDialogs {
  VdbExchangeDialog *downloadDialog = nullptr;
  VdbExchangeDialog *uploadDialog = nullptr;
  VdbExchangeDialog *recordsDialog = nullptr;
  VdbDownloadPage *downloadPage = nullptr;
  VdbUploadPage *uploadPage = nullptr;
  VdbTransferRecordsPage *recordsPage = nullptr;
};

// 分体对话框组（独立下载对话框 + 独立上传对话框 + 独立传输记录对话框）⇄ 编排的接线。
// 接线对象挂在 owner 下（为空时挂在第一个非空对话框下）。
void connectVdbDialogs(const VdbExchangeDialogs &dialogs, VdbExchangeWorkflow *workflow,
                       const VdbPanelHost &host = {}, QObject *owner = nullptr);

} // namespace paleo::vdb
