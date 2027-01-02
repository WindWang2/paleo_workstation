// 层：数据
// io 角色：解析
#include "boundedread.h" // PW-076
#include "outsourceworkbook.h"
#include "xmlstreamsafety.h" // P1-W3：统一 DTD/解析错误策略
#include "ziparchive.h"
#include "domain/wellnumeric.h"

#include <QByteArray>
#include <QDir>
#include <QDate>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QTime>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <limits>

#include "outsourceworkbook_internal.h"

namespace paleo::io
{

using namespace workbook_detail;

QString canonicalWellName( const QString &raw )
{
  QString text = raw.trimmed().toUpper().replace( QLatin1Char( '_' ), QLatin1Char( '-' ) );
  if ( text.isEmpty() )
    return QString();
  static const QRegularExpression pattern( QStringLiteral( "([A-Z]{1,4}\\d{1,2}(?:-[0-9A-Z]+){1,4})" ) );
  const QRegularExpressionMatch match = pattern.match( text );
  if ( match.hasMatch() )
    return match.captured( 1 );
  return text.remove( QStringLiteral( "井" ) );
}

bool parseNumericCell( const QString &raw, double *value, bool *isPercent )
{
  QString text = raw.trimmed();
  if ( isPercent )
    *isPercent = false;
  if ( text.isEmpty() )
    return false;
  if ( text.endsWith( QLatin1Char( '%' ) ) )
  {
    // PW-109：百分号不静默丢弃——经 isPercent 告知调用方（值仍为百分数本身）。
    text.chop( 1 );
    text = text.trimmed();
    if ( isPercent )
      *isPercent = true;
  }
  if ( text.contains( QLatin1Char( ',' ) ) )
  {
    // PW-109：只接受规范千分位（1,234 / 12,345.6）；"12,5" 之类的小数逗号
    // 不再被剥成 125，而是如实拒绝。
    static const QRegularExpression thousands(
        QStringLiteral( "^[+-]?\\d{1,3}(,\\d{3})+(\\.\\d*)?$" ) );
    if ( !thousands.match( text ).hasMatch() )
      return false;
    text.remove( QLatin1Char( ',' ) );
  }
  bool ok = false;
  const double parsed = text.toDouble( &ok );
  if ( !ok || !paleo::wellnumeric::isUsable( parsed ) )
    return false;
  if ( value )
    *value = parsed;
  return true;
}

WorkbookReadResult readSpreadsheetMlWorkbook( const QString &path, const QByteArray &bytes,
                                               const ReadCancelCheck &cancel )
{
  if ( bytes.size() > kMaxWorkbookBytes )
  {
    WorkbookReadResult result;
    result.path = path;
    result.error = QCoreApplication::translate( "OutsourceWorkbook", "SpreadsheetML 文件超过大小上限，请拆分后重试：%1" ).arg( path );
    return result;
  }
  QXmlStreamReader reader(bytes);
  return readSpreadsheetMl( path, reader, {}, kMaxWorkbookCells, cancel );
}

WorkbookReadResult streamSpreadsheetMlWorkbook(const QString &path, const SpreadsheetMlRowVisitor &visitor)
{
  QFile file(path);
  WorkbookReadResult result;
  result.path = path;
  if (!file.open(QIODevice::ReadOnly)) { result.error = file.errorString(); return result; }
  result = streamSpreadsheetMlWorkbook(&file, path, visitor);
  if (file.error() != QFileDevice::NoError) { result.ok = false; result.error = file.errorString(); }
  return result;
}

WorkbookReadResult streamSpreadsheetMlWorkbook(QIODevice *device, const QString &path, const SpreadsheetMlRowVisitor &visitor)
{
  WorkbookReadResult result;
  result.path = path;
  if (!device || !device->isReadable()) { result.error = QStringLiteral("工作簿不可读：%1").arg(path); return result; }
  if (device->size() > 1024LL * 1024 * 1024) {
    result.error = QStringLiteral("综合柱状图 XML 超过 1 GiB 上限：%1").arg(path);
    return result;
  }
  QXmlStreamReader reader(device);
  // P1-W3（#1023）：前导 token 统一走 xmlsafe 策略——裸 readNextStartElement()
  // 会把 DTD 当普通前导 token 静默消耗掉，流式入口（宿主 XML 井曲线/综合柱
  // 状图）因此从不受 DTD 拒收策略保护。XML 声明/BOM/注释/空白照常跳过。
  QString leadingError;
  if (!xmlsafe::advanceToRootElement(reader, path, &leadingError) ||
      reader.name() != QLatin1String("Workbook") || reader.namespaceUri() != kSsNs) {
    result.error = leadingError.isEmpty()
                       ? QStringLiteral("不是受支持的 SpreadsheetML 工作簿：%1").arg(path)
                       : leadingError;
    return result;
  }
  result = readSpreadsheetMl(path, reader, visitor, kStreamingWellCompositeCells);
  return result;
}

WorkbookReadResult readWorkbook( const QString &path, const ReadCancelCheck &cancel )
{
  WorkbookReadResult result;
  result.path = path;
  const QFileInfo info( path );
  if ( !info.exists() || !info.isFile() )
  {
    result.error = QStringLiteral( "文件不存在：%1" ).arg( path );
    return result;
  }
  const QString suffix = info.suffix().toLower();
  if ( suffix == QLatin1String( "xml" ) )
  {
    // FA-002：SpreadsheetML 直读大小闸（xlsx 由 zip 层 512MB 同口径把关）。
    if ( info.size() > kMaxWorkbookBytes )
    {
      result.error = QStringLiteral( "SpreadsheetML 文件超大小上限（512MB），拒收：%1" ).arg( path );
      return result;
    }
    QFile file( path );
    if ( !file.open( QIODevice::ReadOnly ) )
    {
      result.error = QStringLiteral( "无法打开文件：%1" ).arg( path );
      return result;
    }
    file.close();
    // P1-W5：整读前的协作取消点（读大文件前叫停，不留半开句柄）。
    if ( cancel && cancel() )
    {
      result.cancelled = true;
      result.error = QStringLiteral( "已取消读取：%1" ).arg( path );
      return result;
    }
    QByteArray xmlBytes;
    // 与上方 512MB 外闸同口径（kDefaultBoundedReadLimit=500MB 会形成外闸
    // 永不可达的 500-512MB 死区，错误文案还写着 512MB）。
    if ( !paleo::io::readBoundedFile( path, 512LL * 1024 * 1024, &xmlBytes, &result.error ) )
      return result;
    return readSpreadsheetMlWorkbook( path, xmlBytes, cancel );
  }
  if ( suffix == QLatin1String( "xlsx" ) )
    return readXlsx( path, {}, -1, nullptr, cancel ); // 非 ZIP/OOXML 由读面如实报因（不靠扩展名或 mime 猜测）
  result.error = QStringLiteral( "不支持的工作簿扩展名：.%1（只读 .xml/.xlsx）" ).arg( suffix );
  return result;
}

WorkbookReadResult previewXlsxWorkbook(const QString &path, bool *limited)
{
  if (limited) *limited = false; // 与 readXlsx 同参数口径：允许 nullptr
  WorkbookReadResult out; QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) { out.error = file.errorString(); return out; }
  if (file.size() > 2 * 1024 * 1024) { if (limited) *limited = true; return out; }
  const auto archive = file.read(2 * 1024 * 1024); const auto listing = zipListBytes(archive);
  if (!listing.ok) { out.error = listing.error; return out; }
  quint64 expanded = 0;
  for (const auto &entry : listing.entries) expanded += entry.uncompressedSize;
  if (expanded > 4 * 1024 * 1024 || listing.entries.size() > 128) { if (limited) *limited = true; return out; }
  return readXlsx(path, archive, 200, limited);
}

