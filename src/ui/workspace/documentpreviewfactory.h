// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "services/workspace/viewdescriptor.h"
#include "ui/host/ipaleoview.h"

#include <QString>

#include <memory>

class OfficePreviewWidget;
class PaleoTaskService;
class QWidget;

namespace paleo::workspace {

class ViewRegistry;

// 文档预览渲染器请求：路径 / 期望 SHA / 任务服务 / 工程目录，语义与
// OfficePreviewWidget 构造参数一一对应（调用方原有的 RAW 锚定、只读工程
// 判定保持不变，本工厂只负责创建渲染器）。
struct OfficePreviewRendererRequest {
  QString absPath;
  QString expectedSha;
  PaleoTaskService *taskService = nullptr;
  QString projectDir;
};

// 文档预览的唯一渲染器工厂入口（PR-3.3）。
// ui/datapreview 的资料页签（DataPreviewTabs::buildContent）与 ui/workspace 的
// OfficeDocumentView（ViewRegistry 中 kOffice 视图工厂创建的 IPaleoView）都经
// 这里创建 OfficePreviewWidget，不再各自直接 new。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT bool documentPreviewSupportsOffice(const QString &path);
PALEO_DOMAIN_UI_WORKSPACE_EXPORT OfficePreviewWidget *createOfficePreviewRenderer(
    const OfficePreviewRendererRequest &request, QWidget *parent);

// 经 ViewRegistry 创建文档预览视图（IPaleoView）。viewTypeId 为空时按
// primaryItem 取注册表中的主描述符；只接受文档预览视图类型
// （kOffice / kTable / kImageGeoref），其余类型返回错误，避免把专业视口
// 误当文档预览创建。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT bool isDocumentPreviewViewType(const QString &viewTypeId);
PALEO_DOMAIN_UI_WORKSPACE_EXPORT paleo::Result<IPaleoView *> createDocumentPreviewView(
    const ViewRegistry &registry, const ViewOpenRequest &request, QWidget *parent = nullptr);

} // namespace paleo::workspace
