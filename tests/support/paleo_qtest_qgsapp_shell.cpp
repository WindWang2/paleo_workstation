// 层：测试壳
#include "paleo_qtest_qgsapp_shell.h"

#include <qgsapplication.h>
#include <qgsprocessingregistry.h>
#include <gdal_priv.h>

#include <QByteArray>

void PaleoTestBatch::ensureQgsAppShell( int argc, char **argv )
{
  // 函数级静态初始化是线程安全单例；首个用例的 argc/argv 供 QGIS 解析
  // （QTest 自身 argv 不传给 QGIS 批处理参数语义，与独立 main 的传递一致）。
  static bool inited = [argc, argv]() {
    if ( QgsApplication::instance() )
      return true;
    static int argcCopy = argc;
    // 进程级泄漏是故意的： QgsApplication 单例不可析构重建，批内共享到进程退出。
    auto *app = new QgsApplication( argcCopy, argv, false );
    app->setPrefixPath( qEnvironmentVariable( "QGIS_PREFIX_PATH", QStringLiteral( "/usr" ) ), true );  // 与原 main 逐字同形的 /usr 回退
    app->initQgis();
    QgsApplication::processingRegistry();
    GDALAllRegister();
    return true;
  }();
  (void)inited;
}

void PaleoTestBatch::ensureQgsGuiAppShell( int argc, char **argv )
{
  static bool inited = [argc, argv]() {
    if ( QgsApplication::instance() )
      return true;
    static int argcCopy = argc;
    auto *app = new QgsApplication( argcCopy, argv, true );
    app->setPrefixPath( qEnvironmentVariable( "QGIS_PREFIX_PATH", QStringLiteral( "/usr" ) ), true );
    app->initQgis();
    QgsApplication::processingRegistry();
    GDALAllRegister();
    return true;
  }();
  (void)inited;
}
