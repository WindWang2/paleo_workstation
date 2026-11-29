// 层：测试壳
// tests/j1_petrophys_fixture.h — J1 宿主级夹具（在轻量模型夹具之上装配真实宿主）。
//
// 在 ModelFixture（真实 LAS → 主干导入链 → 会话绑定 → 生产 well_curves 取 input_ref）
// 之上接入生产 bindChatToolRunner（CapabilityHost + 适配器注册 + TaskService + 效果门），
// 与产品同源；装配形态与 tst_unit_onnx_agent 同口径（真实 LayerService/AssistWorkflow，
// 测试 main 初始化 QGIS 运行时）。供 operations / result_read / pi 测试使用。
#pragma once

#include "j1_petrophys_model.h"

#include "app/aiwiring.h"
#include "app/capabilityhostwiring.h"
#include "linkage/selectioncontext.h"
#include "metadata/layermanifest.h"
#include "metadata/projectlock.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/qgisruntime.h"
#include "workflow/aichatcontroller.h"
#include "workflow/aiassistworkflow.h"
#include "workflow/capabilityhost.h"

#include <QDir>
#include <QElapsedTimer>
#include <QPointer>
#include <QSignalSpy>
#include <QUuid>

namespace j1_fixture
{

// Runner 派生 Agent callerScope 所用的会话串（setResultSession）。
inline constexpr auto kChatSession = "j1-petrophys-chat";

// 初始化 QGIS 运行时并在结束后关闭（宿主级测试 main）。
inline int runHostTest( QObject *test, int argc, char **argv )
{
  if( !QgisRuntime::initialize() )
    return 2;
  const int result = QTest::qExec( test, argc, argv );
  QgisRuntime::shutdown();
  return result;
}

struct Fixture : ModelFixture
{
  ProjectDirLock lock{ project };
  LayerManifest manifest{ meta };
  QgisProjectService qgisProject;
  QgisLayerService layers{ &qgisProject, &manifest };
  SelectionContext selection;
  paleo::capability::CapabilityHost host;
  AiAssistWorkflow assist{ &layers };
  AiChatController chat;

  void rebind()
  {
    bindChatToolRunner( &chat, &assist, &layers, &catalog, project, session.documentId(), &host, &session );
  }

  bool openHost( const QVector<LogSource> &logs, const QHash<QString, QString> &bores = {} )
  {
    if( !open( logs, bores ) || !lock.tryLock( &error ) || !manifest.open( &error ) )
      return false;
    selection.setActiveHorizon( QStringLiteral( "T1" ) );
    configureCapabilityCallers( &host );
    host.setTaskService( &tasks );
    host.setBindingProvider( [this] {
      return captureCapabilityBinding( &session, &catalog, &lock, &selection, chat.toolRunner() );
    } );
    session.setHostContextProvider( [this] { return host.context(); } );
    assist.setCatalog( &catalog, project );
    assist.setTaskService( &tasks );
    chat.toolRunner()->setTaskService( &tasks );
    rebind();
    chat.toolRunner()->setResultSession( QString::fromLatin1( kChatSession ) );
    return true;
  }

  // 与 Runner 的 callerScope 同源：Runner 用 setResultSession 的会话串派生 Agent 作用域。
  QString scope() { return host.callerScope( paleo::host::Caller::Agent, QString::fromLatin1( kChatSession ) ); }

  QString operationDir() const { return project + QStringLiteral( "/.paleo/capability-ops" ); }

