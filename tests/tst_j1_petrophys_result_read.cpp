// 层：测试壳
// J1 成果 typed 读取（paleo.petrophysics_curve_read）端到端：只读本能力已计算/已发布的
// 认证成果；行窗/游标分页有界且合法 JSON；缺测以 null+状态表达；错 scope/能力/旧
// schema、尚无成果、被改动的工件、伪造路径/端口、来源 provider 离线等场景的判定。
#include "j1_petrophys_fixture.h"

#include "workflow/capabilitygateway.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtTest>

using namespace j1_fixture;
using namespace paleo;

namespace
{

const QJsonObject kVshFixed{ { "FORMULA", "vsh_linear" }, { "OUTPUT_MNEMONIC", "VSH" }, { "GR_BASELINE_MODE", "fixed" },
                            { "GR_MIN", 20 }, { "GR_MAX", 100 }, { "GR_BASELINE_UNIT", "API" } };

LogSource longSource()
{
  LogSource source;
  source.fileName = QStringLiteral( "long.las" );
  source.depths = ramp( 40, 100.0, 0.125 );
  QVector<double> gr;
  for( int i = 0; i < 40; ++i )
    gr.append( i % 11 == 7 ? kNull : 20.0 + 2.0 * i ); // 20–98，每 11 行一个缺测
  source.curves = { { QStringLiteral( "GR" ), QStringLiteral( "API" ), QStringLiteral( "gamma ray" ), gr } };
  return source;
}

QJsonArray rowsOf( const QJsonObject &page ) { return page.value( QStringLiteral( "rows" ) ).toArray(); }

} // namespace

