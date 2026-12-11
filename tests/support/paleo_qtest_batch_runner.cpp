// 层：测试壳
#include "paleo_qtest_batch_registry.h"

#include <QByteArray>

#include <cstdio>

namespace
{
  QByteArray local( const QString &value )
  {
    return value.toLocal8Bit();
  }
} // namespace

int main( int argc, char **argv )
{
  if ( PaleoTestBatch::hasDuplicateNames() )
  {
    std::fprintf( stderr, "Duplicate or invalid batched test registration\n" );
    return 2;
  }

  if ( argc >= 2 )
  {
    const QString selected = QString::fromLocal8Bit( argv[1] );
    if ( selected == QStringLiteral( "-list" ) || selected == QStringLiteral( "--list" ) )
    {
      for ( const QString &name : PaleoTestBatch::testNames() )
        std::fprintf( stdout, "%s\n", qPrintable( name ) );
      return 0;
    }
    const PaleoTestBatch::Entry entry = PaleoTestBatch::entryFor( selected );
    if ( entry )
    {
      // QTest 依赖 argv[0] 解析 -o/-functions 等自身参数；把逻辑测试名放到
      // argv[0]，保持与单测可执行文件相同的命令行语义。
      const QByteArray programName = local( selected );
      int childArgc = argc - 1;
      char **childArgv = argv + 1;
      childArgv[0] = const_cast<char *>( programName.constData() );
      return entry( childArgc, childArgv );
    }

    std::fprintf( stderr, "Unknown batched test: %s\nAvailable tests:\n",
                  qPrintable( selected ) );
    for ( const QString &name : PaleoTestBatch::testNames() )
      std::fprintf( stderr, "  %s\n", qPrintable( name ) );
    return 2;
  }

  for ( const QString &name : PaleoTestBatch::testNames() )
    std::fprintf( stdout, "%s\n", qPrintable( name ) );
  return 0;
}