WorkbookScanResult scanWorkbookDirectory( const QString &dirPath, bool recursive )
{
  WorkbookScanResult result;
  const QDir root( dirPath );
  if ( !root.exists() )
    return result;
  QDirIterator::IteratorFlags flags = QDirIterator::NoIteratorFlags;
  if ( recursive )
    flags |= QDirIterator::Subdirectories;
  QDirIterator iterator( dirPath, QDir::Files | QDir::NoSymLinks, flags );
  while ( iterator.hasNext() )
  {
    const QString path = iterator.next();
    const QString suffix = QFileInfo( path ).suffix().toLower();
    if ( suffix != QLatin1String( "xml" ) && suffix != QLatin1String( "xlsx" ) )
      continue;
    ++result.filesSeen;
    const WorkbookReadResult read = readWorkbook( path );
    WorkbookScanEntry entry;
    entry.path = path;
    entry.ok = read.ok;
    entry.format = read.format;
    entry.error = read.error;
    entry.sheetCount = read.sheets.size();
    for ( const WorkbookSheet &sheet : read.sheets )
      entry.rowCount += sheet.rows.size();
    entry.issues = read.issues;
    if ( !read.ok )
      ++result.filesFailed;
    result.entries.append( entry );
  }
  return result;
}

WellCoordinateTable readWellCoordinateTable( const QString &path )
{
  WellCoordinateTable table;
  const WorkbookReadResult workbook = readWorkbook( path );
  table.issues = workbook.issues;
  if ( !workbook.ok )
  {
    table.error = workbook.error;
    return table;
  }
  const QString fileName = QFileInfo( path ).fileName();
  for ( const WorkbookSheet &sheet : workbook.sheets )
  {
    const int wellColumn = headerIndex( sheet.headers, QStringLiteral( "井号" ) );
    const int xColumn = headerIndex( sheet.headers, QStringLiteral( "X" ) );
    const int yColumn = headerIndex( sheet.headers, QStringLiteral( "Y" ) );
    if ( wellColumn < 0 || xColumn < 0 || yColumn < 0 )
      continue;
    table.sheetName = sheet.name;
    QHash<QString, int> firstRowOfWell;
    for ( int i = 0; i < sheet.rows.size(); ++i )
    {
      const QStringList &row = sheet.rows.at( i );
      const int displayRow = sheet.rowNumbers.value( i, i + sheet.headerRowNumber + 1 );
      const QString rawName = valueAt( row, wellColumn );
      double x = 0;
      double y = 0;
      const bool hasX = parseNumericCell( valueAt( row, xColumn ), &x );
      const bool hasY = parseNumericCell( valueAt( row, yColumn ), &y );
      if ( rawName.isEmpty() && valueAt( row, xColumn ).isEmpty() && valueAt( row, yColumn ).isEmpty() )
        continue; // 全空行：上游也是直接跳过，不记为坏行
      if ( rawName.isEmpty() )
      {
        table.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行井号为空，跳过该行" )
                                 .arg( fileName, sheet.name )
                                 .arg( displayRow ) );
        continue;
      }
      const QString well = canonicalWellName( rawName );
      if ( !hasX || !hasY )
      {
        table.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行井 %4 的 X/Y 非数值（X=\"%5\", Y=\"%6\"），跳过该行" )
                                 .arg( fileName, sheet.name )
                                 .arg( displayRow )
                                 .arg( well, valueAt( row, xColumn ), valueAt( row, yColumn ) ) );
        continue;
      }
      if ( firstRowOfWell.contains( well ) )
      {
        table.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行井 %4 重复（首次出现在第 %5 行），保留首个" )
                                 .arg( fileName, sheet.name )
                                 .arg( displayRow )
                                 .arg( well )
                                 .arg( firstRowOfWell.value( well ) ) );
        continue;
      }
      firstRowOfWell.insert( well, displayRow );
      table.coordinates.append( WellCoordinate{ well, x, y } );
    }
    table.ok = true;
    return table;
  }
  table.error = QStringLiteral( "%1：没有同时含「井号」「X」「Y」三列的工作表" ).arg( fileName );
  return table;
}

