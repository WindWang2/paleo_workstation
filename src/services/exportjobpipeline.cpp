// 层：数据
#include "exportjobpipeline.h"

#include "../metadata/atomicfile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QUuid>

namespace paleo::exporting
{

namespace
{

ExportJobResult fail( const QString &path, const QString &code, const QString &message )
{
  ExportJobResult r;
  r.path = path;
  r.errorCode = code;
  r.message = message;
  return r;
}

ExportJobResult cancelledResult( const QString &path )
{
  ExportJobResult r = fail( path, QStringLiteral( "export.cancelled" ),
                            QStringLiteral( "导出已取消：%1" ).arg( path ) );
  r.cancelled = true;
  return r;
}

bool isCancelled( const ExportJobOptions &options )
{
  return options.cancelled && options.cancelled();
}

void report( const ExportJobOptions &options, int done )
{
  if ( options.progress )
    options.progress( done, 1 );
}

QString stagingPathFor( const QString &path )
{
  const QFileInfo info( path );
  return info.absoluteDir().filePath( QStringLiteral( ".%1.paleo-export-%2.tmp" )
                                          .arg( info.fileName(),
                                                QUuid::createUuid().toString( QUuid::Id128 ) ) );
}

// 把已写好的同目录临时文件原子替换到目标。失败时删除临时文件，目标不动。
ExportJobResult commitStaging( const QString &staging, const QString &path,
                               const ExportJobOptions &options )
{
  const auto drop = [&staging]() { QFile::remove( staging ); };
  const QFileInfo staged( staging );
  if ( !staged.exists() )
  {
    return fail( path, QStringLiteral( "export.staging_missing" ),
                 QStringLiteral( "导出未生成临时文件：%1" ).arg( path ) );
  }
  if ( isCancelled( options ) )
  {
    drop();
    return cancelledResult( path );
  }
  if ( options.overwrite == ExportOverwrite::FailIfExists && QFileInfo::exists( path ) )
  {
    drop();
    return fail( path, QStringLiteral( "export.target_exists" ),
                 QStringLiteral( "导出目标已存在，未覆盖：%1" ).arg( path ) );
  }
  const qint64 size = staged.size();
  if ( !paleoReplaceFile( staging, path ) )
  {
    drop();
    return fail( path, QStringLiteral( "export.commit_failed" ),
                 QStringLiteral( "无法替换导出目标（可能被占用或只读）：%1" ).arg( path ) );
  }
  ExportJobResult r;
  r.ok = true;
  r.path = path;
  r.bytesWritten = size;
  report( options, 1 );
  return r;
}

} // namespace

ExportJobResult ExportJobPipeline::validatePath( const QString &path, const ExportJobOptions &options )
{
  if ( path.trimmed().isEmpty() )
    return fail( path, QStringLiteral( "export.empty_path" ), QStringLiteral( "导出路径为空" ) );
  const QFileInfo info( path );
  if ( info.isDir() )
    return fail( path, QStringLiteral( "export.target_is_directory" ),
                 QStringLiteral( "导出目标是目录：%1" ).arg( path ) );
  const QFileInfo parent( info.absolutePath() );
  if ( parent.exists() && !parent.isDir() )
    return fail( path, QStringLiteral( "export.parent_not_directory" ),
                 QStringLiteral( "导出目录路径被文件占用：%1" ).arg( parent.absoluteFilePath() ) );
  if ( !parent.exists() && !options.createParentDirectories )
    return fail( path, QStringLiteral( "export.parent_missing" ),
                 QStringLiteral( "导出目录不存在：%1" ).arg( parent.absoluteFilePath() ) );
  if ( options.overwrite == ExportOverwrite::FailIfExists && info.exists() )
    return fail( path, QStringLiteral( "export.target_exists" ),
                 QStringLiteral( "导出目标已存在，未覆盖：%1" ).arg( path ) );
  ExportJobResult r;
  r.ok = true;
  r.path = path;
  return r;
}

ExportJobResult ExportJobPipeline::prepareTarget( const QString &path, const ExportJobOptions &options )
{
  ExportJobResult r = validatePath( path, options );
  if ( !r.ok )
    return r;
  if ( isCancelled( options ) )
    return cancelledResult( path );
  const QString parent = QFileInfo( path ).absolutePath();
  if ( !QDir( parent ).exists() && !QDir().mkpath( parent ) )
    return fail( path, QStringLiteral( "export.mkdir_failed" ),
                 QStringLiteral( "无法创建导出目录：%1" ).arg( parent ) );
  report( options, 0 );
  return r;
}

ExportJobResult ExportJobPipeline::writeBytes( const QString &path, const QByteArray &bytes,
                                               const ExportJobOptions &options )
{
  ExportJobResult r = prepareTarget( path, options );
  if ( !r.ok )
    return r;
  const QString staging = stagingPathFor( path );
  QSaveFile out( staging );
  out.setDirectWriteFallback( false );
  if ( !out.open( QIODevice::WriteOnly ) )
    return fail( path, QStringLiteral( "export.open_failed" ),
                 QStringLiteral( "无法写入 %1：%2" ).arg( path, out.errorString() ) );
  if ( out.write( bytes ) != bytes.size() )
  {
    const QString detail = out.errorString();
    out.cancelWriting();
    return fail( path, QStringLiteral( "export.write_failed" ),
                 QStringLiteral( "写入不完整 %1：%2" ).arg( path, detail ) );
  }
  if ( !out.commit() )
    return fail( path, QStringLiteral( "export.write_failed" ),
                 QStringLiteral( "写入不完整 %1：%2" ).arg( path, out.errorString() ) );
  return commitStaging( staging, path, options );
}

ExportJobResult ExportJobPipeline::writeStaged( const QString &path, const StagedWriter &writer,
                                                const ExportJobOptions &options )
{
  ExportJobResult r = prepareTarget( path, options );
  if ( !r.ok )
    return r;
  if ( !writer )
    return fail( path, QStringLiteral( "export.no_writer" ),
                 QStringLiteral( "导出缺少写入实现：%1" ).arg( path ) );
  const QString staging = stagingPathFor( path );
  const paleo::VoidResult wrote = writer( staging );
  if ( !wrote )
  {
    QFile::remove( staging );
    if ( isCancelled( options ) )
      return cancelledResult( path );
    const QString code = wrote.code().isEmpty() ? QStringLiteral( "export.write_failed" ) : wrote.code();
    const QString msg = wrote.message().isEmpty()
                            ? QStringLiteral( "导出写入失败：%1" ).arg( path )
                            : wrote.message();
    return fail( path, code, msg );
  }
  return commitStaging( staging, path, options );
}

} // namespace paleo::exporting
