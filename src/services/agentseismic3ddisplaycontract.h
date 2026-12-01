// 层：数据
#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QtGlobal>

// services/agentseismic3ddisplaycontract.h — M5：已加载三维地震场景显示与缓存
// 平面检查原子的纯值合同。工具名、外部词表、输入 schema、严格校验及资源上限只在本
// 合同与对应 cpp 中定义；工厂、Runner、readiness 和视图 adapter 共用，不另立注册表。
// view/content/plane/row/state 引用仅是宿主当前实例的临时定位符，不是科学版本、
// 持久 operation 或授权票据。本头不包含 QtWidgets，也不依赖 UI/功能层。

namespace paleo::agent::seismic3ddisplay {

inline constexpr auto kContract = "paleo.seismic3d-display.v1";

inline constexpr auto kViewListTool = "paleo.seismic3d_view_list";
inline constexpr auto kViewGetTool = "paleo.seismic3d_view_get";
inline constexpr auto kViewInspectTool = "paleo.seismic3d_view_inspect";
inline constexpr auto kSetCameraTool = "paleo.seismic3d_view_set_camera";
inline constexpr auto kSetRenderTool = "paleo.seismic3d_view_set_render";
inline constexpr auto kSetTransferTool = "paleo.seismic3d_view_set_transfer";
inline constexpr auto kSetOverlaysTool = "paleo.seismic3d_view_set_overlays";
inline constexpr auto kClearOverridesTool = "paleo.seismic3d_view_clear_overrides";

// 外部文本、分页及检查上限。
inline constexpr int kMaxTextLength = 200;
inline constexpr int kMaxIdentifierLength = 64;
inline constexpr int kMaxCursorLength = 160;
inline constexpr int kMaxListLimit = 16;
inline constexpr int kMaxOverlayLimit = 32;
inline constexpr int kMaxInspectPoints = 64;
inline constexpr int kMaxGetSections = 8;
inline constexpr int kMaxResultJsonBytes = 8192;
inline constexpr qint64 kMaxSafeInteger = 9007199254740991ll;

// W11 工程支持域（不是地质阈值）：三个受影响缓存的合计像元与新增工作集。
inline constexpr qint64 kMaxCachePixels = 4194304ll;
inline constexpr qint64 kMaxWorksetBytes = 128ll * 1024 * 1024;
inline constexpr int kMaxHorizons = 64;
inline constexpr int kMaxWells = 256;
inline constexpr int kMaxMeshVertices = 262144;
inline constexpr int kMaxTrajectoryPoints = 131072;

inline constexpr int kMaxRenderPlanes = 3;
inline constexpr int kMinTransferStops = 2;
inline constexpr int kMaxTransferStops = 16;
inline constexpr int kMutationDeadlineMs = 60000;

inline constexpr double kMinSliceAlpha = 0.05;
inline constexpr double kMaxSliceAlpha = 1.0;
inline constexpr double kMinCameraYaw = -360.0;
inline constexpr double kMaxCameraYaw = 360.0;
inline constexpr double kMinCameraPitch = -89.0;
inline constexpr double kMaxCameraPitch = 89.0;
inline constexpr double kMinCameraDistance = 0.2;
inline constexpr double kMaxCameraDistance = 100000.0;
inline constexpr double kMaxSceneCoordinate = 1024.0;

// 精确名称分类；任何前缀、大小写或空白变体均不属于本族。
bool isSeismic3DDisplayToolName(const QString &name);
bool isSeismic3DDisplayMutationToolName(const QString &name);

const QStringList &seismic3DDisplaySectionNames();
const QStringList &seismic3DDisplayCameraPresets();
const QStringList &seismic3DDisplayPlaneSlots();
const QStringList &seismic3DDisplayTransferActions();

// 唯一严格运行时校验入口。空串=通过；否则返回稳定机器码并给首个违规字段。
QString validateSeismic3DDisplayContract(const QString &name, const QJsonObject &args,
                                         QString *field = nullptr);
// 唯一输入 JSON Schema 来源；非本族名称返回空对象。所有对象层均关闭未知键。
QJsonObject seismic3DDisplayArgumentSchema(const QString &name);

} // namespace paleo::agent::seismic3ddisplay
