// 层：测试壳
#pragma once

#include "paleo_qtest_batch_registry.h"

// 宏展开体需要 QTest 入口宏；runner/registry 实现只包含轻量 registry 头，
// 避免每个 runner 主程序都为 QtTest 伞头付编译成本。
#include <QtTest/qtest.h>

// 这些宏复刻仓库 vendored Qt 的 QTEST_MAIN_WRAPPER batch 形态，但注册到
// PaleoTestBatch（Qt 官方 batch registry 是内部 feature，当前 vendored Qt 构建未开启）。
// 非 batch 编译时完全回退原 QTEST_* 宏，因此同一测试源仍可独立编译/迁移。
#if defined( PALEO_QTEST_BATCHED ) && defined( BATCHED_TEST_NAME )

#define PALEO_DETAIL_QTEST_BATCHED_MAIN( TestObject, ... ) \
void paleoRegister##TestObject() \
{ \
  ::PaleoTestBatch::registerTestCase( QStringLiteral( BATCHED_TEST_NAME ), \
      []( int argc, char **argv ) -> int { \
        TESTLIB_SELFCOVERAGE_START( #TestObject ) \
        QT_PREPEND_NAMESPACE( QTest::Internal::callInitMain )<TestObject>(); \
        __VA_ARGS__ \
        TestObject tc; \
        QTEST_SET_MAIN_SOURCE_PATH \
        return QTest::qExec( &tc, argc, argv ); \
      } ); \
} \
Q_CONSTRUCTOR_FUNCTION( paleoRegister##TestObject )

// 独立 exe 的 applicationName 默认来自测试可执行文件名；合并后 runner 文件名
// 不再等于逻辑测试名。创建 app 前恢复为逻辑测试名（Qt 支持在 QCoreApplication
// 构造前设置该静态属性），避免 app 初始化、QSettings/QStandardPaths/QTemporaryFile
// 等基于 applicationName 的行为在 batch 与独立编译间漂移。APPLESS 没有
// application 对象，保持原 Qt 语义。
#define PALEO_QTEST_MAIN( TestObject ) \
  PALEO_DETAIL_QTEST_BATCHED_MAIN( TestObject, \
      QCoreApplication::setApplicationName( QStringLiteral( BATCHED_TEST_NAME ) ); \
      QTEST_MAIN_SETUP() )
#define PALEO_QTEST_GUILESS_MAIN( TestObject ) \
  PALEO_DETAIL_QTEST_BATCHED_MAIN( TestObject, \
      QCoreApplication::setApplicationName( QStringLiteral( BATCHED_TEST_NAME ) ); \
      QTEST_QAPP_SETUP( QCoreApplication ) )
#define PALEO_QTEST_APPLESS_MAIN( TestObject ) \
  PALEO_DETAIL_QTEST_BATCHED_MAIN( TestObject )

#else

#define PALEO_QTEST_MAIN( TestObject ) QTEST_MAIN( TestObject )
#define PALEO_QTEST_GUILESS_MAIN( TestObject ) QTEST_GUILESS_MAIN( TestObject )
#define PALEO_QTEST_APPLESS_MAIN( TestObject ) QTEST_APPLESS_MAIN( TestObject )

#endif
