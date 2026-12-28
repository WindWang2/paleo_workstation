// 层：数据
// io 角色：解析
// PR-2.4：自 outsourceworkbook.cpp 析出——SpreadsheetML / OOXML 工作簿读取。
// 函数体逐字搬迁。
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

namespace paleo::io::workbook_detail
{

// 去掉尾部空列（上游 _normalize_header_row）。
QStringList normalizeHeaderRow( QStringList values )
{
  for ( QString &value : values )
    value = value.trimmed();
  while ( !values.isEmpty() && values.last().isEmpty() )
    values.removeLast();
  return values;
}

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
                                     const SpreadsheetMlRowVisitor &visitor,
                                     qint64 cellLimit,
                                     const ReadCancelCheck &cancel )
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

WorkbookReadResult readXlsx( const QString &path, const QByteArray &provided, int rowLimit,
                             bool *limited, const ReadCancelCheck &cancel )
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


} // namespace paleo::io::workbook_detail
