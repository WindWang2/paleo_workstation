// 层：数据
// io 角色：解析
#pragma once

// PR-2.4：outsourceworkbook.cpp（1613 行）拆 TU 的跨 TU 共享声明。
// 原 paleo::io 内第一个匿名 namespace 的工作簿读取辅助（SpreadsheetML / OOXML
// 解析、限额常量）改为 paleo::io::workbook_detail，定义移到
// outsourceworkbook_read.cpp；函数体逐字搬迁。

#include "outsourceworkbook.h"
#include "ziparchive.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QXmlStreamReader>

namespace paleo::io::workbook_detail
{


const QString kSsNs = QStringLiteral( "urn:schemas-microsoft-com:office:spreadsheet" );
const QString kMainNs = QStringLiteral( "http://schemas.openxmlformats.org/spreadsheetml/2006/main" );
const QString kRelNs = QStringLiteral( "http://schemas.openxmlformats.org/package/2006/relationships" );
const QString kOfficeRelNs =
    QStringLiteral( "http://schemas.openxmlformats.org/officeDocument/2006/relationships" );

// 列号上限：畸形 ss:Index / 列引用（如 200000000）会让补空列的分配失控。
// 16384 列（XFD）已远超任何外委表的实际宽度。
constexpr int kMaxColumns = 16384;
constexpr int kMaxRows = 1048576;
// FA-001/FA-002 总量闸：每格列上限挡不住「行数 × 列填充宽」的乘积放大——
// ~40B 的 ss:Index="16384" 单元格即可换一行 ~128KB 内存（构造工作簿在 GUI
// 线程 OOM/假死）。4M 格 ≈ 正常外委表的百倍量级，超限整簿拒收。
// .xml 直读另有文件大小闸（xlsx 已由 zip 层 512MB 同口径把关）。
constexpr qint64 kMaxWorkbookCells = 4'000'000;
constexpr qint64 kMaxWorkbookBytes = 512LL * 1024 * 1024;

// 综合柱状图流式专用输入格数预算（issue-800 归因）：流式路径自己不驻留行
// （行随读随交访问者，wellcompositexml 另按块装配并只留解析结果），这个
// 预算闸的是「行数 × 列填充宽」的乘积放大而非常驻内存。HXN 实资料最大井
// 373,301 个连续采样 × 43 个输出列 ≈ 1,600 万格（最大源文件 527 MiB，
// 见 docs/progress/hxn-data-support-20261026.md「实现」节）——降回通用
// kMaxWorkbookCells 会让真实工区资料整份拒收，故显式高于它并在此记归因。
constexpr qint64 kStreamingWellCompositeCells = 16'000'000;

QStringList normalizeHeaderRow( QStringList values );
void padTo( QStringList *values, int size );
QString readCellText( QXmlStreamReader &reader );
bool rowHasAnyText( const QStringList &values );
QString cellText( const QString &raw );
WorkbookReadResult readSpreadsheetMl( const QString &path, QXmlStreamReader &reader,
                                     const SpreadsheetMlRowVisitor &visitor = {},
                                     qint64 cellLimit = kMaxWorkbookCells,
                                     const ReadCancelCheck &cancel = {} );
WorkbookReadResult readXlsx( const QString &path, const QByteArray &provided = {}, int rowLimit = -1,
                             bool *limited = nullptr, const ReadCancelCheck &cancel = {} );
int headerIndex( const QStringList &headers, const QString &keyword );
QString valueAt( const QStringList &values, int index );

} // namespace paleo::io::workbook_detail