class TestJ1PetrophysResultRead : public QObject
{
  Q_OBJECT
  QStringList m_sessions, m_parked, m_originals;
  QString m_failure;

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
    restoreDatabase();
  }

  // 准备 + 计算一条 40 样本曲线，compute 操作 id 经 *compute 返回。
  // 非空返回类型的函数里不能用 QVERIFY（失败分支 return; 与返回类型冲突）。
  bool computedFixture( Fixture &fixture, QString *compute )
  {
    if( !fixture.openHost( { longSource() } ) )
    {
      m_failure = fixture.error;
      return false;
    }
    m_sessions.append( fixture.chat.session().id );
    bool ok = false;
    const QJsonObject prepared = fixture.curveCall( "r-1", "prepare", fixture.inputsFor( { "GR" }, 40 ), kVshFixed, &ok );
    const QJsonObject computed = ok ? fixture.curveCall( "r-2", "compute-only",
                                                         QJsonObject{ { "source_operation_id", prepared.value( QStringLiteral( "operationId" ) ).toString() } },
                                                         QJsonObject(), &ok )
                                    : QJsonObject();
    if( !ok || computed.value( QStringLiteral( "operationId" ) ).toString().isEmpty() )
    {
      m_failure = json( ok ? computed : prepared );
      return false;
    }
    *compute = computed.value( QStringLiteral( "operationId" ) ).toString();
    return true;
  }


  // 行窗/游标分页：有界、连续、合法 JSON；缺测 = null + 状态；不触发任何计算或发布。
  void pagesAreBoundedContinuousAndLegalJson()
  {
    Fixture fixture;
    QString compute;
    QVERIFY2( computedFixture( fixture, &compute ), qPrintable( m_failure ) );
    QVERIFY( !compute.isEmpty() );
    const int versionsBefore = int( fixture.catalog.versions().size() );
    bool ok = false;
    const QJsonObject all = fixture.readCall( { { "operation_id", compute } }, &ok );
    QVERIFY2( ok, qPrintable( json( all ) ) );
    QCOMPARE( rowsOf( all ).size(), 40 ); // 默认页长 64 → 一页读完
    QCOMPARE( all.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "has_more" ) ).toBool(), false );
    QCOMPARE( all.value( QStringLiteral( "artifact" ) ).toObject().value( QStringLiteral( "rows" ) ).toInt(), 40 );
    QCOMPARE( all.value( QStringLiteral( "artifact" ) ).toObject().value( QStringLiteral( "port" ) ).toString(), QStringLiteral( "OUTPUT" ) );
    QCOMPARE( all.value( QStringLiteral( "artifact" ) ).toObject().value( QStringLiteral( "sha256" ) ).toString().size(), 64 );
    QCOMPARE( all.value( QStringLiteral( "operation_id" ) ).toString(), compute );
    QCOMPARE( all.value( QStringLiteral( "operation" ) ).toObject().value( QStringLiteral( "execution" ) ).toString(),
              QStringLiteral( "succeeded" ) );
    QCOMPARE( all.value( QStringLiteral( "operation" ) ).toObject().value( QStringLiteral( "commitState" ) ).toString(),
              QStringLiteral( "not_requested" ) ); // compute-only：尚未发布，如实带出
    QCOMPARE( all.value( QStringLiteral( "operation" ) ).toObject().value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
    // 分页：16/16/8，MD 连续，缺测位置一致。
    QJsonArray collected;
    QString cursor;
    int pages = 0;
    do
    {
      QJsonObject args{ { "operation_id", compute }, { "row_count", 16 } };
      if( !cursor.isEmpty() )
        args.insert( QStringLiteral( "cursor" ), cursor );
      const QJsonObject page = fixture.readCall( args, &ok );
      QVERIFY2( ok, qPrintable( json( page ) ) );
      const QString text = QString::fromUtf8( QJsonDocument( page ).toJson( QJsonDocument::Compact ) );
      QVERIFY( text.size() < 16 * 1024 );
      QVERIFY( !text.contains( QLatin1String( "NaN" ) ) && !text.contains( QLatin1String( "Infinity" ) ) );
      QVERIFY( !text.contains( QLatin1String( ".las" ) ) && !text.contains( QLatin1String( "/.paleo/" ) ) );
      const QJsonArray rows = rowsOf( page );
      QVERIFY( rows.size() <= 16 );
      for( const QJsonValue value : rows )
        collected.append( value );
      cursor = page.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).toString();
      ++pages;
    } while( !cursor.isEmpty() && pages < 10 );
    QCOMPARE( pages, 3 );
    QCOMPARE( collected.size(), 40 );
    for( int i = 0; i < 40; ++i )
    {
      const QJsonObject row = collected.at( i ).toObject();
      QCOMPARE( row.value( QStringLiteral( "md" ) ).toDouble(), 100.0 + 0.125 * i );
      const bool missing = i % 11 == 7;
      QCOMPARE( row.value( QStringLiteral( "value" ) ).isNull(), missing );
      QCOMPARE( row.value( QStringLiteral( "status" ) ).toString(), missing ? QStringLiteral( "missing" ) : QStringLiteral( "ok" ) );
      if( !missing )
      {
        const double gr = 20.0 + 2.0 * i;
        QVERIFY( std::abs( row.value( QStringLiteral( "value" ) ).toDouble() - std::min( 1.0, ( gr - 20.0 ) / 80.0 ) ) < 1e-6 );
      }
    }
    QVERIFY( fixture.readCall( { { "operation_id", compute }, { "first_row", 39 }, { "row_count", 16 } }, &ok ).value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "returned" ) ).toInt() == 1 );
    const QJsonObject past = fixture.readCall( { { "operation_id", compute }, { "first_row", 100 } }, &ok );
    QVERIFY( ok );
    QCOMPARE( rowsOf( past ).size(), 0 );
    QCOMPARE( fixture.catalog.versions().size(), versionsBefore ); // 读取不发布
    QCOMPARE( fixture.get( compute ).value( QStringLiteral( "computeCount" ) ).toInt(), 1 ); // 读取不计算
  }

  // 记录准入：未知 id、旧 schema 记录、其它调用方作用域、尚无成果的操作都不是许可。
  void admissionRejectsForeignAndResultlessRecords()
  {
    Fixture fixture;
    QString compute;
    QVERIFY2( computedFixture( fixture, &compute ), qPrintable( m_failure ) );
    bool ok = false;
    const QJsonObject unknown = fixture.readCall( { { "operation_id", "op-does-not-exist" } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( unknown.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "operation_not_found" ) );
    // 其它调用方作用域：另一个会话串派生出不同 Agent 作用域，互不可见。
    AiChatController stranger;
    m_sessions.append( stranger.session().id );
    stranger.toolRunner()->setTaskService( &fixture.tasks );
    bindChatToolRunner( &stranger, &fixture.assist, &fixture.layers, &fixture.catalog, fixture.project,
                        fixture.session.documentId(), &fixture.host, &fixture.session );
    stranger.toolRunner()->setResultSession( QStringLiteral( "j1-other-chat" ) );
    const QJsonObject foreign = Fixture::runOn( *stranger.toolRunner(), QString::fromLatin1( kReadTool ),
                                               { { "operation_id", compute } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( foreign.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "operation_not_found" ) );
    // 尚无成果：prepare 之后的操作不可读，但如实带出状态。
    const QJsonObject prepared = fixture.curveCall( "adm-1", "prepare", fixture.inputsFor( { "GR" }, 40 ), kVshFixed, &ok );
    QVERIFY2( ok, qPrintable( json( prepared ) ) );
    const QJsonObject early = fixture.readCall( { { "operation_id", prepared.value( QStringLiteral( "operationId" ) ).toString() } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( early.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "petrophysics_result_unavailable" ) );
    QCOMPARE( early.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    // 工具表面：路径/端口/文本整数不是本工具的实参。
    for( const QJsonObject &bad : { QJsonObject{ { "operation_id", compute }, { "path", "/tmp/OUTPUT.las" } },
                                    QJsonObject{ { "operation_id", compute }, { "port_id", "QC" } },
                                    QJsonObject{ { "operation_id", compute }, { "first_row", "4" } },
                                    QJsonObject{ { "operation_id", compute }, { "row_count", 0 } },
                                    QJsonObject{ { "operation_id", "../ops/1" } } } )
    {
      const QJsonObject rejected = fixture.readCall( bad, &ok );
      QVERIFY( !ok );
      QVERIFY( reportsCode( rejected, QStringLiteral( "petrophysics_read_page_invalid" ) ) ||
               reportsCode( rejected, QStringLiteral( "invalid_operation_id" ) ) );
    }
    // 旧 schema（v1）日志记录（放在最后，避免混入后续 v2 操作的日志加载）：即便 id
    // 真实存在于同一本日志，也不属于可读的本能力成果。
    paleo::capability::OperationLog log( fixture.operationDir(), fixture.project, fixture.lock.claim() );
    const auto legacy = log.accept( fixture.session.documentId(), fixture.scope(), QStringLiteral( "legacy-key" ),
                                    QString( 64, QLatin1Char( 'c' ) ) );
    QVERIFY2( legacy.code == QLatin1String( "created" ), qPrintable( legacy.code ) );
    const QJsonObject old = fixture.readCall( { { "operation_id", legacy.record.operationId } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( old.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "operation_not_found" ) );
  }

  // 认证链：私有 OUTPUT/QC 被改动 → 读取失败而非给出错误数值；恢复后可读。
  void tamperedArtifactsAreRejectedNotMisread()
  {
    Fixture fixture;
    QString compute;
    QVERIFY2( computedFixture( fixture, &compute ), qPrintable( m_failure ) );
    const QString las = Fixture::findFile( fixture.project + QStringLiteral( "/.paleo" ), QStringLiteral( "OUTPUT.las" ) );
    const QString qc = Fixture::findFile( fixture.project + QStringLiteral( "/.paleo" ), QStringLiteral( "QC.json" ) );
    QVERIFY( !las.isEmpty() && !qc.isEmpty() );
    const auto readAll = []( const QString &path ) {
      QFile f( path );
      return f.open( QIODevice::ReadOnly ) ? f.readAll() : QByteArray();
    };
    const QByteArray lasBytes = readAll( las ), qcBytes = readAll( qc );
    QVERIFY( !lasBytes.isEmpty() && !qcBytes.isEmpty() );
    const auto overwrite = []( const QString &path, const QByteArray &bytes ) {
      QFile f( path );
      QVERIFY( f.open( QIODevice::WriteOnly | QIODevice::Truncate ) );
      QCOMPARE( f.write( bytes ), bytes.size() );
    };
    bool ok = false;
    overwrite( las, lasBytes + "9999.000000 0.000000\n" ); // 追加一行
    const QJsonObject appended = fixture.readCall( { { "operation_id", compute } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( appended.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "artifact_changed" ) );
    QVERIFY( !appended.contains( QStringLiteral( "rows" ) ) );
    overwrite( las, lasBytes );
    overwrite( qc, QByteArray( qcBytes.size(), ' ' ) ); // 同尺寸不同内容
    const QJsonObject forgedQc = fixture.readCall( { { "operation_id", compute } }, &ok );
    QVERIFY( !ok );
    QCOMPARE( forgedQc.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "artifact_changed" ) );
    overwrite( qc, qcBytes );
    QCOMPARE( rowsOf( fixture.readCall( { { "operation_id", compute } }, &ok ) ).size(), 40 );
    QVERIFY( ok );
  }

  // 来源 provider 离线、Catalog 父版本被删：已认证成果仍可读（与「能否新计算/发布」分开判定）。
  void readsSurviveProviderOfflineAndParentRemoval()
  {
    Fixture fixture;
    QString compute;
    QVERIFY2( computedFixture( fixture, &compute ), qPrintable( m_failure ) );
    bool ok = false;
    const QString database = fixture.modelDirectory + QStringLiteral( "/data.sqlite" );
    const QString parked = fixture.temp.filePath( QStringLiteral( "data.sqlite.parked" ) );
    for( const QString &suffix : { QString(), QStringLiteral( "-wal" ), QStringLiteral( "-shm" ) } )
      if( QFileInfo::exists( database + suffix ) )
      {
        QVERIFY( QFile::rename( database + suffix, parked + suffix ) );
        m_parked.append( parked + suffix );
        m_originals.append( database + suffix );
      }
    QCOMPARE( rowsOf( fixture.readCall( { { "operation_id", compute } }, &ok ) ).size(), 40 );
    QVERIFY( ok );
    restoreDatabase();
    const CatalogVersion parent = fixture.catalog.versionById( fixture.ref( "GR" ).value( QStringLiteral( "source_version_id" ) ).toString() );
    QVERIFY2( fixture.catalog.removeAsset( parent.assetId, &fixture.error ), qPrintable( fixture.error ) );
    QCOMPARE( rowsOf( fixture.readCall( { { "operation_id", compute } }, &ok ) ).size(), 40 );
    QVERIFY( ok );
  }

private:
  void restoreDatabase()
  {
    for( int i = 0; i < m_parked.size(); ++i )
      QFile::rename( m_parked.at( i ), m_originals.at( i ) );
    m_parked.clear();
    m_originals.clear();
  }
};

int main( int argc, char **argv )
{
  TestJ1PetrophysResultRead test;
  return runHostTest( &test, argc, argv );
}
#include "tst_j1_petrophys_result_read.moc"
