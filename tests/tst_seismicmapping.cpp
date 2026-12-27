#include <QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <limits>

#include "../src/io/horizonbinner.h"
#include "../src/domain/timedeptool.h"
#include "../src/io/wellfileparsers.h"
#include "../src/services/seismicmapping.h"
#include "../src/linkage/seismicmaplink.h"
#include "../src/linkage/selectioncontext.h"
#include "../src/ui/seismicsection/seismicsectiondockwidget.h"
#include <qgsmapcanvas.h>
#include <qgscoordinatetransform.h>
#include "domain/seismic/sgyvolume.h"

// wave3/derived-publish — §40 SeismicMapLink 的两个新建依赖（E1 决议）：
//   · SurveyGridGeometry：P1/P2/P3 测网仿射，map XY ↔ (inline, crossline)；
//     超出测网 → 明确失败 + 原因（不夹取）。
//   · LineCdpMap：逐 inline 的 (crossline ↔ CDP) 线性映射（道头观测构造）。
//   · VelocityModel：井 TD 表双向插值 depth↔TWT（TimeDepthTool 契约：文件
//     顺序、不排序、不外推；反向按 time 列同一契约实现）。
// 几何参数用真 D61 头（411×641，P1(1315,4165,0,0)→P2(1315,4805,12793,0)→
// P3(1725,4805,12793,16406)）；TD 用真 A1 表夹具（testdata/project_area）。
class TestSeismicMapping : public QObject
{
  Q_OBJECT

private:
  static HorizonHeader realD61Header()
  {
    HorizonHeader h;
    h.gridRows = 411;
    h.gridCols = 641;
    h.p1Inline = 1315; h.p1Xline = 4165; h.p1x = 0.0; h.p1y = 0.0;
    h.p2Inline = 1315; h.p2Xline = 4805; h.p2x = 12793.0; h.p2y = 0.0;
    h.p3Inline = 1725; h.p3Xline = 4805; h.p3x = 12793.0; h.p3y = 16406.0;
    h.hasP1 = h.hasP2 = h.hasP3 = true;
    h.zUnits = QStringLiteral( "ms" );
    return h;
  }

  // {inline, xline, cdp} 观测（模拟道头索引；真文件每 inline 641 道）。
  static QVector<QVector<qint64>> cdpObservations()
  {
    QVector<QVector<qint64>> obs;
    for ( int inl = 1515; inl <= 1517; ++inl )
      for ( int xl = 4165; xl <= 4169; ++xl )
        obs.append( QVector<qint64>{ inl, xl, inl * 100000 + ( xl - 4165 ) } );
    return obs;
  }

private slots:

  // 真 D61 几何：锚点精确、格点往返一致（XY→(inline,xline)→XY 复原）。
  void gridGeometryAnchorsAndRoundTrip()
  {
    const SurveyGridGeometry g = SurveyGridGeometry::fromHorizonHeader( realD61Header() );
    QVERIFY( g.valid );
    QCOMPARE( g.inlineMin, 1315 );
    QCOMPARE( g.inlineMax, 1725 );
    QCOMPARE( g.xlineMin, 4165 );
    QCOMPARE( g.xlineMax, 4805 );

    double x = 0, y = 0;
    g.inlineXlineToXy( 1315, 4165, &x, &y );
    QVERIFY( qAbs( x - 0.0 ) < 1e-6 && qAbs( y - 0.0 ) < 1e-6 );
    g.inlineXlineToXy( 1725, 4805, &x, &y );
    QVERIFY( qAbs( x - 12793.0 ) < 1e-6 && qAbs( y - 16406.0 ) < 1e-6 );
    g.inlineXlineToXy( 1315, 4805, &x, &y );
    QVERIFY( qAbs( x - 12793.0 ) < 1e-6 && qAbs( y - 0.0 ) < 1e-6 );

    // 网内采样点往返：整数 inline/xline → XY → 整数 inline/xline 复原。
    for ( int inl = g.inlineMin; inl <= g.inlineMax; inl += 97 )
      for ( int xl = g.xlineMin; xl <= g.xlineMax; xl += 113 )
      {
        g.inlineXlineToXy( inl, xl, &x, &y );
        int inl2 = -1, xl2 = -1;
        QString reason;
        QVERIFY2( g.xyToInlineXline( x, y, &inl2, &xl2, &reason ),
                  qPrintable( QStringLiteral( "(%1,%2): %3" ).arg( x ).arg( y ).arg( reason ) ) );
        QCOMPARE( inl2, inl );
        QCOMPARE( xl2, xl );
      }

    // 真井 A1（5288.67, 8219.94）：inline ≈ 1315 + 8219.94/16406·410、
    // xline ≈ 4165 + 5288.67/12793·640（与残差行 inline 口径一致）。
    int inlA1 = -1, xlA1 = -1;
    QVERIFY( g.xyToInlineXline( 5288.67, 8219.94, &inlA1, &xlA1 ) );
    QCOMPARE( inlA1, 1315 + static_cast<int>( qRound( 8219.94 / 16406.0 * 410.0 ) ) );
    QCOMPARE( xlA1, 4165 + static_cast<int>( qRound( 5288.67 / 12793.0 * 640.0 ) ) );
  }