  // 经真实 AiChatToolRunner::run 执行一个工具调用（startNext 全链）。
  static QJsonObject runOn( AiChatToolRunner &runner, const QString &name, const QJsonObject &args, bool *ok = nullptr,
                           int timeoutMs = 60000 )
  {
    QSignalSpy done( &runner, &AiChatToolRunner::toolFinished );
    runner.run( { QUuid::createUuid().toString( QUuid::WithoutBraces ), name,
                 QString::fromUtf8( QJsonDocument( args ).toJson( QJsonDocument::Compact ) ) } );
    QElapsedTimer timer;
    timer.start();
    while( done.isEmpty() && timer.elapsed() < timeoutMs )
      QCoreApplication::processEvents( QEventLoop::AllEvents, 20 );
    if( done.isEmpty() )
    {
      if( ok )
        *ok = false;
      return { { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), QStringLiteral( "test_timeout" ) } };
    }
    if( ok )
      *ok = done.first().at( 1 ).toBool();
    return QJsonDocument::fromJson( done.first().at( 2 ).toString().toUtf8() ).object();
  }

  QJsonObject call( const QString &name, const QJsonObject &args, bool *ok = nullptr, int timeoutMs = 60000 )
  {
    return runOn( *chat.toolRunner(), name, args, ok, timeoutMs );
  }

  QJsonObject get( const QString &id )
  {
    return call( QStringLiteral( "paleo.operation_get" ), { { QStringLiteral( "operation_id" ), id } } );
  }

  // 由真实引用构造 prepare 的 inputs。
  QJsonObject inputsFor( const QStringList &roleNames, int count, int first = 0, const QString &driver = QString(),
                         const QString &bore = QString(), bool processed = true ) const
  {
    QJsonObject roles;
    for( const QString &name : roleNames )
      roles.insert( name, ref( name, bore ) );
    QJsonObject inputs{ { QStringLiteral( "well_ref" ), well },
                        { QStringLiteral( "roles" ), roles },
                        { QStringLiteral( "window" ),
                          QJsonObject{ { QStringLiteral( "first_sample" ), first },
                                        { QStringLiteral( "sample_count" ), count } } },
                        { QStringLiteral( "processed" ), processed } };
    if( !driver.isEmpty() )
      inputs.insert( QStringLiteral( "driver_role" ), driver );
    return inputs;
  }

  // compute 工具的三阶段实参。
  QJsonObject phase( const QString &key, const QString &intent, const QJsonObject &inputs,
                     const QJsonObject &parameters = QJsonObject() ) const
  {
    QJsonObject args{ { QStringLiteral( "client_request_id" ), key }, { QStringLiteral( "publish_intent" ), intent },
                      { QStringLiteral( "inputs" ), inputs } };
    if( !parameters.isEmpty() )
      args.insert( QStringLiteral( "parameters" ), parameters );
    return args;
  }

  QJsonObject curveCall( const QString &key, const QString &intent, const QJsonObject &inputs,
                         const QJsonObject &parameters = QJsonObject(), bool *ok = nullptr )
  {
    return call( QString::fromLatin1( kCurveTool ), phase( key, intent, inputs, parameters ), ok );
  }

  QJsonObject readCall( const QJsonObject &args, bool *ok = nullptr )
  {
    return call( QString::fromLatin1( kReadTool ), args, ok );
  }

  // 在给定根下递归查找指定文件名（定位操作的私有 attempt 成员，供故障注入）。
  static QString findFile( const QString &root, const QString &fileName )
  {
    QDir dir( root );
    for( const QString &name : dir.entryList( QStringList{ fileName }, QDir::Files | QDir::NoSymLinks ) )
      return dir.filePath( name );
    for( const QString &child : dir.entryList( QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden ) )
      if( const QString found = findFile( dir.filePath( child ), fileName ); !found.isEmpty() )
        return found;
    return {};
  }

  // Data_service 模型里该井的曲线条数（证明成果没有写回 well_log 模型）。
  int modelCurveCount() const
  {
    paleo::data::DataService model;
    std::string why;
    if( !model.openProjectReadOnly( modelDirectory.toStdString(), why ) )
      return -1;
    std::vector<paleo::data::DataEntry> curves;
    const qlonglong modelWellId = catalog.storedEntityById( wellEntity ).extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong();
    if( !model.listData( "curves", modelWellId, curves, why ) )
      return -1;
    return int( curves.size() );
  }
};

} // namespace j1_fixture
