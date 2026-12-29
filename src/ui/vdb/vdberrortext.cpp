// 层：视图
#include "vdberrortext.h"
#include <QCoreApplication>
namespace paleo::vdb {
QString vdbErrorText(const VdbError &error) {
  const char *text = nullptr;
  switch (error.kind) {
  case VdbErrorKind::None: return {};
  case VdbErrorKind::InvalidInput:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "输入内容不符合要求，请检查后重试。"); break;
  case VdbErrorKind::Authentication:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "登录凭据无效或已过期，请启动数智 CEC 并登录后重试。"); break;
  case VdbErrorKind::Permission:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "当前账号没有执行此操作的权限。"); break;
  case VdbErrorKind::Configuration:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "连接配置有误，请检查平台地址、软件登记和本机代理。"); break;
  case VdbErrorKind::Contract:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "平台返回的数据格式不符合约定，请联系平台管理员。"); break;
  case VdbErrorKind::Network:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "无法连接平台，请检查网络和本机取票代理。"); break;
  case VdbErrorKind::RemoteFailure:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "平台处理失败，请稍后重试或联系平台管理员。"); break;
  case VdbErrorKind::LocalFile:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "本地文件读写失败，请检查目录权限和磁盘空间。"); break;
  case VdbErrorKind::Limit:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "操作超过平台或本机的限制，请缩小范围后重试。"); break;
  case VdbErrorKind::SubmissionUnknown:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "平台可能已收到提交，但响应丢失；请先核对传输记录，不要直接重发。"); break;
  case VdbErrorKind::Cancelled:
    text = QT_TRANSLATE_NOOP("VdbErrorText", "操作已取消。"); break;
  }
  return QCoreApplication::translate("VdbErrorText", text);
}

QString vdbStageText(VdbTransferStage stage) {
  switch (stage) {
  case VdbTransferStage::Queued: return QCoreApplication::translate("VdbErrorText", "排队中");
  case VdbTransferStage::Converting: return QCoreApplication::translate("VdbErrorText", "转换中");
  case VdbTransferStage::Downloading: return QCoreApplication::translate("VdbErrorText", "下载中");
  case VdbTransferStage::Importing: return QCoreApplication::translate("VdbErrorText", "导入中");
  case VdbTransferStage::Imported: return QCoreApplication::translate("VdbErrorText", "已导入");
  case VdbTransferStage::AlreadyInProject: return QCoreApplication::translate("VdbErrorText", "工程中已存在");
  case VdbTransferStage::Failed: return QCoreApplication::translate("VdbErrorText", "失败");
  case VdbTransferStage::Cancelled: return QCoreApplication::translate("VdbErrorText", "已取消");
  case VdbTransferStage::PendingUpload: return QCoreApplication::translate("VdbErrorText", "待上传");
  case VdbTransferStage::Uploading: return QCoreApplication::translate("VdbErrorText", "上传中");
  case VdbTransferStage::UploadedAwaitingSubmit:
    return QCoreApplication::translate("VdbErrorText", "待提交");
  case VdbTransferStage::Submitting: return QCoreApplication::translate("VdbErrorText", "提交中");
  case VdbTransferStage::ConvertingUpload: return QCoreApplication::translate("VdbErrorText", "上传转换中");
  case VdbTransferStage::UploadSucceeded: return QCoreApplication::translate("VdbErrorText", "上传成功");
  case VdbTransferStage::NeedsReview: return QCoreApplication::translate("VdbErrorText", "待复核");
  }
  return {};
}

