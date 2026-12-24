// 层：测试壳
// tests/tst_m4_curveexpression_operations.cpp — M4 宿主/Runner/Recovery 生产端到端闭环测试。
#include "m4_curveexpression_fixture.h"

#include "services/operationretention.h"

#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QtTest>

using namespace m4_fixture;
using namespace paleo::curve_expr_atom;

class TestM4CurveExpressionOperations : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled( true ); }

  void endToEndPrepareComputeReadPublishAndReload()
  {
    HostFixture f;
    QVERIFY2( f.openHost( { standardSource() } ), qPrintable( f.error ) );
    const int initialCurves = f.modelCurveCount();
    const int initialVersions = int( f.catalog.versions().size() );

    // 1) prepare -> compute-only -> typed read (before publish) -> publish -> duplicate publish rejection
    const QJsonObject prepArgs = prepareArgs(
        f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
        QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                    varObj( QStringLiteral( "B" ), f.ref( QStringLiteral( "B" ) ), 0, 6 ) },
        QStringLiteral( "where(A != 0, B / A, 0)" ), QStringLiteral( "BA_M4" ), true,
        QStringLiteral( "op-prep-1" ) );
    bool ok = false;
    const QJsonObject prep = f.exprCall( prepArgs, &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( prep ).toJson() ) );
    QCOMPARE( prep.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    const QString prepId = prep.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( !prepId.isEmpty() );

    const QJsonObject comp = f.exprCall( inheritArgs( QStringLiteral( "op-comp-1" ), QStringLiteral( "compute-only" ), prepId ), &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( comp ).toJson() ) );
    QCOMPARE( comp.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( comp.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( f.modelCurveCount(), initialCurves );
    QCOMPARE( int( f.catalog.versions().size() ), initialVersions );
    const QString compId = comp.value( QStringLiteral( "operationId" ) ).toString();

    const QJsonObject summary = f.readCall( { { QStringLiteral( "operation_id" ), compId },
                                              { QStringLiteral( "view" ), QStringLiteral( "summary" ) } },
                                            &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( summary ).toJson() ) );
    QCOMPARE( summary.value( QStringLiteral( "output" ) ).toObject().value( QStringLiteral( "finite" ) ).toInt(), 4 );

    const QJsonObject samples = f.readCall( { { QStringLiteral( "operation_id" ), compId },
                                              { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                                              { QStringLiteral( "first_row" ), 0 },
                                              { QStringLiteral( "row_count" ), 6 } },
                                            &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( samples ).toJson() ) );
    QCOMPARE( samples.value( QStringLiteral( "rows" ) ).toArray().size(), 6 );
    QCOMPARE( samples.value( QStringLiteral( "rows" ) ).toArray().at( 1 ).toObject().value( QStringLiteral( "value" ) ).toDouble(),
              4.0 );

    const QJsonObject pub = f.exprCall( inheritArgs( QStringLiteral( "op-pub-1" ), QStringLiteral( "publish" ), compId ), &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( pub ).toJson() ) );
    QCOMPARE( pub.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( int( f.catalog.versions().size() ), initialVersions + 3 );
    QCOMPARE( f.modelCurveCount(), initialCurves ); // well_log model untouched
    const QString pubId = pub.value( QStringLiteral( "operationId" ) ).toString();

    // Duplicate publish with different client_request_id rejected cleanly.
    const QJsonObject dupPub = f.exprCall( inheritArgs( QStringLiteral( "op-pub-2" ), QStringLiteral( "publish" ), compId ), &ok );
    QVERIFY( !ok );
    QCOMPARE( dupPub.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "curve_expression_already_published" ) );

    // Constant expression without variables works too.
    QJsonObject constReq = prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 4 ), QJsonArray{},
                                        QStringLiteral( "2" ), QStringLiteral( "C2" ), true,
                                        QStringLiteral( "op-const-prep" ) );
    const QJsonObject constPrep = f.exprCall( constReq, &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( constPrep ).toJson() ) );
    const QJsonObject constComp = f.exprCall(
        inheritArgs( QStringLiteral( "op-const-comp" ), QStringLiteral( "compute-only" ),
                     constPrep.value( QStringLiteral( "operationId" ) ).toString() ),
        &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( constComp ).toJson() ) );

    // OperationRetention protects snapshot path of active prepare record from GC.
    const paleo::storage::OperationRetention ret = paleo::storage::operationRetention( f.project );
    const QDir snapDir( f.operationDir() + QStringLiteral( "/curveexpr-snapshots" ) );
    const QStringList subDirs = snapDir.entryList( QDir::Dirs | QDir::NoDotAndDotDot );
    QVERIFY( subDirs.size() >= 2 ); // 已发布 op-prep-1 + 活动 prepare op-const-prep 各一份
    // 逐目录断言（含活动 prepare 记录的快照），不依赖按名称排序的首项。
    for( const QString &sub : subDirs )
    {
      const QString snapAbs = snapDir.filePath( sub + QStringLiteral( "/snapshot.bin" ) );
      QVERIFY2( ret.complete && ret.protectsPath( snapAbs ), qPrintable( snapAbs ) );
    }

    // Simulate host restart (fresh CapabilityHost + AiChatController wired to same persistent directory)
    auto restarted = std::make_unique<paleo::capability::CapabilityHost>();
    AiChatController chat2;
    configureCapabilityCallers( restarted.get() );
    restarted->setTaskService( &f.tasks );
    restarted->setBindingProvider( [&] {
      return captureCapabilityBinding( &f.session, &f.catalog, &f.lock, &f.selection, chat2.toolRunner() );
    } );
    f.session.setHostContextProvider( [&] { return restarted->context(); } );
    chat2.toolRunner()->setTaskService( &f.tasks );
    bindChatToolRunner( &chat2, &f.assist, &f.layers, &f.catalog, f.project, f.session.documentId(),
                        restarted.get(), &f.session );
    chat2.toolRunner()->setResultSession( QString::fromLatin1( kChatSession ) );

    const QJsonObject reloadedRead = HostFixture::runOn(
        *chat2.toolRunner(), QLatin1String( kReadToolName ),
        { { QStringLiteral( "operation_id" ), pubId }, { QStringLiteral( "view" ), QStringLiteral( "recipe" ) } },
        &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( reloadedRead ).toJson() ) );
    QCOMPARE( reloadedRead.value( QStringLiteral( "unit_honesty" ) ).toObject().value( QStringLiteral( "unit_status" ) ).toString(),
              QStringLiteral( "unknown" ) );

    // Read-only project allows idempotent replay of succeeded/committed keys, rejects new prepare.
    f.catalog.setLockedReadOnly( true );
    const QJsonObject compReplay = HostFixture::runOn(
        *chat2.toolRunner(), QLatin1String( kToolName ),
        inheritArgs( QStringLiteral( "op-comp-1" ), QStringLiteral( "compute-only" ), prepId ), &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( compReplay ).toJson() ) );
    QCOMPARE( compReplay.value( QStringLiteral( "operationId" ) ).toString(), compId );

    const QJsonObject pubReplay = HostFixture::runOn(
        *chat2.toolRunner(), QLatin1String( kToolName ),
        inheritArgs( QStringLiteral( "op-pub-1" ), QStringLiteral( "publish" ), compId ), &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( pubReplay ).toJson() ) );
    QCOMPARE( pubReplay.value( QStringLiteral( "operationId" ) ).toString(), pubId );

    QJsonObject newPrep = prepArgs;
    newPrep.insert( QStringLiteral( "client_request_id" ), QStringLiteral( "op-prep-ro-new" ) );
    const QJsonObject roReject = HostFixture::runOn( *chat2.toolRunner(), QLatin1String( kToolName ), newPrep, &ok );
    QVERIFY( !ok );
    QCOMPARE( roReject.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "project_read_only" ) );
    f.catalog.setLockedReadOnly( false );
  }

  void paginatedCursorDiagnosticsAndSnapshotTamper()
  {
    HostFixture f;
    QVERIFY2( f.openHost( { standardSource() } ), qPrintable( f.error ) );
    bool ok = false;

    // 1) Invalid expression returns structured code + field + bounded compile diagnostic via runner.
    const QJsonObject badExpr = f.exprCall(
        prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ), QJsonArray{},
                     QStringLiteral( "unknownfn(1)" ), QStringLiteral( "BAD" ), true, QStringLiteral( "diag-1" ) ),
        &ok );
    QVERIFY( !ok );
    QCOMPARE( badExpr.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "curve_expression_unknown_function" ) );
    QCOMPARE( badExpr.value( QStringLiteral( "field" ) ).toString(), QStringLiteral( "parameters.EXPRESSION" ) );
    QVERIFY( badExpr.value( QStringLiteral( "diagnostic" ) ).toObject().contains( QStringLiteral( "supported_functions" ) ) );

    // 2) Cursor pagination across multiple pages (2 rows * 3 pages = 6 rows).
    const QJsonObject prep = f.exprCall(
        prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "GR" ) ), 0, 6 ),
                     QJsonArray{ varObj( QStringLiteral( "GR" ), f.ref( QStringLiteral( "GR" ) ), 0, 6 ) },
                     QStringLiteral( "GR * 0.5" ), QStringLiteral( "half_gr" ), true, QStringLiteral( "pg-p" ) ),
        &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( prep ).toJson() ) );
    const QJsonObject comp = f.exprCall(
        inheritArgs( QStringLiteral( "pg-c" ), QStringLiteral( "compute-only" ),
                     prep.value( QStringLiteral( "operationId" ) ).toString() ),
        &ok );
    QVERIFY2( ok, qPrintable( QJsonDocument( comp ).toJson() ) );
    const QString compId = comp.value( QStringLiteral( "operationId" ) ).toString();

    QJsonArray collected;
    QString cursor;
    for( int pageIdx = 0; pageIdx < 3; ++pageIdx )
    {
      QJsonObject rArgs{ { QStringLiteral( "operation_id" ), compId },
                         { QStringLiteral( "view" ), QStringLiteral( "samples" ) } };
      if( cursor.isEmpty() )
      {
        rArgs.insert( QStringLiteral( "first_row" ), 0 );
        rArgs.insert( QStringLiteral( "row_count" ), 2 );
      }
      else
        rArgs.insert( QStringLiteral( "cursor" ), cursor );
      const QJsonObject page = f.readCall( rArgs, &ok );
      QVERIFY2( ok, qPrintable( QJsonDocument( page ).toJson() ) );
      for( const QJsonValue &row : page.value( QStringLiteral( "rows" ) ).toArray() )
        collected.append( row );
      const QJsonObject pageMeta = page.value( QStringLiteral( "page" ) ).toObject();
      QCOMPARE( pageMeta.value( QStringLiteral( "has_more" ) ).toBool(), pageIdx < 2 );
      cursor = pageMeta.value( QStringLiteral( "next_cursor" ) ).toString();
    }
    QCOMPARE( collected.size(), 6 );
    QCOMPARE( collected.at( 5 ).toObject().value( QStringLiteral( "value" ) ).toDouble(), 60.0 );

    // 3) Tampered snapshot is rejected before/during compute-only.
    const QJsonObject prepTamper = f.exprCall(
        prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "GR" ) ), 0, 6 ), QJsonArray{},
                     QStringLiteral( "2" ), QStringLiteral( "c2_tamper" ), true, QStringLiteral( "tamp-p" ) ),
        &ok );
    QVERIFY( ok );
    const QDir snapDir( f.operationDir() + QStringLiteral( "/curveexpr-snapshots" ) );
    for( const QString &sub : snapDir.entryList( QDir::Dirs | QDir::NoDotAndDotDot ) )
    {
      QFile sf( snapDir.filePath( sub + QStringLiteral( "/snapshot.bin" ) ) );
      if( sf.open( QIODevice::ReadWrite ) )
      {
        sf.seek( sf.size() - 4 );
        sf.write( QByteArray( 4, '\x5a' ) );
        sf.close();
      }
    }
    const QJsonObject failComp = f.exprCall(
        inheritArgs( QStringLiteral( "tamp-c" ), QStringLiteral( "compute-only" ),
                     prepTamper.value( QStringLiteral( "operationId" ) ).toString() ),
        &ok );
    QVERIFY( !ok );
    QVERIFY( !failComp.value( QStringLiteral( "code" ) ).toString().isEmpty() );
  }
};

int main( int argc, char **argv )
{
  TestM4CurveExpressionOperations tc;
  return runHostTest( &tc, argc, argv );
}
#include "tst_m4_curveexpression_operations.moc"