  // 超网：明确失败 + 原因；绝不夹取到网边界。
  void gridGeometryOutsideFailsExplicitly()
  {
    const SurveyGridGeometry g = SurveyGridGeometry::fromHorizonHeader( realD61Header() );
    QVERIFY( g.valid );
    // 网外点都取「半道以外」（最近格点语义：网缘半道内归边缘道，见头注释）。
    const QVector<QPair<double, double>> outside = {
      { -100.0, -100.0 }, { 20000.0, 100.0 }, { 100.0, 20000.0 },
      { -1000.0, 100.0 }, { 14000.0, 100.0 } };
    for ( const auto &xy : outside )
    {
      int inl = -999, xl = -999;
      QString reason;
      QVERIFY2( !g.xyToInlineXline( xy.first, xy.second, &inl, &xl, &reason ),
                qPrintable( QStringLiteral( "(%1,%2) should be outside" ).arg( xy.first ).arg( xy.second ) ) );
      QVERIFY2( !reason.isEmpty(), "outside-grid failure must carry a reason" );
      QVERIFY( reason.contains( QStringLiteral( "超出测网" ) ) );
      // 不夹取：返回值不落到网边界。
      QVERIFY( inl != g.inlineMin && inl != g.inlineMax && xl != g.xlineMin && xl != g.xlineMax );
    }

    // 恰在网边界角上的点属于测网（含边界）。
    int inl = 0, xl = 0;
    double x = 0, y = 0;
    g.inlineXlineToXy( g.inlineMax, g.xlineMax, &x, &y );
    QVERIFY( g.xyToInlineXline( x, y, &inl, &xl ) );
    QCOMPARE( inl, g.inlineMax );
    QCOMPARE( xl, g.xlineMax );
  }

  // 斜测网（P1→P2 带旋转）：仿射仍往返一致。
  void gridGeometrySkewedNetwork()
  {
    HorizonHeader h;
    h.gridRows = 5;
    h.gridCols = 7;
    h.p1Inline = 100; h.p1Xline = 200; h.p1x = 0.0; h.p1y = 0.0;
    h.p2Inline = 100; h.p2Xline = 206; h.p2x = 60.0; h.p2y = 25.0;   // crossline 方向斜
    h.p3Inline = 104; h.p3Xline = 206; h.p3x = 60.0; h.p3y = 105.0; // inline 方向正北
    h.hasP1 = h.hasP2 = h.hasP3 = true;
    const SurveyGridGeometry g = SurveyGridGeometry::fromHorizonHeader( h );
    QVERIFY( g.valid );
    for ( int inl = 100; inl <= 104; ++inl )
      for ( int xl = 200; xl <= 206; ++xl )
      {
        double x = 0, y = 0;
        g.inlineXlineToXy( inl, xl, &x, &y );
        int inl2 = -1, xl2 = -1;
        QString reason;
        QVERIFY2( g.xyToInlineXline( x, y, &inl2, &xl2, &reason ), qPrintable( reason ) );
        QCOMPARE( inl2, inl );
        QCOMPARE( xl2, xl );
      }
  }

