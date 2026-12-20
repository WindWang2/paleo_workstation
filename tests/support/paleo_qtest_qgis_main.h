// 层：测试壳
#pragma once

#include "paleo_qtest_batch.h"
#include "qgis/qgisruntime.h"

// QGIS 宿主形态测试 main：QgisRuntime::initialize() 必须先于任何
// QCoreApplication 实例（重复构造 Qt 直接 abort），因此不能用创建 app 的
// PALEO_QTEST_MAIN/GUILESS 批次宏。本宏在两种编译模式下语义一致：
// initialize → qExec → shutdown；batch 模式按进程派发，同样一进程一测试。
#if defined( PALEO_QTEST_BATCHED ) && defined( BATCHED_TEST_NAME )

#define PALEO_QTEST_QGIS_MAIN( TestObject ) \
void paleoRegister##TestObject() \
{ \
  ::PaleoTestBatch::registerTestCase( QStringLiteral( BATCHED_TEST_NAME ), \
      []( int argc, char **argv ) -> int { \
        TESTLIB_SELFCOVERAGE_START( #TestObject ) \
        QT_PREPEND_NAMESPACE( QTest::Internal::callInitMain )<TestObject>(); \
        QCoreApplication::setApplicationName( QStringLiteral( BATCHED_TEST_NAME ) ); \
        if ( !QgisRuntime::initialize() ) \
          return 2; \
        TestObject tc; \
        QTEST_SET_MAIN_SOURCE_PATH \
        const int rc = QTest::qExec( &tc, argc, argv ); \
        QgisRuntime::shutdown(); \
        return rc; \
      } ); \
} \
Q_CONSTRUCTOR_FUNCTION( paleoRegister##TestObject )

#else

#define PALEO_QTEST_QGIS_MAIN( TestObject ) \
int main( int argc, char *argv[] ) \
{ \
  if ( !QgisRuntime::initialize() ) \
    return 2; \
  TestObject tc; \
  const int rc = QTest::qExec( &tc, argc, argv ); \
  QgisRuntime::shutdown(); \
  return rc; \
}

#endif

// /usr 显式前缀变体：QgisRuntime::initialize(QStringLiteral("/usr")) 家族
// （52 个手写 main 的统一形态）——语义同 PALEO_QTEST_QGIS_MAIN，仅 initialize 带前缀。
#if defined( PALEO_QTEST_BATCHED ) && defined( BATCHED_TEST_NAME )

#define PALEO_QTEST_QGISPREFIX_MAIN( TestObject ) \
void paleoRegister##TestObject() \
{ \
  ::PaleoTestBatch::registerTestCase( QStringLiteral( BATCHED_TEST_NAME ), \
      []( int argc, char **argv ) -> int { \
        TESTLIB_SELFCOVERAGE_START( #TestObject ) \
        QT_PREPEND_NAMESPACE( QTest::Internal::callInitMain )<TestObject>(); \
        QCoreApplication::setApplicationName( QStringLiteral( BATCHED_TEST_NAME ) ); \
        if ( !QgisRuntime::initialize( QStringLiteral( "/usr" ) ) ) \
          return 2; \
        TestObject tc; \
        QTEST_SET_MAIN_SOURCE_PATH \
        const int rc = QTest::qExec( &tc, argc, argv ); \
        QgisRuntime::shutdown(); \
        return rc; \
      } ); \
} \
Q_CONSTRUCTOR_FUNCTION( paleoRegister##TestObject )

#else

#define PALEO_QTEST_QGISPREFIX_MAIN( TestObject ) \
int main( int argc, char *argv[] ) \
{ \
  if ( !QgisRuntime::initialize( QStringLiteral( "/usr" ) ) ) \
    return 2; \
  TestObject tc; \
  const int rc = QTest::qExec( &tc, argc, argv ); \
  QgisRuntime::shutdown(); \
  return rc; \
}

#endif
