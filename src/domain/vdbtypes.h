// 层：数据
#pragma once

#include <QDateTime>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

// domain/vdbtypes.h — VDB 数据交换在各层之间传递的纯数据。
// 引擎自己的结构（paleo_data/*）只在 services/vdbgateway.cpp 里出现一次，出来就是这里的样子。
namespace paleo::vdb {

// 平台默认软件标识（VDB V2.8 §4.1 getTicket）：岩相古地理 PaleoLithofacies 1.0.0。
inline constexpr const char *kDefaultSoftware = "PaleoLithofacies";
inline constexpr const char *kDefaultSoftwareVersion = "1.0.0";
inline constexpr const char *kDefaultSoftwareDisplayName = "岩相古地理";

// 连接设置。不含任何凭据：取票由本机代理完成，证书只记路径。
struct VdbConnectionSettings {
  QString software = QString::fromLatin1(kDefaultSoftware);               // 平台登记的软件代码
  QString softwareVersion = QString::fromLatin1(kDefaultSoftwareVersion); // 平台登记的软件版本
  QString baseUrl;             // 平台入口，例如 http://127.0.0.1:19877/vdb
  QString trustAnchorFile;     // HTTPS 根证书（自签名）PEM
  QString intermediateCaFile;  // 现场下级 CA 的 PEM；为空表示只认根证书
  int helperPort = 9876;       // 本机取票代理端口
  bool developmentHttp = false;   // 明文 HTTP；默认仅允许回环，内网测试地址需同时启用 allowTestHttp
  bool allowTestHttp = false;     // 允许 RFC1918 内网测试 HTTP（如 V2.8 测试环境 10.39.255.82:9065）
  int inactivityTimeoutMs = 30000;
  qint64 maxDownloadBytes = 64LL * 1024 * 1024 * 1024; // 对齐 Data_service 64 GiB 流式下载上限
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

struct VdbChoice { QString id, code, name, version; };  // 工区、软件包等“代码 + 名称”的选择项
struct VdbProject { QString id, name, creator; };
struct VdbCrs { QString code, description, wkt; }; // 平台坐标系：编码、说明、WKT 原文
struct VdbPackage {
  QString id;
  QString packageName;
  QString software;
  QString softwareVersion; // 兼容 V2.7 与模拟器字段名 softwareVersion / softwareVerison
  QString createDate;
  QString creator;
};
struct VdbDeptUser {
  QString id;
  QString username;
  QString nickName;
  QString deptId;
};
struct VdbDeptNode {
  QString id;
  QString parentId;
  QString name;
  int sort = 0;
  QVector<VdbDeptUser> users;
  QVector<VdbDeptNode> children;
};
struct VdbMetadataField {
  QString code, name, type;
  QString valueJson;  // 保持平台期望的 JSON 类型；空串表示没给值
  bool required = false;
};
struct VdbDataset {
  QString typeId, typeCode, typeName;
  QString bot;
  QVector<VdbMetadataField> metadata;
  QString typePath;
  bool structured = false;
  QStringList bots; // botPts 字典的全部对象类型键
};
struct VdbResourceQuery {
  QString bot, projectId, packageId, source, resourceName;
  QStringList bos;
  QStringList typeIds;
  int current = 1, size = 100;
  QString creator, startTime, endTime;
  // 跨软件兼容（V2.8 实测）：当源软件 typeId 与 Paleo 目录 typeId 不同但 typeCode 一致时允许放行。
  bool allowForeignTypeId = false;
  QStringList expectedTypeCodes;
};
struct VdbResource {
  QString resourceId, typeId, typeCode, dataType, resourceName, bo, bot, crs;
  QString typeName, workArea, source, creator, createTime, vdbFileId, epObject, epObjectType;
};
struct VdbPreviewFile {
  QString id;
  QString name;
  QString fileName;
  QString content;
  QString error;
  bool ok = false;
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

// ---- VDB V2.8 扩展协议类型（§4.14 / §4.16~4.18 / §4.20~4.24）----

struct VdbTicketUser {
  QString software;
  QString softwareVersion;
  QString loginName;
};

struct VdbMultipartPart {
  int partNumber = 0;
  bool uploaded = false;
};

struct VdbMultipartState {
  QString fileId;
  bool isMerge = false;
  QVector<VdbMultipartPart> parts;
};

struct VdbDatasetMapping {
  QString id;
  QString scenarioId;
  QString scenarioName;
  QString platformDatasetId;
  QString platformDatasetCode;
  QString platformDatasetName;
  QString vdbDatasetId;
  QString vdbDatasetCode;
  QString vdbDatasetName;
  QString datasetType; // "1": 结构化；"0": 非结构化
  QString desc;
};

struct VdbDataItemMapping {
  QString id;
  QString datasetMappingId;
  QString platformDataitemCode;
  QString platformDataitemName;
  QString vdbDataitemCode;
  QString vdbDataitemName;
  QString desc;
};

struct VdbPushResourceItem {
  QString id;
  QString typeId;
  QString crs;
  QString inputFormat;
};

struct VdbPushToSoftwareRequest {
  QStringList dataSource;
  QVector<VdbPushResourceItem> dtoList;
  QString projectId;
  QStringList receivers;
  QString software;
  bool localMapping = false;
  QString scenarioId;
};

struct VdbPushResourceStatus {
  QString id;
  QString pushDataId;
  QString resourceId;
  QString typeId;
  QString typeName;
  QString bo;
  QString bot;
  QString status; // SUCCESS / FAIL
  QString createBy;
  QString createDate;
  QString errorDetail;
};

// ---- 线格式记录（设计 §6.1）----

// 一个字段值，带类型。空值与空串不同：空值写出 JSON null，空串写出 ""。
struct VdbWireValue {
  enum class Kind { Null, Number, String, Bool };
  Kind kind = Kind::Null;
  double number = 0;
  QString text;
  bool flag = false;