  // 缺锚/退化几何 → 构造失败（valid=false），不产生伪映射。
  void gridGeometryRejectsDegenerate()
  {
    HorizonHeader broken = realD61Header();
    broken.hasP2 = false;
    QVERIFY( !SurveyGridGeometry::fromHorizonHeader( broken ).valid );
    HorizonHeader degenerate = realD61Header();
    degenerate.p2x = 0.0; degenerate.p2y = 0.0; // P1==P2 → 行列式 0
    QVERIFY( !SurveyGridGeometry::fromHorizonHeader( degenerate ).valid );
  }

  // 逐线 CDP：正向 cdpFor、反向 xlineFor 往返；未知测线/无变化 CDP 明确失败。
  void lineCdpAffineRoundTrip()
  {
    const LineCdpMap map = LineCdpMap::fromObservations( cdpObservations() );
    QVERIFY( map.valid );
    for ( int inl = 1515; inl <= 1517; ++inl )
      for ( int xl = 4165; xl <= 4169; ++xl )
      {
        qint64 cdp = -1;
        QString reason;
        QVERIFY2( map.cdpFor( inl, xl, &cdp, &reason ), qPrintable( reason ) );
        QCOMPARE( cdp, qint64( inl * 100000 + ( xl - 4165 ) ) );
        int xl2 = -1;
        QVERIFY2( map.xlineFor( inl, cdp, &xl2, &reason ), qPrintable( reason ) );
        QCOMPARE( xl2, xl );
      }

    qint64 cdp = -1;
    QString reason;
    QVERIFY( !map.cdpFor( 1999, 4165, &cdp, &reason ) );
    QVERIFY( !reason.isEmpty() );
    int xl = -1;
    QVERIFY( !map.xlineFor( 1999, 100, &xl, &reason ) );
    QVERIFY( !reason.isEmpty() );
  }

  // 非仿射 CDP（道头乱序/重复错位）→ 该线被拒，可读原因。
  void lineCdpRejectsNonAffine()
  {
    QVector<QVector<qint64>> obs = cdpObservations();
    // 1517 线中间道 CDP 跳变 → 非线性。
    for ( auto &o : obs )
      if ( o[0] == 1517 && o[1] == 4167 )
        o[2] += 500;
    const LineCdpMap map = LineCdpMap::fromObservations( obs );
    qint64 cdp = -1;
    QString reason;
    QVERIFY( !map.cdpFor( 1517, 4167, &cdp, &reason ) );
    QVERIFY( !reason.isEmpty() );
    // 未受影响的线照常可用。
    QVERIFY( map.cdpFor( 1515, 4165, &cdp ) );
    QCOMPARE( cdp, qint64( 1515 * 100000 ) );
  }

