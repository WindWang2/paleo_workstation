// 层：测试壳
// J1 生产链端到端（真实工具解码 → 宿主 per-capability 适配器 → 持久 operation）：
// prepare/compute-only/publish 三段与幂等重放、意图冲突、宿主重启后仅凭持久 journal
// 恢复、准备后源变化、数值 provider 离线、父版本缺失、取消/中断/提交前故障、分相
// readiness、伪造引用在物化前拒绝。装配走生产 bindChatToolRunner（与产品同源）。
#include "j1_petrophys_fixture.h"

#include "workflow/capabilityrecovery.h"
#include "workflow/capabilitysourcepublication.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtTest>

#include <memory>

using namespace j1_fixture;
using namespace paleo;

namespace
{

const QJsonObject kVshFixed{ { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" }, { "GR_BASELINE_MODE", "fixed" },
                            { "GR_MIN", 20 }, { "GR_MAX", 100 }, { "GR_BASELINE_UNIT", "API" } };

QVector<double> readValues( Fixture &fixture, const QString &operationId, bool *ok = nullptr )
{
  const QJsonObject page = fixture.readCall( { { "operation_id", operationId }, { "row_count", 16 } }, ok );
  QVector<double> values;
  for( const QJsonValue value : page.value( QStringLiteral( "rows" ) ).toArray() )
    values.append( value.toObject().value( QStringLiteral( "value" ) ).isNull()
                       ? j1_fixture::kNull
                       : value.toObject().value( QStringLiteral( "value" ) ).toDouble() );
  return values;
}

bool sameValue( double a, double b )
{
  if( std::isnan( a ) || std::isnan( b ) )
    return std::isnan( a ) && std::isnan( b );
  return std::abs( a - b ) <= 1e-12 * std::max( 1.0, std::abs( a ) );
}

void pump( int milliseconds )
{
  QElapsedTimer timer;
  timer.start();
  while( timer.elapsed() < milliseconds )
    QCoreApplication::processEvents( QEventLoop::AllEvents, 10 );
}

} // namespace

class TestJ1PetrophysOperations : public QObject
{
  Q_OBJECT
  QStringList m_sessions;

private slots:
  void initTestCase() { QVERIFY( QgisRuntime::isInitialized() ); }
  void cleanup()
  {
    for( const QString &id : m_sessions )
    {
      QString error;
      ChatSessionStore::remove( id, &error );
    }
    m_sessions.clear();
  }

  // 工具经生产装配可见、可路由；适配器已装进宿主（prepare 能受理即证明）。
  void toolIsAdvertisedAndRoutedThroughProductionBinding()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    QStringList advertised;
    for( const AiToolSpec &tool : fixture.chat.tools() )
      advertised.append( tool.name );
    QCOMPARE( advertised.count( QString::fromLatin1( kCurveTool ) ), 1 );
    QCOMPARE( advertised.count( QString::fromLatin1( kReadTool ) ), 1 );
    QVERIFY( fixture.host.context().open );
    QCOMPARE( fixture.host.context().documentId, fixture.session.documentId() );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "adv-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    QCOMPARE( prepared.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( prepared.value( QStringLiteral( "computeCount" ) ).toInt(), 0 );
    QCOMPARE( prepared.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QVERIFY( prepared.contains( QStringLiteral( "frozen" ) ) ); // prepare 回包带冻结事实
  }