  static VdbWireValue null() { return {}; }
  static VdbWireValue fromNumber(double value) { VdbWireValue v; v.kind = Kind::Number; v.number = value; return v; }
  static VdbWireValue fromString(const QString &value) {
    VdbWireValue v;
    v.kind = Kind::String;
    v.text = value;
    return v;
  }
  static VdbWireValue fromBool(bool value) {
    VdbWireValue v;
    v.kind = Kind::Bool;
    v.flag = value;
    return v;
  }
  // JSON 文本：空值是 null，空串是 ""，数字取最短精确表示并写成不带指数的十进制
  // （1000 是 1000，不是 1e+03；只有超出常规范围的小数和大数才带指数）。
  // 非有限数（NaN、inf）不是合法的 JSON 数值，当空值写出。
  QString toJson() const;
  // toJson 的逆。读不出来（空串、非法 JSON、数组、对象）一律当空值。
  static VdbWireValue fromJson(const QString &json);
};

// 一条线格式记录：有序的（字段编码, 值）。按编码取值是精确匹配、区分大小写；
// set() 覆盖已有字段时不改变它的位置。
struct VdbWireRecord {
  QVector<QPair<QString, VdbWireValue>> fields;
  const VdbWireValue *value(const QString &wireCode) const;
  VdbWireValue *value(const QString &wireCode);
  void set(const QString &wireCode, const VdbWireValue &fieldValue);
};

// 字段规则来自 Data_service 的字段目录，Paleo 不另抄字段表。类型、精度、必填三项同出于
// 目录里合并后的规则（标准表 + 项目表），和引擎编解码器校验值用的是同一个函数；
// 目录里没给的那一项留空（valueType 为空串、decimals 为 -1）。
struct VdbFieldRule {
  QString wireCode, valueType, constraint;
  int decimals = -1;
  bool required = false;
};

// ZMAP+ 网格交换数据（VDB_305 时间域 ms / VDB_306 深度域 m）；与 Data_service VdbZmapGrid 对齐。
struct VdbZmapGrid {
  QString typeCode;
  QStringList comments;
  QString fileType = QStringLiteral("GRID");
  int nodesPerLine = 5;
  int fieldWidth = 15;
  double nullValue = -99999.0;
  QString nullText;
  int decimalPlaces = 7;
  int startColumn = 1;
  int rowCount = 0;
  int colCount = 0;
  double xMin = 0.0, xMax = 0.0, yMin = 0.0, yMax = 0.0;
  double rotationAngle = 0.0, dx = 0.0, dy = 0.0;
  QVector<double> values; // rowCount * colCount；NaN 表示空值
};

// ---- 传输记录（设计 §4.6、§7）----

enum class VdbTransferStage {
  Queued, Converting, Downloading, Importing, Imported, AlreadyInProject, Failed, Cancelled,
  // 上传侧，PR-D 使用
  PendingUpload, Uploading, UploadedAwaitingSubmit, Submitting, ConvertingUpload, UploadSucceeded, NeedsReview
};

enum class VdbDirection { Download, Upload };
enum class VdbObjectType { Well, Wellbore };

struct VdbTransferRecord {
  QString id;
  VdbDirection direction = VdbDirection::Download;
  QString typeCode, typeId;
  QString resourceName;
  VdbObjectType objectType = VdbObjectType::Well;
  QString objectName;
  QString wellbore;
  QString workArea;
  QString crs;
  QString uploadLogId;   // 上传记录号
  QString conversionLogId; // 转换日志号（设计 §4.6 字段清单）
  // 上传：提交刚返回、还没对上条目的本批日志号。平台不按条目顺序返回日志号，轮询带回资源号
  // 之后对上各条、写进 conversionLogId 并清空这个列表。
  QStringList submitLogIds;
  QString resourceId;    // 资源号；上传记录首次生成后固定，重试沿用
  QString fileId;
  // 分片上传未合并的会话文件号：重试时作 existingFileId 续传；fileId 仍空，避免被当成已传完跳过。
  QString multipartFileId;
  QString sha256;
  qint64 bytes = 0;
  QString stagingPath;   // 本地暂存路径（工程相对）
  QString assetId, versionId, wellId;
  // 上传条目编辑框里用户可改的输入（重试重新生成出站文件时需原样回填）：
  QString description;
  QString uploadObjectType;
  QString strataLevel;
  double bottomMd = 0;
  bool hasBottomMd = false;
  VdbTransferStage stage = VdbTransferStage::Queued;
  QString errorType, errorText;
  bool unitAssumed = true; // “单位按标准档案假定”
  QDateTime created, updated;
};

} // namespace paleo::vdb