  // 井 TD 双向插值：真 A1 表（testdata 夹具）——depth→TWT→depth 不发散；
  // 范围外明确 OutOfRange（不外推）；未知井 NoTable。
  void velocityModelRoundTripsRealTable()
  {
#ifdef PROJECT_FIXTURE_DIR
    QFile f( QStringLiteral( PROJECT_FIXTURE_DIR ) + QStringLiteral( "/A1_TD.dat" ) );
    QVERIFY2( f.open( QIODevice::ReadOnly ), qPrintable( f.fileName() ) );
    const TimeDepthTable table = parseTimeDepthText( f.readAll() );
    f.close();
    QVERIFY( table.rows.size() > 10 );
    QVERIFY( !table.wellName.isEmpty() );

    VelocityModel model;
    model.setWellTable( QStringLiteral( "well-A1" ), table );
    QVERIFY( model.hasWell( QStringLiteral( "well-A1" ) ) );

    // 样点与样点间往返：线性段的正反映射互逆，误差数值级 1e-9。
    const double t0 = table.rows.first().timeMs;
    const double t1 = table.rows.last().timeMs;
    for ( int i = 0; i < 24; ++i )
    {
      const double t = t0 + ( t1 - t0 ) * i / 23.0;
      const TimeDepthTool::TdResult d = model.depthForTwt( QStringLiteral( "well-A1" ), t );
      QVERIFY2( d.ok(), qPrintable( TimeDepthTool::reasonText( d.status ) ) );
      const TimeDepthTool::TdResult back = model.twtForDepth( QStringLiteral( "well-A1" ), d.timeMs );
      QVERIFY2( back.ok(), qPrintable( TimeDepthTool::reasonText( back.status ) ) );
      QVERIFY2( qAbs( back.timeMs - t ) < 1e-6 * ( 1.0 + qAbs( t ) ),
                qPrintable( QStringLiteral( "t=%1 back=%2" ).arg( t ).arg( back.timeMs ) ) );
    }

    // 已知样点手算：首行 390ms ↔ TVD 274.208；末行 1356ms ↔ 2169.893。
    {
      const TimeDepthTool::TdResult d = model.depthForTwt( QStringLiteral( "well-A1" ), 390.0 );
      QVERIFY( d.ok() );
      QVERIFY( qAbs( d.timeMs - 274.208 ) < 1e-6 );
      const TimeDepthTool::TdResult t = model.twtForDepth( QStringLiteral( "well-A1" ), 274.208 );
      QVERIFY( t.ok() );
      QVERIFY( qAbs( t.timeMs - 390.0 ) < 1e-6 );
    }

    // 范围外：明确 OutOfRange（不外推、不夹端点）。
    QCOMPARE( model.depthForTwt( QStringLiteral( "well-A1" ), t0 - 10.0 ).status,
              TimeDepthTool::TdStatus::OutOfRange );
    QCOMPARE( model.depthForTwt( QStringLiteral( "well-A1" ), t1 + 10.0 ).status,
              TimeDepthTool::TdStatus::OutOfRange );
    QCOMPARE( model.twtForDepth( QStringLiteral( "well-A1" ), 1.0 ).status,
              TimeDepthTool::TdStatus::OutOfRange );
    QCOMPARE( model.twtForDepth( QStringLiteral( "well-A1" ), 99999.0 ).status,
              TimeDepthTool::TdStatus::OutOfRange );
    // 未知井 → NoTable。
    QCOMPARE( model.twtForDepth( QStringLiteral( "well-XX" ), 1000.0 ).status,
              TimeDepthTool::TdStatus::NoTable );
    QCOMPARE( model.depthForTwt( QStringLiteral( "well-XX" ), 1000.0 ).status,
              TimeDepthTool::TdStatus::NoTable );
#else
    QSKIP( "PROJECT_FIXTURE_DIR not defined" );
#endif
  }

  // 反向插值同契约：time 列不单调 → NonMonotonic；可用样点不足 → NoTable。
  void velocityModelContractMirrorsTimeDepthTool()
  {
    {
      TimeDepthTable bad;
      TdRow a; a.timeMs = 100; a.tvd = 100; a.hasTvd = true;
      TdRow b; b.timeMs = 200; b.tvd = 200; b.hasTvd = true;
      TdRow c; c.timeMs = 150; c.tvd = 150; c.hasTvd = true; // 文件顺序不单调
      bad.rows = { a, b, c };
      VelocityModel model;
      model.setWellTable( QStringLiteral( "w" ), bad );
      QCOMPARE( model.depthForTwt( QStringLiteral( "w" ), 120.0 ).status,
                TimeDepthTool::TdStatus::NonMonotonic );
    }
    {
      TimeDepthTable one;
      TdRow a; a.timeMs = 100; a.tvd = 100; a.hasTvd = true;
      one.rows = { a };
      VelocityModel model;
      model.setWellTable( QStringLiteral( "w" ), one );
      QCOMPARE( model.depthForTwt( QStringLiteral( "w" ), 100.0 ).status,
                TimeDepthTool::TdStatus::NoTable );
    }
  }