IntervalRow readIntervalRow( const QString &path, const QString &sheetName, const QString &intervalName )
{
  IntervalRow result;
  result.sheetName = sheetName;
  const WorkbookReadResult workbook = readWorkbook( path );
  result.issues = workbook.issues;
  if ( !workbook.ok )
  {
    result.error = workbook.error;
    return result;
  }
  const QString fileName = QFileInfo( path ).fileName();
  const WorkbookSheet *found = nullptr;
  for ( const WorkbookSheet &sheet : workbook.sheets )
  {
    if ( sheet.name == sheetName )
    {
      found = &sheet;
      break;
    }
  }
  if ( !found )
  {
    result.error = QStringLiteral( "%1：没有工作表「%2」" ).arg( fileName, sheetName );
    return result;
  }
  const int intervalColumn = headerIndex( found->headers, QStringLiteral( "层号" ) );
  if ( intervalColumn < 0 )
  {
    result.error = QStringLiteral( "%1：工作表「%2」表头没有「层号」列" ).arg( fileName, sheetName );
    return result;
  }
  // 扫完整张表再判：层号重复是**多义**（调用方指名要的那一行可能正是后面那次），
  // 不能悄悄取首次出现——如实报歧义并给出全部候选行号。
  QVector<int> matchingRows;
  for ( int i = 0; i < found->rows.size(); ++i )
  {
    if ( valueAt( found->rows.at( i ), intervalColumn ) == intervalName )
      matchingRows.append( i ); // 存索引；报告时转换为物理行号
  }
  if ( matchingRows.isEmpty() )
  {
    result.error = QStringLiteral( "%1：工作表「%2」没有层号 %3" ).arg( fileName, sheetName, intervalName );
    return result;
  }
  if ( matchingRows.size() > 1 )
  {
    QStringList rowText;
    for ( int row : matchingRows )
      rowText << QString::number( found->rowNumbers.value( row, row + found->headerRowNumber + 1 ) );
    result.error = QStringLiteral( "%1：工作表「%2」层号 %3 出现 %4 次（第 %5 行），无法确定唯一层段行" )
                       .arg( fileName, sheetName, intervalName )
                       .arg( matchingRows.size() )
                       .arg( rowText.join( QStringLiteral( "、" ) ) );
    return result;
  }
  result.headers = found->headers;
  result.values = found->rows.at( matchingRows.first() );
  result.rowNumber = found->rowNumbers.value( matchingRows.first(), matchingRows.first() + found->headerRowNumber + 1 );
  result.ok = true;
  return result;
}