  // §5.5 完整链：prepare（持久 operationId、冻结事实）→ compute-only（私有成果）→
  // typed 读取 → publish（成组 LAS+QC）→ 重放同一发布请求（不重复计算/不重复版本）。
  void prepareComputePublishReplayChain()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    const int versionsBefore = int( fixture.catalog.versions().size() );
    const int curvesBefore = fixture.modelCurveCount();
    bool ok = false;
    // 1. prepare
    const QJsonObject prepared = fixture.curveCall( "chain-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QString source = prepared.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( !source.isEmpty() );
    QCOMPARE( prepared.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( prepared.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( prepared.value( QStringLiteral( "computeCount" ) ).toInt(), 0 );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore ); // 不登记正式成果
    const QJsonObject frozen = prepared.value( QStringLiteral( "frozen" ) ).toObject();
    QCOMPARE( frozen.value( QStringLiteral( "materialized" ) ).toBool(), true );
    QCOMPARE( frozen.value( QStringLiteral( "formula" ) ).toString(), QStringLiteral( "vsh_linear" ) );
    const QJsonObject window = frozen.value( QStringLiteral( "window" ) ).toObject();
    QCOMPARE( window.value( QStringLiteral( "md_first" ) ).toDouble(), 100.0 );
    QCOMPARE( window.value( QStringLiteral( "md_last" ) ).toDouble(), 104.0 );
    QCOMPARE( window.value( QStringLiteral( "depth_unit" ) ).toString(), QStringLiteral( "M" ) );
    QCOMPARE( window.value( QStringLiteral( "depth_reference" ) ).toString(), QStringLiteral( "KB" ) );
    QCOMPARE( frozen.value( QStringLiteral( "roles" ) ).toArray().first().toObject().value( QStringLiteral( "missing" ) ).toInt(), 1 );
    QCOMPARE( frozen.value( QStringLiteral( "snapshot_sha256" ) ).toString().size(), 64 );
    QCOMPARE( frozen.value( QStringLiteral( "wellbore" ) ).toObject().value( QStringLiteral( "status" ) ).toString(),
              QStringLiteral( "unconfirmed" ) );
    QVERIFY( !json( frozen ).contains( QLatin1String( ".paleo/" ) ) );
    QVERIFY( !json( prepared ).contains( QLatin1String( "modelDirectory" ) ) );
    const QJsonObject facts = fixture.get( source );
    QCOMPARE( facts.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    // prepare 后还没有可读成果
    const QJsonObject early = fixture.readCall( { { "operation_id", source } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( early.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "petrophysics_result_unavailable" ) );
    // 2. compute-only（继承）
    const QJsonObject computed = fixture.curveCall( "chain-2", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    const QString compute = computed.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( compute != source );
    QCOMPARE( computed.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( computed.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( computed.value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
    QCOMPARE( computed.value( QStringLiteral( "formula" ) ).toString(), QStringLiteral( "vsh_linear" ) );
    QCOMPARE( computed.value( QStringLiteral( "result" ) ).toObject().value( QStringLiteral( "valid" ) ).toInt(), 4 );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore ); // compute-only 不发布
    QCOMPARE( fixture.modelCurveCount(), curvesBefore );         // 不写回 well_log 模型
    // 3. typed 读取：真实 MD / 数值 / 缺测 / 单位
    const QJsonObject page = fixture.readCall( { { "operation_id", compute }, { "row_count", 16 } }, &ok );
    QVERIFY2( ok, qPrintable( json( page ) ) );
    QCOMPARE( page.value( QStringLiteral( "contract" ) ).toString(), QStringLiteral( "paleo.petrophysics-curve-read.v1" ) );
    const QJsonArray rows = page.value( QStringLiteral( "rows" ) ).toArray();
    QCOMPARE( rows.size(), 5 );
    const double expected[5] = { 0.0, 0.25, 1.0, j1_fixture::kNull, 0.5 };
    for( int i = 0; i < 5; ++i )
    {
      const QJsonObject row = rows.at( i ).toObject();
      QCOMPARE( row.value( QStringLiteral( "md" ) ).toDouble(), 100.0 + i );
      const QJsonValue value = row.value( QStringLiteral( "value" ) );
      if( std::isnan( expected[i] ) )
      {
        QVERIFY( value.isNull() );
        QCOMPARE( row.value( QStringLiteral( "status" ) ).toString(), QStringLiteral( "missing" ) );
      }
      else
      {
        QVERIFY( sameValue( value.toDouble(), expected[i] ) );
        QCOMPARE( row.value( QStringLiteral( "status" ) ).toString(), QStringLiteral( "ok" ) );
      }
    }
    QCOMPARE( page.value( QStringLiteral( "curve" ) ).toObject().value( QStringLiteral( "mnemonic" ) ).toString(), QStringLiteral( "VSH" ) );
    QCOMPARE( page.value( QStringLiteral( "curve" ) ).toObject().value( QStringLiteral( "unit" ) ).toString(), QStringLiteral( "v/v" ) );
    QCOMPARE( page.value( QStringLiteral( "wellbore" ) ).toObject().value( QStringLiteral( "status" ) ).toString(),
              QStringLiteral( "unconfirmed" ) );
    // 4. publish：只搬运认证结果，不重算
    const QJsonObject published = fixture.curveCall( "chain-3", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( published ) ) );
    const QString publish = published.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( published.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QVERIFY( !published.value( QStringLiteral( "commitReceiptRef" ) ).toString().isEmpty() );
    QCOMPARE( published.value( QStringLiteral( "computeCount" ) ).toInt(), 0 );
    QCOMPARE( fixture.get( compute ).value( QStringLiteral( "computeCount" ) ).toInt(), 1 ); // 核未再执行
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore + 2 );
    QStringList formats;
    for( const CatalogVersion &version : fixture.catalog.versions() )
    {
      const CatalogAsset asset = fixture.catalog.assetById( version.assetId );
      if( asset.type != QLatin1String( "agent_result" ) )
        continue;
      formats.append( asset.displayName + QLatin1Char( '|' ) + QFileInfo( version.path ).suffix() );
      QCOMPARE( version.parentVersionIds, QStringList{ fixture.ref( "GR" ).value( QStringLiteral( "source_version_id" ) ).toString() } );
      QVERIFY( version.extra.value( QStringLiteral( "kind" ) ).toString() == QStringLiteral( "agent_result_computed_curve" ) ||
               version.extra.value( QStringLiteral( "kind" ) ).toString() == QStringLiteral( "agent_result_qc" ) );
    }
    QCOMPARE( formats.size(), 2 );
    // 资产名带 MD 窗口：同井同公式的不同窗口是不同成果，不是同一资产的两个版本。
    QVERIFY( formats.contains( QStringLiteral( "petrophysics vsh_linear VSH (J1-WELL) 100-104 m|las" ) ) );
    QVERIFY( formats.contains( QStringLiteral( "petrophysics vsh_linear VSH (J1-WELL) 100-104 m QC|json" ) ) );
    QCOMPARE( fixture.modelCurveCount(), curvesBefore ); // 不自动写入 Data_service well_log 模型
    // 5. 重放同一发布请求：同 operationId、同 receipt、不重复版本
    const QJsonObject replay = fixture.curveCall( "chain-3", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( replay ) ) );
    QCOMPARE( replay.value( QStringLiteral( "operationId" ) ).toString(), publish );
    QCOMPARE( replay.value( QStringLiteral( "commitReceiptRef" ) ).toString(),
              published.value( QStringLiteral( "commitReceiptRef" ) ).toString() );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore + 2 );
    // typed 读取对已计算与已发布操作都有效，数值一致。
    const QVector<double> fromCompute = readValues( fixture, compute );
    bool publishedReadOk = false;
    const QJsonObject publishedPage = fixture.readCall( { { "operation_id", publish }, { "row_count", 16 } }, &publishedReadOk );
    QVERIFY2( publishedReadOk, qPrintable( json( publishedPage ) ) );
    const QVector<double> fromPublish = readValues( fixture, publish );
    QCOMPARE( fromCompute.size(), fromPublish.size() );
    for( int i = 0; i < fromCompute.size(); ++i )
      QVERIFY( sameValue( fromCompute.at( i ), fromPublish.at( i ) ) );
    QVERIFY( sameValue( fromPublish.at( 1 ), 0.25 ) );
    // 新请求号再发布同一成果：不二次立项、不新增版本，直接指回已有的那次发布记录。
    const QJsonObject again = fixture.curveCall( "chain-4", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY( !ok );
    QCOMPARE( again.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "petrophysics_already_published" ) );
    QCOMPARE( again.value( QStringLiteral( "operationId" ) ).toString(), publish );
    QCOMPARE( again.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore + 2 );
    QCOMPARE( fixture.catalog.assetCountsByType().value( QStringLiteral( "agent_result" ) ), 2 );
    QCOMPARE( fixture.get( compute ).value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
  }

  // 同键同意图重放原操作；同键不同公式/窗口/常数 → idempotency_conflict，不建第二操作。
  void idempotencyReplaysOriginalAndConflictsOnDifferentIntent()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    const QJsonObject inputs = fixture.inputsFor( { "GR" }, 5 );
    bool ok = false;
    const QJsonObject first = fixture.curveCall( "same-key", "prepare", inputs, kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( first ) ) );
    const QJsonObject replay = fixture.curveCall( "same-key", "prepare", inputs, kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( replay ) ) );
    QCOMPARE( replay.value( QStringLiteral( "operationId" ) ).toString(), first.value( QStringLiteral( "operationId" ) ).toString() );
    // 省略与显式 pinned-value/contract_version 是同一意图
    QJsonObject explicitArgs = fixture.phase( "same-key", "prepare", inputs, kVshFixed );
    explicitArgs.insert( QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) );
    explicitArgs.insert( QStringLiteral( "contract_version" ), 1 );
    const QJsonObject sameIntent = fixture.call( QString::fromLatin1( kCurveTool ), explicitArgs, &ok );
    QVERIFY2( ok, qPrintable( json( sameIntent ) ) );
    QCOMPARE( sameIntent.value( QStringLiteral( "operationId" ) ).toString(), first.value( QStringLiteral( "operationId" ) ).toString() );
    const auto conflict = [&]( const char *name, const QJsonObject &changedInputs, const QJsonObject &changedParameters ) {
      const QJsonObject rejected = fixture.curveCall( "same-key", "prepare", changedInputs, changedParameters, &ok );
      QVERIFY2( !ok, name );
      QCOMPARE( rejected.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "idempotency_conflict" ) );
    };
    QJsonObject otherFormula = kVshFixed;
    otherFormula.insert( QStringLiteral( "FORMULA" ), QStringLiteral( "vsh_clavier" ) );
    conflict( "formula", inputs, otherFormula );
    conflict( "window", fixture.inputsFor( { "GR" }, 4 ), kVshFixed );
    QJsonObject otherBaseline = kVshFixed;
    otherBaseline.insert( QStringLiteral( "GR_MIN" ), 30 );
    conflict( "baseline", inputs, otherBaseline );
    // compute-only 继承时的同键不同来源 → 冲突
    const QString source = first.value( QStringLiteral( "operationId" ) ).toString();
    const QJsonObject computed = fixture.curveCall( "same-compute", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    const QJsonObject recomputed = fixture.curveCall( "same-compute", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY( ok );
    QCOMPARE( recomputed.value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
    QCOMPARE( recomputed.value( QStringLiteral( "operationId" ) ).toString(), computed.value( QStringLiteral( "operationId" ) ).toString() );
  }

  // 全新宿主 + 全新 Controller（运行期钩子全失）仅凭持久 journal 恢复 compute；
  // 准备后源再变化（同井再导入）不混入未冻结的新值。
  void frozenSnapshotSurvivesHostRestartAndSourceChange()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "restart-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QString source = prepared.value( QStringLiteral( "operationId" ) ).toString();
    // 准备后源变化：模型头前进。
    LogSource extra;
    extra.fileName = QStringLiteral( "after-prepare.las" );
    extra.depths = ramp( 2, 300.0, 1.0 );
    extra.curves = { { QStringLiteral( "SP" ), QStringLiteral( "MV" ), QStringLiteral( "spontaneous" ), { -50, -60 } } };
    const QString extraPath = fixture.temp.filePath( extra.fileName );
    QVERIFY( document_fixture::write( extraPath, lasBytes( extra ) ) );
    QVERIFY2( fixture.importModel( extraPath ), qPrintable( fixture.error ) );
    // 新宿主/新会话：旧捕获（catalog/document 代次）全部失效。
    auto restarted = std::make_unique<paleo::capability::CapabilityHost>();
    AiChatController chat2;
    m_sessions.append( chat2.session().id );
    configureCapabilityCallers( restarted.get() );
    restarted->setTaskService( &fixture.tasks );
    restarted->setBindingProvider( [&] {
      return captureCapabilityBinding( &fixture.session, &fixture.catalog, &fixture.lock, &fixture.selection,
                                      chat2.toolRunner() );
    } );
    fixture.session.setHostContextProvider( [&] { return restarted->context(); } );
    chat2.toolRunner()->setTaskService( &fixture.tasks );
    bindChatToolRunner( &chat2, &fixture.assist, &fixture.layers, &fixture.catalog, fixture.project,
                        fixture.session.documentId(), restarted.get(), &fixture.session );
    chat2.toolRunner()->setResultSession( QString::fromLatin1( kChatSession ) );
    const QJsonObject computed = Fixture::runOn( *chat2.toolRunner(), QString::fromLatin1( kCurveTool ),
                                                fixture.phase( "restart-2", "compute-only", QJsonObject{ { "source_operation_id", source } } ), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    QCOMPARE( computed.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    const QString compute = computed.value( QStringLiteral( "operationId" ) ).toString();
    // 数值来自冻结快照：与基线（未受后续导入影响）的手值一致。
    const QVector<double> values = readValues( fixture, compute );
    QCOMPARE( values.size(), 5 );
    QVERIFY( sameValue( values.at( 1 ), 0.25 ) && sameValue( values.at( 4 ), 0.5 ) );
    // 重启后的宿主也能发布（父版本/授权/目标/receipt 校验照常）。
    const QJsonObject published = Fixture::runOn( *chat2.toolRunner(), QString::fromLatin1( kCurveTool ),
                                                fixture.phase( "restart-3", "publish", QJsonObject{ { "source_operation_id", compute } } ), &ok );
    QVERIFY2( ok, qPrintable( json( published ) ) );
    QCOMPARE( published.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
  }

  // 数值 provider 离线（模型库不可打开）：已准备/已计算成果的 compute、typed 读取与
  // publish 不被「不能新计算」误挡；新 prepare 明确不可用。
  void providerOfflineStillReadsAndPublishesButBlocksNewPrepare()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "offline-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QString source = prepared.value( QStringLiteral( "operationId" ) ).toString();
    const QJsonObject computed = fixture.curveCall( "offline-2", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    const QString compute = computed.value( QStringLiteral( "operationId" ) ).toString();
    // 让数值 provider 离线：移走模型库文件。
    const QString database = fixture.modelDirectory + QStringLiteral( "/data.sqlite" );
    const QString parked = fixture.temp.filePath( QStringLiteral( "data.sqlite.parked" ) );
    for( const QString &suffix : { QString(), QStringLiteral( "-wal" ), QStringLiteral( "-shm" ) } )
      if( QFileInfo::exists( database + suffix ) )
      {
        QVERIFY2( QFile::rename( database + suffix, parked + suffix ), qPrintable( database + suffix ) );
        m_parked.append( parked + suffix );
        m_originals.append( database + suffix );
      }
    QCOMPARE( fixture.modelCurveCount(), -1 ); // provider 确已离线
    AiChatToolRunner::ToolReadiness readiness = fixture.chat.toolRunner()->readiness( QString::fromLatin1( kCurveTool ),
                                                                                     fixture.phase( "x", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed ) );
    QVERIFY( !readiness.ready );
    QCOMPARE( readiness.code, QStringLiteral( "petrophysics_model_unavailable" ) );
    const QJsonObject blocked = fixture.curveCall( "offline-new", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY( !ok );
    // 已受理请求键按 Read 重放不再要求 provider
    readiness = fixture.chat.toolRunner()->readiness( QString::fromLatin1( kCurveTool ), fixture.phase( "offline-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed ) );
    QVERIFY( readiness.ready );
    const QJsonObject replay = fixture.curveCall( "offline-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY( ok );
    QCOMPARE( replay.value( QStringLiteral( "operationId" ) ).toString(), source );
    // 再算一次（新请求号）也不重读源曲线
    const QJsonObject again = fixture.curveCall( "offline-3", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( again ) ) );
    QVERIFY( sameValue( readValues( fixture, again.value( QStringLiteral( "operationId" ) ).toString() ).at( 1 ), 0.25 ) );
    QVERIFY( fixture.readCall( { { "operation_id", compute } }, &ok ).value( QStringLiteral( "ok" ) ).toBool() );
    const QJsonObject published = fixture.curveCall( "offline-4", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( published ) ) );
    QCOMPARE( published.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    // 恢复 provider
    restoreDatabase();
    QVERIFY( fixture.modelCurveCount() > 0 );
  }

  // 父版本（来源 RAW 版本）被删除：provider 在线也不放行 publish——两种离线不混同。
  void publishKeepsCommitGatesWhenParentVersionIsGone()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "parent-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QJsonObject computed = fixture.curveCall( "parent-2", "compute-only", QJsonObject{ { "source_operation_id", prepared.value( QStringLiteral( "operationId" ) ).toString() } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    const QString compute = computed.value( QStringLiteral( "operationId" ) ).toString();
    const int versionsBefore = int( fixture.catalog.versions().size() );
    const CatalogVersion parent = fixture.catalog.versionById( fixture.ref( "GR" ).value( QStringLiteral( "source_version_id" ) ).toString() );
    QVERIFY( parent.id.size() > 0 );
    QVERIFY2( fixture.catalog.removeAsset( parent.assetId, &fixture.error ), qPrintable( fixture.error ) );
    fixture.rebind();
    const QJsonObject rejected = fixture.curveCall( "parent-3", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY( !ok );
    QCOMPARE( rejected.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "input_version_missing" ) );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore - 1 ); // 没有半组成品
    // 已认证成果的 typed 读取仍有效（Catalog 父版本删除不等于成果被改）。
    QVERIFY( fixture.readCall( { { "operation_id", compute } }, &ok ).value( QStringLiteral( "ok" ) ).toBool() );
  }

  // 取消/中断/提交前故障：不误投递、不暴露半组成品、不改写已提交事实。
  void cancelStaleAndFaultsDoNotMisdeliver()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    bool ok = false;
    // 取消已 prepare 的操作：之后不能 compute，也不建持久 compute。
    const QJsonObject prepared = fixture.curveCall( "cancel-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QString source = prepared.value( QStringLiteral( "operationId" ) ).toString();
    const QJsonObject cancel = fixture.call( QStringLiteral( "paleo.operation_cancel" ), { { "operation_id", source } }, &ok );
    QVERIFY2( ok, qPrintable( json( cancel ) ) );
    QCOMPARE( cancel.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "cancel_requested" ) );
    const QJsonObject refused = fixture.curveCall( "cancel-2", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY( !ok );
    QCOMPARE( refused.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "source_result_unavailable" ) );
    // 作废在途：中断后迟到的结果不再回灌，runner 不悬挂。
    {
      const QString curve = QString::fromLatin1( kCurveTool );
      QSignalSpy finished( fixture.chat.toolRunner(), &AiChatToolRunner::toolFinished );
      fixture.chat.toolRunner()->run(
          { QUuid::createUuid().toString( QUuid::WithoutBraces ), curve,
            QString::fromUtf8( QJsonDocument( fixture.phase( "stale-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed ) )
                                   .toJson( QJsonDocument::Compact ) ) } );
      fixture.chat.toolRunner()->interrupt();
      pump( 1500 );
      QCOMPARE( finished.size(), 0 );
      QVERIFY( !fixture.chat.toolRunner()->busy() );
    }
    // 提交前成员写失败：私有 OUTPUT 被改 → publish 拒绝、无新版本；恢复后可发布。
    const QJsonObject computed = fixture.curveCall( "fault-1", "compute-only", QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY( !ok ); // 已取消的来源
    const QJsonObject fresh = fixture.curveCall( "fault-0", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( fresh ) ) );
    const QJsonObject okCompute = fixture.curveCall( "fault-1", "compute-only", QJsonObject{ { "source_operation_id", fresh.value( QStringLiteral( "operationId" ) ).toString() } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( okCompute ) ) );
    const QString compute = okCompute.value( QStringLiteral( "operationId" ) ).toString();
    const QString las = Fixture::findFile( fixture.project + QStringLiteral( "/.paleo" ), QStringLiteral( "OUTPUT.las" ) );
    QVERIFY( !las.isEmpty() );
    QFile lasFile( las );
    QVERIFY( lasFile.open( QIODevice::ReadOnly ) );
    const QByteArray original = lasFile.readAll();
    lasFile.close();
    QVERIFY( lasFile.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
    QVERIFY( lasFile.write( original.left( original.size() / 2 ) ) > 0 );
    lasFile.close();
    const int versionsBefore = int( fixture.catalog.versions().size() );
    const QJsonObject corrupted = fixture.curveCall( "fault-2", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY( !ok );
    QCOMPARE( corrupted.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "artifact_changed" ) );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore );
    QVERIFY( lasFile.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
    QCOMPARE( lasFile.write( original ), original.size() );
    lasFile.close();
    const QJsonObject published = fixture.curveCall( "fault-3", "publish", QJsonObject{ { "source_operation_id", compute } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( published ) ) );
    QCOMPARE( published.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    // 提交后取消：receipt 与正式文件保留，不伪回滚。
    const QString publish = published.value( QStringLiteral( "operationId" ) ).toString();
    const QJsonObject late = fixture.call( QStringLiteral( "paleo.operation_cancel" ), { { "operation_id", publish } }, &ok );
    QCOMPARE( late.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "cancel_after_commit" ) );
    const QJsonObject after = fixture.get( publish );
    QCOMPARE( after.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( after.value( QStringLiteral( "commitReceiptRef" ) ).toString(), published.value( QStringLiteral( "commitReceiptRef" ) ).toString() );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore + 2 );
  }

  // readiness 按阶段：新 prepare 需要 provider；继承/publish/读取不需要；只读工程挡写放读。
  void readinessIsPhaseScoped()
  {
    using paleo::host::Read;
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    AiChatToolRunner *runner = fixture.chat.toolRunner();
    const QString curve = QString::fromLatin1( kCurveTool ), read = QString::fromLatin1( kReadTool );
    QVERIFY( runner->readiness( curve, fixture.phase( "r1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed ) ).ready );
    QVERIFY( runner->readiness( curve, fixture.phase( "r2", "compute-only", QJsonObject{ { "source_operation_id", "op-9" } } ) ).ready );
    QVERIFY( runner->readiness( curve, fixture.phase( "r3", "publish", QJsonObject{ { "source_operation_id", "op-9" } } ) ).ready );
    QVERIFY( runner->readiness( read, { { "operation_id", "op-9" } } ).ready );
    QVERIFY( runner->readiness( curve, QJsonObject(), true ).ready ); // 枚举不依赖实参
    QStringList advertised;
    for( const AiToolSpec &tool : runner->availableTools() )
      advertised.append( tool.name );
    QVERIFY( advertised.contains( curve ) && advertised.contains( read ) );
    // 无 provider（模型库缺席）只挡新 prepare。
    const QString database = fixture.modelDirectory + QStringLiteral( "/data.sqlite" );
    const QString parked = fixture.temp.filePath( QStringLiteral( "data.sqlite.parked" ) );
    for( const QString &suffix : { QString(), QStringLiteral( "-wal" ), QStringLiteral( "-shm" ) } )
      if( QFileInfo::exists( database + suffix ) )
      {
        QVERIFY( QFile::rename( database + suffix, parked + suffix ) );
        m_parked.append( parked + suffix );
        m_originals.append( database + suffix );
      }
    QCOMPARE( runner->readiness( curve, fixture.phase( "r1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed ) ).code,
              QStringLiteral( "petrophysics_model_unavailable" ) );
    QVERIFY( runner->readiness( curve, fixture.phase( "r2", "compute-only", QJsonObject{ { "source_operation_id", "op-9" } } ) ).ready );
    QVERIFY( runner->readiness( curve, fixture.phase( "r3", "publish", QJsonObject{ { "source_operation_id", "op-9" } } ) ).ready );
    QVERIFY( runner->readiness( read, { { "operation_id", "op-9" } } ).ready );
    advertised.clear();
    for( const AiToolSpec &tool : runner->availableTools() )
      advertised.append( tool.name );
    QVERIFY( advertised.contains( read ) );
    restoreDatabase();
    // 只读工程：prepare/compute/publish 被 effect 门挡住，成果读取（Read）仍就绪。
    fixture.host.setBindingProvider( [&] {
      auto binding = captureCapabilityBinding( &fixture.session, &fixture.catalog, &fixture.lock, &fixture.selection, runner );
      binding.context.readOnly = true;
      return binding;
    } );
    QCOMPARE( runner->readiness( curve, fixture.phase( "r1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed ) ).code,
              QStringLiteral( "project_read_only" ) );
    QCOMPARE( runner->readiness( curve, fixture.phase( "r3", "publish", QJsonObject{ { "source_operation_id", "op-9" } } ) ).code,
              QStringLiteral( "project_read_only" ) );
    QVERIFY( runner->readiness( read, { { "operation_id", "op-9" } } ).ready );
    Q_UNUSED( Read )
  }

  // 只读绑定：新 prepare / compute-only / publish 被宿主效果门挡住；同键重放经宿主恢复层
  // 按阶段效果复核同样被拒（宿主既有口径）；typed 读取不受影响；不产生任何新版本。
  void readOnlyProjectRejectsEveryPhaseButStillReads()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    const int versionsBefore = int( fixture.catalog.versions().size() );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "ro-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QString source = prepared.value( QStringLiteral( "operationId" ) ).toString();
    const QJsonObject computed = fixture.curveCall( "ro-2", "compute-only",
                                                    QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    const QString compute = computed.value( QStringLiteral( "operationId" ) ).toString();
    fixture.host.setBindingProvider( [&] {
      auto binding = captureCapabilityBinding( &fixture.session, &fixture.catalog, &fixture.lock, &fixture.selection,
                                               fixture.chat.toolRunner() );
      binding.context.readOnly = true;
      return binding;
    } );
    const auto rejected = [&]( const char *key, const QString &intent, const QJsonObject &inputs ) {
      const QJsonObject response = fixture.curveCall( key, intent, inputs, intent == QLatin1String( "prepare" ) ? kVshFixed : QJsonObject(), &ok );
      QVERIFY2( !ok, qPrintable( json( response ) ) );
      QCOMPARE( response.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "project_read_only" ) );
      QVERIFY( !response.contains( QStringLiteral( "operationId" ) ) );
    };
    rejected( "ro-3", QStringLiteral( "prepare" ), fixture.inputsFor( { "GR" }, 5 ) );
    rejected( "ro-4", QStringLiteral( "compute-only" ), QJsonObject{ { "source_operation_id", source } } );
    rejected( "ro-5", QStringLiteral( "publish" ), QJsonObject{ { "source_operation_id", compute } } );
    // 同键重放：宿主恢复层按 prepare 阶段效果复核 → 只读下同样拒绝（不是静默放行）。
    rejected( "ro-1", QStringLiteral( "prepare" ), fixture.inputsFor( { "GR" }, 5 ) );
    // typed 读取：只读不受影响。
    const QJsonObject page = fixture.readCall( { { "operation_id", compute } }, &ok );
    QVERIFY2( ok, qPrintable( json( page ) ) );
    QCOMPARE( page.value( QStringLiteral( "rows" ) ).toArray().size(), 5 );
    QCOMPARE( int( fixture.catalog.versions().size() ), versionsBefore );
  }

  // 冻结快照在 prepare 之后被改动：compute-only 经生产路径如实拒绝（不回落当前曲线重读），
  // 不立项、不发布；同一内容重新 prepare 会修复被改坏的快照并恢复可计算。
  void tamperedSnapshotRefusesComputeThroughProductionPath()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    const int versionsBefore = int( fixture.catalog.versions().size() );
    const int curvesBefore = fixture.modelCurveCount();
    QVERIFY( curvesBefore > 0 );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "tamper-1", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QString source = prepared.value( QStringLiteral( "operationId" ) ).toString();
    const QString snapshot = Fixture::findFile( fixture.project + QStringLiteral( "/.paleo" ), QStringLiteral( "curves.bin" ) );
    QVERIFY( !snapshot.isEmpty() );
    {
      QFile file( snapshot );
      QVERIFY( file.open( QIODevice::ReadWrite ) );
      QVERIFY( file.seek( file.size() - 8 ) );
      const QByteArray original = file.read( 1 );
      QVERIFY( file.seek( file.size() - 8 ) );
      QCOMPARE( file.write( QByteArray( 1, char( original.at( 0 ) ^ 0x01 ) ) ), 1 );
    }
    const QJsonObject refused = fixture.curveCall( "tamper-2", "compute-only",
                                                   QJsonObject{ { "source_operation_id", source } }, QJsonObject(), &ok );
    QVERIFY( !ok );
    QVERIFY2( reportsCode( refused, QStringLiteral( "petrophysics_snapshot_unavailable" ) ), qPrintable( json( refused ) ) );
    QVERIFY( !refused.contains( QStringLiteral( "operationId" ) ) ); // 立项前即拒，没有留下半个 compute 操作
    QCOMPARE( int( fixture.catalog.versions().size() ), versionsBefore );
    QCOMPARE( fixture.modelCurveCount(), curvesBefore );
    // 同一内容重新 prepare：内容寻址目录被改坏 → 用本次编码内容原子修复 → 再次可计算。
    const QJsonObject repaired = fixture.curveCall( "tamper-3", "prepare", fixture.inputsFor( { "GR" }, 5 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( repaired ) ) );
    const QString fresh = repaired.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( fresh != source );
    QCOMPARE( repaired.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "snapshot_sha256" ) ).toString(),
              prepared.value( QStringLiteral( "frozen" ) ).toObject().value( QStringLiteral( "snapshot_sha256" ) ).toString() ); // 同内容同摘要
    const QJsonObject computed = fixture.curveCall( "tamper-4", "compute-only",
                                                    QJsonObject{ { "source_operation_id", fresh } }, QJsonObject(), &ok );
    QVERIFY2( ok, qPrintable( json( computed ) ) );
    QVERIFY( !computed.value( QStringLiteral( "operationId" ) ).toString().isEmpty() );
  }

  // 伪造引用：错来源版本/未知曲线/冒名井/跨工程/伪造井支——物化前拒绝，不建操作。
  void rejectsForgedReferencesBeforeMaterialization()
  {
    Fixture fixture;
    QVERIFY2( fixture.openHost( { standardSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    const int versionsBefore = int( fixture.catalog.versions().size() );
    bool ok = false;
    const auto reject = [&]( const char *name, const QJsonObject &inputs, const QString &code ) {
      const QJsonObject response = fixture.curveCall( name, "prepare", inputs, kVshFixed, &ok );
      QVERIFY2( !ok, name );
      QVERIFY2( reportsCode( response, code ), qPrintable( QString::fromLatin1( name ) + QStringLiteral( ": " ) + json( response ) ) );
      QVERIFY( !response.contains( QStringLiteral( "operationId" ) ) );
    };
    const QJsonObject good = fixture.inputsFor( { "GR" }, 5 );
    QJsonObject inputs = good;
    {
      QJsonObject roles = inputs.value( QStringLiteral( "roles" ) ).toObject();
      QJsonObject ref = roles.value( QStringLiteral( "GR" ) ).toObject();
      ref.insert( QStringLiteral( "source_version_id" ), QStringLiteral( "ver-not-a-version" ) );
      roles.insert( QStringLiteral( "GR" ), ref );
      inputs.insert( QStringLiteral( "roles" ), roles );
    }
    reject( "source-version", inputs, QStringLiteral( "curve_source_mapping_unavailable" ) );
    inputs = good;
    {
      QJsonObject roles = inputs.value( QStringLiteral( "roles" ) ).toObject();
      QJsonObject ref = roles.value( QStringLiteral( "GR" ) ).toObject();
      ref.insert( QStringLiteral( "curve_id" ), QStringLiteral( "999999" ) );
      roles.insert( QStringLiteral( "GR" ), ref );
      inputs.insert( QStringLiteral( "roles" ), roles );
    }
    reject( "unknown-curve", inputs, QStringLiteral( "petrophysics_curve_mismatch" ) );
    inputs = good;
    {
      QJsonObject roles = inputs.value( QStringLiteral( "roles" ) ).toObject();
      QJsonObject ref = roles.value( QStringLiteral( "GR" ) ).toObject();
      ref.insert( QStringLiteral( "well_id" ), QStringLiteral( "8" ) );
      roles.insert( QStringLiteral( "GR" ), ref );
      inputs.insert( QStringLiteral( "roles" ), roles );
    }
    reject( "forged-well", inputs, QStringLiteral( "petrophysics_well_mismatch" ) );
    inputs = good;
    {
      QJsonObject well = inputs.value( QStringLiteral( "well_ref" ) ).toObject();
      well.insert( QStringLiteral( "document_id" ), QStringLiteral( "another-document" ) );
      inputs.insert( QStringLiteral( "well_ref" ), well );
      // 引用里的来源文档一并伪造到同一"其它文档"：引用与 well_ref 自洽，才轮到宿主判作用域。
      QJsonObject roles = inputs.value( QStringLiteral( "roles" ) ).toObject();
      QJsonObject ref = roles.value( QStringLiteral( "GR" ) ).toObject();
      QJsonObject source = ref.value( QStringLiteral( "source_ref" ) ).toObject();
      source.insert( QStringLiteral( "documentId" ), QStringLiteral( "another-document" ) );
      ref.insert( QStringLiteral( "source_ref" ), source );
      roles.insert( QStringLiteral( "GR" ), ref );
      inputs.insert( QStringLiteral( "roles" ), roles );
    }
    reject( "cross-document", inputs, QStringLiteral( "well_ref_scope_mismatch" ) );
    inputs = good;
    {
      QJsonObject roles = inputs.value( QStringLiteral( "roles" ) ).toObject();
      QJsonObject ref = roles.value( QStringLiteral( "GR" ) ).toObject();
      ref.insert( QStringLiteral( "wellbore_key" ), QStringLiteral( "main" ) ); // 来源并未确认井支
      roles.insert( QStringLiteral( "GR" ), ref );
      inputs.insert( QStringLiteral( "roles" ), roles );
    }
    reject( "forged-bore", inputs, QStringLiteral( "petrophysics_wellbore_mismatch" ) );
    reject( "path-as-role", [&] { QJsonObject bad = good; bad.insert( QStringLiteral( "roles" ), QJsonObject{ { "GR", QStringLiteral( "/host/std.las" ) } } ); return bad; }(),
           QStringLiteral( "petrophysics_roles_invalid" ) );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore );
  }

private:
  QStringList m_parked, m_originals;
  void restoreDatabase()
  {
    for( int i = 0; i < m_parked.size(); ++i )
      QVERIFY( QFile::rename( m_parked.at( i ), m_originals.at( i ) ) );
    m_parked.clear();
    m_originals.clear();
  }
};

int main( int argc, char **argv )
{
  TestJ1PetrophysOperations test;
  return runHostTest( &test, argc, argv );
}
#include "tst_j1_petrophys_operations.moc"
