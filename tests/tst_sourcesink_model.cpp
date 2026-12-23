#include <QtTest>

#include "domain/sourcesink/sourcesinksystem.h"

class TstSourceSinkModel : public QObject
{
  Q_OBJECT
  private slots:
    void azimuthNormalizationAndFromPoints()
    {
      QCOMPARE( SourceSink::normalizeAzimuthDeg( 0.0 ), 0.0 );
      QCOMPARE( SourceSink::normalizeAzimuthDeg( 360.0 ), 0.0 );
      QCOMPARE( SourceSink::normalizeAzimuthDeg( -90.0 ), 270.0 );
      QCOMPARE( SourceSink::normalizeAzimuthDeg( 450.0 ), 90.0 );
      QVERIFY( std::isnan( SourceSink::normalizeAzimuthDeg( std::numeric_limits<double>::quiet_NaN() ) ) );

      // North = 0, East = 90, South = 180, West = 270
      QCOMPARE( SourceSink::azimuthFromPoints( { 0, 0 }, { 0, 10 } ), 0.0 );
      QCOMPARE( SourceSink::azimuthFromPoints( { 0, 0 }, { 10, 0 } ), 90.0 );
      QCOMPARE( SourceSink::azimuthFromPoints( { 0, 0 }, { 0, -10 } ), 180.0 );
      QCOMPARE( SourceSink::azimuthFromPoints( { 0, 0 }, { -10, 0 } ), 270.0 );
    }

    void sourceIsPointPlusAzimuthAndSinkIsPolygon()
    {
      SourceSink::SourceFeature src;
      src.id = QStringLiteral( "src-1" );
      src.name = QStringLiteral( "北西物源" );
      src.point = QPointF( 100.0, 200.0 );
      src.azimuthDeg = 135.0;
      const auto srcRes = SourceSink::validateSource( src );
      QVERIFY2( srcRes.hasValue(), qPrintable( srcRes.message() ) );

      SourceSink::SourceFeature badAz = src;
      badAz.azimuthDeg = 360.0;
      QVERIFY( !SourceSink::validateSource( badAz ) );

      SourceSink::SinkFeature snk;
      snk.id = QStringLiteral( "snk-1" );
      snk.name = QStringLiteral( "东南湖盆汇" );
      snk.polygon = QPolygonF{ { 300, 100 }, { 500, 100 }, { 500, 250 }, { 300, 250 } };
      const auto snkRes = SourceSink::validateSink( snk );
      QVERIFY2( snkRes.hasValue(), qPrintable( snkRes.message() ) );

      SourceSink::SinkFeature degenerate = snk;
      degenerate.polygon = QPolygonF{ { 0, 0 }, { 10, 0 }, { 20, 0 } };
      QVERIFY( !SourceSink::validateSink( degenerate ) );

      // WKT round-trip
      const QString ptWkt = SourceSink::pointToWkt( src.point );
      QVERIFY( ptWkt.startsWith( QStringLiteral( "POINT (" ) ) );
      const auto parsedPt = SourceSink::wktToPoint( ptWkt );
      QVERIFY2( parsedPt.hasValue(), qPrintable( parsedPt.message() ) );
      QCOMPARE( parsedPt.value(), src.point );

      const QString polyWkt = SourceSink::polygonToWkt( snk.polygon );
      QVERIFY( polyWkt.startsWith( QStringLiteral( "POLYGON ((" ) ) );
      const auto parsedPoly = SourceSink::wktToPolygon( polyWkt );
      QVERIFY2( parsedPoly.hasValue(), qPrintable( parsedPoly.message() ) );
      QCOMPARE( parsedPoly.value().size(), 5 );
      QCOMPARE( parsedPoly.value().first(), parsedPoly.value().last() );
    }