bool intervalRowNumber( const IntervalRow &row, const QString &field, double *value, QString *error )
{
  const int column = headerIndex( row.headers, field );
  if ( column < 0 )
  {
    if ( error )
      *error = QStringLiteral( "工作表「%1」第 %2 行的表头没有「%3」列" ).arg( row.sheetName ).arg( row.rowNumber ).arg( field );
    return false;
  }
  const QString raw = valueAt( row.values, column );
  if ( raw.isEmpty() )
  {
    if ( error )
      *error = QStringLiteral( "工作表「%1」第 %2 行字段「%3」为空" ).arg( row.sheetName ).arg( row.rowNumber ).arg( field );
    return false;
  }
  if ( !parseNumericCell( raw, value ) )
  {
    if ( error )
      *error = QStringLiteral( "工作表「%1」第 %2 行字段「%3」不是数值：\"%4\"" )
                   .arg( row.sheetName )
                   .arg( row.rowNumber )
                   .arg( field, raw );
    return false;
  }
  return true;
}

// ---- 方向67：曲线统计与因素候选发现 ----

namespace
{

// 深度列口径：表头含「深度」的首列（顶深/底深/深度都算），不进曲线统计。
int depthColumnIndex( const QStringList &headers )
{
  // PW-110：优先以「深度」开头的列（深度/深度(m)），其次才是顶深/底深等包含列。
  int contains = -1;
  for ( int i = 0; i < headers.size(); ++i )
  {
    const QString h = headers.at( i ).trimmed();
    if ( h.startsWith( QStringLiteral( "深度" ) ) )
      return i;
    if ( contains < 0 && h.contains( QStringLiteral( "深度" ) ) )
      contains = i;
  }
  return contains;
}

} // namespace

