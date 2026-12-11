// 层：数据
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// domain/vdbtypes.h — VDB 数据交换在各层之间传递的纯数据。
// 引擎自己的结构（paleo_data/*）只在 services/vdbgateway.cpp 里出现一次，出来就是这里的样子。
namespace paleo::vdb {

// 连接设置。不含任何凭据：取票由本机代理完成，证书只记路径。
struct VdbConnectionSettings {
  QString software;            // 平台登记的软件代码
  QString softwareVersion;     // 平台登记的软件版本
  QString baseUrl;             // 平台入口，例如 http://127.0.0.1:19877/vdb
  QString trustAnchorFile;     // HTTPS 根证书（自签名）PEM
  QString intermediateCaFile;  // 现场下级 CA 的 PEM；为空表示只认根证书
  int helperPort = 9876;       // 本机取票代理端口
  bool developmentHttp = false;   // 明文 HTTP，只允许本机回环地址
  int inactivityTimeoutMs = 30000;
  qint64 maxDownloadBytes = 4LL * 1024 * 1024 * 1024; // 一期单个文件上限 4 GB
  bool entryEnabled = false;      // 是否显示面板入口；默认不显示（设计 §14 U7）
};

enum class VdbErrorKind {
  None,
  InvalidInput,
  Authentication,
  Permission,
  Configuration,
  Contract,
  Network,
  RemoteFailure,
  LocalFile,
  Limit,
  SubmissionUnknown, // 平台可能已经收到提交，但应答丢了：先核对，不要直接重发
  Cancelled
};

struct VdbError {
  VdbErrorKind kind = VdbErrorKind::None;
  QString message;   // 引擎或校验给出的英文原文，给排障用；给用户看的文案由界面层按 kind 取
  int httpStatus = 0;
  bool has() const { return kind != VdbErrorKind::None; }
};

struct VdbChoice { QString id, code, name; };  // 工区、软件包等“代码 + 名称”的选择项
struct VdbProject { QString id, name, creator; };
struct VdbCrs { QString code, description, wkt; }; // 平台坐标系：编码、说明、WKT 原文
struct VdbMetadataField {
  QString code, name, type;
  QString valueJson;  // 保持平台期望的 JSON 类型；空串表示没给值
  bool required = false;
};
struct VdbDataset {
  QString typeId, typeCode, typeName;
  QString bot;
  QVector<VdbMetadataField> metadata;
};
struct VdbResourceQuery {
  QString bot, projectId, packageId, resourceName;
  QStringList typeIds;
  int current = 1, size = 100;
};
struct VdbResource {
  QString resourceId, typeId, typeCode, dataType, resourceName, bo, bot, crs;
};
struct VdbDownloadLog { QString resourceId, logId; };
enum class VdbExchangeState { Wait, Process, Success, Fail };
struct VdbExchangeStatus {
  QString logId, resourceId, typeId, fileId, errorType, errorMessage;
  VdbExchangeState state = VdbExchangeState::Wait;
};
struct VdbDownloadReceipt {
  qint64 bytes = 0;
  QString sha256, contentDisposition;
};
struct VdbUploadItem {
  QString bo, bot, resourceId, resourceName, typeId;
  QStringList fileIds;
  QString workArea, epObject, epObjectType, crs, description;
  QVector<VdbMetadataField> metadata;
};

} // namespace paleo::vdb
