// 层：测试壳
// 实际层位之间的分析身份、持久化与方案查询。
#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QSet>
#include <QLockFile>
#include <paleo_data/service.h>
#include "../../src/domain/stratigraphicunit.h"
#include "../../src/services/analysisunitcontext.h"
#include "../../src/services/stratigraphicsubintervals.h"
#include "../../src/linkage/unitselectionbridge.h"
#include "../../src/linkage/selectioncontext.h"
#include "../../src/services/subintervalfactors.h"
#include "../../src/io/areamodel.h"

using namespace paleo::strat;

class StratigraphicIntervalsTest : public QObject
{
  Q_OBJECT
private:
  static QStringList boundaries() { return { QStringLiteral( "T70" ), QStringLiteral( "T71" ), QStringLiteral( "T72" ) }; }
  static WellTopTable tops()
  {
    WellTopTable t;
    t[1] = { { "T70", 1000 }, { "T71", 1100 }, { "T72", 1180 } };
    t[2] = { { "T70", 1250 }, { "T71", 1290 } }; // 未钻穿 T72
    return t;
  }

private slots:
  void existingSchemeQueriesDoNotRequireTheWriter()
  {
    QTemporaryDir project;
    QVERIFY( project.isValid() );
    const auto root = paleo::area_model::directory( project.path() );
    paleo::data::StratigraphicScheme committed;
    {
      paleo::data::DataService ds;
      std::string error;
      QVERIFY2( ds.createProject( root.toStdString(), "HY", error ), error.c_str() );
      const auto draft = draftScheme( "default", "HY", boundaries(), tops() );
      std::vector<paleo::data::FrameworkIssue> issues;
      QVERIFY2( ds.commitStratigraphicScheme( draft, {}, committed, issues, error ), error.c_str() );
    }

    QLockFile otherWriter( root + QStringLiteral( ".write.lock" ) );
    QVERIFY( otherWriter.tryLock( 0 ) );
    QString error;
    const QString head = QString::fromStdString( committed.revision.value );
    QVector<SchemeChoice> schemes;
    QVERIFY2( listProjectSchemesFromDir( project.path(), schemes, &error ), qPrintable( error ) );
    QCOMPARE( schemes.size(), 1 );
    QCOMPARE( schemes.first().headRevision, head );
    QVector<SchemeRevisionChoice> revisions;
    QVERIFY2( listProjectSchemeRevisionsFromDir( project.path(), "default", revisions, &error ), qPrintable( error ) );
    QCOMPARE( revisions.size(), 1 );
    QCOMPARE( revisions.first().revision, head );
    paleo::data::StratigraphicScheme loaded;
    std::vector<paleo::data::SubIntervalResultBinding> bindings;
    SchemeSelectorChoices choices;
    QVERIFY2( loadProjectSchemeFromDir( project.path(), {}, {}, loaded, &bindings, &error, &choices ), qPrintable( error ) );
    QCOMPARE( choices.schemes.size(), schemes.size() );
    QCOMPARE( choices.schemes.first().id, QStringLiteral( "default" ) );
    QCOMPARE( choices.schemes.first().headRevision, head );
    QCOMPARE( choices.revisions.size(), revisions.size() );
    QCOMPARE( choices.revisions.first().revision, head );
    QCOMPARE( QString::fromStdString( loaded.revision.value ), head );
    QVERIFY2( loadProjectSchemeFromDir( project.path(), "default", head, loaded, &bindings, &error ), qPrintable( error ) );
    QVERIFY( !loadProjectSchemeFromDir( project.path(), "default", "absent", loaded, nullptr, &error ) );
    QVERIFY2( error.contains( QStringLiteral( "修订不存在" ) ), qPrintable( error ) );
  }