CurveSheetStats curveSheetStatistics( const WorkbookSheet &sheet, int minCurveRows )
{
  CurveSheetStats stats;
  stats.sheetName = sheet.name;
  stats.minCurveRows = std::max( 1, minCurveRows );
  if ( sheet.headers.isEmpty() )
  {
    stats.error = QStringLiteral( "工作表「%1」没有表头" ).arg( sheet.name );
    return stats;
  }
  const int depthColumn = depthColumnIndex( sheet.headers );
  if ( depthColumn >= 0 )
  {
    stats.depthColumn = sheet.headers.at( depthColumn );
  }
  else
  {
    stats.issues.append( QStringLiteral( "表头不含「深度」列，深度区间不可用" ) );
  }

  // 行对齐的深度序列（无深度列/空或非数值行 → NaN），供各列深度区间配对。
  std::vector<double> depthByRow;
  if ( depthColumn >= 0 )
  {
    depthByRow.reserve( static_cast<std::size_t>( sheet.rows.size() ) );
    for ( const QStringList &row : sheet.rows )
    {
      const QString raw = depthColumn < row.size() ? row.at( depthColumn ) : QString();
      double value = 0;
      depthByRow.push_back( !raw.trimmed().isEmpty() && parseNumericCell( raw, &value )
                                ? value
                                : std::numeric_limits<double>::quiet_NaN() );
    }
  }

  for ( int column = 0; column < sheet.headers.size(); ++column )
  {
    if ( column == depthColumn )
      continue;
    int badCells = 0;
    std::vector<double> values;
    std::vector<std::size_t> rowIndexes; // values[k] 来自 sheet.rows 的下标（深度配对用）
    for ( std::size_t r = 0; r < sheet.rows.size(); ++r )
    {
      const QString raw =
          column < sheet.rows[r].size() ? sheet.rows[r].at( column ) : QString();
      if ( raw.trimmed().isEmpty() )
        continue;
      double value = 0;
      if ( parseNumericCell( raw, &value ) )
      {
        values.push_back( value );
        rowIndexes.push_back( r );
      }
      else
      {
        ++badCells;
      }
    }
    if ( static_cast<int>( values.size() ) < stats.minCurveRows )
    {
      if ( !values.empty() || badCells > 0 )
        stats.issues.append( QStringLiteral( "列「%1」数值行数 %2 不足 %3，不进曲线统计（坏单元格 %4 个）" )
                                 .arg( sheet.headers.at( column ) )
                                 .arg( values.size() )
                                 .arg( stats.minCurveRows )
                                 .arg( badCells ) );
      continue;
    }
    CurveColumnStats columnStats;
    columnStats.name = sheet.headers.at( column );
    columnStats.rowCount = static_cast<int>( values.size() );
    columnStats.badCells = badCells;
    std::vector<double> sorted = values;
    std::sort( sorted.begin(), sorted.end() );
    columnStats.min = sorted.front();
    columnStats.max = sorted.back();
    columnStats.median = sorted.size() % 2 == 1
                             ? sorted[sorted.size() / 2]
                             : 0.5 * ( sorted[sorted.size() / 2 - 1] + sorted[sorted.size() / 2] );
    double sum = 0;
    for ( double value : values )
      sum += value;
    columnStats.mean = sum / static_cast<double>( values.size() );
    if ( depthColumn >= 0 )
    {
      double depthMin = std::numeric_limits<double>::max();
      double depthMax = std::numeric_limits<double>::lowest();
      bool anyDepth = false;
      for ( std::size_t k = 0; k < rowIndexes.size(); ++k )
      {
        const double depth = depthByRow[rowIndexes[k]];
        if ( !std::isfinite( depth ) )
          continue;
        depthMin = std::min( depthMin, depth );
        depthMax = std::max( depthMax, depth );
        anyDepth = true;
      }
      columnStats.hasDepth = anyDepth;
      columnStats.depthMin = depthMin;
      columnStats.depthMax = depthMax;
    }
    stats.columns.append( columnStats );
  }
  if ( stats.columns.isEmpty() )
    stats.issues.append( QStringLiteral( "工作表「%1」没有可统计的曲线列" ).arg( sheet.name ) );
  stats.ok = true;
  return stats;
}