QString vdbEnvironmentName(const QUrl &baseUrl) {
  const QString host = baseUrl.host().toLower();
  if (host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost") || host == QLatin1String("::1"))
    return QCoreApplication::translate("VdbErrorText", "本地模拟器");
  if (host.isEmpty()) return QCoreApplication::translate("VdbErrorText", "未配置平台");
  return host;
}

QString vdbUploadDatasetName(const QString &typeCode) {
  const char *text = nullptr;
  if (typeCode == QLatin1String("VDB_1")) text = QT_TRANSLATE_NOOP("VdbErrorText", "井头");
  else if (typeCode == QLatin1String("VDB_3")) text = QT_TRANSLATE_NOOP("VdbErrorText", "分层");
  else if (typeCode == QLatin1String("VDB_4")) text = QT_TRANSLATE_NOOP("VdbErrorText", "井斜");
  else if (typeCode == QLatin1String("VDB_16")) text = QT_TRANSLATE_NOOP("VdbErrorText", "时深");
  else if (typeCode == QLatin1String("VDB_5")) text = QT_TRANSLATE_NOOP("VdbErrorText", "测井");
  else if (typeCode == QLatin1String("VDB_6")) text = QT_TRANSLATE_NOOP("VdbErrorText", "井壁取心");
  else if (typeCode == QLatin1String("VDB_7")) text = QT_TRANSLATE_NOOP("VdbErrorText", "取心信息");
  else if (typeCode == QLatin1String("VDB_8")) text = QT_TRANSLATE_NOOP("VdbErrorText", "测井解释");
  else if (typeCode == QLatin1String("VDB_10")) text = QT_TRANSLATE_NOOP("VdbErrorText", "录井解释");
  else if (typeCode == QLatin1String("VDB_11")) text = QT_TRANSLATE_NOOP("VdbErrorText", "岩心物性分析");
  else if (typeCode == QLatin1String("VDB_15")) text = QT_TRANSLATE_NOOP("VdbErrorText", "岩性剖面");
  else if (typeCode == QLatin1String("VDB_17")) text = QT_TRANSLATE_NOOP("VdbErrorText", "单井相");
  else if (typeCode == QLatin1String("VDB_18")) text = QT_TRANSLATE_NOOP("VdbErrorText", "岩屑录井");
  else if (typeCode == QLatin1String("VDB_301")) text = QT_TRANSLATE_NOOP("VdbErrorText", "断层(时间3D)");
  else if (typeCode == QLatin1String("VDB_302")) text = QT_TRANSLATE_NOOP("VdbErrorText", "断层(深度3D)");
  else if (typeCode == QLatin1String("VDB_303")) text = QT_TRANSLATE_NOOP("VdbErrorText", "断层(时间2D)");
  else if (typeCode == QLatin1String("VDB_304")) text = QT_TRANSLATE_NOOP("VdbErrorText", "断层(深度2D)");
  else if (typeCode == QLatin1String("VDB_305")) text = QT_TRANSLATE_NOOP("VdbErrorText", "层位网格(时间)");
  else if (typeCode == QLatin1String("VDB_306")) text = QT_TRANSLATE_NOOP("VdbErrorText", "层位网格(深度)");
  else if (typeCode == QLatin1String("VDB_308")) text = QT_TRANSLATE_NOOP("VdbErrorText", "断层多边形");
  else if (typeCode == QLatin1String("VDB_313")) text = QT_TRANSLATE_NOOP("VdbErrorText", "解释层位(时间3D)");
  else if (typeCode == QLatin1String("VDB_314")) text = QT_TRANSLATE_NOOP("VdbErrorText", "解释层位(深度3D)");
  else if (typeCode == QLatin1String("VDB_315")) text = QT_TRANSLATE_NOOP("VdbErrorText", "解释层位(时间2D)");
  else if (typeCode == QLatin1String("VDB_316")) text = QT_TRANSLATE_NOOP("VdbErrorText", "解释层位(深度2D)");
  else if (typeCode == QLatin1String("VDB_2034")) text = QT_TRANSLATE_NOOP("VdbErrorText", "压汞毛管压力");
  else if (typeCode == QLatin1String("VDB_2067")) text = QT_TRANSLATE_NOOP("VdbErrorText", "地震数据体3D");
  else if (typeCode == QLatin1String("VDB_504")) text = QT_TRANSLATE_NOOP("VdbErrorText", "沉积相");
  else if (typeCode == QLatin1String("VDB_2201")) text = QT_TRANSLATE_NOOP("VdbErrorText", "地震数据");
  else if (typeCode == QLatin1String("VDB_2205")) text = QT_TRANSLATE_NOOP("VdbErrorText", "岩性");
  else if (typeCode == QLatin1String("VDB_2206")) text = QT_TRANSLATE_NOOP("VdbErrorText", "油水解释");
  else if (typeCode == QLatin1String("VDB_2208")) text = QT_TRANSLATE_NOOP("VdbErrorText", "断层多边形-解释体");
  else if (typeCode == QLatin1String("VDB_2216")) text = QT_TRANSLATE_NOOP("VdbErrorText", "原油性质");
  else if (typeCode == QLatin1String("VDB_2217")) text = QT_TRANSLATE_NOOP("VdbErrorText", "地震子波（历史兼容）");
  else if (typeCode == QLatin1String("VDB_2268")) text = QT_TRANSLATE_NOOP("VdbErrorText", "地震子波");
  return text ? QCoreApplication::translate("VdbErrorText", text) : typeCode;
}
}