  void bridgePackingAndTopBottom()
  {
    using namespace paleo::strat;
    qRegisterMetaType<UnitSelection>();
    const QStringList bounds{ QStringLiteral( "T70" ), QStringLiteral( "T71" ), QStringLiteral( "T72" ) };
    const auto scheme = draftScheme( QStringLiteral( "project-default" ), QStringLiteral( "t" ), bounds, {} );
    const auto opts = selectorOptions( scheme );
    QCOMPARE( opts.size(), 2 );
    QCOMPARE( classifyLabel( "T70–T71", bounds ).kind, LabelKind::Interval );
    QCOMPARE( classifyLabel( "T70-T72", bounds ).kind, LabelKind::NonAdjacent );
    QCOMPARE( classifyLabel( "T70-T71/S3", bounds ).kind, LabelKind::Unknown );
    QCOMPARE( classifyLabel( "D61", bounds ).kind, LabelKind::Unknown );
    const UnitSelection unit = makeSelection( scheme, opts.at( 0 ).intervalId );
    QVERIFY( unit.isValid() );
    QCOMPARE( unit.topBoundary, QStringLiteral( "T70" ) );
    QCOMPARE( unit.bottomBoundary, QStringLiteral( "T71" ) );
    QCOMPARE( unit.intervalId, opts.first().intervalId );
    QVERIFY( unit.subIntervalId.isEmpty() );
    const QVariantMap m = toMap( unit );
    QCOMPARE( m.value( QStringLiteral( "intervalId" ) ).toString(), unit.intervalId );
    QCOMPARE( fromMap( m ), unit );
    QCOMPARE( analysisLayerKey( unit ), layerToken( unit ) );
    QCOMPARE( analysisLayerKey( {}, QStringLiteral( "T70" ) ), QStringLiteral( "T70" ) );

    // 二级层段选择：保持 L1 键不变，二级层段拥有独立 token/cacheKey 并拒收半填边界
    UnitSelection sec = unit;
    sec.secondaryTop = QStringLiteral( "T70" );
    QVERIFY( !sec.isValid() );
    sec.secondaryBottom = QStringLiteral( "(70-72)1_charisma" );
    QVERIFY( sec.isValid() );
    QVERIFY( sec.isSecondaryInterval() );
    QVERIFY( !( sec == unit ) );
    QVERIFY( layerToken( sec ) != layerToken( unit ) );
    QVERIFY( layerToken( sec ).startsWith( layerToken( unit ) + QStringLiteral( "-s2-" ) ) );
    QVERIFY( cacheKey( sec, "fp", "sha" ) != cacheKey( unit, "fp", "sha" ) );
    const QVariantMap secMap = toMap( sec );
    QCOMPARE( fromMap( secMap ), sec );
    QVariantMap badMap = secMap;
    badMap.insert( QStringLiteral( "secondaryTop" ), 42 );
    QVERIFY( !fromMap( badMap ).isValid() );
  }

  void retiredResultIdentityUsesStoredAnalysisProvenance()
  {
    const QVariantMap child{ { "schemeId", "demo" }, { "intervalId", "Upper-Lower" },
                             { "subIntervalId", "Upper-Lower-S1" }, { "subIndex", 1 },
                             { "aggregate", false } };
    QVERIFY( isRetiredAnalysisResult( { { "unitSelection", child } } ) );
    const QVariantMap parameters{ { "unitSelection", child } };
    QVERIFY( isRetiredAnalysisResult( { { "algorithm_parameters", parameters } } ) );
    QVERIFY( !isRetiredAnalysisResult( { { "horizon", "Upper" }, { "subIntervalId", "Upper" } } ) );
    QVERIFY( !isRetiredAnalysisResult( { { "horizon", "S1" }, { "subIntervalId", "S1" } } ) );
    QVERIFY( !isRetiredAnalysisResult( { { "horizon", "T70-T72-S1" }, { "subIntervalId", "T70-T72-S1" } } ) );
    QVERIFY( isRetiredAnalysisResult( { { "intervalId", "D61-D62" }, { "subIntervalId", "D61-D62-S2" } } ) );
    const QVariantMap interval{ { "schemeId", "demo" }, { "intervalId", "Upper-Lower" },
                                { "aggregate", true } };
    QVERIFY( !isRetiredAnalysisResult( { { "unitSelection", interval } } ) );
  }