FactorDiscovery discoverFactorCandidates( const WorkbookSheet &sheet, double minAbsCorrelation,
                                          int minPairedRows, int minCurveRows )
{
  FactorDiscovery discovery;
  if ( !( minAbsCorrelation >= 0 && minAbsCorrelation <= 1 ) )
  {
    discovery.error = QStringLiteral( "minAbsCorrelation 必须在 [0,1]" );
    return discovery;
  }
  const int minRows = std::max( 1, minCurveRows );
  if ( sheet.headers.isEmpty() )
  {
    discovery.error = QStringLiteral( "工作表「%1」没有表头" ).arg( sheet.name );
    return discovery;
  }
  const int depthColumn = depthColumnIndex( sheet.headers );

  // 预算闸：本函数按 表头列数×行数 稠密分配序列（每格 8 字节），而读取期的
  // kMaxWorkbookCells 按每行实际宽度扣减——宽表头 + 窄数据行可绕过读取预算
  // 触发 GB 级分配。沿用同一总量闸拒绝此类工作表。
  if ( qint64( sheet.headers.size() ) * qint64( sheet.rows.size() ) > kMaxWorkbookCells )
  {
    discovery.error = QStringLiteral( "工作表「%1」表头列数×行数（%2×%3）超出 %4 格预算，无法评估因素候选" )
                          .arg( sheet.name )
                          .arg( sheet.headers.size() )
                          .arg( sheet.rows.size() )
                          .arg( kMaxWorkbookCells );
    return discovery;
  }

  // 行对齐数值序列（NaN = 空单元格/非数值）；曲线列 = 有限值行数 ≥ minRows 且
  // 不是深度列（与 curveSheetStatistics 的曲线列判定同口径）。
  std::vector<int> curveColumns;
  std::vector<std::vector<double>> seriesByColumn( static_cast<std::size_t>( sheet.headers.size() ) );
  for ( int column = 0; column < sheet.headers.size(); ++column )
  {
    if ( column == depthColumn )
      continue;
    std::vector<double> &series = seriesByColumn[static_cast<std::size_t>( column )];
    series.assign( static_cast<std::size_t>( sheet.rows.size() ),
                   std::numeric_limits<double>::quiet_NaN() );
    int finite = 0;
    for ( std::size_t r = 0; r < sheet.rows.size(); ++r )
    {
      const QString raw = column < sheet.rows[r].size() ? sheet.rows[r].at( column ) : QString();
      double value = 0;
      if ( !raw.trimmed().isEmpty() && parseNumericCell( raw, &value ) )
      {
        series[r] = value;
        ++finite;
      }
    }
    if ( finite >= minRows )
      curveColumns.push_back( column );
  }
  if ( curveColumns.size() < 2 )
  {
    discovery.ok = true;
    discovery.notes.append( QStringLiteral( "曲线列不足两列，无候选可评估" ) );
    return discovery;
  }

  // Pearson 两遍法（先均值，后方差/协方差）；常数列相关无定义，如实跳过计数。
  const auto pearson = []( const std::vector<double> &a, const std::vector<double> &b, int *paired,
                           bool *degenerate ) -> double {
    double sumA = 0, sumB = 0;
    int n = 0;
    for ( std::size_t r = 0; r < a.size(); ++r )
    {
      if ( std::isfinite( a[r] ) && std::isfinite( b[r] ) )
      {
        sumA += a[r];
        sumB += b[r];
        ++n;
      }
    }
    *paired = n;
    if ( n < 3 )
    {
      *degenerate = true;
      return 0;
    }
    const double meanA = sumA / n;
    const double meanB = sumB / n;
    double cov = 0, varA = 0, varB = 0;
    for ( std::size_t r = 0; r < a.size(); ++r )
    {
      if ( !( std::isfinite( a[r] ) && std::isfinite( b[r] ) ) )
        continue;
      cov += ( a[r] - meanA ) * ( b[r] - meanB );
      varA += ( a[r] - meanA ) * ( a[r] - meanA );
      varB += ( b[r] - meanB ) * ( b[r] - meanB );
    }
    if ( varA <= 0 || varB <= 0 )
    {
      *degenerate = true;
      return 0;
    }
    *degenerate = false;
    return std::clamp( cov / std::sqrt( varA * varB ), -1.0, 1.0 );
  };

  for ( std::size_t i = 0; i + 1 < curveColumns.size(); ++i )
  {
    for ( std::size_t j = i + 1; j < curveColumns.size(); ++j )
    {
      const int columnA = curveColumns[i];
      const int columnB = curveColumns[j];
      ++discovery.pairsConsidered;
      int paired = 0;
      bool degenerate = false;
      const double r = pearson( seriesByColumn[static_cast<std::size_t>( columnA )],
                                seriesByColumn[static_cast<std::size_t>( columnB )], &paired,
                                &degenerate );
      if ( degenerate )
      {
        ++discovery.pairsSkippedDegenerate;
        continue;
      }
      if ( paired < minPairedRows )
      {
        ++discovery.pairsSkippedSparse;
        continue;
      }
      if ( std::fabs( r ) < minAbsCorrelation )
        continue;
      FactorCandidate candidate;
      const QString nameA = sheet.headers.at( columnA );
      const QString nameB = sheet.headers.at( columnB );
      if ( nameA <= nameB )
      {
        candidate.columnA = nameA;
        candidate.columnB = nameB;
      }
      else
      {
        candidate.columnA = nameB;
        candidate.columnB = nameA;
      }
      candidate.correlation = r;
      candidate.pairedRows = paired;
      discovery.candidates.append( candidate );
    }
  }
  // |r| 降序；同 |r| 按列名字典序（稳定可复现）。
  std::sort( discovery.candidates.begin(), discovery.candidates.end(),
             []( const FactorCandidate &a, const FactorCandidate &b ) {
               if ( std::fabs( a.correlation ) != std::fabs( b.correlation ) )
                 return std::fabs( a.correlation ) > std::fabs( b.correlation );
               if ( a.columnA != b.columnA )
                 return a.columnA < b.columnA;
               return a.columnB < b.columnB;
             } );
  discovery.ok = true;
  return discovery;
}

} // namespace paleo::io

