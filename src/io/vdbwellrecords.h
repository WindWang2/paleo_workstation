// 层：数据
#pragma once

#include <QByteArray>
#include <QHash>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include "../domain/result.h"
#include "../domain/vdbtypes.h"

namespace paleo::io::vdbrecords {

// vdbwellrecords — VDB 线格式记录与 Paleo 表格文本之间的转换（设计 §6）。
// 只认 domain/vdbtypes.h 的线格式类型，不认识引擎。
// 同一份输入两次转换的输出逐字节相同：导入链靠内容摘要判定“项目已存在”。
// 读不回来的记录不进表，原因收在 rejected 里：下载结果和传输记录要把它给用户看。

// 线格式类型在 paleo::vdb 里（domain/vdbtypes.h），不在本名字空间的外层：下面的声明用短名。
using paleo::vdb::VdbWireRecord;

struct WellHeadRow {
  QString name;
  double x = 0, y = 0, kb = 0, td = 0;
  double surfaceElevation = 0;
  double bottomX = 0, bottomY = 0;
  QString wellType;
  bool hasKb = false, hasTd = false, hasSurfaceElevation = false, hasBottom = false, hasWellType = false;
  // X/Y 取自 Longitude/Latitude（记录没给投影坐标）：数值是度，不是工程网格坐标。换算到工程网格
  // （设计 §6.4）要靠这两项。
  bool geographic = false;
  // Horizontal_coordinate_system 的原文；空 = 记录没声明。geographic 行只保留
  // 地理坐标系声明（投影声明与度值矛盾，wellHeadRows 解析时清空）。
  QString coordinateSystem;
};

struct StratigraphyRow {
  QString well, wellbore, horizon, level;
  double topMd = 0, bottomMd = 0, tvd = 0, timeMs = 0;
  bool hasTvd = false, hasTime = false;
};

struct SurveyStation {
  double md = 0, incl = 0, azim = 0;
  QString wellName; // surveyRows 记录井名；surveyTable 优先用它（空则用调用方传入的井名）
};

struct TimeDepthRow {
  double twtMs = 0, tvdss = 0;
  double tvd = 0, md = 0;
  bool hasTvd = false, hasMd = false;
  QString wellName; // timeDepthRows 记录井名；timeDepthTable 优先用它
};

// ---- 取值：缺失、类型不符、JSON null 一律当缺失 ----
QString recordText(const VdbWireRecord &record, const QString &wireCode);
bool recordNumber(const VdbWireRecord &record, const QString &wireCode, double *out);

// 按字段目录的精度定点输出，去掉末尾的 0；-1 表示不限位数（取最短精确表示）。
QString formatNumber(double value, int decimals);

// ---- 下载方向：线格式记录 → 表格文本 ----
// rejected 收下不能承载的记录的原因：“第 3 条：缺 MD”“第 2 条：Strata_Name 含空白或逗号”
// “第 1 条：Bottom_MD 小于 MD”“第 2 条：TVDSS = -999 是缺值约定”。序号是记录在输入里的位置（1 起）。
// 一条都转不出来时返回空数组，原因都在 rejected 里。每次调用先清空两个输出。
bool wellHeadRows(const QVector<VdbWireRecord> &records, QVector<WellHeadRow> *rows, QStringList *rejected);
bool stratigraphyRows(const QVector<VdbWireRecord> &records, QVector<StratigraphyRow> *rows, QStringList *rejected);
bool surveyRows(const QVector<VdbWireRecord> &records, QVector<SurveyStation> *stations, QStringList *rejected);
bool timeDepthRows(const QVector<VdbWireRecord> &records, QVector<TimeDepthRow> *rows, QStringList *rejected);

// ---- 上传方向：Paleo 行 → 线格式记录 ----
// missing 收下不能上传的原因（“第 2 层：缺层底 MD”）；序号是行在输入里的位置（1 起）。有任何缺失就
// 不生成那条记录，不让半条数据出门。没有 has 标志的数值（层顶、层底、测斜三列、TWT、TVDSS）里 NaN 就是
// “没有”。数值按字段目录的精度取整后再交出去：编解码器按小数位拒收。每次调用先清空 missing。
// longitude / latitude 是必填，调用方负责先算好再传进来；NaN 或没给都算没有，不拿别的井的顶替。
// projectCrs 是工程坐标系编码，写进 Horizontal_coordinate_system；行自己声明了坐标系时以行为准。
// geographic 行的 X/Y 是经纬度而不是投影坐标：这种行不写 X/Y、井底和坐标系。
QVector<VdbWireRecord> wellHeadRecords(const QVector<WellHeadRow> &rows, const QString &projectCrs,
                                       const QVector<QPair<double, double>> &lonLat, QStringList *missing);
QVector<VdbWireRecord> stratigraphyRecords(const QVector<StratigraphyRow> &rows,
                                           const QHash<QString, QPair<double, double>> &lonLatByWell,
                                           QStringList *missing);
// VDB_4 的 Wellbore_Name 是必填且编解码器不会自动补，所以要传井筒名。VDB_16 的可省：给了才写。
QVector<VdbWireRecord> surveyRecords(const QString &well, const QString &wellbore,
                                     const QVector<SurveyStation> &stations, QStringList *missing);
QVector<VdbWireRecord> timeDepthRecords(const QString &well, const QString &wellbore,
                                        const QVector<TimeDepthRow> &rows, QStringList *missing);

// 层底预填（设计 §6.3）：bottomMd 有限的算显式层底，不动；NaN 的取同井其下最近一个层顶的 MD
// （层顶严格更深才算“其下”）；都取不到留 NaN。Paleo 的分层没有显式层底界，所以实际上只有第二条。
// 返回 false = 还有层没补上层底，要靠用户在清单里补填。
bool prefillBottomMd(QVector<StratigraphyRow> *rows);

// 与现有解析器列契约一致的文本。文件名后缀必须是 .dat（井位表）。
QByteArray wellHeadTable(const QVector<WellHeadRow> &rows);
// destination 非空时把井口、井底换算到目标坐标系（设计 §6.4）：每行来源优先取行自己的
// coordinateSystem，为空时 geographic 行按 EPSG:4326，其余用 source；三处都没有则返回 `vdb_transform_failed`，context 说明是哪口井。
// destination 为空时与上一个重载逐字节相同。
paleo::VoidResult wellHeadTable(const QVector<WellHeadRow> &rows, const QString &source,
                                const QString &destination, QByteArray *out);
QByteArray stratigraphyTable(const QVector<StratigraphyRow> &rows);
QByteArray surveyTable(const QString &well, const QVector<SurveyStation> &stations);
QByteArray timeDepthTable(const QString &well, const QVector<TimeDepthRow> &rows);

} // namespace paleo::io::vdbrecords