  void bindAnalysisIgnoresPageHorizonString()
  {
    // combo / pageHorizon 不可驱动分析键；无 UnitSelection → analysisKey 空。
    SelectionContext ctx;
    ctx.setActiveHorizon( QStringLiteral( "T70" ) );
    {
      const auto b = bindAnalysis( &ctx, QStringLiteral( "D61" ) );
      QVERIFY( !b.hasUnit );
      QVERIFY( b.analysisKey.isEmpty() );
      QCOMPARE( b.constraintHorizon, QStringLiteral( "D61" ) ); // 界面编辑 legacy
    }
    UnitSelection u;
    u.schemeId = QStringLiteral( "sch" );
    u.revision = QStringLiteral( "r1" );
    u.intervalId = QStringLiteral( "int-1" );
    u.aggregate = true;
    u.topBoundary = QStringLiteral( "T70" );
    u.bottomBoundary = QStringLiteral( "T71" );
    u.displayName = QStringLiteral( "T70–T71" );
    QVERIFY( u.isValid() );
    ctx.setActiveUnit( u );
    {
      const auto b = bindAnalysis( &ctx, QStringLiteral( "D61" ) );
      QVERIFY( b.hasUnit );
      QCOMPARE( b.analysisKey, layerToken( u ) );
      QCOMPARE( b.constraintHorizon, QStringLiteral( "T70" ) );
      const auto id = b.publishIdentity();
      QCOMPARE( id.value( QStringLiteral( "intervalId" ) ).toString(), u.intervalId );
      QCOMPARE( id.value( QStringLiteral( "source_horizon" ) ).toString(), layerToken( u ) );
    }
  }

  void autoBindAndSeismicPublishPath()
  {
    // 生产路径：提取行 → autoBindSandRatio；切片投票 → publishSeismicSliceAggregate
    QTemporaryDir dir;
    QVERIFY( dir.isValid() );
    const QString projectDir = dir.path();
    const QString areaRoot = projectDir + QStringLiteral( "/artifacts/metadata/area-model" );
    QVERIFY( QDir().mkpath( areaRoot ) );

    UnitSelection unit;
    QVariantList rows;
    {
      std::string err;
      paleo::data::DataService ds;
      QVERIFY2( ds.createProject( areaRoot.toStdString(), "自动绑定", err ), err.c_str() );
      auto draft = draftScheme( "auto-scheme", "自动", boundaries(), tops() );
      paleo::data::StratigraphicScheme head;
      std::vector<paleo::data::FrameworkIssue> issues;
      QVERIFY2( ds.commitStratigraphicScheme( draft, {}, head, issues, err ), err.c_str() );
      const auto options = selectorOptions( head );
      unit = makeSelection( head, options[0].intervalId );
      QVERIFY( unit.isValid() );

      QVariantMap row;
      row.insert( QStringLiteral( "well_id" ), QStringLiteral( "W1" ) );
      row.insert( QStringLiteral( "value" ), 0.8 );
      row.insert( QStringLiteral( "contributing" ), true );
      row.insert( QStringLiteral( "windowTopMd" ), 1000.0 );
      row.insert( QStringLiteral( "windowBottomMd" ), 1100.0 );
      rows << row;

      const auto metrics = metricsFromKnownRatio( 1000.0, 1100.0, 0.8 );
      QVERIFY( metrics.ok );
      QCOMPARE( metrics.faciesClass.id, QStringLiteral( "clean_sand" ) );

      QVector<SeismicSliceVote> votes{ { 3, 10 }, { 3, 5 }, { 2, 4 } };
      const auto pub = publishSeismicSliceAggregate( ds, unit, votes, QStringLiteral( "seis-int-pub" ), 0.5,
                                                     true, QStringLiteral( "seis-slice-pub" ) );
      QVERIFY2( pub.ok, qPrintable( pub.error ) );
      QCOMPARE( pub.aggregate.classCode, 3 );
      QVERIFY( pub.intervalBind.ok );
      QVERIFY( pub.sliceBinds.size() >= 2 );
      QVERIFY( !bindSeismicFaciesResult( ds, unit, SeismicFaciesScope::Interval, 1, 0.9, {}, "bad" ).ok );
    }

    // 无 area-model → 跳过
    const auto skip = autoBindSandRatioExtraction( projectDir + QStringLiteral( "/empty" ), unit, rows,
                                                   QStringLiteral( "asset" ) );
    QVERIFY( !skip.attempted );

    // 有 area-model/data.sqlite → 自动 bind 砂地比+井相
    const auto bound = autoBindSandRatioExtraction( projectDir, unit, rows, QStringLiteral( "asset-auto" ) );
    QVERIFY2( bound.attempted, qPrintable( bound.message ) );
    QCOMPARE( bound.boundWells, 1 );

    std::string error;
    paleo::data::DataService reader;
    QVERIFY2( reader.openProjectReadOnly( areaRoot.toStdString(), error ), error.c_str() );
    std::vector<paleo::data::SubIntervalResultBinding> bindings;
    QVERIFY2( reader.listSubIntervalResults( unit.schemeId.toStdString(), {}, bindings, error ), error.c_str() );
    const auto legitimateCount = bindings.size();
    QVERIFY( legitimateCount >= 4 );
    auto retired = bindings.front();
    retired.aggregate = false;
    retired.subInterval.value = "sub-0123456789abcdef";
    bindings.push_back( retired );
    const auto evidence = evidenceRowsFromBindings( bindings );
    QCOMPARE( size_t( evidence.size() ), legitimateCount );
    QSet<QString> kinds;
    for ( const auto &entry : evidence )
    {
      const auto record = entry.toMap();
      kinds.insert( record.value( QStringLiteral( "kind" ) ).toString() );
      QCOMPARE( record.value( QStringLiteral( "intervalId" ) ).toString(), unit.intervalId );
      QCOMPARE( record.value( QStringLiteral( "source_horizon" ) ).toString(), layerToken( unit ) );
    }
    QCOMPARE( kinds, QSet<QString>( { "single_factor", "well_facies", "seismic_facies" } ) );
  }