  void seismicMapLinkAttachDockAndHoverSync()
  {
    QgsMapCanvas canvas;
    canvas.resize(800, 600);
    canvas.setExtent(QgsRectangle(0.0, 0.0, 15000.0, 20000.0));

    SelectionContext ctx;
    SeismicMapLink link(&canvas, &ctx);

    seismic::SeismicSectionDockWidget dock;
    // 信号化接线（W3b）：linkage 不持有 dock——壳侧语义用 connect 复演。
    connect(dock.canvas(), &seismic::SeismicSectionCanvas::traceHovered,
            &link, &SeismicMapLink::onSectionTraceHovered);
    connect(dock.canvas(), &seismic::SeismicSectionCanvas::traceClicked,
            &link, &SeismicMapLink::onSectionTraceClicked);

    // Simulate trace hover with map coordinates (5288.67, 8219.94)
    emit dock.canvas()->traceHovered(10, 800.0, 1000.0, 0.5f, 5288.67, 8219.94);

    // Click recenters canvas
    emit dock.canvas()->traceClicked(10, 800.0, 1000.0, 0.5f, 5288.67, 8219.94);
    QVERIFY(qAbs(canvas.center().x() - 5288.67) < 1e-3);
    QVERIFY(qAbs(canvas.center().y() - 8219.94) < 1e-3);
  }

  void seismicMapLinkPolylineTriggerValidation()
  {
    QgsMapCanvas canvas;
    SelectionContext ctx;
    SeismicMapLink link(&canvas, &ctx);

    seismic::SeismicSectionDockWidget dock;
    connect(dock.canvas(), &seismic::SeismicSectionCanvas::traceHovered,
            &link, &SeismicMapLink::onSectionTraceHovered);

    // Set grid geometry
    const SurveyGridGeometry g = SurveyGridGeometry::fromHorizonHeader(realD61Header());
    link.setGridGeometry(g);

    QSignalSpy extractSpy(&link, &SeismicMapLink::sectionExtractedFromMap);

    // Single point -> rejected
    link.triggerSectionFromMapPolyline({QPointF(100.0, 100.0)});
    QCOMPARE(extractSpy.count(), 1);
    QCOMPARE(extractSpy.takeFirst().at(0).toBool(), false);

    // Points outside grid -> rejected
    link.triggerSectionFromMapPolyline({QPointF(-5000.0, -5000.0), QPointF(-6000.0, -6000.0)});
    QCOMPARE(extractSpy.count(), 1);
    QCOMPARE(extractSpy.takeFirst().at(0).toBool(), false);
  }
  // review-fix-numerics R3-7：线号步长 >1 时吸附到实际存在的格线。
  void xyToInlineXlineHonoursLineStep();
  // #1656：连续反解必须先证有限且在 double 半道域内。巨大但有限的系数/输入
  // 可让分子 inf−inf 得到 NaN；NaN 直接进入 lround/int 在旧实现下可能吸附到 0 附近。
  void xyToInlineXlineRejectsNonFiniteInverseBeforeRounding() {
    SurveyGridGeometry g;
    g.valid = true;
    g.inlineMin = 0; g.inlineMax = 10;
    g.xlineMin = 0; g.xlineMax = 10;
    g.p1Inline = 0; g.p1Xline = 0;
    g.p1x = 0.0; g.p1y = 0.0;
    g.a = 1e154;
    g.d = 1.0000000000000002e154;
    g.b = 1e154;
    g.c = 1e154;
    int inl = 777, xl = 888;
    QString reason;
    QVERIFY( !g.xyToInlineXline( 1e155, 1e155, &inl, &xl, &reason ) );
    QCOMPARE( inl, 777 );
    QCOMPARE( xl, 888 );
    QVERIFY( !reason.isEmpty() );

    SurveyGridGeometry normal;
    normal.valid = true;
    normal.inlineMax = normal.xlineMax = 10;
    normal.a = normal.d = 1.0;
    inl = 777; xl = 888;
    QVERIFY( !normal.xyToInlineXline( 3e9, 0.0, &inl, &xl, &reason ) );
    QCOMPARE( inl, 777 );
    QCOMPARE( xl, 888 );

    // int 线号域的半道上沿也要先在宽整数域判定：INT_MAX+0.5 会 round 到
    // INT_MAX+1，不能依赖 32-bit long/int 溢出的平台行为。
    SurveyGridGeometry extreme;
    extreme.valid = true;
    extreme.inlineMin = extreme.xlineMin = std::numeric_limits<int>::min();
    extreme.inlineMax = extreme.xlineMax = std::numeric_limits<int>::max();
    extreme.a = extreme.d = 1.0;
    const double upperHalfCell = static_cast<double>( std::numeric_limits<int>::max() ) + 0.5;
    QVERIFY( !extreme.xyToInlineXline( 0.0, upperHalfCell, &inl, &xl, &reason ) );
    QVERIFY( extreme.xyToInlineXline( 0.0, upperHalfCell - 1.0, &inl, &xl, &reason ) );
    QCOMPARE( inl, std::numeric_limits<int>::max() );
  }

