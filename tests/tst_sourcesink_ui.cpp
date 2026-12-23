#include <QtTest>

#include "catalog/datacatalog.h"
#include "catalog/frameworkstore.h"
#include "domain/sequenceframework.h"
#include "io/dataimportservice.h"
#include "qgis/sourcesinklayerops.h"
#include "services/commandspec.h"
#include "services/previewdoc.h"
#include "ui/pages/datalist.h"
#include "ui/sourcesinkdrawcontroller.h"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>

namespace
{

QTreeWidgetItem *findItemByText( QTreeWidget *tree, const QString &text )
{
  QTreeWidgetItemIterator it( tree );
  while ( *it )
  {
    if ( ( *it )->text( 0 ) == text )
      return *it;
    ++it;
  }
  return nullptr;
}

} // namespace

class TstSourceSinkUi : public QObject
{
  Q_OBJECT
  private slots:
    void ribbonCommandsAreRegisteredUnderComposeSourceSink()
    {
      const QStringList ids = {
          QStringLiteral( "compose.sourcesink.new" ),
          QStringLiteral( "compose.sourcesink.drawSource" ),
          QStringLiteral( "compose.sourcesink.drawSink" ),
          QStringLiteral( "compose.sourcesink.open" ),
      };
      for ( const QString &id : ids )
      {
        const auto spec = paleo::command::CommandRegistry::spec( id );
        QCOMPARE( spec.commandId, id );
        QCOMPARE( spec.ribbonGroup, QStringLiteral( "古地理编图/源汇" ) );
      }
    }

    void drawControllerAndDataListShowSourceSinkRootAndReadOnlyGate()
    {
      QTemporaryDir tmp;
      QVERIFY( tmp.isValid() );
      const QString projDir = tmp.path();

      DataImportService importSvc;
      importSvc.setProjectDir( projDir );
      DataCatalog *cat = importSvc.catalog();
      QVERIFY( cat != nullptr );

      // Setup SequenceFramework
      SequenceFramework::Framework fw;
      fw.name = QStringLiteral( "主格架" );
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

      SequenceFramework::FrameworkStore fwStore( cat, projDir );
      QString err;
      QVERIFY2( fwStore.save( fw, &err ), qPrintable( err ) );

      // Draw controller creates document for sfu-2, adds source+sink, edits azimuth attribute, commits & publishes
      SourceSink::SourceSinkWorkflow wf;
      wf.setAutoSyncLayers( false );
      SourceSink::SourceSinkDrawController ctl( &wf );
      ctl.bindProject( cat, projDir, nullptr );

      const auto openRes = ctl.createOrOpenForUnit( QStringLiteral( "sfu-2" ) );
      QVERIFY2( openRes.hasValue(), qPrintable( openRes.message() ) );
      const auto sRes = ctl.workflow()->addSource( QPointF( 200.0, 750.0 ), 135.0,
                                                   QStringLiteral( "北西物源" ) );
      QVERIFY2( sRes.hasValue(), qPrintable( sRes.message() ) );
      const QString sId = sRes.value();
      const auto azRes = ctl.editSourceAzimuth( sId, 150.0 );
      QVERIFY2( azRes.hasValue(), qPrintable( azRes.message() ) );
      QCOMPARE( ctl.workflow()->document().sources[0].azimuthDeg, 150.0 );

      const auto kRes = ctl.workflow()->addSink(
          QPolygonF{ { 350, 250 }, { 700, 220 }, { 760, 480 }, { 420, 520 }, { 320, 380 } },
          QStringLiteral( "中央湖盆汇" ) );
      QVERIFY2( kRes.hasValue(), qPrintable( kRes.message() ) );

      const auto pubRes = ctl.publishVersion( true );
      QVERIFY2( pubRes.hasValue(), qPrintable( pubRes.message() ) );
      const QString assetId = pubRes.value().assetId;
      QVERIFY( !assetId.isEmpty() );

      // Read-only gate refuses drawing and azimuth edits
      ctl.setReadOnly( true );
      const auto roSrc = ctl.startDrawSource();
      QVERIFY( !roSrc.hasValue() );
      QVERIFY( roSrc.message().contains( QStringLiteral( "只读" ) ) );
      QVERIFY( !ctl.startDrawSink().hasValue() );
      QVERIFY( !ctl.editSourceAzimuth( sId, 10.0 ).hasValue() );

      // DataListPanel shows independent root 「源汇系统」 grouped by unitPath ("SQ1 / HST")
      PreviewDocService previewDoc( &importSvc );
      DataListPanel panel( nullptr, nullptr );
      panel.setDocService( &previewDoc );
      panel.refreshAssetTable();

      auto *tree = panel.findChild<QTreeWidget *>( QStringLiteral( "dataTree" ) );
      QVERIFY( tree != nullptr );

      QTreeWidgetItem *ssRoot = findItemByText( tree, QStringLiteral( "源汇系统" ) );
      QVERIFY2( ssRoot != nullptr, "DataListPanel should display independent root 「源汇系统」" );
      QCOMPARE( ssRoot->childCount(), 1 );

      QTreeWidgetItem *unitGroup = ssRoot->child( 0 );
      QCOMPARE( unitGroup->text( 0 ), QStringLiteral( "SQ1 / HST" ) );
      QCOMPARE( unitGroup->childCount(), 1 );

      QTreeWidgetItem *leaf = unitGroup->child( 0 );
      QCOMPARE( leaf->data( 0, Qt::UserRole ).toString(), assetId );
      QCOMPARE( leaf->data( 0, Qt::UserRole + 2 ).toString(), QStringLiteral( "source_sink" ) );
      QVERIFY( leaf->text( 1 ).contains( QStringLiteral( "源 1 / 汇 1" ) ) );

      // Activating the leaf emits sourceSinkActivated(assetId)
      QSignalSpy spy( &panel, &DataListPanel::sourceSinkActivated );
      emit tree->itemActivated( leaf, 0 );
      QCOMPARE( spy.count(), 1 );
      QCOMPARE( spy.first().first().toString(), assetId );

      // Published version with map_exports also appears under 「工区图件输出」
      QTreeWidgetItem *outRoot = findItemByText( tree, QStringLiteral( "工区图件输出" ) );
      QVERIFY( outRoot != nullptr );
      QVERIFY( outRoot->childCount() >= 1 );
    }
};

QTEST_MAIN( TstSourceSinkUi )
#include "tst_sourcesink_ui.moc"