  void pageLabeledChoicesFiltersAndPages()
  {
    QVector<LabeledIdChoice> all;
    for ( int i = 0; i < 95; ++i )
    {
      LabeledIdChoice c;
      c.id = QStringLiteral( "id-%1" ).arg( i, 3, 10, QChar( '0' ) );
      c.label = QStringLiteral( "修订-%1%2" ).arg( i ).arg( i % 7 == 0 ? QStringLiteral( "-特殊" ) : QString() );
      all.push_back( c );
    }
    // 默认页大小 40 → 3 页
    auto p0 = pageLabeledChoices( all, {}, 0 );
    QCOMPARE( p0.filteredTotal, 95 );
    QCOMPARE( p0.pageCount, 3 );
    QCOMPARE( p0.pageIndex, 0 );
    QCOMPARE( p0.items.size(), kSchemeRevisionPageSize );
    QCOMPARE( p0.items.first().id, QStringLiteral( "id-000" ) );

    auto p2 = pageLabeledChoices( all, {}, 2 );
    QCOMPARE( p2.pageIndex, 2 );
    QCOMPARE( p2.items.size(), 15 );
    QCOMPARE( p2.items.last().id, QStringLiteral( "id-094" ) );

    // 越界夹到末页
    auto pOver = pageLabeledChoices( all, {}, 99 );
    QCOMPARE( pOver.pageIndex, 2 );

    // 过滤「特殊」：95/7 ≈ 14 条（0,7,...,91）→ 单页
    auto filtered = pageLabeledChoices( all, QStringLiteral( "特殊" ), 0 );
    QCOMPARE( filtered.filteredTotal, 14 );
    QCOMPARE( filtered.pageCount, 1 );
    QVERIFY( filtered.items.first().label.contains( QStringLiteral( "特殊" ) ) );

    // 小页大小
    auto tiny = pageLabeledChoices( all, {}, 1, 10 );
    QCOMPARE( tiny.pageSize, 10 );
    QCOMPARE( tiny.pageCount, 10 );
    QCOMPARE( tiny.pageIndex, 1 );
    QCOMPARE( tiny.items.size(), 10 );
    QCOMPARE( tiny.items.first().id, QStringLiteral( "id-010" ) );

    // 无匹配
    auto none = pageLabeledChoices( all, QStringLiteral( "不存在的关键字XYZ" ), 0 );
    QCOMPARE( none.filteredTotal, 0 );
    QCOMPARE( none.pageCount, 0 );
    QVERIFY( none.items.isEmpty() );
  }

