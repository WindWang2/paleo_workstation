#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QPushButton>
#include <QMessageBox>
#include <QTimer>
#include <QDialog>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
#include <QToolButton>
#include <QTableWidget>
#include <QScopeGuard>
#include <QGraphicsView>
#include "../src/ui/pages/stratigraphysectionview.h"
#include "../src/ui/wellcomposite/wellcompositepanel.h"
#include "../src/ui/wellsection/wellsectionstyle.h"
#include <QMouseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonDocument>
#include <QImage>
#include <algorithm>
#include <cmath>
#include <paleo_data/service.h>
#include <paleo_stratigraphy/workflow.h>
#include "../src/io/areamodel.h"
#include "../src/linkage/viewlinkagehub.h"
#include "../src/ui/workspace/stratigraphycorrview.h"
#include "../src/workflow/stratigraphyworkflow.h"
#include "../src/workflow/stratigraphysectionlinks.h"
#include "../src/ui/pages/stratigraphypage.h"
#include "../src/services/previewdoc.h"
#include "../src/ui/paleotheme.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/stratigraphyexport.h"
#include "../src/services/stratigraphyediting.h"
using namespace paleo::data;
namespace {
struct Fixture {
 QTemporaryDir directory;
 long long first=0,second=0;
 QString interpretation,revision;
 bool create(QString& error) {
  DataService service;std::string e;const auto path=paleo::area_model::directory(directory.path()).toStdString();
  if(!service.createProject(path,"SYNTHETIC ONLY",e)){error=QString::fromStdString(e);return false;}
  for(int w=0;w<2;++w) {
   QFile file(directory.filePath(QString("SYNTH-%1.las").arg(w+1)));if(!file.open(QIODevice::WriteOnly))return false;
   QByteArray las="~Version\nVERS. 2.0\nWRAP. NO\n~Well\nWELL. SYNTH-"+QByteArray::number(w+1)+"\nNULL. -999.25\n~Curve\nMD.m\nGR.API\nSP.mV\n~Ascii\n";
   for(int i=100;i<=240;++i)las+=QByteArray::number(i)+" "+QByteArray::number(50+20*std::sin(i*.3))+" "+QByteArray::number(-20+10*std::cos(i*.2))+'\n';file.write(las);file.close();
   ImportReport report;if(!service.importFile(file.fileName().toStdString(),{},report,e)){error=QString::fromStdString(e);return false;}
  }
  std::vector<WellSummary> wells;if(!service.listWells(wells,e)||wells.size()!=2)return false;
  first=wells[0].id;second=wells[1].id;CorrelationInputRequest request;
  for(const auto& w:wells){std::vector<DataEntry> curves;if(!service.listData("curves",w.id,curves,e)||curves.empty())return false;CorrelationWellSelection s;s.wellId=w.id;s.curveId=curves[0].id;request.wells.push_back(s);}
  InterpretationDocument doc;doc.id="manual-test";doc.name="Synthetic annotation";
  if(!service.captureCorrelationInputs(request,doc.snapshot,e)){error=QString::fromStdString(e);return false;}doc.projectId=doc.snapshot.projectId;
  for(size_t n=0;n<doc.snapshot.wells.size();++n) {
   WellInterpretation w;w.wellId=doc.snapshot.wells[n].wellId;w.name=doc.snapshot.wells[n].well.wellName;w.input=doc.snapshot.wells[n];
   const double offset=n*10;const char* names[]={"T70","T72","T73","T80","internal"};const double depths[]={110,140,170,190,125};
   for(int i=0;i<5;++i){InterpretationBoundary b;b.id=names[i];b.name=names[i];b.role=i==4?"cycle":names[i];b.md=b.originalMd=depths[i]+offset;b.locked=true;w.boundaries.push_back(b);}
   InterpretationCycle parent;parent.id="parent";parent.name="E12 L3";parent.segmentId="E12";parent.topBoundaryId="T70";parent.bottomBoundaryId="T72";parent.level=3;parent.direction=1;parent.source="manual";w.cycles.push_back(parent);
   auto child=parent;child.id="upper";child.name="Upper";child.level=4;child.parentId="parent";child.bottomBoundaryId="internal";w.cycles.push_back(child);
   child.id="lower";child.name="Lower";child.topBoundaryId="internal";child.bottomBoundaryId="T72";w.cycles.push_back(child);
   InterpretationSeries curve;curve.id="pace";curve.kind="PACE";curve.name="PACE24";curve.segmentId="E12";curve.axis={110+offset,125+offset,140+offset};curve.values={0,1,0};w.series.push_back(curve);
   curve.id="cdmt";curve.kind="FISCHER_CDMT";curve.name="CDMT";curve.axisKind="CYCLE_INDEX";curve.axisUnit="1";curve.axis={0,1,2};w.series.push_back(curve);doc.wells.push_back(w);
  }
  InterpretationCommitResult result;if(!service.commitInterpretation(doc,{"","initial"},result,e)){error=QString::fromStdString(e);return false;}
  interpretation=QString::fromStdString(result.interpretationId);revision=QString::fromStdString(result.revision);return true;
 }
};
const WellInterpretation& well(const StratigraphyWorkflow& wf,long long id){for(const auto& w:wf.document().wells)if(w.wellId==id)return w;throw std::runtime_error("missing well");}
const InterpretationBoundary& boundary(const StratigraphyWorkflow& wf,long long id,const std::string& key){for(const auto& b:well(wf,id).boundaries)if(b.id==key)return b;throw std::runtime_error("missing boundary");}
void mouse(QWidget* viewport,QEvent::Type type,const QPoint& point,Qt::MouseButton button,Qt::MouseButtons buttons) {
 QMouseEvent event(type,QPointF(point),QPointF(viewport->mapToGlobal(point)),button,buttons,Qt::NoModifier);QApplication::sendEvent(viewport,&event);QCoreApplication::processEvents();
}
}
class StratigraphyEditingTest:public QObject {
 Q_OBJECT
private slots:
 void hiddenPageLoadsCurrentWellsAndHistoryOnDemand() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
  StratigraphyWorkflow workflow(nullptr);
  StratigraphyPage page(&workflow);
  auto *wells=page.findChild<QListWidget*>("stratigraphyWells");
  auto *saved=page.findChild<QComboBox*>("savedInterpretation");
  auto *revisions=page.findChild<QComboBox*>("interpretationRevision");
  auto *toggle=page.findChild<QPushButton*>("stratigraphyAdvancedToggle");
  QVERIFY(wells && saved && revisions && toggle);
  workflow.setProject(fixture.directory.path(),false);
  QCOMPARE(workflow.wells().size(),2);
  QCOMPARE(wells->count(),0);
  page.show();
  QVERIFY(QTest::qWaitForWindowExposed(&page));
  QCOMPARE(wells->count(),2);
  QCOMPARE(saved->count(),0);
  toggle->click();
  QCOMPARE(saved->currentData().toString(),fixture.interpretation);
  QCOMPARE(revisions->currentData().toString(),fixture.revision);
  wells->item(0)->setCheckState(Qt::Unchecked);
  page.hide();
  workflow.setProject({},false);
  QCOMPARE(wells->count(),0);
  workflow.setProject(fixture.directory.path(),false);
  page.show();
  QCOMPARE(wells->count(),2);
  QCOMPARE(wells->item(0)->checkState(),Qt::Checked);
  page.hide();
  workflow.setProject({},false);
  page.show();
  QCOMPARE(wells->count(),0);
  QCOMPARE(saved->count(),0);
  QCOMPARE(revisions->count(),0);
 }
 void selectedWellsStartEmptyAndLoadOneChart() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
  // 无时深表的井也必须可选、可加载及人工划分，不能被井震计算前置条件隐藏。
  paleo::data::DataService data;std::string detail;std::vector<paleo::data::DataEntry> relations;
  QVERIFY(data.openProjectReadOnly(paleo::area_model::directory(fixture.directory.path()).toStdString(),detail));
  QVERIFY(data.listData("time_depth",0,relations,detail));QVERIFY(relations.empty());data.closeProject();
  PaleoTaskService tasks;StratigraphyWorkflow wf(&tasks);wf.setProject(fixture.directory.path(),false);
  StratigraphyPage page(&wf);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
  auto* list=page.findChild<QListWidget*>("stratigraphyWells");QVERIFY(list);QCOMPARE(list->count(),2);
  for(int i=0;i<list->count();++i)QCOMPARE(list->item(i)->checkState(),Qt::Checked);
  list->item(1)->setCheckState(Qt::Unchecked);wf.refreshWells();
  QCOMPARE(list->item(0)->checkState(),Qt::Checked);QCOMPARE(list->item(1)->checkState(),Qt::Unchecked);
  page.findChild<QPushButton*>("loadCorrelationWells")->click();
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),15000);
  QCOMPARE(wf.document().wells.size(),size_t(1));
  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");QVERIFY(section);QCOMPARE(section->wellCount(),1);
  auto* status=page.findChild<QLabel*>("stratigraphyStatus");QVERIFY(status);
  QVERIFY(status->text().contains("MD"));QVERIFY(!status->text().contains(QStringLiteral("未选择时深")));QVERIFY(!status->text().contains('\n'));
  QVERIFY(!wf.document().wells.front().input.warnings.empty()); // Raw alignment diagnostics remain available in history.
  list->setCurrentRow(0);
  auto* role=page.findChild<QComboBox*>("newBoundaryRole");auto* depth=page.findChild<QDoubleSpinBox*>("boundaryMd");auto* add=page.findChild<QPushButton*>("addBoundary");QVERIFY(role&&depth&&add);
  role->setCurrentIndex(role->findData("T70"));depth->setValue(110);add->click();
  role->setCurrentIndex(role->findData("T72"));depth->setValue(190);add->click();
  QCOMPARE(wf.document().wells.front().boundaries.size(),size_t(2));
  role->setCurrentIndex(role->findData("T73"));depth->setValue(100);add->click();
  QCOMPARE(wf.document().wells.front().boundaries.size(),size_t(2));
  role->setCurrentIndex(0);depth->setValue(150);add->click();
  QCOMPARE(wf.document().wells.front().boundaries.size(),size_t(3));QVERIFY(!wf.document().wells.front().cycles.empty());
  wf.undo();QCOMPARE(wf.document().wells.front().boundaries.size(),size_t(2));wf.redo();
 }
 void comparisonChromeReservesSpaceForTracks() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
  StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  StratigraphyPage page(&wf);page.resize(1800,1100);page.show();QTest::qWait(60);
  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");QVERIFY(section);QCOMPARE(section->wellCount(),2);
  // #973：不再有进程级 facies factory；对比预览未显式注入时必须明确未接入，
  // 因此不会隐式拉模型或订阅预测可用性。
  WellComposite::WellCompositePanel comparison(nullptr, WellComposite::WellCompositePanel::PredictionScope::Comparison);
  QVERIFY(comparison.findChild<QToolButton*>("btnPredictFacies"));
  QVERIFY(!comparison.hasFaciesWorkflow());
  QCOMPARE(section->themeId(),QStringLiteral("colored"));
  const auto tpl=section->sectionTemplate();
  QCOMPARE(tpl.topFilter,wellsection::TopFilter::All);
  QCOMPARE(tpl.tracks.size(),6);
  QCOMPARE(tpl.tracks[0].kind,wellsection::TrackKind::Zone);
  QCOMPARE(tpl.tracks[1].kind,wellsection::TrackKind::Curve);
  QVERIFY(tpl.tracks[1].sandFill);
  QCOMPARE(tpl.tracks[2].kind,wellsection::TrackKind::Depth);
  QCOMPARE(tpl.tracks[3].kind,wellsection::TrackKind::Lithology);
  QCOMPARE(tpl.tracks[4].kind,wellsection::TrackKind::Curve);
  QCOMPARE(tpl.tracks[4].curves.size(),2);
  QCOMPARE(tpl.tracks[5].kind,wellsection::TrackKind::Cycle);
  QVERIFY(section->linkCount()>=4);
  auto* bar=section->findChild<QWidget*>("stratigraphySectionToolBar");
  auto* header=section->findChild<QWidget*>("stratigraphySectionHeader");
  QVERIFY(bar&&header&&section->canvasViewport());
  QVERIFY(section->canvasViewport()->height()>=section->height()-bar->height()-header->height()-4*PaleoTheme::tokens().spacingXs);
  auto* table=page.findChild<QTableWidget*>("stratigraphyResults");QVERIFY(table);QVERIFY(!table->isVisible());
  auto* tableToggle=page.findChild<QPushButton*>("stratigraphyTableToggle");QVERIFY(tableToggle);tableToggle->click();QVERIFY(table->isVisible());tableToggle->click();QVERIFY(!table->isVisible());
  auto* range=page.findChild<QDoubleSpinBox*>("displayTop");QVERIFY(range);QVERIFY(!range->isVisible());
  page.findChild<QPushButton*>("stratigraphyAdvancedToggle")->click();QVERIFY(range->isVisible());
 }
 void realProjectLoadsOneWellChart() {
  const auto project=qEnvironmentVariable("PALEO_STRATIGRAPHY_QA_PROJECT");
  if(project.isEmpty())QSKIP("PALEO_STRATIGRAPHY_QA_PROJECT not set");
  PaleoTaskService tasks;StratigraphyWorkflow wf(&tasks);wf.setProject(project,false);
  StratigraphyPage page(&wf);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
  auto* list=page.findChild<QListWidget*>("stratigraphyWells");QVERIFY(list);QVERIFY(list->count()>0);
  for(int i=0;i<list->count();++i)QCOMPARE(list->item(i)->checkState(),Qt::Checked);
  for(int i=1;i<list->count();++i)list->item(i)->setCheckState(Qt::Unchecked);
  page.findChild<QPushButton*>("loadCorrelationWells")->click();
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),60000);
  QCOMPARE(wf.document().wells.size(),size_t(1));
  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");QVERIFY(section);QCOMPARE(section->wellCount(),1);
  const auto axis=wf.document().wells.front().input.log.axis;QVERIFY(axis.size()>4);
  const double top=axis[axis.size()/4],bottom=axis[axis.size()*3/4];QVERIFY(bottom>top);
  list->setCurrentRow(0);auto* role=page.findChild<QComboBox*>("newBoundaryRole");auto* depth=page.findChild<QDoubleSpinBox*>("boundaryMd");auto* add=page.findChild<QPushButton*>("addBoundary");QVERIFY(role&&depth&&add);
  role->setCurrentIndex(role->findData("T70"));depth->setValue(top);add->click();
  role->setCurrentIndex(role->findData("T72"));depth->setValue(bottom);add->click();
  role->setCurrentIndex(0);depth->setValue((top+bottom)/2);add->click();
  QCOMPARE(wf.document().wells.front().boundaries.size(),size_t(3));QVERIFY(!wf.document().wells.front().cycles.empty());
 }
 void splitSharedBoundaryUndoRedoAndPersistence() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  const auto id=fixture.first;const auto raw=well(wf,id).input.log.values;const auto numeric=well(wf,id).series[1].values;
  QSignalSpy failures(&wf,&StratigraphyWorkflow::statusChanged);
  wf.moveBoundary(id,"T72",140);QVERIFY(!wf.canUndo());QVERIFY(!wf.hasUnsavedChanges());
  wf.moveBoundary(id,"T72",105);QCOMPARE(boundary(wf,id,"T72").md,140.);QVERIFY(!wf.canUndo());QVERIFY(!failures.isEmpty());
  wf.addBoundary(id,120,"Manual pick");QCOMPARE(well(wf,id).cycles.size(),size_t(4));QCOMPARE(well(wf,id).series[0].status,std::string("current"));QCOMPARE(well(wf,id).series[1].status,std::string("stale"));
  const auto added=well(wf,id).boundaries.back().id;QVERIFY(boundary(wf,id,added).locked);QCOMPARE(boundary(wf,id,added).originalMd,120.);
  for(const auto& c:well(wf,id).cycles)if(c.level==4)QCOMPARE(c.parentId,std::string("parent"));
  wf.undo();QCOMPARE(well(wf,id).cycles.size(),size_t(3));QCOMPARE(well(wf,id).series[1].status,std::string("current"));wf.redo();QCOMPARE(boundary(wf,id,added).md,120.);
  wf.moveBoundary(id,QString::fromStdString(added),122);QCOMPARE(boundary(wf,id,added).md,122.);QCOMPARE(boundary(wf,id,added).originalMd,120.);
  wf.undo();QCOMPARE(boundary(wf,id,added).md,120.);wf.redo();
  wf.removeBoundary(id,QString::fromStdString(added));QCOMPARE(well(wf,id).cycles.size(),size_t(3));
  wf.removeBoundary(id,"internal");QCOMPARE(well(wf,id).cycles.size(),size_t(2));
  wf.removeBoundary(id,"T70");QCOMPARE(well(wf,id).boundaries.size(),size_t(4));
  wf.undo();QCOMPARE(boundary(wf,id,"internal").md,125.);
  wf.editCycle(id,"upper","Renamed",3,-1);QCOMPARE(well(wf,id).cycles[1].level,4);
  wf.editCycle(id,"upper","Renamed",4,-1);QCOMPARE(well(wf,id).cycles[1].direction,-1);
  wf.editHierarchy(id,"E12",{{"upper",1,-1},{"lower",1,-1}});QCOMPARE(well(wf,id).cycles.back().direction,-1);
  const auto count=wf.document().edits.size();wf.editHierarchy(id,"E12",{{"upper",1,1},{"lower",1,-1}});QCOMPARE(wf.document().edits.size(),count);
  wf.editBoundary(id,"T72",142,"ignored regional name",true);QCOMPARE(boundary(wf,id,"T72").name,std::string("T72"));QCOMPARE(boundary(wf,id,"T72").originalMd,140.);
  QCOMPARE(well(wf,id).input.log.values,raw);QCOMPARE(well(wf,id).series[1].values,numeric);
  wf.save();QVERIFY(!wf.hasUnsavedChanges());const auto saved=wf.document().revision;QVERIFY(saved!=fixture.revision.toStdString());
  QVERIFY(wf.loadVersion(fixture.interpretation,fixture.revision));QCOMPARE(boundary(wf,id,"T72").md,140.);
  QVERIFY(wf.loadVersion(fixture.interpretation,QString::fromStdString(saved)));QCOMPARE(boundary(wf,id,"T72").md,142.);QVERIFY(!wf.canUndo());
  wf.setProject(fixture.directory.path(),true);wf.addBoundary(id,118,"read only");QCOMPARE(wf.document().revision,saved);
 }
 // #868/#869：未保存时「加载井道图」走 PaleoNotify::ask，离屏默认拒绝（旧 QMessageBox 会阻塞）；
 // 页内 Ctrl+Z（stratigraphy.undo）撤销编辑。
 void unsavedReplaceDefaultsToCancelAndUndoShortcut() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  StratigraphyPage page(&wf);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
  const auto id=fixture.first;wf.addBoundary(id,120,"Manual pick");QVERIFY(wf.hasUnsavedChanges());const auto cycles=well(wf,id).cycles.size();
  auto* load=page.findChild<QPushButton*>("loadCorrelationWells");QVERIFY(load);
  const bool nativeDialogsDisabled=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  const auto restoreDialogs=qScopeGuard([nativeDialogsDisabled]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDialogsDisabled);});
  bool cancelIsDefault=false;
  QTimer::singleShot(0,&page,[&cancelIsDefault]{
    if(auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
      cancelIsDefault=box->defaultButton()==box->button(QMessageBox::Cancel);
      box->reject();
    }
  });
  load->click();QVERIFY(cancelIsDefault);
  QVERIFY(wf.hasUnsavedChanges());QCOMPARE(well(wf,id).cycles.size(),cycles);
  QVERIFY(wf.canUndo());auto* undoButton=page.findChild<QPushButton*>("undoInterpretation");QVERIFY(undoButton);QTRY_VERIFY(undoButton->isEnabled());
  page.activateWindow();QVERIFY(QTest::qWaitForWindowActive(&page));page.setFocus();
  QTest::keySequence(&page,QKeySequence(QKeySequence::Undo));QCoreApplication::processEvents();
  QCOMPARE(well(wf,id).cycles.size(),cycles-1);
 }
 void annotationOnWellTracksAndFlattenedDrag() {
  PaleoTheme::applyLightTheme();
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  StratigraphyPage page(&wf);page.resize(1800,1100);page.show();QTest::qWait(100);
  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");QVERIFY(section);QCOMPARE(section->wellCount(),2);
  auto* view=section->canvasViewport();QVERIFY(view);
  const auto id=section->wellIdAt(0);QCOMPARE(id,fixture.first);
  WellComposite::ComprehensiveWellData preview;QVERIFY(PreviewDocService::wellCompositeForWell(paleo::area_model::directory(fixture.directory.path()),id,&preview,&error));
  QCOMPARE(preview.continuousCurves.size(),2);
  const auto* w0=section->wellAt(0);QVERIFY(w0);QVERIFY(w0->curves.size()>=3);
  const auto* grCurve=w0->curve("GR");QVERIFY(grCurve);
  QCOMPARE(grCurve->values,preview.continuousCurves[0].values);
  for(const auto& track:wf.tracks())QVERIFY2(!track.mnemonic.contains("CDMT"),"Cycle-index CDMT must not be rendered as a depth track");
  const auto point=[section,first=fixture.first](double md){return section->pointForWellMd(first,md);};
  auto* md=page.findChild<QDoubleSpinBox*>("boundaryMd");auto* name=page.findChild<QLineEdit*>("boundaryName");QVERIFY(md&&name);
  QTest::mouseClick(view,Qt::LeftButton,Qt::NoModifier,point(120));QCoreApplication::processEvents();
  QVERIFY2(std::abs(md->value()-120)<.5,qPrintable(QString("picked=%1, viewport=%2x%3, y=%4").arg(md->value()).arg(view->width()).arg(view->height()).arg(point(120).y())));md->setValue(120);name->setText("Native graph pick");page.findChild<QPushButton*>("addBoundary")->click();
  const auto added=well(wf,fixture.first).boundaries.back().id;QCOMPARE(boundary(wf,fixture.first,added).md,120.);
  auto* flatten=page.findChild<QComboBox*>("flattenDatum");QVERIFY(flatten);flatten->setCurrentIndex(flatten->findData("T70"));QCoreApplication::processEvents();
  QVERIFY(std::abs(section->boundarySceneY(fixture.first,QStringLiteral("T70"))-section->boundarySceneY(fixture.second,QStringLiteral("T70")))<=1.0);
  const auto start=point(120),end=point(123);
  mouse(view,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
  mouse(view,QEvent::MouseMove,(start+end)/2,Qt::NoButton,Qt::LeftButton);
  mouse(view,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
  mouse(view,QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
  QTRY_VERIFY(std::abs(boundary(wf,fixture.first,added).md-123)<.5);
  wf.undo();QCOMPARE(boundary(wf,fixture.first,added).md,120.);wf.redo();QVERIFY(std::abs(boundary(wf,fixture.first,added).md-123)<.5);
  const auto cancelStart=point(123),cancelEnd=point(128);
  mouse(view,QEvent::MouseButtonPress,cancelStart,Qt::LeftButton,Qt::LeftButton);
  mouse(view,QEvent::MouseMove,cancelEnd,Qt::NoButton,Qt::LeftButton);
  QTest::keyClick(view,Qt::Key_Escape);
  mouse(view,QEvent::MouseButtonRelease,cancelEnd,Qt::LeftButton,Qt::NoButton);
  QVERIFY(std::abs(boundary(wf,fixture.first,added).md-123)<.5);
  page.findChild<QDoubleSpinBox*>("displayTop")->setValue(0);page.findChild<QDoubleSpinBox*>("displayBottom")->setValue(30);page.findChild<QPushButton*>("applyDisplayRange")->click();
  QVERIFY(std::abs(section->displayDepthRange().first)<.01);QVERIFY(std::abs(section->displayDepthRange().second-30)<.01);
  const auto imagePath=fixture.directory.filePath("all-wells.png");QVERIFY(section->exportTo(imagePath));QImage exported(imagePath);QVERIFY(!exported.isNull());QVERIFY(exported.width()>300);QVERIFY(exported.height()>300);
  page.findChild<QPushButton*>("fitFormation")->click();QVERIFY(section->displayDepthRange().first<0);QVERIFY(section->displayDepthRange().second>80);
  const QImage rendered=section->renderImage();QVERIFY(!rendered.isNull());
  const QString captureDir=qEnvironmentVariable("PALEO_VISUAL_CAPTURE");
  if(!captureDir.isEmpty()){
   QDir().mkpath(captureDir);
   QVERIFY(rendered.save(captureDir+"/cycle-track.png"));
  }
  const int gapX=qRound(section->wellAt(0)?(16.0+section->sectionTemplate().columnWidth()+20.0):100.0);
  bool hasCorrelationBandPixel=false;
  for(int y=80;y<rendered.height()-10&&gapX<rendered.width();++y){
   const QColor c=rendered.pixelColor(gapX,y);
   if(c.red()<250||c.green()<250||c.blue()<250){hasCorrelationBandPixel=true;break;}
  }
  QVERIFY2(hasCorrelationBandPixel,"Expected colored inter-well correlation lines/bands in gap");
  const double oldPpm=section->pxPerMeter();section->zoomDepth(1.2);
  QVERIFY(section->pxPerMeter()>oldPpm);
  QVERIFY(std::abs(section->boundarySceneY(fixture.first,QStringLiteral("T70"))-section->boundarySceneY(fixture.second,QStringLiteral("T70")))<=1.0);
  page.findChild<QPushButton*>("fitFormation")->click();
  QCoreApplication::processEvents();
  QVERIFY(std::abs(section->pointForWellMd(fixture.first,110).y()-section->pointForWellMd(fixture.second,120).y())<=1);
  const auto capture=qEnvironmentVariable("PALEO_VISUAL_CAPTURE");if(!capture.isEmpty()){QDir().mkpath(capture);QVERIFY(page.grab().save(capture+"/native-stratigraphy-annotated.png"));}
  wf.setViewOptions({{"flatten","T70"},{"top",0.},{"bottom",30.}});wf.save();const auto saved=QString::fromStdString(wf.document().revision);
  flatten->setCurrentIndex(0);QVERIFY(wf.loadVersion(fixture.interpretation,saved));
  QTRY_VERIFY(std::abs(section->displayDepthRange().first)<.01&&std::abs(section->displayDepthRange().second-30)<.01);
  QVERIFY(wf.loadVersion(fixture.interpretation,fixture.revision));QCOMPARE(md->value(),0.);QVERIFY(name->text().isEmpty());
  wf.setProject(fixture.directory.path(),true);QVERIFY(!section->isEditable());
  const auto roStart=point(110),roEnd=point(115);
  mouse(view,QEvent::MouseButtonPress,roStart,Qt::LeftButton,Qt::LeftButton);
  mouse(view,QEvent::MouseMove,roEnd,Qt::NoButton,Qt::LeftButton);
  mouse(view,QEvent::MouseButtonRelease,roEnd,Qt::LeftButton,Qt::NoButton);
  QCOMPARE(boundary(wf,fixture.first,"T70").md,110.);
 }
 void candidateAdoptionProfilesGeometryAndExport() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  DataService service;std::string e;QVERIFY(service.openProject(paleo::area_model::directory(fixture.directory.path()).toStdString(),e));
  auto doc=wf.document();auto candidate=doc.wells[0].boundaries[1];candidate.id="T72-candidate";candidate.role="candidate:T72";candidate.source="intersection";candidate.locked=false;candidate.md=candidate.originalMd=145;candidate.evidenceJson="{\"synthetic\":true}";doc.wells[0].boundaries.push_back(candidate);
  InterpretationCommitResult result;QVERIFY2(service.commitInterpretation(doc,{doc.revision,"candidate"},result,e),e.c_str());wf.setProject(fixture.directory.path(),false);
  const auto id=fixture.first;wf.confirmBoundary(id,"T72-candidate");QCOMPARE(boundary(wf,id,"T72").md,145.);QVERIFY(boundary(wf,id,"T72").locked);QCOMPARE(boundary(wf,id,"T72").status,std::string("confirmed"));QCOMPARE(boundary(wf,id,"T72").originalMd,145.);QCOMPARE(boundary(wf,id,"T72").evidenceJson,candidate.evidenceJson);
  QVERIFY(std::none_of(well(wf,id).boundaries.begin(),well(wf,id).boundaries.end(),[](const auto& b){return b.id=="T72-candidate";}));
  for(const auto& s:well(wf,id).series)QCOMPARE(s.status,std::string("stale"));wf.undo();QCOMPARE(boundary(wf,id,"T72").md,140.);wf.redo();
  auto settings=wf.geometrySettings();QCOMPARE(settings["maximumLogExtrapolationM"].toDouble(),100.);QVERIFY(settings["allowTopExtrapolation"].toBool());QVERIFY(settings["allowBottomExtrapolation"].toBool());
  settings["wellOffsetMs"]=12.5;settings["coordinateSystem"]="SYNTHETIC_TEST_CRS";wf.setGeometrySettings(settings);wf.setViewOptions({{"flatten","T70"},{"segmentScope","E12"}});
  auto profile=wf.document().profile;profile.arOrders={2,4,8};profile.invertPhase=false;wf.setProfile(profile);const auto raw=well(wf,id).input.log.values;
  wf.save();const auto revision=QString::fromStdString(wf.document().revision);QVERIFY(wf.loadVersion(fixture.interpretation,revision));QCOMPARE(wf.geometrySettings()["wellOffsetMs"].toDouble(),12.5);QCOMPARE(wf.document().profile.arOrders,profile.arOrders);QCOMPARE(well(wf,id).input.log.values,raw);
  const auto view=QJsonDocument::fromJson(QByteArray::fromStdString(wf.document().viewStateJson)).object();QCOMPARE(view["flatten"].toString(),QString("T70"));QCOMPARE(view["segmentScope"].toString(),QString("E12"));
  const auto file=fixture.directory.filePath("derived.csv");auto series=well(wf,id).series.front();series.values[1]=paleo::data::Missing;series.quality={0,1,4};QVERIFY2(exportStratigraphySeries(series,file,error),qPrintable(error));QFile csv(file);QVERIFY(csv.open(QIODevice::ReadOnly));const auto lines=csv.readAll().split('\n');QCOMPARE(lines[0],QByteArray("axis,value,quality"));QCOMPARE(lines[2],QByteArray("125,,1"));QCOMPARE(lines[3],QByteArray("140,0,4"));
 }
 void loadTracksWithoutRunningSubdivision() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));PaleoTaskService tasks;StratigraphyWorkflow wf(&tasks);wf.setProject(fixture.directory.path(),false);
  wf.loadWells({fixture.first,fixture.second});QVERIFY(wf.isRunning());wf.addBoundary(fixture.first,120,"busy edit");QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),15000);
  QCOMPARE(wf.document().wells.size(),size_t(2));QVERIFY(!wf.tracks().isEmpty());QVERIFY(well(wf,fixture.first).boundaries.empty());QVERIFY(well(wf,fixture.first).cycles.empty());QVERIFY(!wf.canSubdivide({fixture.first,fixture.second}));
 }
 void webEngineButtonsAndConfidenceColumn() {
   Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
   StratigraphyPage page(&wf);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
   QVERIFY(page.findChild<QPushButton*>("webClustering"));QVERIFY(page.findChild<QPushButton*>("webSequence"));QVERIFY(page.findChild<QPushButton*>("webCrosswell"));
   auto* table=page.findChild<QTableWidget*>("stratigraphyResults");QVERIFY(table);QCOMPARE(table->columnCount(),8);
   QCOMPARE(table->horizontalHeaderItem(7)->text(),QString("置信度"));
  }
  void webClusteringPreviewPreservesMethodAndManualRevision() {
   Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
   auto groups=wf.previewWebClustering({fixture.first,fixture.second},paleo::stratigraphy_web::ClusterMethod::Hybrid,2,55);
   QCOMPARE(groups.members.size(),size_t(2));QVERIFY(groups.method.starts_with("web_hybrid"));
   groups.members.front().group=1;groups.members.front().manual=true;wf.saveClustering(groups);
   QVERIFY(!wf.document().activeClusteringId.empty());bool found=false;
   for(const auto& value:wf.document().clusterings)if(value.id==wf.document().activeClusteringId){found=true;QVERIFY(value.method.starts_with("web_hybrid"));QVERIFY(value.members.front().manual);}
   QVERIFY(found);
  }
  void webBoundarySnapAndDragRange() {
   Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
   DataService service;std::string detail;QVERIFY(service.openProject(paleo::area_model::directory(fixture.directory.path()).toStdString(),detail));
   auto doc=wf.document();for(auto& well:doc.wells)if(well.wellId==fixture.first)for(auto& boundary:well.boundaries)if(boundary.id=="internal")
    boundary.evidenceJson=QJsonDocument(QJsonObject{{"confidence",0.42},{"alternatives",QJsonArray{QJsonObject{{"depth",128.0},{"probability",0.7}},QJsonObject{{"depth",126.0},{"probability",0.6}}}}}).toJson(QJsonDocument::Compact).toStdString();
   InterpretationCommitResult saved;QVERIFY2(service.commitInterpretation(doc,{doc.revision,"web-evidence"},saved,detail),detail.c_str());wf.setProject(fixture.directory.path(),false);
   const auto range=wf.boundaryDragRange(fixture.first,"internal");QCOMPARE(range.first,112.0);QCOMPARE(range.second,138.0);
   wf.moveBoundaryWithSnap(fixture.first,"internal",127.0,false);QCOMPARE(boundary(wf,fixture.first,"internal").md,128.0);
   QCOMPARE(boundary(wf,fixture.first,"internal").source,std::string("manual"));QVERIFY(boundary(wf,fixture.first,"internal").locked);
   wf.undo();wf.moveBoundaryWithSnap(fixture.first,"internal",127.0,true);QCOMPARE(boundary(wf,fixture.first,"internal").md,127.0);
   QCOMPARE(boundary(wf,fixture.first,"internal").originalMd,125.0);QVERIFY(wf.canUndo());
  }
  void manualLinkAuthoringUndoRedo() {
   // crosswell-links/v1 交互写回：人工连接创建/弯折/删除全部走 undo 快照，
   // 快照必须含 document.links——否则撤销链静默损坏连接模型。
   Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
   StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
   QVERIFY(wf.document().links.empty());
   wf.addManualLink(fixture.first,"internal",125.0,fixture.second,"",136.5);
   QCOMPARE(wf.document().links.size(),size_t(1));
   const auto id=QString::fromStdString(wf.document().links.front().id);
   QCOMPARE(wf.document().links.front().source,std::string("manual"));
   QCOMPARE(wf.document().links.front().status,std::string("confirmed"));
   QCOMPARE(wf.document().links.front().left.objectId,std::string("internal"));
   QCOMPARE(wf.document().links.front().right.type,std::string("depth"));
   wf.setLinkControlOffset(id,0.4);
   QCOMPARE(wf.document().links.front().controlOffset,0.4);
   wf.undo();QCOMPARE(wf.document().links.front().controlOffset,0.0);
   wf.redo();QCOMPARE(wf.document().links.front().controlOffset,0.4);
   wf.undo();wf.undo();QVERIFY(wf.document().links.empty());
   wf.redo();QCOMPARE(wf.document().links.size(),size_t(1));
   wf.removeLink(id);QVERIFY(wf.document().links.empty());
   wf.undo();QCOMPARE(wf.document().links.size(),size_t(1));
  }
  void reorderWellsJoinsUndoRedoAndRestoresOrder() {
   // 井序重排必须走同一 undo/redo 快照栈，且快照恢复要还原井序（否则脏态/顺序错位）。
   Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
   StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
   QCOMPARE(wf.document().wells.size(),size_t(2));
   QCOMPARE(wf.document().wells[0].wellId,fixture.first);
   QCOMPARE(wf.document().wells[1].wellId,fixture.second);
   QVERIFY(!wf.hasUnsavedChanges());
   wf.reorderWells({fixture.second,fixture.first});
   QCOMPARE(wf.document().wells[0].wellId,fixture.second);
   QCOMPARE(wf.document().wells[1].wellId,fixture.first);
   QVERIFY(wf.hasUnsavedChanges());
   QVERIFY(wf.canUndo());
   wf.undo();
   QCOMPARE(wf.document().wells[0].wellId,fixture.first);
   QCOMPARE(wf.document().wells[1].wellId,fixture.second);
   QVERIFY(!wf.hasUnsavedChanges());
   wf.redo();
   QCOMPARE(wf.document().wells[0].wellId,fixture.second);
   QCOMPARE(wf.document().wells[1].wellId,fixture.first);
   QVERIFY(wf.hasUnsavedChanges());
   wf.undo();
   // 先编辑再重排：撤销一次回到重排前井序（仍脏），再撤销回到已保存修订（干净）。
   wf.editCycle(fixture.first,"lower","Lower",4,-1);
   wf.reorderWells({fixture.second,fixture.first});
   QCOMPARE(wf.document().wells[0].wellId,fixture.second);
   wf.undo();
   QCOMPARE(wf.document().wells[0].wellId,fixture.first);
   QCOMPARE(wf.document().wells[1].wellId,fixture.second);
   QVERIFY(wf.hasUnsavedChanges());
   wf.undo();
   QCOMPARE(wf.document().wells[0].wellId,fixture.first);
   QCOMPARE(wf.document().wells[1].wellId,fixture.second);
   QVERIFY(!wf.hasUnsavedChanges());
  }
  void mergeCycleWithLowerFirstKeepsLinkReview() {
   // #1383：cycles 向量中下盘排在上盘前时 erase(下盘) 使上盘迭代器失效——
   // 合并后触及合并旋回的确认链接必须转 review，不能因悬空 id 静默留在 confirmed。
   InterpretationDocument doc;
   WellInterpretation w;w.wellId=7;
   auto mkB=[&](const char* key,double md){InterpretationBoundary b;b.id=key;b.name=key;b.role="cycle";b.md=b.originalMd=md;b.locked=true;w.boundaries.push_back(b);};
   mkB("T70",110);mkB("internal",125);mkB("T72",140);
   InterpretationCycle parent;parent.id="parent";parent.segmentId="E12";parent.topBoundaryId="T70";parent.bottomBoundaryId="T72";parent.level=3;parent.direction=1;
   InterpretationCycle upper;upper.id="upper";upper.segmentId="E12";upper.parentId="parent";upper.topBoundaryId="T70";upper.bottomBoundaryId="internal";upper.level=4;upper.direction=1;
   InterpretationCycle lower;lower.id="lower";lower.segmentId="E12";lower.parentId="parent";lower.topBoundaryId="internal";lower.bottomBoundaryId="T72";lower.level=4;lower.direction=1;
   w.cycles.push_back(parent);w.cycles.push_back(lower);w.cycles.push_back(upper);  // 下盘在前：触发悬空的排布
   doc.wells.push_back(w);
   InterpretationLink link;link.id="L1";link.status="confirmed";link.source="manual";
   link.left.wellId=7;link.left.type="cycles";link.left.objectId="upper";
   link.right.wellId=8;link.right.type="depth";link.right.depth=136.5;
   doc.links.push_back(link);
   paleo::stratigraphy_edit::remove(doc,7,"internal");
   QCOMPARE(doc.wells.front().cycles.size(),size_t(2));
   const auto merged=std::find_if(doc.wells.front().cycles.begin(),doc.wells.front().cycles.end(),[](const auto& c){return c.level==4;});
   QVERIFY(merged!=doc.wells.front().cycles.end());
   QCOMPARE(merged->bottomBoundaryId,std::string("T72"));
   QCOMPARE(doc.links.front().status,std::string("review"));
   QCOMPARE(doc.links.front().reviewReason,std::string("cycle merged with neighbor"));
  }
  void sectionPersistentLinksAndInteractiveLinkEdit() {
   Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
   StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
   StratigraphyPage page(&wf);page.resize(1800,1100);page.show();QTest::qWait(80);
   auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");
   QVERIFY(section);QCOMPARE(section->wellCount(),2);
   auto* view=section->canvasViewport();QVERIFY(view);
   page.cmdSetLinkEditMode(true);
   QVERIFY(page.linkEditModeActive());QVERIFY(section->linkEditMode());
   const QPoint leftPt=section->pointForWellMd(fixture.first,125.0);
   const QPoint rightPt=section->pointForWellMd(fixture.second,136.5);
   mouse(view,QEvent::MouseButtonPress,leftPt,Qt::LeftButton,Qt::LeftButton);
   mouse(view,QEvent::MouseMove,(leftPt+rightPt)/2,Qt::NoButton,Qt::LeftButton);
   mouse(view,QEvent::MouseButtonRelease,rightPt,Qt::LeftButton,Qt::NoButton);
   QCoreApplication::processEvents();
   QCOMPARE(wf.document().links.size(),size_t(1));
   QCOMPARE(wf.document().links.front().source,std::string("manual"));
   QCOMPARE(wf.document().links.front().left.objectId,std::string("internal"));
   const auto* set=section->correlationLinkSet(fixture.first,fixture.second);
   QVERIFY(set);QCOMPARE(set->links.size(),1);
   QCOMPARE(section->linkCount(),1);
   const auto& lnk=set->links.front();
   const QPoint pL=section->pointForWellMd(fixture.first,lnk.leftMd);
   const QPoint pR=section->pointForWellMd(fixture.second,lnk.rightMd);
   const QPoint mid((pL.x()+pR.x())/2,(pL.y()+pR.y())/2);
   const QPoint bent=mid+QPoint(80,0);
   mouse(view,QEvent::MouseButtonPress,mid,Qt::LeftButton,Qt::LeftButton);
   mouse(view,QEvent::MouseMove,bent,Qt::NoButton,Qt::LeftButton);
   mouse(view,QEvent::MouseButtonRelease,bent,Qt::LeftButton,Qt::NoButton);
   QCoreApplication::processEvents();
   QVERIFY(wf.document().links.front().controlOffset>0.1);
   wf.undo();
   QCOMPARE(wf.document().links.front().controlOffset,0.0);
   QVERIFY(std::abs(section->correlationLinkSet(fixture.first,fixture.second)->links.front().controlOffset)<1e-6);
   page.cmdSetLinkEditMode(false);
   QVERIFY(!section->linkEditMode());
  }
  void perWellSegmentTemplatesPreserveReferenceAndRecommendGroup() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  QSignalSpy status(&wf,&StratigraphyWorkflow::statusChanged);wf.makeTemplate(fixture.first,"Synthetic manual E12",0);
  const auto templates=wf.templates();QVERIFY2(!templates.isEmpty(),status.isEmpty()?"no template":qPrintable(status.last()[0].toString()));
  const auto key=templates.last().id;auto rows=wf.prepareAssignments("E12",key);QCOMPARE(rows.size(),2);
  for(const auto& row:rows)if(row.well==fixture.first){QVERIFY(row.key.isEmpty());QVERIFY(row.choices.isEmpty());}else{QCOMPARE(row.well,fixture.second);QCOMPARE(row.key,key);QCOMPARE(row.choices.size(),1);}
  auto groups=wf.previewClustering(1);QCOMPARE(groups.members.size(),size_t(2));wf.saveClustering(groups);rows=wf.prepareAssignments("E12",key);
  for(const auto& row:rows)if(row.well==fixture.second){QCOMPARE(row.key,key);QVERIFY(row.choices[0].sameGroup);}
  const auto other=wf.prepareAssignments("E3",key);QCOMPARE(other.size(),2);for(const auto& row:other){QVERIFY(row.key.isEmpty());QVERIFY(row.choices.isEmpty());}
  QCOMPARE(boundary(wf,fixture.first,"internal").md,125.);QCOMPARE(boundary(wf,fixture.second,"internal").md,135.);
 }
 void cycleTrackRenderingAndClickSelection() {
  PaleoTheme::applyLightTheme();
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
  StratigraphyWorkflow wf(nullptr);wf.setProject(fixture.directory.path(),false);
  // Flip one L4 cycle to negative (-1) so both positive (+1 rose) and negative (-1 blue) appear.
  wf.editCycle(fixture.first,"lower","Lower",4,-1);
  StratigraphyPage page(&wf);page.resize(1800,1100);page.show();QTest::qWait(80);
  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");
  QVERIFY(section);QCOMPARE(section->wellCount(),2);
  const QImage rendered=section->renderImage();QVERIFY(!rendered.isNull());
  const QString captureDir=qEnvironmentVariable("PALEO_VISUAL_CAPTURE");
  if(!captureDir.isEmpty()){
   QDir().mkpath(captureDir);
   QVERIFY(rendered.save(captureDir+"/cycle-track.png"));
  }
  // Locate the 旋回 track x-span inside the first column (16px margin + sum of tracks 0..4).
  const auto tpl=section->sectionTemplate();
  int cycleX0=16;
  for(int i=0;i<5;++i)cycleX0+=qBound(24,tpl.tracks[i].width,200);
  const int cycleX1=cycleX0+qBound(24,tpl.tracks[5].width,200);
  const QColor rose=PaleoTheme::cyclePolarityColor(1);
  const QColor blue=PaleoTheme::cyclePolarityColor(-1);
  bool hasRose=false,hasBlue=false;
  for(int y=60;y<rendered.height()-5;++y){
   for(int x=cycleX0;x<cycleX1&&x<rendered.width();++x){
    const QColor c=rendered.pixelColor(x,y);
    if(std::abs(c.red()-rose.red())<25&&std::abs(c.green()-rose.green())<25&&std::abs(c.blue()-rose.blue())<25)hasRose=true;
    if(std::abs(c.red()-blue.red())<25&&std::abs(c.green()-blue.green())<25&&std::abs(c.blue()-blue.blue())<25)hasBlue=true;
   }
  }
  QVERIFY2(hasRose,"Expected positive rose cycle triangle pixels in cycle track");
  QVERIFY2(hasBlue,"Expected negative blue cycle triangle pixels in cycle track");
  const QPoint clickPt=section->pointForWellCycle(fixture.first,"lower");
  QVERIFY(!clickPt.isNull());
  QTest::mouseClick(section->canvasViewport(),Qt::LeftButton,Qt::NoModifier,clickPt);
  QCoreApplication::processEvents();
  auto* nameEdit=page.findChild<QLineEdit*>("boundaryName");
  auto* levelCombo=page.findChild<QComboBox*>("cycleLevel");
  auto* dirCombo=page.findChild<QComboBox*>("cycleDirection");
  QVERIFY(nameEdit&&levelCombo&&dirCombo);
  QCOMPARE(nameEdit->text(),QString("Lower"));
  QCOMPARE(levelCombo->currentData().toInt(),4);
  QCOMPARE(dirCombo->currentData().toInt(),-1);
 }
 void divideFrameworkSequencesSeedsProjectIntervalsAndCreatesCycles() {
  QTemporaryDir dir;QVERIFY(dir.isValid());
  DataService ds;std::string detail;
  const std::string modelDir=paleo::area_model::directory(dir.path()).toStdString();
  QVERIFY2(ds.createProject(modelDir,"SYNTHETIC SEQ",detail),detail.c_str());
  const QString srcPath=dir.filePath("src.txt");
  QFile f(srcPath);QVERIFY(f.open(QIODevice::WriteOnly));f.write("seed");f.close();
  paleo::data::ParsedFile parsed;parsed.path=srcPath.toStdString();parsed.kind="test";parsed.status="parsed";
  for(int w=0;w<2;++w){
   paleo::data::WellDataset wd;wd.wellInfo.wellName="SEQ-W"+std::to_string(w+1);
   wd.defaultDepthInfo.depthType="MD";wd.defaultDepthInfo.depthUnit="m";
   paleo::data::LogSet logs;logs.logSetName="logs";logs.depthInfo=wd.defaultDepthInfo;
   paleo::data::LogCurve gr;gr.curveName="GR";gr.curveUnit="API";
   for(int d=3600;d<=4400;++d){
    logs.samplingAxis.depthValues.push_back(double(d));
    gr.sampleValues.push_back(65.0+25.0*std::sin((d-3600+w*5)*0.11)+12.0*std::cos((d-3600)*0.27));
   }
   logs.logCurves.push_back(std::move(gr));wd.wellbore.logSets.push_back(std::move(logs));
   paleo::data::IntervalTrack ivs;ivs.trackName="地震层位";ivs.trackType="地震层位";ivs.depthInfo=wd.defaultDepthInfo;
   const struct{const char* n;double a,b;} segs[]={{"T70-T72",3700,3900},{"T72-T73",3900,4050},{"T73-T80",4050,4300}};
   for(const auto& s:segs){
    paleo::data::GeologicalInterval row;row.intervalName=s.n;row.topDepth=s.a;row.bottomDepth=s.b;
    ivs.intervals.push_back(std::move(row));
   }
   wd.wellbore.intervalTracks.push_back(std::move(ivs));
   parsed.wells.push_back(std::move(wd));
  }
  const auto sha=QCryptographicHash::hash("seed",QCryptographicHash::Sha256).toHex().toStdString();
  long long sourceId=0;
  QVERIFY2(ds.importPreparedFile(srcPath.toStdString(),srcPath.toStdString(),srcPath.toStdString(),sha,parsed,sourceId,detail),detail.c_str());
  std::vector<WellSummary> summaries;QVERIFY(ds.listWells(summaries,detail));QCOMPARE(summaries.size(),size_t(2));
  ds.closeProject();

  PaleoTaskService tasks;StratigraphyWorkflow wf(&tasks);wf.setProject(dir.path(),false);
  StratigraphyPage page(&wf);page.resize(1600,900);page.show();QTest::qWait(40);
  // Load ONLY well 0 first (simulating checked != loaded!).
  wf.loadWells({summaries[0].id});
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),15000);
  QCOMPARE(wf.document().wells.size(),size_t(1));

  StratigraphySequenceRequest req;
  req.wellIds={summaries[0].id,summaries[1].id};
  req.method=StratigraphySequenceMethod::Auto;
  req.seedFrameworkFromProject=true;
  const auto pre=wf.preflightSequences(req);
  QCOMPARE(pre.readyWellCount,2);
  QVERIFY(pre.rows[0].seededFramework);
  QCOMPARE(pre.rows[0].readySegments,QStringList({"E12","E3","E4"}));

  QSignalSpy statusSpy(&wf,&StratigraphyWorkflow::statusChanged);
  wf.divideFrameworkSequences(req);
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),30000);
  QCOMPARE(wf.document().wells.size(),size_t(2));
  for(const auto& w:wf.document().wells){
   int l4=0;
   for(const auto& c:w.cycles)if(c.level==4)++l4;
   QCOMPARE(l4,14); // 6 (E12) + 4 (E3) + 4 (E4)
  }
  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");
  QVERIFY(section);QCOMPARE(section->wellCount(),2);
  QVERIFY(section->renderImage().height()>200);

  // Also test WebSemimarkov matching using well 0 as reference to divide well 1.
  StratigraphySequenceRequest webReq;
  webReq.wellIds={summaries[0].id,summaries[1].id};
  webReq.method=StratigraphySequenceMethod::WebSemimarkov;
  webReq.referenceWellId=summaries[0].id;
  webReq.seedFrameworkFromProject=true;
  wf.divideFrameworkSequences(webReq);
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),30000);
  const auto& w1=well(wf,summaries[1].id);
  int w1L4=0;
  for(const auto& c:w1.cycles)if(c.level==4)++w1L4;
  QCOMPARE(w1L4,14);
  QVERIFY(wf.canUndo());
 }
 void projectManualLibraryReferenceAndOpenBottomSequence() {
  QTemporaryDir dir;QVERIFY(dir.isValid());
  DataService ds;std::string detail;
  const std::string modelDir=paleo::area_model::directory(dir.path()).toStdString();
  QVERIFY2(ds.createProject(modelDir,"SYNTHETIC LIBREF",detail),detail.c_str());
  const QString srcPath=dir.filePath("libref.txt");
  QFile f(srcPath);QVERIFY(f.open(QIODevice::WriteOnly));f.write("libref");f.close();
  paleo::data::ParsedFile parsed;parsed.path=srcPath.toStdString();parsed.kind="test";parsed.status="parsed";

  auto addGrLog=[](paleo::data::WellDataset& wd,int d0,int d1,double phase){
   paleo::data::LogSet logs;logs.logSetName="logs";logs.depthInfo=wd.defaultDepthInfo;
   paleo::data::LogCurve gr;gr.curveName="GR";gr.curveUnit="API";
   for(int d=d0;d<=d1;++d){
    logs.samplingAxis.depthValues.push_back(double(d));
    gr.sampleValues.push_back(65.0+25.0*std::sin((d-d0+phase)*0.11)+12.0*std::cos((d-d0)*0.27));
   }
   logs.logCurves.push_back(std::move(gr));wd.wellbore.logSets.push_back(std::move(logs));
  };

  auto makeIv=[](int id,const char* nm,int ord,double a,double b){
   paleo::data::GeologicalInterval gi;gi.intervalId=id;gi.intervalName=nm;gi.displayOrder=ord;gi.topDepth=a;gi.bottomDepth=b;return gi;
  };
  {
   paleo::data::WellDataset wd;wd.wellInfo.wellName="REF-1";
   wd.defaultDepthInfo.depthType="MD";wd.defaultDepthInfo.depthUnit="m";
   addGrLog(wd,3400,4500,0.0);
   paleo::data::IntervalTrack segs;segs.trackName="段";segs.trackType="地层";segs.depthInfo=wd.defaultDepthInfo;
   segs.intervals.push_back(makeIv(1,"恩一,二段",0,3651.6,3857.0));
   segs.intervals.push_back(makeIv(2,"恩三段",1,3857.0,4142.0));
   segs.intervals.push_back(makeIv(3,"恩四段",2,4142.0,4380.0));
   wd.wellbore.intervalTracks.push_back(std::move(segs));

   paleo::data::IntervalTrack l4;l4.trackName="四级";l4.trackType="旋回";l4.depthInfo.depthType="MD";l4.depthInfo.depthUnit="m";
   const struct{const char* n;double a,b;} rows14[]={
    {"正旋回",3652,3673},{"正旋回",3673,3734},{"反旋回",3734,3789},{"正旋回",3789,3802},
    {"反旋回",3802,3853},{"正旋回",3853,3858},{"反旋回",3858,3961},{"正旋回",3961,3987},
    {"反旋回",3987,4044},{"正旋回",4044,4142},{"反旋回",4142,4192},{"正旋回",4192,4242},
    {"反旋回",4242,4292},{"正旋回",4292,4380}
   };
   int oid=1;
   for(const auto& r:rows14){
    paleo::data::GeologicalInterval gi;gi.intervalId=oid++;gi.intervalName=r.n;gi.topDepth=r.a;gi.bottomDepth=r.b;
    l4.intervals.push_back(std::move(gi));
   }
   wd.wellbore.intervalTracks.push_back(std::move(l4));

   paleo::data::IntervalTrack l3;l3.trackName="三级";l3.trackType="旋回";l3.depthInfo.depthType="MD";l3.depthInfo.depthUnit="m";
   const struct{const char* n;double a,b;} rows7[]={
    {"正旋回",3652,3734},{"反旋回",3734,3853},{"正旋回",3853,3858},{"反旋回",3858,3961},
    {"正旋回",3961,4142},{"反旋回",4142,4292},{"正旋回",4292,4380}
   };
   for(const auto& r:rows7){
    paleo::data::GeologicalInterval gi;gi.intervalId=oid++;gi.intervalName=r.n;gi.topDepth=r.a;gi.bottomDepth=r.b;
    l3.intervals.push_back(std::move(gi));
   }
   wd.wellbore.intervalTracks.push_back(std::move(l3));
   parsed.wells.push_back(std::move(wd));
  }

  {
   paleo::data::WellDataset wd;wd.wellInfo.wellName="TGT-CLOSED";
   wd.defaultDepthInfo.depthType="MD";wd.defaultDepthInfo.depthUnit="m";
   addGrLog(wd,3400,4500,4.0);
   paleo::data::IntervalTrack ivs;ivs.trackName="地震层位";ivs.trackType="地震层位";ivs.depthInfo=wd.defaultDepthInfo;
   ivs.intervals.push_back(makeIv(10,"T70-T72",0,3700,3900));
   ivs.intervals.push_back(makeIv(11,"T72-T73",1,3900,4050));
   ivs.intervals.push_back(makeIv(12,"T73-T80",2,4050,4300));
   wd.wellbore.intervalTracks.push_back(std::move(ivs));
   parsed.wells.push_back(std::move(wd));
  }

  {
   paleo::data::WellDataset wd;wd.wellInfo.wellName="TGT-OPEN";
   wd.defaultDepthInfo.depthType="MD";wd.defaultDepthInfo.depthUnit="m";
   addGrLog(wd,3400,3900,8.0);
   paleo::data::IntervalTrack ivs;ivs.trackName="地震层位";ivs.trackType="地震层位";ivs.depthInfo=wd.defaultDepthInfo;
   ivs.intervals.push_back(makeIv(20,"T70-T72",0,3700,4020));
   wd.wellbore.intervalTracks.push_back(std::move(ivs));
   parsed.wells.push_back(std::move(wd));
  }

  const auto sha=QCryptographicHash::hash("libref",QCryptographicHash::Sha256).toHex().toStdString();
  long long sourceId=0;
  QVERIFY2(ds.importPreparedFile(srcPath.toStdString(),srcPath.toStdString(),srcPath.toStdString(),sha,parsed,sourceId,detail),detail.c_str());
  std::vector<WellSummary> summaries;QVERIFY(ds.listWells(summaries,detail));QCOMPARE(summaries.size(),size_t(3));
  ds.closeProject();

  PaleoTaskService tasks;StratigraphyWorkflow wf(&tasks);wf.setProject(dir.path(),false);
  const long long refId=summaries[0].id,closedId=summaries[1].id,openId=summaries[2].id;

  StratigraphySequenceRequest req;
  req.wellIds={closedId,openId};
  req.method=StratigraphySequenceMethod::Auto;
  const auto preAuto=wf.preflightSequences(req);
  QVERIFY(preAuto.hasManualReference);
  QCOMPARE(preAuto.readyWellCount,2);
  QVERIFY(preAuto.rows[1].openBottom);

  StratigraphySequenceRequest reqCan=req;
  reqCan.method=StratigraphySequenceMethod::CanonicalEvents;
  const auto preCan=wf.preflightSequences(reqCan);
  QVERIFY(!preCan.rows[1].ready);

  StratigraphySequenceRequest runAll;
  runAll.wellIds={refId,closedId,openId};
  runAll.method=StratigraphySequenceMethod::Auto;
  wf.divideFrameworkSequences(runAll);
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),30000);
  QCOMPARE(wf.document().wells.size(),size_t(3));

  const auto& wRef=well(wf,refId);
  QCOMPARE(int(std::count_if(wRef.cycles.begin(),wRef.cycles.end(),[](const auto& c){return c.level==4;})),14);
  QCOMPARE(int(std::count_if(wRef.cycles.begin(),wRef.cycles.end(),[](const auto& c){return c.level==3;})),7);
  QVERIFY(paleo::stratigraphy::validateInterpretation(wRef).empty());

  const auto& wClosed=well(wf,closedId);
  QCOMPARE(int(std::count_if(wClosed.cycles.begin(),wClosed.cycles.end(),[](const auto& c){return c.level==4;})),14);
  QCOMPARE(int(std::count_if(wClosed.cycles.begin(),wClosed.cycles.end(),[](const auto& c){return c.level==3;})),7);
  QVERIFY(paleo::stratigraphy::validateInterpretation(wClosed).empty());
  const bool hasConfidence=std::any_of(wClosed.boundaries.begin(),wClosed.boundaries.end(),[](const auto& b){
   return !b.evidenceJson.empty()&&QJsonDocument::fromJson(QByteArray::fromStdString(b.evidenceJson)).object().contains("confidence");
  });
  QVERIFY(hasConfidence);

  const auto& wOpen=well(wf,openId);
  QVERIFY(!wOpen.cycles.empty());
  QVERIFY(paleo::stratigraphy::validateInterpretation(wOpen).empty());
  QVERIFY(std::any_of(wOpen.boundaries.begin(),wOpen.boundaries.end(),[](const auto& b){
   return b.role=="observed_limit"&&b.md<=3900.01;
  }));

  QSignalSpy savedSpy(&wf,&StratigraphyWorkflow::saved);
  wf.save();
  QCOMPARE(savedSpy.count(),1);
 }
 void multiWellCrosswellPreflightCorrelateAndRender() {
  PaleoTheme::applyLightTheme();
  QTemporaryDir dir;QVERIFY(dir.isValid());
  DataService ds;std::string detail;
  const std::string modelDir=paleo::area_model::directory(dir.path()).toStdString();
  QVERIFY2(ds.createProject(modelDir,"SYNTHETIC CROSSWELL",detail),detail.c_str());
  const QString srcPath=dir.filePath("crosswell.txt");
  QFile f(srcPath);QVERIFY(f.open(QIODevice::WriteOnly));f.write("cw");f.close();
  paleo::data::ParsedFile parsed;parsed.path=srcPath.toStdString();parsed.kind="test";parsed.status="parsed";

  auto makeIv=[](int id,const char* nm,int ord,double a,double b){
   paleo::data::GeologicalInterval gi;gi.intervalId=id;gi.intervalName=nm;gi.displayOrder=ord;gi.topDepth=a;gi.bottomDepth=b;return gi;
  };
  auto buildWell=[&](const std::string& name,double wx,double shift,bool withManual){
   paleo::data::WellDataset wd;wd.wellInfo.wellName=name;wd.wellInfo.wellheadX=wx;wd.wellInfo.wellheadY=0.0;
   wd.defaultDepthInfo.depthType="MD";wd.defaultDepthInfo.depthUnit="m";
   paleo::data::LogSet logs;logs.logSetName="logs";logs.depthInfo=wd.defaultDepthInfo;
   paleo::data::LogCurve gr;gr.curveName="GR";gr.curveUnit="API";
   for(int d=3500;d<=4450;++d){
    logs.samplingAxis.depthValues.push_back(double(d));
    gr.sampleValues.push_back(65.0+25.0*std::sin((d-3500-shift)*0.09)+10.0*std::cos((d-3500-shift)*0.23));
   }
   logs.logCurves.push_back(std::move(gr));wd.wellbore.logSets.push_back(std::move(logs));
   paleo::data::IntervalTrack ivs;ivs.trackName="地震层位";ivs.trackType="地震层位";ivs.depthInfo=wd.defaultDepthInfo;
   ivs.intervals.push_back(makeIv(1,"T70-T72",0,3650+shift,3850+shift));
   ivs.intervals.push_back(makeIv(2,"T72-T73",1,3850+shift,4100+shift));
   ivs.intervals.push_back(makeIv(3,"T73-T80",2,4100+shift,4350+shift));
   wd.wellbore.intervalTracks.push_back(std::move(ivs));
   if(withManual){
    paleo::data::IntervalTrack l4;l4.trackName="四级";l4.trackType="旋回";l4.depthInfo=wd.defaultDepthInfo;
    const struct{const char* n;double a,b;} r14[]={
     {"正旋回",3650,3675},{"正旋回",3675,3725},{"反旋回",3725,3765},{"正旋回",3765,3795},{"反旋回",3795,3825},{"正旋回",3825,3850},
     {"反旋回",3850,3910},{"正旋回",3910,3975},{"反旋回",3975,4040},{"正旋回",4040,4100},
     {"反旋回",4100,4160},{"正旋回",4160,4225},{"反旋回",4225,4290},{"正旋回",4290,4350}
    };
    int oid=10;
    for(const auto& r:r14)l4.intervals.push_back(makeIv(oid++,r.n,oid,r.a+shift,r.b+shift));
    wd.wellbore.intervalTracks.push_back(std::move(l4));
    paleo::data::IntervalTrack l3;l3.trackName="三级";l3.trackType="旋回";l3.depthInfo=wd.defaultDepthInfo;
    const struct{const char* n;double a,b;} r7[]={
     {"正旋回",3650,3725},{"反旋回",3725,3795},{"正旋回",3795,3850},
     {"反旋回",3850,3975},{"正旋回",3975,4100},{"反旋回",4100,4225},{"正旋回",4225,4350}
    };
    for(const auto& r:r7)l3.intervals.push_back(makeIv(oid++,r.n,oid,r.a+shift,r.b+shift));
    wd.wellbore.intervalTracks.push_back(std::move(l3));
   }
   parsed.wells.push_back(std::move(wd));
  };
  buildWell("CW-W1",0.0,0.0,true);
  buildWell("CW-W3",2000.0,30.0,false);
  buildWell("CW-W2",500.0,15.0,true);

  const auto sha=QCryptographicHash::hash("cw",QCryptographicHash::Sha256).toHex().toStdString();
  long long sourceId=0;
  QVERIFY2(ds.importPreparedFile(srcPath.toStdString(),srcPath.toStdString(),srcPath.toStdString(),sha,parsed,sourceId,detail),detail.c_str());
  std::vector<WellSummary> summaries;QVERIFY(ds.listWells(summaries,detail));QCOMPARE(summaries.size(),size_t(3));
  qlonglong w1=0,w2=0,w3=0;
  for(const auto& s:summaries){
   if(s.name=="CW-W1")w1=s.id;
   else if(s.name=="CW-W2")w2=s.id;
   else if(s.name=="CW-W3")w3=s.id;
  }
  QVERIFY(w1>0&&w2>0&&w3>0);
  ds.closeProject();

  PaleoTaskService tasks;StratigraphyWorkflow wf(&tasks);wf.setProject(dir.path(),false);
  StratigraphyPage page(&wf);page.resize(1800,1050);page.show();QTest::qWait(50);

  wf.loadWells({w1,w3,w2});
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),15000);
  StratigraphySequenceRequest seqReq;seqReq.wellIds={w1,w3,w2};seqReq.method=StratigraphySequenceMethod::Auto;
  wf.divideFrameworkSequences(seqReq);
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),30000);
  QVERIFY(wf.hasUnsavedChanges());

  StratigraphyCrosswellRequest cwReq;
  cwReq.wellIds={w1,w3,w2};
  cwReq.ordering=StratigraphyCrosswellOrder::SpatialMst;
  cwReq.method=StratigraphyCrosswellMethod::Auto;
  cwReq.levels=StratigraphyCrosswellLevels::L3AndL4;
  cwReq.minimumScore=0.45;
  const auto pre=wf.preflightCrosswell(cwReq);
  QCOMPARE(pre.readyWellCount,3);
  QCOMPARE(pre.pairCount,2);
  QCOMPARE(pre.plannedOrder,QList<qlonglong>({w1,w2,w3}));

  wf.addManualLink(w1,{},3660.0,w2,{},3675.0);
  QVERIFY(wf.hasUnsavedChanges());

  QSignalSpy cwSpy(&wf,&StratigraphyWorkflow::crosswellCompleted);
  wf.correlateMultiWells(cwReq);
  QTRY_VERIFY_WITH_TIMEOUT(!wf.isRunning(),30000);
  QCOMPARE(cwSpy.count(),1);
  const auto report=cwSpy.first().first().toJsonObject();
  QCOMPARE(report.value("kind").toString(),QStringLiteral("crosswell"));
  QCOMPARE(report.value("ordering").toString(),QStringLiteral("spatial_mst"));
  QVERIFY(report.value("horizonLinkCount").toInt()>=4);
  QVERIFY(report.value("l3LinkCount").toInt()>0);
  QVERIFY(report.value("l4LinkCount").toInt()>0);
  QVERIFY(report.value("preservedManualCount").toInt()>=1);
  QCOMPARE(wf.documentWellIds(),QList<qlonglong>({w1,w2,w3}));

  auto* section=page.findChild<StratigraphySectionView*>("stratigraphySection");
  QVERIFY(section);
  QTRY_VERIFY(section->wellCount()==3);
  QCOMPARE(section->wellIdAt(0),w1);
  QCOMPARE(section->wellIdAt(1),w2);
  QCOMPARE(section->wellIdAt(2),w3);
  const auto* set12=section->correlationLinkSet(w1,w2);
  const auto* set23=section->correlationLinkSet(w2,w3);
  QVERIFY(set12&&set23);
  QVERIFY(set12->links.size()>5);
  QVERIFY(set23->links.size()>5);
  bool sawManual12=false,sawCycleBottom=false,sawHorizon12=false;
  QString candidateConfirmId;
  for(const auto& lk:set12->links){
   if(lk.source=="manual")sawManual12=true;
   if(lk.level=="horizon")sawHorizon12=true;
   if(lk.level=="L4"&&std::isfinite(lk.leftBottomMd)&&std::isfinite(lk.rightBottomMd)){
    sawCycleBottom=true;
    if(candidateConfirmId.isEmpty()&&lk.source=="algorithm")candidateConfirmId=lk.linkId;
   }
  }
  QVERIFY(sawManual12&&sawHorizon12&&sawCycleBottom&&!candidateConfirmId.isEmpty());

  QTest::qWait(80);
  const QImage rendered=section->renderImage();QVERIFY(!rendered.isNull());
  const QString captureDir=qEnvironmentVariable("PALEO_VISUAL_CAPTURE");
  if(!captureDir.isEmpty()){
   QDir().mkpath(captureDir);
   QVERIFY(rendered.save(captureDir+"/crosswell-links.png"));
  }
  const int gap0X0=qRound(16.0+section->sectionTemplate().columnWidth()+4.0);
  const int gap0X1=gap0X0+40;
  const QColor draftRed=PaleoTheme::crosswellDraftColor("L4");
  const QColor manualTeal=PaleoTheme::crosswellManualColor();
  bool hasDraftRed=false,hasManualTeal=false;
  for(int y=40;y<rendered.height()-10;++y){
   for(int x=gap0X0;x<gap0X1&&x<rendered.width();++x){
    const QColor c=rendered.pixelColor(x,y);
    if(std::abs(c.red()-draftRed.red())<35&&std::abs(c.green()-draftRed.green())<35&&std::abs(c.blue()-draftRed.blue())<35)hasDraftRed=true;
    if(std::abs(c.red()-manualTeal.red())<35&&std::abs(c.green()-manualTeal.green())<35&&std::abs(c.blue()-manualTeal.blue())<35)hasManualTeal=true;
   }
  }
  QVERIFY2(hasDraftRed,"Expected crimson cycle correlation links rendered in gap");
  QVERIFY2(hasManualTeal,"Expected teal manual correlation link rendered in gap");

  // Verify a pure L4 correlation curve renders as a dashed line (alternating
  // stroke and gap pixels along its midpoint), and stays dashed after confirmLink.
  double pureL4LeftBot=-1.0,pureL4RightBot=-1.0,pureL4Offset=0.0;
  QString pureL4LinkId;
  for(const auto& lk:set12->links){
   if(lk.level=="L4"&&lk.source=="algorithm"&&std::isfinite(lk.leftBottomMd)&&
      std::isfinite(lk.rightBottomMd)&&std::abs(lk.leftBottomMd-3675.0)<2.0){
    pureL4LeftBot=lk.leftBottomMd;pureL4RightBot=lk.rightBottomMd;pureL4LinkId=lk.linkId;
    pureL4Offset=lk.controlOffset;
    break;
   }
  }
  QVERIFY2(!pureL4LinkId.isEmpty(),"Expected pure-L4 bottom link near 3675 m");
  auto *sectionView=qobject_cast<QGraphicsView*>(section->canvasViewport()?section->canvasViewport()->parentWidget():nullptr);
  QVERIFY(sectionView);
  auto *sectionHeader=section->findChild<wellsectionui::HeaderWidget*>();
  QVERIFY(sectionHeader);
  const double headerPx=sectionHeader->headerHeight();
  const double colW=section->sectionTemplate().columnWidth();
  const QPointF leftScene=sectionView->mapToScene(section->pointForWellMd(w1,pureL4LeftBot));
  const QPointF rightScene=sectionView->mapToScene(section->pointForWellMd(w2,pureL4RightBot));
  const double linkX0=leftScene.x()+colW*0.5;
  const double linkX1=rightScene.x()-colW*0.5;
  const double linkY0=headerPx+leftScene.y();
  const double linkY1=headerPx+rightScene.y();
  // 沿链接实际中心线采样（colored 主题 S 形三次贝塞尔；带 controlOffset 走二次），
  // 要求出现多段交替的命中/断裂 run——实线无论斜/平都只有 1 段命中。
  const auto hasDashedLink=[&](const QImage& img,const QColor& strokeCol,
                               double xL,double xR,double yL,double yR,double off){
   const auto hitAt=[&](double x,double y){
    const int cx=int(std::lround(x)),cy=int(std::lround(y));
    for(int dy=-1;dy<=1;++dy){
     for(int dx=-1;dx<=1;++dx){
      const int px=cx+dx,py=cy+dy;
      if(px<0||py<0||px>=img.width()||py>=img.height())continue;
      const QColor c=img.pixelColor(px,py);
      if(std::abs(c.red()-strokeCol.red())<40&&std::abs(c.green()-strokeCol.green())<40&&
         std::abs(c.blue()-strokeCol.blue())<40)return true;
     }
    }
    return false;
   };
   const double midX=0.5*(xL+xR);
   const int steps=400;
   int hits=0,hitRuns=0;bool inHit=false;
   for(int i=0;i<=steps;++i){
    const double t=double(i)/steps,mt=1.0-t;
    double x=0.0,y=0.0;
    if(std::abs(off)>1e-9){
     const double cx=midX+off*(xR-xL),cy=0.5*(yL+yR);
     x=mt*mt*xL+2*mt*t*cx+t*t*xR;y=mt*mt*yL+2*mt*t*cy+t*t*yR;
    }else{
     x=mt*mt*mt*xL+3*mt*mt*t*midX+3*mt*t*t*midX+t*t*t*xR;
     y=mt*mt*mt*yL+3*mt*mt*t*yL+3*mt*t*t*yR+t*t*t*yR;
    }
    const bool hit=hitAt(x,y);
    if(hit)++hits;
    if(hit&&!inHit)++hitRuns;
    inHit=hit;
   }
   return hits>0&&hitRuns>=3;
  };
  QVERIFY2(hasDashedLink(rendered,draftRed,linkX0,linkX1,linkY0,linkY1,pureL4Offset),
           "Expected dashed L4 stroke run in gap");

  wf.confirmLink(pureL4LinkId);
  const auto afterConfirm=wf.sectionLinksForPair(w1,w2);
  const auto foundConfirmed=std::find_if(afterConfirm.begin(),afterConfirm.end(),[&](const auto& l){return l.linkId==pureL4LinkId;});
  QVERIFY(foundConfirmed!=afterConfirm.end());
  QCOMPARE(foundConfirmed->source,QStringLiteral("manual"));
  QCOMPARE(foundConfirmed->status,QStringLiteral("confirmed"));
  QCoreApplication::processEvents();
  const QImage confirmedImg=section->renderImage();
  QVERIFY2(hasDashedLink(confirmedImg,manualTeal,linkX0,linkX1,linkY0,linkY1,pureL4Offset),
           "Expected confirmed L4 link to remain dashed");
  wf.undo();
  const auto afterUndo=wf.sectionLinksForPair(w1,w2);
  const auto foundUndo=std::find_if(afterUndo.begin(),afterUndo.end(),[&](const auto& l){return l.linkId==pureL4LinkId;});
  QVERIFY(foundUndo!=afterUndo.end());
  QCOMPARE(foundUndo->source,QStringLiteral("algorithm"));

  for(const auto& w:wf.document().wells)QVERIFY(paleo::stratigraphy::validateInterpretation(w).empty());
  QSignalSpy savedSpy(&wf,&StratigraphyWorkflow::saved);
  wf.save();
  QCOMPARE(savedSpy.count(),1);
 }

 void stratigraphyCorrViewPublishesObjectFootprintAndCleansUp() {
  using namespace paleo::workspace;
  ViewLinkageHub hub;
  QVector<StratigraphyWellPoint> pts = {
      {1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")},
      {2, QStringLiteral("W2"), 110.0, 120.0, QStringLiteral("EPSG:3857")},
  };
  StratigraphyCorrViewHooks hooks;
  hooks.linkageHub = &hub;
  hooks.resolveWellPoints = [&]() { return pts; };
  {
    StratigraphyCorrView view(QStringLiteral("strat-fp-test"), hooks);
    const auto fps = hub.footprintsForChannel(LinkageChannel::A);
    QCOMPARE(fps.size(), 1);
    QCOMPARE(fps.first().geometryKind, CompanionGeometryKind::Polyline);
    QCOMPARE(fps.first().objectRef.kind, QString::fromLatin1(DataItemKinds::kStratigraphyProject));
    QCOMPARE(fps.first().features.size(), 1);
    QCOMPARE(fps.first().features.first().vertices.size(), 2);

    pts = {{1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")}};
    view.publishCompanionFootprint();
    const auto fpsPt = hub.footprintsForChannel(LinkageChannel::A);
    QCOMPARE(fpsPt.size(), 1);
    QCOMPARE(fpsPt.first().geometryKind, CompanionGeometryKind::Point);

    pts.clear();
    view.publishCompanionFootprint();
    QVERIFY(hub.footprintsForChannel(LinkageChannel::A).isEmpty());

    pts = {{1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")},
           {2, QStringLiteral("W2"), 110.0, 120.0, QStringLiteral("EPSG:3857")}};
    view.publishCompanionFootprint();
    QCOMPARE(hub.footprintsForChannel(LinkageChannel::A).size(), 1);

    // Mixed declared CRS must never be concatenated into one geometry or
    // regrouped into invented adjacency (W1-W3 across W2 below).  Until the
    // view can transform every point into one explicit CRS, publication is
    // fail-closed.
    pts = {{1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")},
           {2, QStringLiteral("W2"), 1.0, 2.0, QStringLiteral("EPSG:4326")},
           {3, QStringLiteral("W3"), 110.0, 120.0, QStringLiteral("EPSG:3857")},
           {4, QStringLiteral("W4"), 3.0, 4.0, QStringLiteral("EPSG:4326")}};
    view.publishCompanionFootprint();
    QVERIFY(hub.footprintsForChannel(LinkageChannel::A).isEmpty());

    // Returning to a homogeneous CRS recovers the footprint.
    pts = {{1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")},
           {2, QStringLiteral("W2"), 110.0, 120.0, QStringLiteral("EPSG:3857")}};
    view.publishCompanionFootprint();
    const auto homogeneousFps = hub.footprintsForChannel(LinkageChannel::A);
    QCOMPARE(homogeneousFps.size(), 1);
    QCOMPARE(homogeneousFps.first().footprintId, QStringLiteral("stratigraphy_corr_line"));

    // Unknown CRS must not be silently reinterpreted as the declared CRS.
    pts = {{1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")},
           {2, QStringLiteral("W2"), 110.0, 120.0, QString()}};
    view.publishCompanionFootprint();
    QVERIFY(hub.footprintsForChannel(LinkageChannel::A).isEmpty());

    // 同一坐标系的不同写法（VDB 沿用来源导入时常见）不是混合 CRS：
    // 归一后必须照常发布，对比线不能从地图上消失。
    pts = {{1, QStringLiteral("W1"), 10.0, 20.0, QStringLiteral("EPSG:3857")},
           {2, QStringLiteral("W2"), 110.0, 120.0, QStringLiteral("epsg:3857")},
           {3, QStringLiteral("W3"), 130.0, 140.0, QStringLiteral("3857")}};
    view.publishCompanionFootprint();
    const auto spellingFps = hub.footprintsForChannel(LinkageChannel::A);
    QCOMPARE(spellingFps.size(), 1);
    QCOMPARE(spellingFps.first().features.first().vertices.size(), 3);
    QCOMPARE(spellingFps.first().crsWktOrAuthId, QStringLiteral("EPSG:3857"));
  }
  QVERIFY(hub.footprintsForChannel(LinkageChannel::A).isEmpty());
 }

 void strongExceptionSafetyOnFailedAddAndHierarchy() {
  InterpretationDocument doc;
  WellInterpretation w;
  w.wellId=101;
  w.name="EX-1";
  auto mkB=[](const char* id,const char* role,double md){
   InterpretationBoundary b;b.id=id;b.name=id;b.role=role;b.md=b.originalMd=md;b.locked=true;return b;
  };
  w.boundaries={mkB("T70","T70",100.0),mkB("b1","cycle",110.0),mkB("b2","cycle",120.0),
                mkB("b3","cycle",130.0),mkB("T72","T72",140.0)};
  auto mkC=[](const char* id,const char* seg,int lvl,const char* top,const char* bot,const char* parent){
   InterpretationCycle c;c.id=id;c.name=id;c.segmentId=seg;c.level=lvl;
   c.topBoundaryId=top;c.bottomBoundaryId=bot;c.parentId=parent;return c;
  };
  w.cycles={mkC("l3-1","E12",3,"T70","b1",""),
            mkC("c1","E12",4,"T70","b1","l3-1"),
            mkC("c2","E12",4,"b2","b3","")};
  doc.wells.push_back(w);

  // add() 落在已有界面/空隙深度抛异常时，不得遗留孤儿界面或改动旋回/审计日志。
  bool addThrew=false;
  try {
   paleo::stratigraphy_edit::add(doc,101,115.0,"orphan","");
  } catch (const std::runtime_error&) {
   addThrew=true;
  }
  QVERIFY(addThrew);
  QCOMPARE(doc.wells[0].boundaries.size(),size_t(5));
  QCOMPARE(doc.wells[0].cycles.size(),size_t(3));
  QCOMPARE(doc.edits.size(),size_t(0));

  // hierarchy() 跨未连接四级旋回抛异常时，不得清空原有三级旋回或清空四级 parentId。
  bool hierThrew=false;
  try {
   paleo::stratigraphy_edit::hierarchy(doc,101,"E12",{{"c1",1,1},{"c2",1,1}});
  } catch (const std::runtime_error&) {
   hierThrew=true;
  }
  QVERIFY(hierThrew);
  QCOMPARE(doc.wells[0].cycles.size(),size_t(3));
  QCOMPARE(doc.wells[0].cycles[0].id,std::string("l3-1"));
  QCOMPARE(doc.wells[0].cycles[1].parentId,std::string("l3-1"));
  QCOMPARE(doc.edits.size(),size_t(0));
 }

 // UI 优化 P1：「选择输入资料」先检查是否选中井，再只弹一个 PaleoPrompt 表单。
 void resourceChoiceChecksWellBeforeSingleFormDialog() {
  Fixture fixture;QString error;QVERIFY2(fixture.create(error),qPrintable(error));
  StratigraphyWorkflow workflow(nullptr);
  StratigraphyPage page(&workflow);
  workflow.setProject(fixture.directory.path(),false);
  page.show();
  QVERIFY(QTest::qWaitForWindowExposed(&page));
  auto *wells=page.findChild<QListWidget*>("stratigraphyWells");
  auto *inputs=page.findChild<QPushButton*>("stratigraphyInputs");
  auto *status=page.findChild<QLabel*>("stratigraphyStatus");
  QVERIFY(wells && inputs && status);
  wells->setCurrentItem(nullptr);
  wells->clearSelection();

  struct Seen { bool form=false; bool legacy=false; int typeCount=-1; QString accept; };
  auto drive=[&](Seen &seen) {
   QTimer::singleShot(0,&page,[&seen]{
    auto *modal=QApplication::activeModalWidget();
    if(!modal)return;
    seen.legacy=modal->inherits("QInputDialog");
    seen.form=modal->objectName()==QLatin1String("paleoPromptForm");
    if(auto *type=modal->findChild<QComboBox*>(QStringLiteral("paleoPromptField.type")))seen.typeCount=type->count();
    if(auto *accept=modal->findChild<QPushButton*>(QStringLiteral("paleoDialogAccept")))seen.accept=accept->text();
    if(auto *reject=modal->findChild<QPushButton*>(QStringLiteral("paleoDialogReject")))reject->click();
    else if(auto *d=qobject_cast<QDialog*>(modal))d->reject();
   });
  };

  Seen noWell;drive(noWell);
  inputs->click();
  QVERIFY(!noWell.legacy);
  QVERIFY2(noWell.form,"未选井时应直接打开一个 PaleoPrompt 表单");
  QCOMPARE(noWell.typeCount,4); // 只有 T70/T72/T73/T80 区域层位面
  QCOMPARE(noWell.accept,QStringLiteral("应用"));
  QVERIFY2(status->text().contains(QStringLiteral("选中一口井")),qPrintable(status->text()));

  QVERIFY(wells->count()>0);
  wells->setCurrentRow(0);
  Seen withWell;drive(withWell);
  inputs->click();
  QVERIFY(withWell.form);
  QCOMPARE(withWell.typeCount,10); // 6 类井资料 + 4 个区域层位面
 }
};
QTEST_MAIN(StratigraphyEditingTest)
#include "tst_stratigraphy_editing.moc"
