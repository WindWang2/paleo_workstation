// Synthetic SEG-Y fixture; no private well data.
#define main seismicFixtureMain
#include "../support/paleo_qtest_batch.h"
#include "../vendor/Data_service/tests/seismic_service_tests.cpp"
#undef main
#include "catalog/datacatalog.h"
#include "catalog/areawellprojection.h"
#include "io/areamodel.h"
#include "services/timedepthalignment.h"
#include "workflow/sectionworkbench.h"
#include "ui/seismicsection/timedepthalignmentdialog.h"
#include <QtTest>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <algorithm>
#include <cmath>
#include <limits>

class TestTimeDepthAlignment:public QObject{
  Q_OBJECT
private slots:
  void sourcesAndVolumeCommitTogether(){
    QTemporaryDir temp;const auto project=temp.path()+"/project";DataService ds;std::string error;
    QVERIFY(ds.createProject(utf8(paleo::area_model::directory(project)),"Alignment",error));
    const auto path=temp.filePath("checkshots");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("# Petrel checkshots format\n# Unit in depth: m\nVERSION 1\nBEGIN HEADER\nX\nY\nZ\nTWT picked\nMD\nWell\nEND HEADER\n"
               "1 2 -100 -50 110 A\n1 2 -200 -100 210 A\n1 2 -100 -60 120 B\n1 2 -200 -110 220 B\n");file.close();
    ImportReport report;QVERIFY2(ds.importFile(utf8(path),{},report,error),error.c_str());
    const auto other=temp.filePath("checkshots2");QVERIFY(file.copy(other));
    QFile second(other);QVERIFY(second.open(QIODevice::ReadWrite));auto text=second.readAll();text.replace(" A\n"," C\n").replace(" B\n"," D\n");second.resize(0);second.write(text);second.close();
    QVERIFY2(ds.importFile(utf8(other),{},report,error),error.c_str());
    const auto seismic=temp.filePath("volume.sgy");fixture(seismic);const auto volumeId=importVolume(ds,seismic,error);
    std::vector<DataEntry> entries;QVERIFY(ds.listData("time_depth",0,entries,error));QCOMPARE(entries.size(),size_t(4));
    const auto id=entries.front().id;
    QVERIFY(!ds.confirmTimeDepthAlignment({id},"ms","TWT","zero",true,volumeId+999,error));
    TimeDepthTable table;QVERIFY(ds.readTimeDepth(id,table,error));QVERIFY(table.timeUnit.empty());QCOMPARE(table.depthTimePairs[0].timeValue,-50.);
    QVERIFY(!ds.confirmTimeDepthAlignment({id,999999},"ms","TWT","zero",true,volumeId,error));
    QVERIFY(ds.readTimeDepth(id,table,error));QVERIFY(table.timeUnit.empty());
    SeismicVolume before;QVERIFY(ds.readVolume(volumeId,before,error));auto owt=before;owt.sampling.timeType="OWT";
    QVERIFY(ds.saveVolume(volumeId,owt,error));QVERIFY(!ds.confirmTimeDepthAlignment({id},"ms","TWT","zero",true,volumeId,error));
    QVERIFY(ds.readTimeDepth(id,table,error));QVERIFY(table.timeReference.empty());QVERIFY(ds.saveVolume(volumeId,before,error));
    DataCatalog catalog;QString detail;QVERIFY2(catalog.open(project,&detail),qPrintable(detail));QVERIFY2(registerAreaWells(catalog,&detail),qPrintable(detail));
    const auto a=catalog.wellsMatchingName("A");QCOMPARE(a.size(),1);SectionWorkbench workbench(&catalog);
    const auto options=workbench.timeDepthAlignmentOptions(a,&detail);QVERIFY2(detail.isEmpty(),qPrintable(detail));
    QCOMPARE(options.value("sources").toList().size(),1);QCOMPARE(options.value("sources").toList().first().toMap().value("relations").toInt(),2);
    TimeDepthAlignmentDialog dialog(options);QSignalSpy requested(&dialog,&TimeDepthAlignmentDialog::saveRequested);
    auto *save=dialog.findChild<QPushButton*>("saveTimeDepthSemantics");QVERIFY(!save->isEnabled());
    dialog.findChild<QComboBox*>("timeDepthUnit")->setCurrentIndex(1);
    dialog.findChild<QComboBox*>("timeDepthSign")->setCurrentIndex(2);
    dialog.findChild<QLineEdit*>("timeDepthReference")->setText("shared zero");
    dialog.findChild<QComboBox*>("timeDepthVolume")->setCurrentIndex(1);QVERIFY(save->isEnabled());save->click();QCOMPARE(requested.size(),1);
    QSignalSpy changed(&workbench,&SectionWorkbench::alignmentsChanged);
    QVERIFY2(workbench.saveTimeDepthAlignment(requested.first()[0].toMap(),&detail),qPrintable(detail));QCOMPARE(changed.size(),1);
    for(const auto &entry:entries){QVERIFY(ds.readTimeDepth(entry.id,table,error));
      if(entry.sourceId==entries.front().sourceId){QCOMPARE(table.timeReference,std::string("shared zero"));QVERIFY(table.depthTimePairs[0].timeValue>0);}
      else QVERIFY(table.timeReference.empty());
    }
    QVERIFY(ds.confirmTimeDepthAlignment({id,entries.back().id},"ms","TWT","shared zero",true,volumeId,error));
    for(const auto &entry:entries){QVERIFY(ds.readTimeDepth(entry.id,table,error));QCOMPARE(table.timeReference,std::string("shared zero"));QVERIFY(table.depthTimePairs[0].timeValue>0);}
    SeismicVolume after;QVERIFY(ds.readVolume(volumeId,after,error));QCOMPARE(after.sampling.timeType,std::string("TWT"));QCOMPARE(after.sampling.timeReference,std::string("shared zero"));
    QCOMPARE(after.sampling.firstTime,before.sampling.firstTime);QCOMPARE(after.sampling.sampleInterval,before.sampling.sampleInterval);QCOMPARE(after.sampling.sampleCount,before.sampling.sampleCount);
    QVERIFY(ds.confirmTimeDepthAlignment({id},"ms","TWT","shared zero",true,volumeId,error));QVERIFY(ds.readTimeDepth(id,table,error));QCOMPARE(table.depthTimePairs[0].timeValue,50.);
    QVERIFY(ds.confirmTimeDepthSemantics(id,"ms","TWT","shared zero",false,error));QVERIFY(ds.readTimeDepth(id,table,error));QCOMPARE(table.depthTimePairs[0].timeValue,-50.);
    catalog.setLockedReadOnly(true);QVERIFY(!workbench.saveTimeDepthAlignment(requested.first()[0].toMap(),&detail));
    const auto readOnly=workbench.timeDepthAlignmentOptions(a,&detail);TimeDepthAlignmentDialog readonlyDialog(readOnly);
    QVERIFY(!readonlyDialog.findChild<QPushButton*>("saveTimeDepthSemantics")->isEnabled());
  }
  // 时深口径确认后，井上按旧口径物化的地震层位道必须跟着重建：此前确认只写口径，
  // '地震层位' 道与 '地震层位标志层' 仍是导入期算出的深度。重建只保留完整层位道，
  // 原地刷新未被修改的生成道（道与标志层对象 id 不变），并发布方案新修订。
  void confirmedSemanticsRebuildSeismicTracks(){
    QTemporaryDir temp;const auto project=temp.path()+"/project";DataService ds;std::string error;
    QVERIFY(ds.createProject(utf8(paleo::area_model::directory(project)),"Rebuild",error));
    // 井口格点上 TA=1000 ms、TB=1100 ms；井 W1 的时深表 1 m/ms → TA 1000 m、TB 1100 m。
    const auto source=temp.filePath("grid.txt");const QByteArray bytes="rebuild-fixture";
    {QFile fixture(source);QVERIFY(fixture.open(QIODevice::WriteOnly));fixture.write(bytes);fixture.close();}
    ParsedFile parsed;parsed.kind="test";parsed.status="parsed";
    for(const auto& [name,twt]:{std::pair{"TA",1000.0},std::pair{"TB",1100.0}}) {
      SeismicHorizon h;h.horizonName=name;h.coordinateSystem="EPSG:32650";h.coordinateUnit="m";h.timeUnit="ms";h.timeType="TWT";h.timeReference="fixture";
      h.points.push_back({100,200,500000.0,4000000.0,twt});parsed.horizons.push_back(h);
    }
    WellDataset well;well.wellInfo.wellName="W1";well.wellInfo.wellheadX=500000;well.wellInfo.wellheadY=4000000;
    well.wellInfo.coordinateSystem="EPSG:32650";well.wellInfo.coordinateUnit="m";
    well.defaultDepthInfo.depthType="MD";well.defaultDepthInfo.depthUnit="m";well.defaultDepthInfo.mdReference="KB";
    TimeDepthTable td;td.relationName="td";td.depthInfo=well.defaultDepthInfo;td.timeUnit="ms";td.timeType="TWT";td.timeReference="fixture";
    td.depthTimePairs={{0,0},{2000,2000}};well.timeDepthRelations.push_back(td);parsed.wells.push_back(well);
    long long sourceId=0;
    QVERIFY2(ds.importPreparedFile(utf8(source),utf8(source),utf8(source),
        QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString(),parsed,sourceId,error),error.c_str());
    SeismicStratigraphyBuildReport built;
    QVERIFY2(ds.buildSeismicStratigraphicFramework({},built,error),error.c_str());
    std::vector<WellSummary> wells;QVERIFY(ds.listWells(wells,error)&&wells.size()==1);const auto wellId=wells.front().id;
    const auto tracks=[&]{std::vector<DataEntry> out;ds.listData("intervals",wellId,out,error);
      std::sort(out.begin(),out.end(),[](const DataEntry& a,const DataEntry& b){return a.id<b.id;});return out;};
    const auto markers=[&]{std::vector<DataEntry> out;ds.listData("markers",wellId,out,error);return out;};
    const auto markerDepth=[&](const char* name)->double{
      WellPlotData plot;if(!ds.readWellPlotData(wellId,{},plot,error))return std::numeric_limits<double>::quiet_NaN();
      for(const auto& group:plot.markers)for(const auto& m:group.value.markers)if(m.markerName==name)return m.depthValue;
      return std::numeric_limits<double>::quiet_NaN();};
    const auto before=tracks();QCOMPARE(before.size(),size_t(1));QCOMPARE(before.front().name,QStringLiteral("地震层位"));
    const auto markersBefore=markers();QCOMPARE(markersBefore.size(),size_t(1));
    QVERIFY(std::abs(markerDepth("TA")-1000.)<1e-6&&std::abs(markerDepth("TB")-1100.)<1e-6);
    // 再加入同井第二份点更多的时深表。若不尊重显式选择，重建会错误地选它；
    // 保存口径时必须把第一份写入逐井优选，后续重建仍用第一份。
    ParsedFile additional;additional.kind="test";additional.status="parsed";
    WellDataset other;other.wellInfo=well.wellInfo;other.defaultDepthInfo=well.defaultDepthInfo;
    TimeDepthTable td2;td2.relationName="td2";td2.depthInfo=well.defaultDepthInfo;td2.timeUnit="ms";td2.timeType="TWT";td2.timeReference="fixture";
    td2.depthTimePairs={{0,0},{1000,1000},{2000,4000}}; // 0.5 m/ms → TA 500 m，且点数更多
    other.timeDepthRelations.push_back(td2);additional.wells.push_back(other);
    const auto otherSource=temp.filePath("other.txt");const QByteArray otherBytes="other-relation";
    {QFile fixture(otherSource);QVERIFY(fixture.open(QIODevice::WriteOnly));fixture.write(otherBytes);fixture.close();}
    long long otherSourceId=0;
    QVERIFY2(ds.importPreparedFile(utf8(otherSource),utf8(otherSource),utf8(otherSource),
        QCryptographicHash::hash(otherBytes,QCryptographicHash::Sha256).toHex().toStdString(),additional,otherSourceId,error),error.c_str());
    // 把口径确认为"秒"：同一张表现在按 1000 倍换算（1000 ms 对应 1 m），物化道必须跟着变。
    std::vector<DataEntry> tables;QVERIFY(ds.listData("time_depth",wellId,tables,error)&&tables.size()==2);
    QVariantMap summary;QString detail;
    DataCatalog catalog;QVERIFY2(catalog.open(project,&detail),qPrintable(detail));
    const QVariantMap selection{{"sources",QVariantList{tables.front().id}},{"unit","s"},{"type","TWT"},{"reference","zero"},{"negate",false},{"volume",0}};
    QVERIFY2(paleo::saveTimeDepthAlignment(&catalog,selection,&detail),qPrintable(detail));
    std::vector<CorrelationTimeDepthPreference> preferences;QVERIFY(ds.readCorrelationTimeDepthPreferences(preferences,error));
    QCOMPARE(preferences.size(),size_t(1));QCOMPARE(preferences.front().wellId,wellId);QCOMPARE(preferences.front().timeDepthId,tables.front().id);
    QVERIFY2(paleo::refreshSeismicStratigraphyTracks(project,&detail,{},&summary),qPrintable(detail));
    QCOMPARE(summary.value("matchedWells").toInt(),1);QCOMPARE(summary.value("refreshedTracks").toInt(),1);
    QVERIFY(summary.value("revision").toString()!=QString::fromStdString(built.revision.value));
    const auto after=tracks();QCOMPARE(after.size(),before.size());
    for(size_t i=0;i<after.size();++i){QCOMPARE(after[i].id,before[i].id);QCOMPARE(after[i].name,before[i].name);}
    QCOMPARE(markers().size(),size_t(1));QCOMPARE(markers().front().id,markersBefore.front().id);
    QVERIFY(std::abs(markerDepth("TA")-1.0)<1e-6&&std::abs(markerDepth("TB")-1.1)<1e-6);
    std::vector<StratigraphicSchemeRevisionSummary> revisions;QVERIFY(ds.listStratigraphicSchemeRevisions("default",revisions,error));
    QCOMPARE(revisions.size(),size_t(2));
    // 没有工区模型的工程如实失败，不静默成功。
    QVERIFY(!paleo::refreshSeismicStratigraphyTracks(temp.filePath("missing"),&detail,{},&summary));QVERIFY(!detail.isEmpty());
  }
  // 整来源确认不能只保存列表第一口井的优选；优选存储失败时，口径写入也必须回滚。
  void sourceConfirmationStoresAllWellPreferencesAtomically(){
    QTemporaryDir temp;const auto project=temp.path()+"/project";DataService ds;std::string error;
    QVERIFY(ds.createProject(utf8(paleo::area_model::directory(project)),"Source preferences",error));
    const auto path=temp.filePath("multi.checkshots");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("# Petrel checkshots format\n# Unit in depth: m\nVERSION 1\nBEGIN HEADER\nX\nY\nZ\nTWT picked\nMD\nWell\nEND HEADER\n"
      "1 2 -100 -50 110 A\n1 2 -200 -100 210 A\n1 2 -110 -60 120 B\n1 2 -210 -110 220 B\n");file.close();
    ImportReport report;QVERIFY2(ds.importFile(utf8(path),{},report,error),error.c_str());
    std::vector<DataEntry> entries;QVERIFY(ds.listData("time_depth",0,entries,error)&&entries.size()==2);
    DataCatalog catalog;QString detail;QVERIFY2(catalog.open(project,&detail),qPrintable(detail));
    const QVariantMap selection{{"sources",QVariantList{entries.front().id}},{"unit","ms"},{"type","TWT"},{"reference","zero"},{"negate",true},{"volume",0}};
    QVERIFY2(paleo::saveTimeDepthAlignment(&catalog,selection,&detail),qPrintable(detail));
    std::vector<CorrelationTimeDepthPreference> preferences;QVERIFY(ds.readCorrelationTimeDepthPreferences(preferences,error));
    QCOMPARE(preferences.size(),size_t(2));
    for(const auto& entry:entries){const auto it=std::find_if(preferences.cbegin(),preferences.cend(),[&](const auto& p){return p.wellId==entry.wellId;});
      QVERIFY(it!=preferences.cend());QCOMPARE(it->timeDepthId,entry.id);}
    const auto connection="source-prefs-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
      auto db=QSqlDatabase::addDatabase("QSQLITE",connection);db.setDatabaseName(paleo::area_model::directory(project)+"/data.sqlite");QVERIFY(db.open());
      QSqlQuery q(db);QVERIFY(q.exec("SELECT value FROM ds_meta WHERE key='correlation_time_depth_preferences_v1'"));QVERIFY(q.next());const auto stored=q.value(0);q.finish();
      QVERIFY(q.exec("UPDATE ds_meta SET value='{}' WHERE key='correlation_time_depth_preferences_v1'"));
      QVERIFY(!ds.confirmTimeDepthAlignment({entries.front().id},"s","TWT","zero2",true,0,error));
      TimeDepthTable table;QVERIFY(ds.readTimeDepth(entries.front().id,table,error));
      QCOMPARE(table.timeUnit,std::string("ms"));QCOMPARE(table.timeReference,std::string("zero"));
      QSqlQuery restore(db);restore.prepare("UPDATE ds_meta SET value=? WHERE key='correlation_time_depth_preferences_v1'");restore.addBindValue(stored);QVERIFY(restore.exec());restore.finish();
    }
    QSqlDatabase::removeDatabase(connection);
  }
};
PALEO_QTEST_MAIN( TestTimeDepthAlignment )
#include "tst_timedepthalignment.moc"
