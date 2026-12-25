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

// 层：数据
namespace paleo::io
{
namespace
{

const QString kSsNs = QStringLiteral( "urn:schemas-microsoft-com:office:spreadsheet" );
const QString kMainNs = QStringLiteral( "http://schemas.openxmlformats.org/spreadsheetml/2006/main" );
const QString kRelNs = QStringLiteral( "http://schemas.openxmlformats.org/package/2006/relationships" );
const QString kOfficeRelNs =
    QStringLiteral( "http://schemas.openxmlformats.org/officeDocument/2006/relationships" );

// 去掉尾部空列（上游 _normalize_header_row）。
QStringList normalizeHeaderRow( QStringList values )
{
  for ( QString &value : values )
    value = value.trimmed();
  while ( !values.isEmpty() && values.last().isEmpty() )
    values.removeLast();
  return values;
}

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

void padTo( QStringList *values, int size )
{
  while ( values->size() < size )
    values->append( QString() );
}

// 读取元素文本并**包含子元素**：SpreadsheetML/Excel 的富文本与批注会在
// Data/si 里嵌 Font/r/t 等子节点，Qt 默认的 ErrorOnUnexpectedElement 会让
// reader 进入 error 态，外层循环随之退出——整表剩余行会静默消失。
QString readCellText( QXmlStreamReader &reader )
{
  return reader.readElementText( QXmlStreamReader::IncludeChildElements );
}

// 表头行判定：至少有一个非空白单元格（显式循环，不依赖正则重载的行为差异）。
bool rowHasAnyText( const QStringList &values )
{
  for ( const QString &value : values )
  {
    if ( !value.trimmed().isEmpty() )
      return true;
  }
  return false;
}

QString cellText( const QString &raw )
{
  return raw.trimmed();
}

// ---- SpreadsheetML 2003 ----

WorkbookReadResult readSpreadsheetMl( const QString &path, QXmlStreamReader &reader,
                                     const SpreadsheetMlRowVisitor &visitor = {},
                                     qint64 cellLimit = kMaxWorkbookCells,
                                     const ReadCancelCheck &cancel = {} )
{
  WorkbookReadResult result;
  result.path = path;
  result.format = QStringLiteral( "spreadsheetml" );
  const auto cancelledOut = [&]() {
    result.cancelled = true;
    result.error = QStringLiteral( "已取消读取：%1" ).arg( path );
    return result;
  };

  WorkbookSheet sheet;
  bool inSheet = false;
  bool inRow = false;
  int rowNumber = 0;
  int nextColumn = 0;
  QStringList row;
  bool rowHasError = false;
  std::bitset<kMaxColumns> usedColumns;
  qint64 cellBudget = cellLimit;
  bool visitorOk = true;
  const QString source = QStringLiteral( "工作簿 %1" ).arg( path );
  const auto finishRow = [&]() {
    if ( !inRow )
      return;
    if ( rowHasError ) cellBudget -= row.size(); // IO-03-F02：错误行同样扣预算，防 16384 列绕过
    if ( !rowHasError )
    {
      if ( sheet.headers.isEmpty() )
      {
        if ( rowHasAnyText( row ) )
        {
          sheet.headers = normalizeHeaderRow( row );
          sheet.headerRowNumber = rowNumber;
          cellBudget -= sheet.headers.size();
          if (visitor) visitorOk = visitor(sheet.name, sheet.headers, row, rowNumber, true);
        }
      }
      else
      {
        if (visitor) visitorOk = visitor(sheet.name, sheet.headers, row, rowNumber, false);
        else {
          sheet.rows.append( row );
          sheet.rowNumbers.append( rowNumber );
        }
        cellBudget -= row.size();
      }
    }
    row.clear();
    rowHasError = false;
    usedColumns.reset();
    inRow = false;
  };
  const auto finishSheet = [&]() {
    finishRow();
    if ( inSheet )
    {
      if ( sheet.headers.isEmpty() )
        result.issues.append( QStringLiteral( "%1：工作表「%2」没有表头行" )
                                  .arg( QFileInfo( path ).fileName(), sheet.name ) );
      result.sheets.append( sheet );
    }
    sheet = WorkbookSheet();
    inSheet = false;
  };
  while ( !reader.atEnd() )
  {
    if (!visitorOk) { result.error = QStringLiteral("工作表行读取被调用方拒绝"); return result; }
    if ( cellBudget < 0 )
    {
      result.error = QStringLiteral( "工作簿累计单元格超预算（%1）——文件疑似畸形，整簿拒收" )
                         .arg( cellLimit );
      return result;
    }
    // P1-W5：行粒度协作取消——大表整读可被叫停，取消不冒充解析失败。
    if ( cancel && cancel() )
      return cancelledOut();
    const QXmlStreamReader::TokenType token = reader.readNext();
    // L-07（#1023 经 xmlsafe 统一）：第三方工作簿的 DTD/内部实体声明拒收
    //——QXmlStreamReader 会展开内部实体（billion laughs 可把数十 KB 声明
    // 展开成 GB 级文本）。合法 SpreadsheetML 不带 DTD；令牌级捕获不依赖
    // 头部嗅探、任意位置可命中。
    if ( xmlsafe::rejectDtdToken( token, source, &result.error ) )
      return result;
    if ( token == QXmlStreamReader::StartElement )
    {
      const QStringView name = reader.name();
      if ( name == QLatin1String( "Worksheet" ) )
      {
        finishSheet();
        inSheet = true;
        rowNumber = 0; // 行号按工作表重置：issues 的「第 N 行」永远是本表内行号
        sheet.name = reader.attributes().value( kSsNs, QStringLiteral( "Name" ) ).toString();
        if ( sheet.name.isEmpty() )
          sheet.name = QStringLiteral( "Sheet%1" ).arg( result.sheets.size() + 1 );
      }
      else if ( inSheet && name == QLatin1String( "Row" ) )
      {
        finishRow();
        inRow = true;
        ++rowNumber;
        nextColumn = 1;
        const QStringView index = reader.attributes().value( kSsNs, QStringLiteral( "Index" ) );
        if ( !index.isEmpty() )
        {
          bool ok = false;
          const int value = index.toInt( &ok );
          if ( !ok || value < 1 )
          {
            result.issues.append( QStringLiteral( "工作表「%1」第 %2 行：ss:Index=%3 不是正整数，整行跳过" )
                                      .arg( sheet.name )
                                      .arg( rowNumber )
                                      .arg( index.toString() ) );
            rowHasError = true;
          }
          else if ( value > kMaxRows )
          {
            result.issues.append( QStringLiteral( "工作表「%1」第 %2 行：ss:Index=%3 超过行上限 %4，整行跳过" )
                                      .arg( sheet.name )
                                      .arg( rowNumber )
                                      .arg( value )
                                      .arg( kMaxRows ) );
            rowHasError = true;
          }
          else
          {
            rowNumber = value;
          }
        }
      }
      else if ( inSheet && inRow && name == QLatin1String( "Cell" ) )
      {
        int column = nextColumn;
        bool cellOk = true;
        const auto attributes = reader.attributes();
        const QStringView index = attributes.value( kSsNs, QStringLiteral( "Index" ) );
        if ( !index.isEmpty() )
        {
          bool ok = false;
          const int value = index.toInt( &ok );
          if ( !ok || value < 1 )
          {
            result.issues.append( QStringLiteral( "工作表「%1」第 %2 行：ss:Index=%3 不是正整数，该单元格跳过" )
                                      .arg( sheet.name )
                                      .arg( rowNumber )
                                      .arg( index.toString() ) );
            cellOk = false;
          }
          else if ( value > kMaxColumns )
          {
            result.issues.append( QStringLiteral( "工作表「%1」第 %2 行：ss:Index=%3 超过列上限 %4，该单元格跳过" )
                                      .arg( sheet.name )
                                      .arg( rowNumber )
                                      .arg( value )
                                      .arg( kMaxColumns ) );
            cellOk = false;
          }
          else
          {
            column = value;
          }
        }
        int span = 0;
        const QStringView merge = attributes.value( kSsNs, QStringLiteral( "MergeAcross" ) );
        if ( !merge.isEmpty() )
        {
          bool ok = false;
          const int value = merge.toInt( &ok );
          if ( !ok || value < 0 )
          {
            result.issues.append( QStringLiteral( "工作表「%1」第 %2 行：ss:MergeAcross=%3 不是非负整数，按 0 处理" )
                                      .arg( sheet.name )
                                      .arg( rowNumber )
                                      .arg( merge.toString() ) );
          }
          else
          {
            span = value;
          }
        }
        if ( column < 1 || column > kMaxColumns || usedColumns.test( column - 1 ) )
        {
          result.issues.append( QCoreApplication::translate( "OutsourceWorkbook", "工作表「%1」第 %2 行列 %3 重复或越界，该格跳过" )
                                    .arg( sheet.name ).arg( rowNumber ).arg( column ) );
          cellOk = false;
        }
        if ( span > 0 && span > kMaxColumns - column )
        {
          result.issues.append( QStringLiteral( "工作表「%1」第 %2 行：合并跨度 %3 超过列上限 %4，按不合并处理" )
                                    .arg( sheet.name )
                                    .arg( rowNumber )
                                    .arg( span )
                                    .arg( kMaxColumns ) );
          span = 0;
        }
        if ( cellOk && span > 0 && column < nextColumn )
          for ( int merged = column + 1; merged <= column + span; ++merged )
            if ( usedColumns.test( merged - 1 ) )
            {
              result.issues.append( QCoreApplication::translate( "OutsourceWorkbook", "工作表「%1」第 %2 行合并范围覆盖已有列 %3，该格跳过" )
                                        .arg( sheet.name ).arg( rowNumber ).arg( merged ) );
              cellOk = false;
              break;
            }
        QString text;
        while ( !reader.atEnd() )
        {
          const QXmlStreamReader::TokenType inner = reader.readNext();
          if ( inner == QXmlStreamReader::StartElement && reader.name() == QLatin1String( "Data" ) )
          {
            text = cellText( readCellText( reader ) );
            break;
          }
          if ( inner == QXmlStreamReader::EndElement && reader.name() == QLatin1String( "Cell" ) )
            break;
        }
        if ( cellOk )
        {
          padTo( &row, column + span );
          row[column - 1] = text;
          for ( int merged = column; merged <= column + span; ++merged )
            usedColumns.set( merged - 1 );
          nextColumn = std::max( nextColumn, column + span + 1 );
        }
      }
    }
    else if ( token == QXmlStreamReader::EndElement )
    {
      const QStringView name = reader.name();
      if ( name == QLatin1String( "Row" ) )
        finishRow();
      else if ( name == QLatin1String( "Worksheet" ) )
        finishSheet();
    }
  }
  finishSheet();
  if (!visitorOk || cellBudget < 0) {
    result.error = QStringLiteral("工作簿行读取失败或累计单元格超预算");
    return result;
  }
  if ( reader.hasError() )
  {
    result.error = xmlsafe::parseErrorMessage( reader, path ); // P1-W3：含源与行列
    return result;
  }
  if ( result.sheets.isEmpty() )
  {
    result.error = QStringLiteral( "没有找到 Worksheet 工作簿节点（不是 SpreadsheetML 工作簿）" );
    return result;
  }
  result.ok = true;
  return result;
}

// ---- OOXML（.xlsx）----

// P1-W4：OOXML 辅助部件读取结果——区分「完整成功（允许合法空集合）」与
// 「部件在场但 XML 损坏/含 DTD」。后者不能冒充空集合或部分集合：坏 rels
// 会以「每张表 r:id 没有目标」的症状级文案出现，坏 sharedStrings 会把整列
// 单元格当越界置空，坏 styles 会静默改变日期/数值解释。部件缺失（包里没
// 有该条目）不经过这里——由 readZipEntry 的 false 分支按「合法缺失」处理。
template <typename T>
struct PartResult
{
  bool ok = false;
  QString error; // 解析失败/DTD：含部件名与行列，不回显原始内容
  T value{};
};

// P1-W4 统一部件读取口径：收集循环内做 DTD 令牌检查（#1023），循环结束
// 检查 hasError——两者都把「在场但坏」如实报成部件级失败，而不是把已收
// 集到的部分集合当完整结果交回。
PartResult<QHash<QString, QString>> readRelationships( const QByteArray &bytes )
{
  PartResult<QHash<QString, QString>> out;
  const QString part = QStringLiteral( "xl/_rels/workbook.xml.rels" );
  QXmlStreamReader reader( bytes );
  while ( !reader.atEnd() )
  {
    const QXmlStreamReader::TokenType token = reader.readNext();
    if ( xmlsafe::rejectDtdToken( token, part, &out.error ) )
      return out;
    if ( token == QXmlStreamReader::StartElement &&
         reader.name() == QLatin1String( "Relationship" ) &&
         ( reader.namespaceUri() == kRelNs || reader.namespaceUri().isEmpty() ) )
    {
      const QString id = reader.attributes().value( QStringLiteral( "Id" ) ).toString();
      QString target = reader.attributes().value( QStringLiteral( "Target" ) ).toString();
      // P1-W4：外部关系（链接工作簿/图片/URL）不是归档成员——不解析成
      // 工作表目标（不触发网络/本地文件读取），用它的表在下面按
      // 「r:id 没有对应目标」如实报因。
      const QString mode = reader.attributes().value( QStringLiteral( "TargetMode" ) ).toString();
      if ( mode.compare( QLatin1String( "External" ), Qt::CaseInsensitive ) == 0 )
        continue;
      if ( target.startsWith( QLatin1Char( '/' ) ) )
        target = target.mid( 1 );
      else if ( !target.startsWith( QLatin1String( "xl/" ) ) )
        target = QStringLiteral( "xl/" ) + target;
      if ( !id.isEmpty() && !target.isEmpty() )
        out.value.insert( id, target );
    }
  }
  if ( reader.hasError() )
  {
    out.error = xmlsafe::parseErrorMessage( reader, part );
    return out;
  }
  out.ok = true; // 合法空 rels 也算完整成功
  return out;
}

PartResult<QVector<QString>> readSharedStrings( const QByteArray &bytes )
{
  PartResult<QVector<QString>> out;
  const QString part = QStringLiteral( "xl/sharedStrings.xml" );
  QXmlStreamReader reader( bytes );
  QString current;
  bool inItem = false;
  while ( !reader.atEnd() )
  {
    const QXmlStreamReader::TokenType token = reader.readNext();
    if ( xmlsafe::rejectDtdToken( token, part, &out.error ) )
      return out;
    if ( token == QXmlStreamReader::StartElement )
    {
      const QString name = reader.name().toString();
      if ( name == QLatin1String( "si" ) )
      {
        inItem = true;
        current.clear();
      }
      else if ( inItem && name == QLatin1String( "rPh" ) )
      {
        // PW-141：注音（振假名/拼音）run 不属于单元格文本——整段跳过。
        reader.skipCurrentElement();
      }
      else if ( inItem && name == QLatin1String( "t" ) )
      {
        current += readCellText( reader ); // 富文本 <r><t> 串接
      }
    }
    else if ( token == QXmlStreamReader::EndElement && reader.name() == QLatin1String( "si" ) )
    {
      out.value.append( current );
      inItem = false;
    }
  }
  if ( reader.hasError() )
  {
    out.error = xmlsafe::parseErrorMessage( reader, part );
    return out;
  }
  out.ok = true;
  return out;
}

// PW-141：numFmt 是否日期/时间格式。内置 14-22、27-36、45-47、50-58；自定义
// 格式码去掉引号串、[..] 段与转义后含 y/m/d/h/s 记日期。
bool isDateFormatCode( const QString &code )
{
  QString stripped;
  bool inQuote = false;
  bool inBracket = false;
  for ( int i = 0; i < code.size(); ++i )
  {
    const QChar c = code.at( i );
    if ( inQuote ) { if ( c == QLatin1Char( '"' ) ) inQuote = false; continue; }
    if ( inBracket ) { if ( c == QLatin1Char( ']' ) ) inBracket = false; continue; }
    if ( c == QLatin1Char( '"' ) ) { inQuote = true; continue; }
    if ( c == QLatin1Char( '[' ) ) { inBracket = true; continue; }
    if ( c == QLatin1Char( '\\' ) || c == QLatin1Char( '_' ) || c == QLatin1Char( '*' ) ) { ++i; continue; }
    stripped += c.toLower();
  }
  for ( const QChar c : stripped )
    if ( c == QLatin1Char( 'y' ) || c == QLatin1Char( 'm' ) || c == QLatin1Char( 'd' ) ||
         c == QLatin1Char( 'h' ) || c == QLatin1Char( 's' ) )
      return true;
  return false;
}

bool isBuiltinDateFormat( int id )
{
  return ( id >= 14 && id <= 22 ) || ( id >= 27 && id <= 36 ) || ( id >= 45 && id <= 47 ) ||
         ( id >= 50 && id <= 58 );
}

// xl/styles.xml → 每个 cellXfs 下标是否日期样式。
PartResult<QVector<bool>> readDateStyles( const QByteArray &bytes )
{
  PartResult<QVector<bool>> out;
  const QString part = QStringLiteral( "xl/styles.xml" );
  QHash<int, bool> customDate;
  QXmlStreamReader reader( bytes );
  bool inCellXfs = false;
  while ( !reader.atEnd() )
  {
    const QXmlStreamReader::TokenType token = reader.readNext();
    if ( xmlsafe::rejectDtdToken( token, part, &out.error ) )
      return out;
    if ( token == QXmlStreamReader::StartElement )
    {
      const QStringView name = reader.name();
      if ( name == QLatin1String( "numFmt" ) )
        customDate.insert( reader.attributes().value( QStringLiteral( "numFmtId" ) ).toInt(),
                           isDateFormatCode( reader.attributes().value( QStringLiteral( "formatCode" ) ).toString() ) );
      else if ( name == QLatin1String( "cellXfs" ) )
        inCellXfs = true;
      else if ( inCellXfs && name == QLatin1String( "xf" ) )
      {
        const int id = reader.attributes().value( QStringLiteral( "numFmtId" ) ).toInt();
        out.value.append( customDate.contains( id ) ? customDate.value( id ) : isBuiltinDateFormat( id ) );
      }
    }
    else if ( token == QXmlStreamReader::EndElement && reader.name() == QLatin1String( "cellXfs" ) )
      inCellXfs = false;
  }
  if ( reader.hasError() )
  {
    out.error = xmlsafe::parseErrorMessage( reader, part );
    return out;
  }
  out.ok = true;
  return out;
}

// Excel 序列日 → ISO 文本（整数日 yyyy-MM-dd；带小数加 HH:mm:ss）。1900 系
// 含 1900-02-29 闰年 bug：serial ≥ 61 减一天；1904 系从 1904-01-01 起算。
QString excelSerialToIso( double serial, bool date1904 )
{
  if ( !std::isfinite( serial ) || serial < 0 || serial > 2958465.0 )
    return QString();
  qint64 days = static_cast<qint64>( std::floor( serial ) );
  const double frac = serial - static_cast<double>( days );
  QDate base;
  if ( date1904 )
    base = QDate( 1904, 1, 1 );
  else
  {
    base = QDate( 1899, 12, 31 );
    if ( days >= 61 )
      --days;
  }
  const QDate d = base.addDays( days );
  const int secs = static_cast<int>( std::llround( frac * 86400.0 ) );
  if ( secs <= 0 )
    return d.toString( Qt::ISODate );
  if ( secs >= 86400 )
    return d.addDays( 1 ).toString( Qt::ISODate );
  return d.toString( Qt::ISODate ) + QLatin1Char( ' ' ) + QTime( 0, 0 ).addSecs( secs ).toString( QStringLiteral( "HH:mm:ss" ) );
}

// "BC12" → 列号（1 基）；引用非法返回 -1。
int columnIndexFromRef( const QString &ref, int *rowNumber )
{
  static const QRegularExpression pattern( QStringLiteral( "^([A-Za-z]{1,3})([1-9][0-9]{0,6})$" ) );
  const auto match = pattern.match( ref );
  if ( !match.hasMatch() )
    return -1;
  bool ok = false;
  const int row = match.captured( 2 ).toInt( &ok );
  if ( !ok || row > kMaxRows )
    return -1;
  int index = 0;
  for ( const QChar &character : match.captured( 1 ).toUpper() )
    index = index * 26 + character.unicode() - 'A' + 1;
  if ( rowNumber )
    *rowNumber = row;
  return index;
}

// 同一个内存 ZIP 读面解 OOXML 包（不落临时文件、不依赖 QMimeDatabase）。
// PW-074：目录只列一次（ZipListResult），逐条按已列条目解压。
bool readZipEntry( const QByteArray &archive, const ZipListResult &listing, const QString &entry,
                   QByteArray *bytes, QString *error )
{
  if ( !listing.ok )
  {
    if ( error )
      *error = listing.error;
    return false;
  }
  const ZipEntry *item = listing.entry( entry );
  if ( !item )
  {
    if ( error )
      *error = QStringLiteral( "ZIP 内没有条目：%1" ).arg( entry );
    return false;
  }
  return zipExtractEntry( archive, *item, bytes, error );
}

WorkbookReadResult readXlsx( const QString &path, const QByteArray &provided = {}, int rowLimit = -1,
                             bool *limited = nullptr, const ReadCancelCheck &cancel = {} )
{
  WorkbookReadResult result;
  result.path = path;
  result.format = QStringLiteral( "xlsx" );
  const QString fileName = QFileInfo( path ).fileName();
  const auto cancelledOut = [&]() {
    result.cancelled = true;
    result.error = QStringLiteral( "已取消读取：%1" ).arg( path );
    return result;
  };

  QString archiveError;
  const QByteArray archive = provided.isEmpty() ? zipReadArchive( path, &archiveError ) : provided;
  if ( archive.isEmpty() )
  {
    result.error = QStringLiteral( "%1 不是 OOXML 工作簿：%2" )
                       .arg( fileName, archiveError.isEmpty() ? QStringLiteral( "无法读取包" ) : archiveError );
    return result;
  }
  const ZipListResult listing = zipListBytes( archive );
  QByteArray workbookBytes;
  QString entryError;
  if ( !readZipEntry( archive, listing, QStringLiteral( "xl/workbook.xml" ), &workbookBytes, &entryError ) )
  {
    result.error = QStringLiteral( "%1 不是 OOXML 工作簿：%2" ).arg( fileName, entryError );
    return result;
  }
  // P1-W4：三个辅助部件「在场但损坏」→ 整簿拒收（文件级失败），不冒充
  // 空集合/部分集合：rels 坏则工作表定位不可信；sharedStrings 坏则整批
  // 字符串格会被当越界置空；styles 坏则日期/数值解释静默改变。部件缺失
  // 仍按原语义（rels 缺失记 issue，sharedStrings/styles 缺失按空表用）。
  QByteArray relBytes;
  QString relError;
  const bool hasRelationships =
      readZipEntry( archive, listing, QStringLiteral( "xl/_rels/workbook.xml.rels" ), &relBytes, &relError );
  QHash<QString, QString> relationships;
  if ( hasRelationships )
  {
    const PartResult<QHash<QString, QString>> rels = readRelationships( relBytes );
    if ( !rels.ok )
    {
      result.error = QStringLiteral( "%1：%2——无法可靠定位工作表，整簿拒收" ).arg( fileName, rels.error );
      return result;
    }
    relationships = rels.value;
  }
  else
  {
    // 根因单独列一条：否则后面只剩「每张表 r:id 没有目标」这种症状级文案。
    result.issues.append(
        QStringLiteral( "%1：读不到 xl/_rels/workbook.xml.rels（%2），无法定位工作表" ).arg( fileName, relError ) );
  }
  QByteArray sharedBytes;
  QString sharedError;
  const bool hasSharedStrings =
      readZipEntry( archive, listing, QStringLiteral( "xl/sharedStrings.xml" ), &sharedBytes, &sharedError );
  QVector<QString> sharedStrings;
  if ( hasSharedStrings )
  {
    const PartResult<QVector<QString>> shared = readSharedStrings( sharedBytes );
    if ( !shared.ok )
    {
      result.error = QStringLiteral( "%1：%2——共享字符串表不可信，整簿拒收" ).arg( fileName, shared.error );
      return result;
    }
    sharedStrings = shared.value;
  }

  // PW-141：日期样式表 + 1904 日期系，数值格按样式转 ISO 日期而非留序列号。
  QByteArray stylesBytes;
  QString stylesError;
  QVector<bool> dateStyles;
  if ( readZipEntry( archive, listing, QStringLiteral( "xl/styles.xml" ), &stylesBytes, &stylesError ) )
  {
    const PartResult<QVector<bool>> styles = readDateStyles( stylesBytes );
    if ( !styles.ok )
    {
      result.error = QStringLiteral( "%1：%2——日期样式不可信（数值格可能被静默换算），整簿拒收" )
                         .arg( fileName, styles.error );
      return result;
    }
    dateStyles = styles.value;
  }
  bool date1904 = false;

  QVector<QPair<QString, QString>> sheetTargets;
  {
    QXmlStreamReader reader( workbookBytes );
    while ( !reader.atEnd() )
    {
      const QXmlStreamReader::TokenType wbToken = reader.readNext();
      if ( xmlsafe::rejectDtdToken( wbToken, QStringLiteral( "%1：xl/workbook.xml" ).arg( fileName ),
                                    &result.error ) )
        return result;
      if ( wbToken == QXmlStreamReader::StartElement && reader.name() == QLatin1String( "workbookPr" ) )
      {
        const QString v = reader.attributes().value( QStringLiteral( "date1904" ) ).toString();
        date1904 = ( v == QLatin1String( "1" ) || v.compare( QLatin1String( "true" ), Qt::CaseInsensitive ) == 0 );
      }
      if ( wbToken == QXmlStreamReader::StartElement &&
           reader.name() == QLatin1String( "sheet" ) &&
           ( reader.namespaceUri() == kMainNs || reader.namespaceUri().isEmpty() ) )
      {
        const QString name = reader.attributes().value( QStringLiteral( "name" ) ).toString();
        const QString relId = reader.attributes().value( kOfficeRelNs, QStringLiteral( "id" ) ).toString();
        if ( relId.isEmpty() )
        {
          result.issues.append(
              QStringLiteral( "%1：工作表「%2」没有 r:id，无法定位 sheet XML" ).arg( fileName, name ) );
          continue;
        }
        const QString target = relationships.value( relId );
        if ( target.isEmpty() )
        {
          result.issues.append(
              QStringLiteral( "%1：工作表「%2」的 r:id=%3 在 rels 里没有对应目标" ).arg( fileName, name, relId ) );
          continue;
        }
        sheetTargets.append( { name.isEmpty() ? target : name, target } );
      }
    }
    if ( reader.hasError() )
    {
      result.error = xmlsafe::parseErrorMessage(
          reader, QStringLiteral( "%1：xl/workbook.xml" ).arg( fileName ) );
      return result;
    }
  }
  if ( sheetTargets.isEmpty() )
  {
    result.error = QStringLiteral( "%1：xl/workbook.xml 里没有工作表" ).arg( fileName );
    return result;
  }

  // R2-MF-01：xlsx 预算与 .xml 路径同口径——**整簿累计**（此前声明在 sheet
  // 循环内每表重置，多表恶意簿每表 pad 到 ~4M 格仍可 N×4M 放大驻留）。
  qint64 cellBudget = kMaxWorkbookCells; // FA-001：累计格数预算（列填充放大闸）
  for ( const QPair<QString, QString> &item : sheetTargets )
  {
    QByteArray sheetBytes;
    QString sheetError;
    if ( !readZipEntry( archive, listing, item.second, &sheetBytes, &sheetError ) )
    {
      result.issues.append( QStringLiteral( "%1：工作表「%2」%3" ).arg( fileName, item.first, sheetError ) );
      continue;
    }
    WorkbookSheet sheet;
    sheet.name = item.first;
    QXmlStreamReader reader( sheetBytes );
    QStringList row;
    bool inRow = false;
    int rowNumber = 0;
    int nextColumn = 1;
    bool rowHasError = false;
    bool rowIsExplicit = false;
    QSet<int> usedColumns;
    const auto finishRow = [&]() {
      if ( !inRow )
        return;
      if ( rowHasError ) cellBudget -= row.size(); // IO-03-F02：错误行同样扣预算
      if ( !rowHasError && sheet.headers.isEmpty() )
      {
        if ( rowHasAnyText( row ) )
        {
          sheet.headers = normalizeHeaderRow( row );
          sheet.headerRowNumber = rowNumber;
          cellBudget -= sheet.headers.size();
        }
      }
      else if ( !rowHasError )
      {
        sheet.rows.append( row );
        sheet.rowNumbers.append( rowNumber );
        cellBudget -= row.size();
      }
      row.clear();
      inRow = false;
      rowHasError = false;
      usedColumns.clear();
    };
    while ( !reader.atEnd() )
    {
      if ( cellBudget < 0 )
      {
        result.error = QStringLiteral( "%1：工作表「%2」累计单元格超预算（%3）——文件疑似畸形，整簿拒收" )
                           .arg( fileName, sheet.name )
                           .arg( kMaxWorkbookCells );
        return result;
      }
      // P1-W5：行粒度协作取消（单张大表整读可叫停；取消不冒充解析失败）。
      if ( cancel && cancel() )
        return cancelledOut();
      const QXmlStreamReader::TokenType token = reader.readNext();
      if ( xmlsafe::rejectDtdToken( token,
                                    QStringLiteral( "%1：工作表「%2」" ).arg( fileName, item.second ),
                                    &result.error ) )
        return result;
      if ( token == QXmlStreamReader::StartElement )
      {
        const QString name = reader.name().toString();
        if ( name == QLatin1String( "row" ) )
        {
          finishRow();
          if (rowLimit >= 0 && sheet.rows.size() >= rowLimit) { if (limited) *limited = true; break; }
          inRow = true;
          ++rowNumber;
          nextColumn = 1;
          const QString rawRow = reader.attributes().value( QStringLiteral( "r" ) ).toString();
          rowIsExplicit = !rawRow.isEmpty();
          if ( rowIsExplicit )
          {
            bool ok = false;
            const int physicalRow = rawRow.toInt( &ok );
            if ( !ok || physicalRow < 1 || physicalRow > kMaxRows )
            {
              result.issues.append( QCoreApplication::translate( "OutsourceWorkbook", "%1：工作表「%2」行号 %3 非法，整行跳过" )
                                        .arg( fileName, sheet.name, rawRow ) );
              rowHasError = true;
            }
            else
              rowNumber = physicalRow;
          }
        }
        else if ( inRow && name == QLatin1String( "c" ) )
        {
          const QString ref = reader.attributes().value( QStringLiteral( "r" ) ).toString();
          const QString type = reader.attributes().value( QStringLiteral( "t" ) ).toString();
          const QString styleAttr = reader.attributes().value( QStringLiteral( "s" ) ).toString();
          int column = nextColumn;
          if ( !ref.isEmpty() )
          {
            int cellRow = 0;
            const int parsed = columnIndexFromRef( ref, &cellRow );
            if ( parsed > 0 && !rowIsExplicit && usedColumns.isEmpty() ) rowNumber = cellRow;
            if ( parsed < 0 || cellRow != rowNumber )
            {
              result.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行单元格引用 %4 非法，该格跳过" )
                                        .arg( fileName, sheet.name )
                                        .arg( rowNumber )
                                        .arg( ref ) );
              reader.skipCurrentElement();
              continue;
            }
            if ( parsed > kMaxColumns )
            {
              result.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行列号 %4 超过列上限 %5，该格跳过" )
                                        .arg( fileName, sheet.name )
                                        .arg( rowNumber )
                                        .arg( parsed )
                                        .arg( kMaxColumns ) );
              reader.skipCurrentElement();
              continue;
            }
            column = parsed;
          }
          if ( column > kMaxColumns || usedColumns.contains( column ) )
          {
            result.issues.append( QCoreApplication::translate( "OutsourceWorkbook", "%1：工作表「%2」第 %3 行列 %4 重复或越界，该格跳过" )
                                      .arg( fileName, sheet.name ).arg( rowNumber ).arg( column ) );
            reader.skipCurrentElement();
            continue;
          }
          usedColumns.insert( column );
          QString value;
          QString errorText;
          bool isError = false;
          while ( !reader.atEnd() )
          {
            const QXmlStreamReader::TokenType inner = reader.readNext();
            if ( inner == QXmlStreamReader::StartElement )
            {
              const QString innerName = reader.name().toString();
              // IncludeChildElements：富文本/公式子节点不会把 reader 打成 error
              // 态（否则外层循环退出，整表剩余行静默消失）。
              if ( innerName == QLatin1String( "v" ) )
                value = readCellText( reader );
              else if ( innerName == QLatin1String( "t" ) )
                value += readCellText( reader );
            }
            else if ( inner == QXmlStreamReader::EndElement && reader.name() == QLatin1String( "c" ) )
            {
              break;
            }
          }
          if ( type == QLatin1String( "s" ) )
          {
            if ( !hasSharedStrings )
              result.issues.append( QCoreApplication::translate( "OutsourceWorkbook", "%1：工作表「%2」第 %3 行需要共享字符串表但读不到 xl/sharedStrings.xml（%4），该格置空" )
                                        .arg( fileName, sheet.name ).arg( rowNumber ).arg( sharedError ) );
            bool ok = false;
            const int index = value.toInt( &ok );
            if ( !ok || index < 0 || index >= sharedStrings.size() )
            {
              result.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行共享字符串索引 %4 越界" )
                                        .arg( fileName, sheet.name )
                                        .arg( rowNumber )
                                        .arg( value ) );
              value.clear();
            }
            else
            {
              value = sharedStrings.at( index );
            }
          }
          else if ( type == QLatin1String( "e" ) )
          {
            isError = true;
            errorText = value;
          }
          else if ( ( type.isEmpty() || type == QLatin1String( "n" ) ) && !styleAttr.isEmpty() &&
                    !value.isEmpty() )
          {
            bool styleOk = false;
            const int xf = styleAttr.toInt( &styleOk );
            bool numOk = false;
            const double serial = value.toDouble( &numOk );
            if ( styleOk && numOk && xf >= 0 && xf < dateStyles.size() && dateStyles.at( xf ) )
            {
              const QString iso = excelSerialToIso( serial, date1904 );
              if ( !iso.isEmpty() )
                value = iso;
            }
          }
          if ( isError )
          {
            result.issues.append( QStringLiteral( "%1：工作表「%2」第 %3 行单元格公式错误值 %4，该格置空" )
                                      .arg( fileName, sheet.name )
                                      .arg( rowNumber )
                                      .arg( errorText ) );
            value.clear();
          }
          padTo( &row, column );
          row[column - 1] = cellText( value );
          nextColumn = std::max( nextColumn, column + 1 );
        }
      }
      else if ( token == QXmlStreamReader::EndElement && reader.name() == QLatin1String( "row" ) )
      {
        finishRow();
      }
    }
    finishRow();
    if ( reader.hasError() )
    {
      // P1-W4：工作表部件损坏保留兄弟表，但来源必须可追溯（表名 + 行列）。
      result.issues.append( xmlsafe::parseErrorMessage(
          reader, QStringLiteral( "%1：工作表「%2」" ).arg( fileName, sheet.name ) ) );
      continue;
    }
    if ( sheet.headers.isEmpty() )
      result.issues.append(
          QStringLiteral( "%1：工作表「%2」没有表头行" ).arg( fileName, sheet.name ) );
    result.sheets.append( sheet );
  }
  if ( result.sheets.isEmpty() )
  {
    result.error = QStringLiteral( "%1：没有任何工作表被成功读取" ).arg( fileName );
    return result;
  }
  result.ok = true;
  return result;
}

// 表头关键字命中（PW-110）：分级——精确 > 前缀 > 包含，各级取首个。
// 单字母 X/Y 不走「包含」级（否则 X 命中 INDEX、Y 命中 KELLY…）。
int headerIndex( const QStringList &headers, const QString &keyword )
{
  const QString target = keyword.toUpper();
  const bool singleAxis = keyword == QLatin1String( "X" ) || keyword == QLatin1String( "Y" );
  int prefix = -1;
  int contains = -1;
  for ( int index = 0; index < headers.size(); ++index )
  {
    const QString cleaned = headers.at( index ).trimmed().toUpper();
    if ( cleaned == target )
      return index;
    if ( prefix < 0 && cleaned.startsWith( target ) )
      prefix = index;
    if ( !singleAxis && contains < 0 && cleaned.contains( target ) )
      contains = index;
  }
  return prefix >= 0 ? prefix : contains;
}

QString valueAt( const QStringList &values, int index )
{
  if ( index < 0 || index >= values.size() )
    return QString();
  return values.at( index ).trimmed();
}

} // namespace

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