    void frameworkBindingAndStaleDetection()
    {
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

      const auto bindRes = SourceSink::bindToFrameworkUnit(
          fw, QStringLiteral( "asset-fw-1" ), QStringLiteral( "ver-1" ), QStringLiteral( "sfu-2" ) );
      QVERIFY2( bindRes.hasValue(), qPrintable( bindRes.message() ) );
      SourceSink::FrameworkBinding b = bindRes.value();
      QVERIFY( b.isBound() );
      QCOMPARE( b.unitPath, QStringLiteral( "SQ1 / HST" ) );
      QCOMPARE( b.topHorizon, QStringLiteral( "T1" ) );
      QCOMPARE( b.baseHorizon, QStringLiteral( "T2" ) );
      QVERIFY( !b.stale );

      // Rename unit -> keep original unitPath for display and mark stale
      SequenceFramework::Framework renamedFw = fw;
      renamedFw.units[1].name = QStringLiteral( "TST" );
      SourceSink::refreshFrameworkBinding( &b, renamedFw, QStringLiteral( "asset-fw-1" ), QStringLiteral( "ver-2" ) );
      QVERIFY( b.stale );
      QCOMPARE( b.staleReason, QStringLiteral( "unit_renamed" ) );
      QCOMPARE( b.unitPath, QStringLiteral( "SQ1 / HST" ) );

      // Delete unit -> keep unitPath and mark stale
      SequenceFramework::Framework deletedFw = fw;
      deletedFw.units.removeLast();
      SourceSink::refreshFrameworkBinding( &b, deletedFw, QStringLiteral( "asset-fw-1" ), QStringLiteral( "ver-3" ) );
      QVERIFY( b.stale );
      QCOMPARE( b.staleReason, QStringLiteral( "unit_missing" ) );
      QCOMPARE( b.unitPath, QStringLiteral( "SQ1 / HST" ) );
    }

    void jsonForwardCompatibilityAndRoundTrip()
    {
      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "SQ1 / HST 源汇系统" );
      doc.crsWkt = QStringLiteral( "ENGCRS[\"LocalGrid\"]" );
      doc.binding.frameworkAssetId = QStringLiteral( "fw-a1" );
      doc.binding.frameworkVersionId = QStringLiteral( "fw-v1" );
      doc.binding.unitId = QStringLiteral( "sfu-2" );
      doc.binding.unitPath = QStringLiteral( "SQ1 / HST" );
      doc.binding.topHorizon = QStringLiteral( "T1" );
      doc.binding.baseHorizon = QStringLiteral( "T2" );

      SourceSink::SourceFeature s;
      s.id = SourceSink::nextSourceId( doc );
      s.name = QStringLiteral( "源1" );
      s.point = QPointF( 12.5, 34.5 );
      s.azimuthDeg = 215.5;
      doc.sources.append( s );

      SourceSink::SinkFeature k;
      k.id = SourceSink::nextSinkId( doc );
      k.name = QStringLiteral( "汇1" );
      k.polygon = QPolygonF{ { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 } };
      doc.sinks.append( k );

      const auto docRes = SourceSink::validateDocument( doc );
      QVERIFY2( docRes.hasValue(), qPrintable( docRes.message() ) );

      QJsonObject json = SourceSink::toJson( doc );
      json.insert( QStringLiteral( "futureUnknownKey" ), 42 );
      const auto parsedRes = SourceSink::fromJson( json );
      QVERIFY2( parsedRes.hasValue(), qPrintable( parsedRes.message() ) );
      const SourceSink::SystemDocument &parsed = parsedRes.value();
      QCOMPARE( parsed.schemaVersion, SourceSink::kSchemaVersion );
      QCOMPARE( parsed.binding.unitId, QStringLiteral( "sfu-2" ) );
      QCOMPARE( parsed.binding.unitPath, QStringLiteral( "SQ1 / HST" ) );
      QCOMPARE( parsed.sources.size(), 1 );
      QCOMPARE( parsed.sources[0].point, QPointF( 12.5, 34.5 ) );
      QCOMPARE( parsed.sources[0].azimuthDeg, 215.5 );
      QCOMPARE( parsed.sinks.size(), 1 );
      QCOMPARE( parsed.sinks[0].polygon.size(), 5 );
    }
};

QTEST_MAIN( TstSourceSinkModel )
#include "tst_sourcesink_model.moc"
