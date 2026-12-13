// 层：功能
#pragma once
#include "../domain/exportrequest.h"
#include <functional>
class DataCatalog;
class QObject;
class PaleoTask;
class PaleoTaskService;
// 源 catalog 只读：启动时创建 staging 快照，导出 worker 不回写目录。
// 视图/只读编排可经 CatalogQuery 隐式退化来的 const 指针调用（#977）。
PaleoTask *startDataExport(const DataCatalog *catalog, PaleoTaskService *tasks,
    const paleo::exporting::DataRequest &request, QObject *receiver,
    std::function<void(const paleo::exporting::Result &)> done, QString *error = nullptr);
