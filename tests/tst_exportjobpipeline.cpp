// 层：测试壳
// tests/tst_exportjobpipeline.cpp — PR-2.4 ExportJobPipeline 验收：
//   · 路径校验：空路径 / 目标是目录 / 父路径被文件占用 / 父目录缺失
//   · 目录创建：createParentDirectories 按需补建父目录
//   · 原子写：覆盖成功；写入失败或取消时旧文件保持原样，不留临时文件
//   · 覆盖策略：FailIfExists 拒绝覆盖
//   · writeStaged：调用方写临时路径后原子替换；writer 失败不破坏旧文件
//   · 进度钩子：0/1 → 1/1
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "../../src/services/exportjobpipeline.h"

using paleo::exporting::ExportJobOptions;
using paleo::exporting::ExportJobPipeline;
using paleo::exporting::ExportJobResult;
using paleo::exporting::ExportOverwrite;

namespace
{

QByteArray readAll( const QString &path )
{
  QFile f( path );
  if ( !f.open( QIODevice::ReadOnly ) )
    return {};
  return f.readAll();
}

bool writeAll( const QString &path, const QByteArray &bytes )
{
  QFile f( path );
  if ( !f.open( QIODevice::WriteOnly | QIODevice::Truncate ) )
    return false;
  return f.write( bytes ) == bytes.size();
}

QStringList stagingLeftovers( const QString &dir )
{
  return QDir( dir ).entryList( QStringList{ QStringLiteral( ".*.paleo-export-*.tmp" ) },
                                QDir::Files | QDir::Hidden );
}

} // namespace

class TstExportJobPipeline : public QObject
{
    Q_OBJECT

  private slots:
    void rejectsEmptyPath()
    {
      const ExportJobResult r = ExportJobPipeline::writeBytes( QStringLiteral( "   " ), "x" );
      QVERIFY( !r.ok );
      QCOMPARE( r.errorCode, QStringLiteral( "export.empty_path" ) );
    }

    void rejectsDirectoryTarget()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const ExportJobResult r = ExportJobPipeline::writeBytes( dir.path(), "x" );
      QVERIFY( !r.ok );
      QCOMPARE( r.errorCode, QStringLiteral( "export.target_is_directory" ) );
    }

    void rejectsParentThatIsFile()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const QString file = dir.filePath( QStringLiteral( "plain" ) );
      QVERIFY( writeAll( file, "f" ) );
      const ExportJobResult r = ExportJobPipeline::writeBytes( file + QStringLiteral( "/out.csv" ), "x" );
      QVERIFY( !r.ok );
      QCOMPARE( r.errorCode, QStringLiteral( "export.parent_not_directory" ) );
    }

    void missingParentHonoursCreateFlag()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const QString target = dir.filePath( QStringLiteral( "a/b/out.csv" ) );
      ExportJobOptions noCreate;
      noCreate.createParentDirectories = false;
      ExportJobResult r = ExportJobPipeline::writeBytes( target, "x", noCreate );
      QVERIFY( !r.ok );
      QCOMPARE( r.errorCode, QStringLiteral( "export.parent_missing" ) );
      QVERIFY( !QFileInfo::exists( target ) );

      r = ExportJobPipeline::writeBytes( target, "hello" );
      QVERIFY2( r.ok, qPrintable( r.message ) );
      QCOMPARE( r.bytesWritten, qint64( 5 ) );
      QCOMPARE( readAll( target ), QByteArray( "hello" ) );
    }

    void writesAndReplacesAtomically()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const QString target = dir.filePath( QStringLiteral( "out.csv" ) );
      QVERIFY( writeAll( target, "old-content" ) );
      const ExportJobResult r = ExportJobPipeline::writeBytes( target, "new" );
      QVERIFY2( r.ok, qPrintable( r.message ) );
      QCOMPARE( readAll( target ), QByteArray( "new" ) );
      QVERIFY( stagingLeftovers( dir.path() ).isEmpty() );
    }

    void failIfExistsKeepsOldFile()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const QString target = dir.filePath( QStringLiteral( "out.csv" ) );
      QVERIFY( writeAll( target, "old" ) );
      ExportJobOptions options;
      options.overwrite = ExportOverwrite::FailIfExists;
      const ExportJobResult r = ExportJobPipeline::writeBytes( target, "new", options );
      QVERIFY( !r.ok );
      QCOMPARE( r.errorCode, QStringLiteral( "export.target_exists" ) );
      QCOMPARE( readAll( target ), QByteArray( "old" ) );
      QVERIFY( stagingLeftovers( dir.path() ).isEmpty() );
    }

    void cancelBeforeWriteKeepsOldFile()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const QString target = dir.filePath( QStringLiteral( "out.csv" ) );
      QVERIFY( writeAll( target, "old" ) );
      ExportJobOptions options;
      options.cancelled = [] { return true; };
      const ExportJobResult r = ExportJobPipeline::writeBytes( target, "new", options );
      QVERIFY( !r.ok );
      QVERIFY( r.cancelled );
      QCOMPARE( r.errorCode, QStringLiteral( "export.cancelled" ) );
      QCOMPARE( readAll( target ), QByteArray( "old" ) );
      QVERIFY( stagingLeftovers( dir.path() ).isEmpty() );
    }

    void stagedWriterCommitsAndCleansUp()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      const QString target = dir.filePath( QStringLiteral( "img.png" ) );
      QVERIFY( writeAll( target, "old" ) );
      ExportJobResult r = ExportJobPipeline::writeStaged(
          target, []( const QString &staging ) -> paleo::VoidResult {
            if ( !writeAll( staging, "png-bytes" ) )
              return paleo::VoidResult::error( QStringLiteral( "export.write_failed" ), QString() );
            return paleo::VoidResult::ok( {} );
          } );
      QVERIFY2( r.ok, qPrintable( r.message ) );
      QCOMPARE( readAll( target ), QByteArray( "png-bytes" ) );

      r = ExportJobPipeline::writeStaged( target, []( const QString &staging ) -> paleo::VoidResult {
        writeAll( staging, "partial" );
        return paleo::VoidResult::error( QStringLiteral( "export.write_failed" ),
                                         QStringLiteral( "模拟写入失败" ) );
      } );
      QVERIFY( !r.ok );
      QCOMPARE( r.errorCode, QStringLiteral( "export.write_failed" ) );
      QCOMPARE( r.message, QStringLiteral( "模拟写入失败" ) );
      QCOMPARE( readAll( target ), QByteArray( "png-bytes" ) );
      QVERIFY( stagingLeftovers( dir.path() ).isEmpty() );
    }

    void reportsProgress()
    {
      QTemporaryDir dir;
      QVERIFY( dir.isValid() );
      QList<QPair<int, int>> seen;
      ExportJobOptions options;
      options.progress = [&seen]( int done, int total ) { seen.append( qMakePair( done, total ) ); };
      const ExportJobResult r =
          ExportJobPipeline::writeBytes( dir.filePath( QStringLiteral( "p.txt" ) ), "abc", options );
      QVERIFY2( r.ok, qPrintable( r.message ) );
      QCOMPARE( seen.size(), 2 );
      QCOMPARE( seen.first(), qMakePair( 0, 1 ) );
      QCOMPARE( seen.last(), qMakePair( 1, 1 ) );
    }
};

QTEST_GUILESS_MAIN( TstExportJobPipeline )
#include "tst_exportjobpipeline.moc"