  void resolvesSecondaryHorizonIdsAndValidatesSeismicGeometry()
  {
    QTemporaryDir project;
    QVERIFY( project.isValid() );
    const auto root = paleo::area_model::directory( project.path() );
    paleo::data::StratigraphicScheme committed;
    {
      paleo::data::DataService ds;
      std::string error;
      QVERIFY2( ds.createProject( root.toStdString(), "HY", error ), error.c_str() );

      const QString srcDir = project.filePath( QStringLiteral( "src" ) );
      QVERIFY( QDir().mkpath( srcDir + QStringLiteral( "/horizon_charisma" ) ) );
      auto importHor = [&]( const QString &rel, double twtBase, long long &hid ) {
        const QString fullPath = srcDir + rel;
        QFile f( fullPath );
        QVERIFY( f.open( QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text ) );
        const QString line1 = QStringLiteral( "INLINE :   100 XLINE :   200    1000.0   2000.0   %1\n" )
                                  .arg( twtBase, 0, 'f', 2 );
        const QString line2 = QStringLiteral( "INLINE :   102 XLINE :   204    1010.0   2020.0   %1\n" )
                                  .arg( twtBase + 5.0, 0, 'f', 2 );
        f.write( line1.toUtf8() );
        f.write( line2.toUtf8() );
        f.close();
        paleo::data::ImportOptions opts;
        opts.copySources = false;
        paleo::data::ImportReport rep;
        QVERIFY2( ds.importFile( fullPath.toStdString(), opts, rep, error ), error.c_str() );
        std::vector<paleo::data::DataEntry> entries;
        QVERIFY2( ds.listData( "horizons", 0, entries, error ), error.c_str() );
        const QString targetName = QFileInfo( fullPath ).completeBaseName();
        hid = 0;
        for ( const auto &e : entries )
          if ( QString::fromUtf8( e.name.c_str() ).compare( targetName, Qt::CaseInsensitive ) == 0 )
            hid = e.id;
        QVERIFY2( hid > 0, qPrintable( targetName ) );
      };
      long long l1TopId = 0, l1BotId = 0, l2TopId = 0, l2BotId = 0;
      importHor( QStringLiteral( "/T70" ), 2700.0, l1TopId );
      importHor( QStringLiteral( "/T72" ), 2900.0, l1BotId );
      importHor( QStringLiteral( "/horizon_charisma/(70-72)1_charisma" ), 2750.0, l2TopId );
      importHor( QStringLiteral( "/horizon_charisma/(70-72)7_charisma" ), 2820.0, l2BotId );
      QVERIFY( l2TopId > 0 && l2BotId > 0 && l2TopId != l2BotId );

      auto draft = draftScheme( "default", "HY", { QStringLiteral( "T70" ), QStringLiteral( "T72" ) }, tops() );
      for ( auto &b : draft.boundaries )
      {
        if ( b.name == "T70" ) b.seismicHorizonResourceId = l1TopId;
        if ( b.name == "T72" ) b.seismicHorizonResourceId = l1BotId;
      }
      std::vector<paleo::data::FrameworkIssue> issues;
      QVERIFY2( ds.commitStratigraphicScheme( draft, {}, committed, issues, error ), error.c_str() );

      UnitSelection l2 = makeSelection( committed, QString::fromStdString( committed.intervals.front().id.value ) );
      l2.secondaryTop = QStringLiteral( "(70-72)1_charisma" );
      l2.secondaryBottom = QStringLiteral( "(70-72)7_charisma" );
      QVERIFY( l2.isValid() );

      const auto resolved = resolveSecondaryHorizonIds( ds, l2 );
      QVERIFY2( resolved.hasValue(), qPrintable( resolved.message() ) );
      QCOMPARE( resolved.value().first, l2TopId );
      QCOMPARE( resolved.value().second, l2BotId );

      UnitSelection missing = l2;
      missing.secondaryBottom = QStringLiteral( "(70-72)99_charisma" );
      QVERIFY( !resolveSecondaryHorizonIds( ds, missing ).hasValue() );

      QString geoErr;
      QVERIFY2( analysisUnitGeometryCurrentFor( project.path(), l2,
                                                AnalysisGeometryDependency::SeismicSurface, 0, &geoErr ),
                qPrintable( geoErr ) );
      QVERIFY( !analysisUnitGeometryCurrentFor( project.path(), l2,
                                                AnalysisGeometryDependency::WellRange, 1, &geoErr ) );
      QVERIFY( !geoErr.isEmpty() );
    }
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN( StratigraphicIntervalsTest )
#include "tst_stratigraphic_intervals.moc"
