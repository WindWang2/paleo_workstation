#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "domain/sequenceframework.h"
#include "workflow/sourcesinkworkflow.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

class TstSourceSinkWorkflow : public QObject
{
  Q_OBJECT
  private slots:
    void requiresFrameworkAndSupportsWorkingCopyCommitPublishExportAndReadOnlyGate()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();

      DataCatalog cat;
      QVERIFY( cat.open( projDir ) );

      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      wf.bindProject( &cat, projDir );

      // 1. No framework -> refused with prompt
      QVERIFY( !wf.hasFramework() );
      const auto noFwRes = wf.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
      QVERIFY( !noFwRes.hasValue() );
      QVERIFY( noFwRes.message().contains( QStringLiteral( "地层格架" ) ) );

      // 2. Create SequenceFramework
      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "默认格架" );
      SequenceFramework::FrameworkUnit sq;
      sq.id = QStringLiteral( "sfu-1" );
      sq.name = QStringLiteral( "SQ1" );
      sq.level = SequenceFramework::UnitLevel::Sequence;
      sq.topBoundary = QStringLiteral( "T1" );
      sq.baseBoundary = QStringLiteral( "T3" );
      SequenceFramework::FrameworkUnit hst;
      hst.id = QStringLiteral( "sfu-2" );
      hst.parentId = QStringLiteral( "sfu-1" );
      hst.name = QStringLiteral( "HST" );
      hst.level = SequenceFramework::UnitLevel::SystemsTract;
      hst.topBoundary = QStringLiteral( "T1" );
      hst.baseBoundary = QStringLiteral( "T2" );
      fw.units = { sq, hst };

      QString err;
      SequenceFramework::FrameworkStore fwStore( &cat, projDir );
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );
      QVERIFY( wf.hasFramework() );
      QCOMPARE( wf.availableUnits().size(), 1 );
      QCOMPARE( wf.availableUnits()[0].id, QStringLiteral( "sfu-2" ) );

      // 3. Create blank working copy for unit sfu-2
      const auto createRes = wf.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
      QVERIFY2( createRes.hasValue(), qPrintable( createRes.message() ) );
      QVERIFY( wf.hasActiveDocument() );
      QVERIFY( QFileInfo::exists( wf.activeWorkingCopyPath() ) );
      QVERIFY( wf.isDirty() );

      // 4. Draw source (Point + azimuthDeg attribute), update azimuth (same attribute), draw sink (Polygon)
      const auto srcRes = wf.addSource( QPointF( 500.0, 900.0 ), 120.0, QStringLiteral( "西北物源" ) );
      QVERIFY2( srcRes.hasValue(), qPrintable( srcRes.message() ) );
      const QString srcId = srcRes.value();
      QCOMPARE( wf.document().sources.size(), 1 );
      QCOMPARE( wf.document().sources[0].azimuthDeg, 120.0 );

      const auto azRes = wf.updateSourceAzimuth( srcId, 165.5 );
      QVERIFY2( azRes.hasValue(), qPrintable( azRes.message() ) );
      QCOMPARE( wf.document().sources[0].azimuthDeg, 165.5 );

      const auto snkRes = wf.addSink( QPolygonF{ { 600, 400 }, { 900, 400 }, { 900, 700 }, { 600, 700 } },
                                      QStringLiteral( "中央汇" ) );
      QVERIFY2( snkRes.hasValue(), qPrintable( snkRes.message() ) );
      QCOMPARE( wf.document().sinks.size(), 1 );

      // 5. Commit version (DERIVED)
      const auto commitRes = wf.commitVersion();
      QVERIFY2( commitRes.hasValue(), qPrintable( commitRes.message() ) );
      const QString assetId = commitRes.value().assetId;
      QVERIFY( !assetId.isEmpty() );
      QVERIFY( !wf.isDirty() );
      QCOMPARE( cat.currentVersion( assetId ).stage, QStringLiteral( "DERIVED" ) );

      // 6. Publish version (OUTPUT + map_exports)
      const auto pubRes = wf.publishVersion( true );
      QVERIFY2( pubRes.hasValue(), qPrintable( pubRes.message() ) );
      const CatalogVersion pubVer = cat.currentVersion( pubRes.value().assetId );
      QCOMPARE( pubVer.stage, QStringLiteral( "OUTPUT" ) );
      QVERIFY( !pubVer.extra.value( QStringLiteral( "map_exports" ) ).toList().isEmpty() );

      // 7. Export vector (GeoJSON)
      const QString gjPath = QDir( projDir ).filePath( QStringLiteral( "export_ss.geojson" ) );
      const auto expRes = wf.exportVector( gjPath, QStringLiteral( "geojson" ) );
      QVERIFY2( expRes.hasValue(), qPrintable( expRes.message() ) );
      QVERIFY( QFileInfo::exists( gjPath ) );

      // 8. Read-only gate refuses edits and commits
      wf.setReadOnly( true );
      const auto roAdd = wf.addSource( QPointF( 1, 2 ), 45.0 );
      QVERIFY( !roAdd.hasValue() );
      QVERIFY( roAdd.message().contains( QStringLiteral( "只读" ) ) );
      QVERIFY( !wf.updateSourceAzimuth( srcId, 10.0 ).hasValue() );
      QVERIFY( !wf.commitVersion().hasValue() );
    }
};

QTEST_MAIN( TstSourceSinkWorkflow )
#include "tst_sourcesink_workflow.moc"
