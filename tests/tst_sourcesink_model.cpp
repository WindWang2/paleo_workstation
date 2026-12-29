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

    void originProvenanceJsonV2AndV1BackwardCompatAndRefreshRealign()
    {
      QCOMPARE( SourceSink::kSchemaVersion, 3 );

      SourceSink::SystemDocument doc;
      doc.binding.unitId = QStringLiteral( "sfu-1" );
      doc.binding.unitPath = QStringLiteral( "SQ1" );

      SourceSink::SourceFeature s;
      s.id = QStringLiteral( "src-1" );
      s.name = QStringLiteral( "亮点物源" );
      s.point = QPointF( 100.0, 200.0 );
      s.azimuthDeg = 45.0;
      s.origin.kind = SourceSink::OriginKind::SeismicMarker;
      s.origin.sectionId = QStringLiteral( "sec-1" );
      s.origin.sectionTitle = QStringLiteral( "IL-100" );
      s.origin.markerId = QStringLiteral( "mk-1" );
      s.origin.markerLabel = QStringLiteral( "构造高点A" );
      s.origin.twtMs = 1520.5;
      s.origin.depthM = 2350.0;
      s.origin.horizonName = QStringLiteral( "T2" );
      doc.sources.append( s );

      // v2 round-trip preserves full provenance
      const auto v2Res = SourceSink::fromJson( SourceSink::toJson( doc ) );
      QVERIFY2( v2Res.hasValue(), qPrintable( v2Res.message() ) );
      const auto &o = v2Res.value().sources[0].origin;
      QCOMPARE( o.kind, SourceSink::OriginKind::SeismicMarker );
      QVERIFY( o.isSeismicMarker() );
      QCOMPARE( o.sectionId, QStringLiteral( "sec-1" ) );
      QCOMPARE( o.sectionTitle, QStringLiteral( "IL-100" ) );
      QCOMPARE( o.markerId, QStringLiteral( "mk-1" ) );
      QCOMPARE( o.markerLabel, QStringLiteral( "构造高点A" ) );
      QCOMPARE( o.twtMs, 1520.5 );
      QCOMPARE( o.depthM, 2350.0 );
      QCOMPARE( o.horizonName, QStringLiteral( "T2" ) );
      QVERIFY( !o.originStale );

      // v1 JSON without "origin" parses cleanly as Manual
      QJsonObject legacy = SourceSink::toJson( doc );
      legacy.insert( QStringLiteral( "schemaVersion" ), 1 );
      QJsonArray arr = legacy.value( QStringLiteral( "sources" ) ).toArray();
      QJsonObject sObj = arr[0].toObject();
      sObj.remove( QStringLiteral( "origin" ) );
      arr[0] = sObj;
      legacy.insert( QStringLiteral( "sources" ), arr );
      const auto v1Res = SourceSink::fromJson( legacy );
      QVERIFY2( v1Res.hasValue(), qPrintable( v1Res.message() ) );
      QCOMPARE( v1Res.value().schemaVersion, SourceSink::kSchemaVersion );
      QCOMPARE( v1Res.value().sources[0].origin.kind, SourceSink::OriginKind::Manual );
      QVERIFY( !v1Res.value().sources[0].origin.hasOrigin() );

      // refreshSourceOrigin marks moved without overwriting src.point
      const QPointF movedPt( 125.0, 210.0 );
      QVERIFY( SourceSink::refreshSourceOrigin( &s, &movedPt, QStringLiteral( "IL-100 新" ),
                                                QStringLiteral( "构造高点A'" ), true ) );
      QCOMPARE( s.point, QPointF( 100.0, 200.0 ) );
      QVERIFY( s.origin.originStale );
      QCOMPARE( s.origin.staleReason, QStringLiteral( "marker_moved" ) );
      QCOMPARE( s.origin.sectionTitle, QStringLiteral( "IL-100 新" ) );
      QCOMPARE( s.origin.markerLabel, QStringLiteral( "构造高点A'" ) );

      // Deleted upstream marker marks marker_deleted without touching src.point
      QVERIFY( SourceSink::refreshSourceOrigin( &s, nullptr, QString(), QString(), false ) );
      QCOMPARE( s.point, QPointF( 100.0, 200.0 ) );
      QVERIFY( s.origin.originStale );
      QCOMPARE( s.origin.staleReason, QStringLiteral( "marker_deleted" ) );

      // Realign updates point and clears stale flags
      QVERIFY( SourceSink::realignSourceToOrigin( &s, movedPt, QStringLiteral( "IL-100" ),
                                                  QStringLiteral( "构造高点A" ) ) );
      QCOMPARE( s.point, movedPt );
      QVERIFY( !s.origin.originStale );
      QVERIFY( s.origin.staleReason.isEmpty() );
    }

    void sinkMultiPolygonWithHolesOriginAndLegacyAutoUpgrade()
    {
      SourceSink::SystemDocument doc;
      doc.binding.unitId = QStringLiteral( "sfu-mp" );
      doc.binding.unitPath = QStringLiteral( "D61" );

      SourceSink::SinkPolygonPart p1;
      p1.exterior = QPolygonF{ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } };
      p1.holes = {
          QPolygonF{ { 10, 10 }, { 30, 10 }, { 30, 30 }, { 10, 30 } },
          QPolygonF{ { 60, 60 }, { 80, 60 }, { 80, 80 }, { 60, 80 } },
      };
      SourceSink::SinkPolygonPart p2;
      p2.exterior = QPolygonF{ { 200, 0 }, { 260, 0 }, { 260, 60 }, { 200, 60 } };

      SourceSink::SinkFeature k;
      k.id = QStringLiteral( "snk-1" );
      k.name = QStringLiteral( "水下分流河道" );
      SourceSink::setSinkParts( &k, { p1, p2 } );
      k.origin.kind = SourceSink::SinkOriginKind::PaleogeographicMap;
      k.origin.mapAssetId = QStringLiteral( "asset-d61" );
      k.origin.mapTitle = QStringLiteral( "D61沉积相" );
      k.origin.mapVersionId = QStringLiteral( "ver-1" );
      k.origin.featureUid = QStringLiteral( "uid-d61-1" );
      k.origin.faciesCode = QStringLiteral( "201" );
      k.origin.faciesName = QStringLiteral( "水下分流河道" );
      doc.sinks.append( k );

      QVERIFY2( SourceSink::validateSink( k ).hasValue(), "valid multipolygon sink" );

      // MultiPolygon WKT round-trip preserves 2 parts and 2 holes on part 0
      const QString mpWkt = SourceSink::multiPolygonToWkt( SourceSink::effectiveSinkParts( k ) );
      QVERIFY( mpWkt.startsWith( QStringLiteral( "MULTIPOLYGON (" ) ) );
      const auto parsedWkt = SourceSink::wktToMultiPolygon( mpWkt );
      QVERIFY2( parsedWkt.hasValue(), qPrintable( parsedWkt.message() ) );
      QCOMPARE( parsedWkt.value().size(), 2 );
      QCOMPARE( parsedWkt.value()[0].holes.size(), 2 );
      QCOMPARE( parsedWkt.value()[1].holes.size(), 0 );

      // v3 JSON round-trip preserves parts, holes, and sink origin
      const auto jsonRes = SourceSink::fromJson( SourceSink::toJson( doc ) );
      QVERIFY2( jsonRes.hasValue(), qPrintable( jsonRes.message() ) );
      QCOMPARE( jsonRes.value().schemaVersion, 3 );
      const auto &rk = jsonRes.value().sinks[0];
      QCOMPARE( rk.parts.size(), 2 );
      QCOMPARE( rk.parts[0].holes.size(), 2 );
      QVERIFY( rk.origin.isPaleogeographicMap() );
      QCOMPARE( rk.origin.mapAssetId, QStringLiteral( "asset-d61" ) );
      QCOMPARE( rk.origin.mapVersionId, QStringLiteral( "ver-1" ) );
      QCOMPARE( rk.origin.featureUid, QStringLiteral( "uid-d61-1" ) );
      QCOMPARE( rk.origin.faciesCode, QStringLiteral( "201" ) );

      // Legacy v2 JSON without "parts" upgrades to v3 automatically
      QJsonObject legacyV2 = SourceSink::toJson( doc );
      legacyV2.insert( QStringLiteral( "schemaVersion" ), 2 );
      QJsonArray sinksArr = legacyV2.value( QStringLiteral( "sinks" ) ).toArray();
      QJsonObject sObj = sinksArr[0].toObject();
      sObj.remove( QStringLiteral( "parts" ) );
      sObj.remove( QStringLiteral( "origin" ) );
      sinksArr[0] = sObj;
      legacyV2.insert( QStringLiteral( "sinks" ), sinksArr );
      const auto upRes = SourceSink::fromJson( legacyV2 );
      QVERIFY2( upRes.hasValue(), qPrintable( upRes.message() ) );
      QCOMPARE( upRes.value().schemaVersion, 3 );
      QCOMPARE( upRes.value().sinks[0].parts.size(), 1 );
      QVERIFY( upRes.value().sinks[0].parts[0].holes.isEmpty() );
      QVERIFY( !upRes.value().sinks[0].origin.isPaleogeographicMap() );

      // refreshSinkOrigin marks version_updated without mutating geometry
      SourceSink::SinkFeature tracked = rk;
      QVERIFY( !SourceSink::refreshSinkOrigin( &tracked, QStringLiteral( "ver-1" ),
                                               QStringLiteral( "D61沉积相" ), true ) );
      QVERIFY( !tracked.origin.originStale );
      QVERIFY( SourceSink::refreshSinkOrigin( &tracked, QStringLiteral( "ver-2" ),
                                              QStringLiteral( "D61沉积相" ), true ) );
      QVERIFY( tracked.origin.originStale );
      QCOMPARE( tracked.origin.staleReason, QStringLiteral( "version_updated" ) );
      QCOMPARE( tracked.parts.size(), 2 );
      QCOMPARE( tracked.parts[0].holes.size(), 2 );
      QCOMPARE( tracked.parts[0].holes[0], rk.parts[0].holes[0] );

      QVERIFY( SourceSink::refreshSinkOrigin( &tracked, QString(), QString(), false ) );
      QCOMPARE( tracked.origin.staleReason, QStringLiteral( "asset_missing" ) );
    }

    void twoLevelStratigraphicUnitBindingRoundTrip()
    {
      paleo::strat::UnitSelection l1;
      l1.schemeId = QStringLiteral( "sch-1" );
      l1.revision = QStringLiteral( "rev-1" );
      l1.intervalId = QStringLiteral( "int-70-72" );
      l1.topBoundary = QStringLiteral( "T70" );
      l1.bottomBoundary = QStringLiteral( "T72" );
      l1.displayName = QStringLiteral( "T70–T72" );
      QVERIFY( l1.isValid() );

      paleo::strat::UnitSelection l2a = l1;
      l2a.secondaryTop = QStringLiteral( "(70-72)1_charisma" );
      l2a.secondaryBottom = QStringLiteral( "(70-72)7_charisma" );
      l2a.displayName = QStringLiteral( "(70-72)1–(70-72)7" );
      QVERIFY( l2a.isValid() );

      paleo::strat::UnitSelection l2b = l1;
      l2b.secondaryTop = QStringLiteral( "(70-72)7_charisma" );
      l2b.secondaryBottom = QStringLiteral( "(70-72)4_charisma" );
      QVERIFY( l2b.isValid() );

      const auto b1 = SourceSink::bindToStratigraphicUnit( l1 );
      const auto b2a = SourceSink::bindToStratigraphicUnit( l2a );
      const auto b2b = SourceSink::bindToStratigraphicUnit( l2b );
      QVERIFY2( b1.hasValue(), qPrintable( b1.message() ) );
      QVERIFY2( b2a.hasValue(), qPrintable( b2a.message() ) );
      QVERIFY2( b2b.hasValue(), qPrintable( b2b.message() ) );

      QCOMPARE( b1.value().stratLevel, 1 );
      QCOMPARE( b2a.value().stratLevel, 2 );
      QCOMPARE( b1.value().unitPath, QStringLiteral( "T70–T72" ) );
      QCOMPARE( b2a.value().unitPath, QStringLiteral( "T70–T72 / (70-72)1–(70-72)7" ) );
      QVERIFY( b1.value().unitId != b2a.value().unitId );
      QVERIFY( b2a.value().unitId != b2b.value().unitId );

      SourceSink::SystemDocument doc;
      doc.title = QStringLiteral( "L2 源汇" );
      doc.crsWkt = QStringLiteral( "LOCAL_CS[\"test\"]" );
      doc.binding = b2a.value();

      const auto rt = SourceSink::fromJson( SourceSink::toJson( doc ) );
      QVERIFY2( rt.hasValue(), qPrintable( rt.message() ) );
      QVERIFY( rt.value().binding.isStratigraphicUnit() );
      QVERIFY( rt.value().binding.isSecondaryStratUnit() );
      QCOMPARE( rt.value().binding.stratLevel, 2 );
      QCOMPARE( rt.value().binding.schemeId, l2a.schemeId );
      QCOMPARE( rt.value().binding.intervalId, l2a.intervalId );
      QCOMPARE( rt.value().binding.secondaryTop, l2a.secondaryTop );
      QCOMPARE( rt.value().binding.secondaryBottom, l2a.secondaryBottom );
      QCOMPARE( rt.value().binding.unitId, b2a.value().unitId );

      const QVariantMap extra = SourceSink::bindingToCatalogExtra( doc );
      QCOMPARE( extra.value( QStringLiteral( "horizon" ) ).toString(), b2a.value().analysisKey() );
      QCOMPARE( extra.value( QStringLiteral( "stratLevel" ) ).toInt(), 2 );
      const auto extraBack = SourceSink::bindingFromCatalogExtra( extra );
      QVERIFY( extraBack.isSecondaryStratUnit() );
      QCOMPARE( extraBack.secondaryTop, l2a.secondaryTop );
      QCOMPARE( extraBack.secondaryBottom, l2a.secondaryBottom );
      QCOMPARE( extraBack.toUnitSelection().intervalId, l2a.intervalId );
    }
};

QTEST_MAIN( TstSourceSinkModel )
#include "tst_sourcesink_model.moc"
