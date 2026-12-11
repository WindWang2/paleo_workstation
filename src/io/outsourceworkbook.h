// 层：数据
// io 角色：解析
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QByteArray>
#include <functional>
class QIODevice;

namespace paleo::io {
// P1-W5：可选协作取消谓词——返回 true 表示调用方要求停止读取。默认空 =
// 行为与旧调用方完全一致（兼容补充，不强制改接口）。读取被取消时
// WorkbookReadResult::cancelled 置位、error 以「已取消」开头（区别于解析
// 失败——取消不得伪装成格式/内容错误）。
using ReadCancelCheck = std::function<bool()>;
}

// 方向41：外委资料批量读取（上游 Drawing/drawing/single_factor/workflow.py
// @27fdb998a32d7a7f50d7e6ef0d2ebb3a5d06378f 的扫描口径）。
//
// 两种工作簿容器：
//   - SpreadsheetML 2003（.xml，urn:schemas-microsoft-com:office:spreadsheet）
//   - OOXML（.xlsx，ZIP：xl/workbook.xml + xl/_rels/workbook.xml.rels +
//     xl/worksheets/sheetN.xml；sharedStrings.xml 仅共享字符串单元格需要）
// 单元格语义与上游一致：首行为表头，其后为数据行；ss:Index/ss:MergeAcross 与
// OOXML 的 r="B3" 列引用都按 1 基列号补齐空洞。
//
// 诚实面：文件级失败 → ok=false + error（缺 workbook.xml、根元素不是工作簿、
// XML 结构损坏、目标工作表缺失）；行/单元格级坏数据 → issues 逐条列因（行号 +
// 原因），照常返回其余行，不静默丢行、不假装读全。
// 层：数据
namespace paleo::io
{

struct WorkbookSheet
{
  QString name;
  QStringList headers;         // 首个非空行的单元格（原样，尾部空列已去掉）
  int headerRowNumber = 1;     // 首个非空表头的物理行号
  QVector<int> rowNumbers;     // 与 rows 平行；不按缺行分配空洞
  QVector<QStringList> rows;   // 表头之后的行（保留原始列数，含空行位置）
};

struct WorkbookReadResult
{
  bool ok = false;
  QString error;
  QString path;
  QString format; // "spreadsheetml" | "xlsx"
  QVector<WorkbookSheet> sheets;
  QStringList issues;
  bool cancelled = false; // P1-W5：取消谓词触发（error 以「已取消」开头），非解析失败
};

// 按扩展名分派（.xml → SpreadsheetML，.xlsx → OOXML）。不抛异常。cancel
// 可选（P1-W5，行粒度协作取消；缺省与旧行为一致）。
WorkbookReadResult readWorkbook( const QString &path, const ReadCancelCheck &cancel = {} );
// Scan-only OOXML sample: <=2 MiB archive, <=4 MiB inflated, <=200 rows/sheet.
// A budget limit sets *limited without falling back to the complete reader.
WorkbookReadResult previewXlsxWorkbook(const QString &path, bool *limited);

// Content-selected SpreadsheetML adapter; keeps the caller's source identity
// when the file extension differs. Uses the same cell and XML safety checks.
WorkbookReadResult readSpreadsheetMlWorkbook( const QString &path, const QByteArray &bytes,
                                              const ReadCancelCheck &cancel = {} );

// Bounded file streaming for comprehensive well documents (1 GiB /
// kStreamingWellCompositeCells input cells — 16M, attribution in the .cpp).
// The header is delivered as the first row; subsequent callbacks retain physical
// row numbers. No data rows are retained in the returned workbook metadata.
using SpreadsheetMlRowVisitor = std::function<bool(const QString &sheet, const QStringList &headers,
                                                  const QStringList &row, int rowNumber, bool isHeader)>;
WorkbookReadResult streamSpreadsheetMlWorkbook(const QString &path, const SpreadsheetMlRowVisitor &visitor);
WorkbookReadResult streamSpreadsheetMlWorkbook(QIODevice *device, const QString &path, const SpreadsheetMlRowVisitor &visitor);

struct WorkbookScanEntry
{
  QString path;
  bool ok = false;
  QString format;
  QString error;
  int sheetCount = 0;
  int rowCount = 0;
  QStringList issues;
};

struct WorkbookScanResult
{
  QVector<WorkbookScanEntry> entries;
  int filesSeen = 0;
  int filesFailed = 0;
};

// 扫描目录（可递归）里的 .xml/.xlsx 普通文件，逐个读。单文件失败不中断其余文件。
WorkbookScanResult scanWorkbookDirectory( const QString &dirPath, bool recursive = true );

// 坐标表（上游「坐标统计.xlsx」：井号 / X / Y）。找不到同时含这三列的
// 工作表时 ok=false 并说明；坏行列因，不静默。
struct WellCoordinate
{
  QString wellName;
  double x = 0;
  double y = 0;
};

struct WellCoordinateTable
{
  bool ok = false;
  QString error;
  QString sheetName;
  QVector<WellCoordinate> coordinates;
  QStringList issues;
};

WellCoordinateTable readWellCoordinateTable( const QString &path );

// 上游 _extract_interval_row_from_xml / _row_to_mapping：在指定工作表里按
// 「层号」列取一行。表头缺失、找不到层号、同一层号出现多次都如实报因。
struct IntervalRow
{
  bool ok = false;
  QString error;
  QString sheetName;
  int rowNumber = 0; // 工作簿内物理行号
  QStringList headers;
  QStringList values;
  QStringList issues;
};

IntervalRow readIntervalRow( const QString &path, const QString &sheetName, const QString &intervalName );

// 从层段行取数值字段（厚度/顶深/底深/顶TVD/底TVD 等）：空值与「-」等占位
// 一律报因并返回 false，不静默当 0。
bool intervalRowNumber( const IntervalRow &row, const QString &field, double *value, QString *error );

// 上游 _canonicalize_well_name：大写、下划线转连字符，取 井号样式 子串；
// 取不到时去掉「井」字返回大写原文。空输入返回空串。
QString canonicalWellName( const QString &raw );

// 上游 _parse_numeric：去空白与规范千分位逗号（非千分位逗号如 "12,5" 拒绝，
// PW-109）、去尾部百分号（isPercent 置位，值不换算），非有限返回 false。
bool parseNumericCell( const QString &raw, double *value, bool *isPercent = nullptr );

// ---- 方向67：曲线统计与因素候选发现（读面之上的纯统计，不自动进图）----

// 单列曲线统计。深度区间 = 该列有限值所在行的深度取值范围（没识别到深度列
// 则 hasDepth=false，区间字段无效）。
struct CurveColumnStats
{
  QString name;
  int rowCount = 0;   // 参与统计的有限值行数
  int badCells = 0;   // 非数值单元格（如实计数，不静默丢弃）
  double mean = 0;
  double median = 0;
  double min = 0;
  double max = 0;
  bool hasDepth = false;
  double depthMin = 0;
  double depthMax = 0;
};

// 一个工作表的曲线统计。深度列口径：表头含「深度」的首个列（顶深/底深/深度
// 都算），不进曲线列；曲线列 = 至少 minCurveRows（默认 3）个有限数值的数值列。
struct CurveSheetStats
{
  bool ok = false;
  QString error;
  QString sheetName;
  QString depthColumn;
  int minCurveRows = 3;
  QVector<CurveColumnStats> columns; // 按表头顺序
  QStringList issues;                // 没有数值列/深度列缺失等非致命提示
};

CurveSheetStats curveSheetStatistics( const WorkbookSheet &sheet, int minCurveRows = 3 );

// 因素自动发现：曲线列两两 Pearson 相关，|r| ≥ minAbsCorrelation（默认 0.7——
// 常规经验「强相关」下沿，阈值口径钉死在参数注释）且共同有限样本 ≥ minPairedRows
//（默认 8）→ 候选对。这是候选不是结论：调用方自行审阅，不自动进图。
// 排序 |r| 降序、|r| 相同按列名字典序——同输入同输出（可复现）。
struct FactorCandidate
{
  QString columnA; // 字典序不大于 columnB
  QString columnB;
  double correlation = 0; // Pearson r，符号保留
  int pairedRows = 0;     // 两列同时有限的行数
};

struct FactorDiscovery
{
  bool ok = false;
  QString error;
  QVector<FactorCandidate> candidates; // 按 |r| 降序
  int pairsConsidered = 0;             // 评估过的列对总数（含被阈值滤掉的）
  int pairsSkippedSparse = 0;          // 共同样本不足被跳过的对数
  int pairsSkippedDegenerate = 0;      // 某列常数（零方差）无法定义相关的对数
  QStringList notes;
};

FactorDiscovery discoverFactorCandidates( const WorkbookSheet &sheet,
                                          double minAbsCorrelation = 0.7,
                                          int minPairedRows = 8, int minCurveRows = 3 );

} // namespace paleo::io