  void capturedWellRouteExtendsSnappedEndsAndPreservesFreeVertices() {
    auto index=std::make_shared<seismic::SgyIndex>();
    index->complete=true; index->coordinateFieldsPresent=true;
    index->inlineMin=index->xlineMin=0;
    index->inlineMax=index->xlineMax=6;
    index->inlineValues=index->xlineValues={0,1,2,3,4,5,6};
    for (int il:index->inlineValues) for (int xl:index->xlineValues)
      index->coordinateSamples.push_back({0,il,xl,100.*il,100.*xl});
    auto volume=std::make_shared<seismic::SgyVolume>();
    volume->AdoptIndex(index);
    QgsMapCanvas canvas;
    SeismicMapLink link(&canvas,nullptr);
    link.setActiveVolume(volume);
    QVERIFY(link.gridGeometry().valid);
    link.setSourceCrs("EPSG:3857");
    canvas.setDestinationCrs(QgsCoordinateReferenceSystem("EPSG:4326"));
    QgsCoordinateTransform toMap(QgsCoordinateReferenceSystem("EPSG:3857"),
        canvas.mapSettings().destinationCrs(),canvas.mapSettings().transformContext());
    seismic::SectionWellInfo a,b;
    a.wellId="a"; a.surfaceX=200; a.surfaceY=200; a.trajectory={{0,0,200,200,0},{100,99,100,200,100}};
    b.wellId="b"; b.surfaceX=400; b.surfaceY=200; b.trajectory={{0,0,400,200,0},{100,99,500,200,100}};
    const std::vector<seismic::SectionWellInfo> wells{a,b};
    const QStringList ids{"a","b"};
    using Path=std::vector<glm::dvec2>;
    Path result;
    QStringList selected;
    connect(&link,&SeismicMapLink::sectionExtractRequested,this,
        [&](auto,auto,auto,const Path &path,const QStringList &selection){result=path;selected=selection;});
    connect(&link,&SeismicMapLink::snappedWellRouteCaptured,this,
        [&](const Path &vertices,const QStringList &selection,const QStringList &vertexIds){
          link.triggerSectionFromWellRoute(vertices,wells,selection,vertexIds);
        });
    const auto capture=[&](const Path &vertices,const QStringList &wellIds,const QStringList &vertexIds) {
      result.clear();
      QVector<QPointF> points;
      for (const auto &p:vertices) {
        const auto m = toMap.transform(QgsPointXY(p.x,p.y));
        points << QPointF(m.x(), m.y());
      }
      link.onSectionPathCaptured(points,wellIds,vertexIds);
    };
    const Path heads{{200,200},{400,200}};
    const auto samePath=[](const Path &actual,const Path &expected) {
      return actual.size()==expected.size() && std::equal(actual.begin(),actual.end(),expected.begin(),
          [](auto a,auto b){ return glm::length(a-b)<1e-6; });
    };
    link.triggerSectionFromWellRoute(heads,wells,ids);
    const auto listed=result;
    QVERIFY(samePath(listed,{{100,200},{200,200},{400,200},{500,200}}));
    capture(heads,ids,ids);
    QVERIFY(result==listed); QCOMPARE(selected,ids);
    const Path mixed{{200,200},{300,200},{400,200},{500,300},{600,300}};
    capture(mixed,ids,{"a","","b","",""});
    auto expected=mixed; expected.insert(expected.begin(),{100,200});
    QVERIFY(samePath(result,expected));
    const Path reverse(mixed.rbegin(),mixed.rend());
    capture(reverse,{"b","a"},{"","","b","","a"});
    std::reverse(expected.begin(),expected.end());
    QVERIFY(samePath(result,expected));
    capture(mixed,{"a"},{"a","","","",""});
    QVERIFY(samePath(result,mixed)); QVERIFY(selected.isEmpty());
  }
  void capturedPathSnapsToRealSparseAxes() {
    auto index=std::make_shared<seismic::SgyIndex>();index->complete=true;index->coordinateFieldsPresent=true;
    index->inlineMin=1000;index->inlineMax=1006;index->xlineMin=2000;index->xlineMax=2004;
    index->inlineValues={1000,1002,1006};index->xlineValues={2000,2004};
    for(int il:index->inlineValues)for(int xl:index->xlineValues)
      index->coordinateSamples.push_back({0,il,xl,double(il-1000)*100,double(xl-2000)*50});
    auto volume=std::make_shared<seismic::SgyVolume>();volume->AdoptIndex(index);
    QgsMapCanvas canvas;SeismicMapLink link(&canvas,nullptr);link.setActiveVolume(volume);
    QVERIFY(link.gridGeometry().valid);int calls=0;
    connect(&link,&SeismicMapLink::sectionExtractRequested,this,
      [&](std::shared_ptr<const seismic::SgyVolume>,std::vector<glm::ivec2> grid,QString,std::vector<glm::dvec2> route){
        ++calls;QCOMPARE(grid.size(),size_t(2));QCOMPARE(grid[0].x,1002);QCOMPARE(grid[0].y,2000);
        QCOMPARE(grid[1].x,1006);QCOMPARE(grid[1].y,2004);QCOMPARE(route[0].x,200.);QCOMPARE(route[0].y,0.);
        QCOMPARE(route[1].x,600.);QCOMPARE(route[1].y,200.);
      });
    QStringList selected;
    connect(&link,&SeismicMapLink::sectionExtractRequested,this,[&](auto,auto,auto,auto,QStringList ids){selected=ids;});
    link.triggerSectionFromMapPolyline({{130,60},{570,190}},"selected",{"one","two"});QCOMPARE(calls,1);QCOMPARE(selected,QStringList({"one","two"}));
    canvas.setDestinationCrs(QgsCoordinateReferenceSystem("EPSG:4326"));canvas.setExtent(QgsRectangle(-.01,-.01,.01,.01));link.setSourceCrs("EPSG:3857");
    QgsCoordinateTransform transform(QgsCoordinateReferenceSystem("EPSG:3857"),canvas.mapSettings().destinationCrs(),canvas.mapSettings().transformContext());
    const auto p0 = transform.transform(QgsPointXY(130,60));
    const auto p1 = transform.transform(QgsPointXY(570,190));
    link.onSectionPathCaptured({QPointF(p0.x(),p0.y()),QPointF(p1.x(),p1.y())});
    QCOMPARE(calls,2);link.onSectionTraceClicked(0,50,0,1,200,0);
    QVERIFY2(std::abs(canvas.center().x()-.001796630568239043)<1e-9,qPrintable(QString::number(canvas.center().x(),'g',17)));
    QVERIFY(std::abs(canvas.center().y())<1e-9);
  }
};


void TestSeismicMapping::xyToInlineXlineHonoursLineStep()
{
  HorizonHeader h;
  h.gridRows = 3; h.gridCols = 3;
  h.p1Inline = 1000; h.p1Xline = 2000; h.p1x = 0.0; h.p1y = 0.0;
  h.p2Inline = 1000; h.p2Xline = 2004; h.p2x = 100.0; h.p2y = 0.0;
  h.p3Inline = 1004; h.p3Xline = 2004; h.p3x = 100.0; h.p3y = 100.0;
  h.hasP1 = h.hasP2 = h.hasP3 = true;
  const SurveyGridGeometry g = SurveyGridGeometry::fromHorizonHeader( h );
  QVERIFY( g.valid );
  int inl = 0, xl = 0;
  // 连续解 inline 1001.2 / xline 2001.2：旧式 lround 给出不存在的 1001/2001。
  QVERIFY( g.xyToInlineXline( 30.0, 30.0, &inl, &xl ) );
  QCOMPARE( inl, 1002 );
  QCOMPARE( xl, 2002 );
}

QTEST_MAIN( TestSeismicMapping )
#include "tst_seismicmapping.moc"
