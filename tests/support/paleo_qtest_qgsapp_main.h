// 层：测试壳
#pragma once

#include "paleo_qtest_batch_registry.h"
#include "paleo_qtest_qgsapp_shell.h"

#include <QtTest/qtest.h>

// qexec-bare 家族批次宏：手写 main 统一形态
//   QgsApplication app(argc,argv,false); setPrefixPath; initQgis;
//   processingRegistry; GDALAllRegister; qExec; exitQgis
// 批内进程级共享壳承载（ensureQgsAppShell），独立编译逐字保留原 main 语义
// （含 exitQgis）。ctest 逻辑名/逐项进程/沙箱不变。
#if defined( PALEO_QTEST_BATCHED ) && defined( BATCHED_TEST_NAME )

#define PALEO_QTEST_QGSAPP_MAIN( TestObject ) \
void paleoRegister##TestObject() \
{ \
  ::PaleoTestBatch::registerTestCase( QStringLiteral( BATCHED_TEST_NAME ), \
      []( int argc, char **argv ) -> int { \
        TESTLIB_SELFCOVERAGE_START( #TestObject ) \
        QT_PREPEND_NAMESPACE( QTest::Internal::callInitMain )<TestObject>(); \
        QCoreApplication::setApplicationName( QStringLiteral( BATCHED_TEST_NAME ) ); \
        ::PaleoTestBatch::ensureQgsAppShell( argc, argv ); \
        TestObject tc; \
        QTEST_SET_MAIN_SOURCE_PATH \
        return QTest::qExec( &tc, argc, argv ); \
      } ); \
} \
Q_CONSTRUCTOR_FUNCTION( paleoRegister##TestObject )

#else

#define PALEO_QTEST_QGSAPP_MAIN( TestObject ) \
int main( int argc, char *argv[] ) \
{ \
  QgsApplication app( argc, argv, false ); \
  app.setPrefixPath( qEnvironmentVariable( "QGIS_PREFIX_PATH" ), true ); \
  app.initQgis(); \
  QgsApplication::processingRegistry(); \
  GDALAllRegister(); \
  TestObject tc; \
  const int rc = QTest::qExec( &tc, argc, argv ); \
  QgsApplication::exitQgis(); \
  return rc; \
}

#endif

#if defined( PALEO_QTEST_BATCHED ) && defined( BATCHED_TEST_NAME )

#define PALEO_QTEST_QGSAPPGUI_MAIN( TestObject ) \
void paleoRegister##TestObject() \
{ \
  ::PaleoTestBatch::registerTestCase( QStringLiteral( BATCHED_TEST_NAME ), \
      []( int argc, char **argv ) -> int { \
        TESTLIB_SELFCOVERAGE_START( #TestObject ) \
        QT_PREPEND_NAMESPACE( QTest::Internal::callInitMain )<TestObject>(); \
        QCoreApplication::setApplicationName( QStringLiteral( BATCHED_TEST_NAME ) ); \
        ::PaleoTestBatch::ensureQgsGuiAppShell( argc, argv ); \
        TestObject tc; \
        QTEST_SET_MAIN_SOURCE_PATH \
        return QTest::qExec( &tc, argc, argv ); \
      } ); \
} \
Q_CONSTRUCTOR_FUNCTION( paleoRegister##TestObject )

#else

#define PALEO_QTEST_QGSAPPGUI_MAIN( TestObject ) \
int main( int argc, char *argv[] ) \
{ \
  QgsApplication app( argc, argv, true ); \
  app.setPrefixPath( qEnvironmentVariable( "QGIS_PREFIX_PATH" ), true ); \
  app.initQgis(); \
  QgsApplication::processingRegistry(); \
  GDALAllRegister(); \
  TestObject tc; \
  const int rc = QTest::qExec( &tc, argc, argv ); \
  QgsApplication::exitQgis(); \
  return rc; \
}

#endif
