// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <QList>
#include <QStringList>
#include <QVector>
#include <memory>
#include <functional>
#include <QJsonObject>
#include <QPair>
#include <QtNumeric>
#include <cmath>
#include "domain/stratigraphywebtypes.h"
namespace paleo::data { struct InterpretationDocument; struct CorrelationAlgorithmProfile; struct InterpretationClustering; struct InterpretationSeries; }
class PaleoTaskService;
class StratigraphyWebWorkflow;
namespace metadata { struct StratigraphyWebRecord; }
namespace paleo::stratigraphy_web { struct SectionLink; }
namespace WellComposite { struct ComprehensiveWellData; }
namespace wellsection { struct Well; struct Top; }
struct StratigraphyWell { qlonglong id; QString name; };
struct StratigraphyWellPoint {
 qlonglong wellId = 0;
 QString name;
 double x = qQNaN();
 double y = qQNaN();
 QString crs;
 bool hasCoordinates() const { return std::isfinite(x) && std::isfinite(y); }
};
// 井位坐标系声明是自由文本（VDB `Horizontal_coordinate_system` 原文、工程坐标系等），
// 同一坐标系常有多种写法（"EPSG:4490" / "epsg:4490" / "4490" / 完整 WKT）。比较或发布前
// 先归一成权威码（无权威码时归一 WKT）；解析失败按原文返回，保证异写不误判、异系不错并。
PALEO_DOMAIN_WORKFLOW_EXPORT QString canonicalizeCrsSpec(const QString &spec);
struct StratigraphyRow { qlonglong wellId; QString well, id, name, level, status; double top, bottom;
 bool cycle=false,locked=false;int direction=0;QString source,evidence,segment,parent;double original=0;QString role; };
struct StratigraphyGroup { QString cycle;int number=0,direction=0; };
struct StratigraphyVersion { QString id,name,head; };
struct StratigraphyTemplateChoice { QString key,name;bool sameGroup=false; };
struct StratigraphyAssignment { qlonglong well=0;QString name,segment,key;QList<StratigraphyTemplateChoice> choices; };
struct StratigraphyIssue { qlonglong well;QString field,message;QList<qlonglong> candidates; };
struct StratigraphyTrack { qlonglong wellId; QString name, mnemonic; QVector<float> depths, values; };
struct StratigraphyResource { qlonglong id; QString name; };
struct StratigraphyConventions { QString depthType, depthUnit, timeUnit, evidence; bool provisional=false; };
enum class StratigraphySequenceMethod { Auto = 0, WebSemimarkov = 1, CanonicalEvents = 2, UniformTemplate = 3 };
struct StratigraphySequenceRequest {
 QList<qlonglong> wellIds;
 QString segmentScope;
 StratigraphySequenceMethod method = StratigraphySequenceMethod::Auto;
 qlonglong referenceWellId = 0;
 QString referenceTemplateKey;
 bool seedFrameworkFromProject = true;
 bool importProjectManualCycles = true;
};
struct StratigraphyReferenceOption { QString label; qlonglong wellId = 0; QString templateKey; QString sourceKind; };
struct StratigraphySequencePreflightRow {
 qlonglong wellId = 0;
 QString wellName;
 bool ready = false;
 bool seededFramework = false;
 bool openBottom = false;
 bool hasProjectManualCycles = false;
 QStringList readySegments;
 QStringList missingSegments;
 int existingCycles = 0;
 int protectedAnchors = 0;
 QString note;
};
struct StratigraphySequencePreflight {
 QList<StratigraphySequencePreflightRow> rows;
 QList<StratigraphyReferenceOption> references;
 int readyWellCount = 0;
 int projectReadyWellCount = 0;
 bool hasManualReference = false;
 QString summary;
};
enum class StratigraphyCrosswellOrder { CurrentSection = 0, SpatialMst = 1 };
enum class StratigraphyCrosswellMethod { Auto = 0, FeatureSimilarity = 1, TopDownOrdinal = 2 };
enum class StratigraphyCrosswellLevels { L3AndL4 = 0, L4Only = 1, L3Only = 2 };
struct StratigraphyCrosswellRequest {
 QList<qlonglong> wellIds;
 StratigraphyCrosswellOrder ordering = StratigraphyCrosswellOrder::CurrentSection;
 StratigraphyCrosswellMethod method = StratigraphyCrosswellMethod::Auto;
 StratigraphyCrosswellLevels levels = StratigraphyCrosswellLevels::L3AndL4;
 bool includeHorizons = true;
 bool seedFrameworkFromProject = true;
 bool importProjectManualCycles = true;
 double minimumScore = 0.55;
};
struct StratigraphyCrosswellPreflightRow {
 qlonglong wellId = 0;
 QString wellName;
 bool loaded = false;
 bool hasGr = false;
 bool hasCoords = false;
 bool hasProjectManualCycles = false;
 int horizonCount = 0;
 int l3Count = 0;
 int l4Count = 0;
 QString note;
};
struct StratigraphyCrosswellPreflight {
 QList<StratigraphyCrosswellPreflightRow> rows;
 QList<qlonglong> plannedOrder;
 QStringList plannedOrderNames;
 int readyWellCount = 0;
 int cycleWellCount = 0;
 int horizonWellCount = 0;
 int pairCount = 0;
 int existingManualLinks = 0;
 QString summary;
};
class PALEO_DOMAIN_WORKFLOW_EXPORT StratigraphyWorkflow : public QObject {
 Q_OBJECT
public:
 explicit StratigraphyWorkflow(PaleoTaskService *tasks, QObject *parent=nullptr);
 ~StratigraphyWorkflow() override;
 void setTaskService(PaleoTaskService *tasks);
 void setProject(const QString &project, bool readOnly);
 void refreshWells();
 bool canEdit() const;
 QList<StratigraphyWell> wells() const;
 QList<StratigraphyRow> rows() const;
 QList<StratigraphyTrack> tracks() const;
 // 井道预览数据。baseLoaded 非空时回写工区模型基础井道的装载结果（#827）：
 // 为 false 表示基础模型读失败，data 里只剩解释版本派生曲线——调用方必须
 // 显式提示，不得把「有曲线」当作装载成功。
 bool previewWellData(qlonglong well, WellComposite::ComprehensiveWellData *data, QString *error,
                      bool *baseLoaded=nullptr) const;
 bool previewSectionWell(qlonglong well, const QStringList &mnemonics,
                         wellsection::Well *out,
                         QVector<wellsection::Top> *referenceTops = nullptr,
                         QStringList *availableMnemonics = nullptr,
                         QString *error = nullptr,
                         bool *baseLoaded = nullptr) const;
 std::vector<paleo::stratigraphy_web::SectionLink> sectionLinksForPair(
     qlonglong leftWellId, qlonglong rightWellId) const;
 void undo();
 void redo();
 bool canUndo() const;
 bool canRedo() const;
 bool hasUnsavedChanges() const;
 bool isRunning() const;
 void exportCurve(const paleo::data::InterpretationSeries& series,const QString& path);
 const paleo::data::InterpretationDocument& document() const;
 QList<qlonglong> documentWellIds() const;
 QVector<StratigraphyWellPoint> orderedWellCoordinates() const;
 QString viewStateJson() const;
 // #828：最近一次打开工程读取解释失败的原因（读取失败/列表失败）；无解释方案
 // 与读取成功均为空。界面据此区分「没有解释」与「读不出来」。
 QString documentLoadError() const;
 void loadWells(const QList<qlonglong>& wells);
 void derive(const QString& segment);
 void propagate(const QList<StratigraphyAssignment>& assignments,const QString& segment);
 QList<StratigraphyVersion> templates() const;
 QList<StratigraphyAssignment> prepareAssignments(const QString& segment,const QString& selected) const;
 void setProfile(const paleo::data::CorrelationAlgorithmProfile& profile);
 QList<StratigraphyVersion> versions(const QString& interpretation={}) const;
 bool loadVersion(const QString& interpretation,const QString& revision);
 void reorderWells(const QList<qlonglong>& order);
 void cancel();
 bool selectionMatches(const QList<qlonglong>& wells) const;
 bool canSubdivide(const QList<qlonglong>& wells,const QString& segment={}) const;
 QList<StratigraphyIssue> inputIssues(const QList<qlonglong>& wells) const;
 QJsonObject geometrySettings() const;
 void setGeometrySettings(const QJsonObject& value);
 void setViewOptions(const QJsonObject& value);
 paleo::data::InterpretationClustering previewClustering(int count);
  paleo::data::InterpretationClustering previewWebClustering(const QList<qlonglong> &wellIds, paleo::stratigraphy_web::ClusterMethod method, int count, double sensitivity);
  void saveClustering(const paleo::data::InterpretationClustering& value);
  void runWebClustering(const QList<qlonglong> &wellIds, paleo::stratigraphy_web::ClusterMethod method, int count, double sensitivity);
  void runWebSequence(const QList<qlonglong> &wellIds, qlonglong referenceWellId);
  void runWebCrosswell(const QList<qlonglong> &wellIds);
  bool isWebRunning() const;
  QJsonObject webResult() const;
  metadata::StratigraphyWebRecord loadWebResult(const QString &interpretationId, const QString &revision, QString *error = nullptr) const;
 QList<StratigraphyResource> resources(qlonglong well, const QString &kind) const;
 void chooseResource(qlonglong well, const QString &kind, qlonglong id);
 StratigraphyConventions conventions() const;
 void setConventions(const StratigraphyConventions &value);
 void calculate(const QList<qlonglong> &wells, bool subdivide,const QString& segment={});
 StratigraphySequencePreflight preflightSequences(const StratigraphySequenceRequest &request) const;
 void divideFrameworkSequences(const StratigraphySequenceRequest &request);
 StratigraphyCrosswellPreflight preflightCrosswell(const StratigraphyCrosswellRequest &request) const;
 void correlateMultiWells(const StratigraphyCrosswellRequest &request);
 void save();
 void activateClassification(qlonglong wellId);
 void moveBoundary(qlonglong well, const QString &boundary, double md);
 void moveBoundaryWithSnap(qlonglong well, const QString &boundary, double md, bool freePlacement);
 QPair<double, double> boundaryDragRange(qlonglong well, const QString &boundary) const;
 void editBoundary(qlonglong well,const QString& boundary,double md,const QString& name,bool locked);
 void addBoundary(qlonglong well,double md,const QString& name,const QString& role={});
 void removeBoundary(qlonglong well,const QString& boundary);
 void confirmBoundary(qlonglong well,const QString& boundary);
 void editCycle(qlonglong well,const QString& cycle,const QString& name,int level,int direction);
 void editHierarchy(qlonglong well,const QString& segment,const QList<StratigraphyGroup>& groups);
 // crosswell-links/v1 manual authoring (edit mode in the section overlay):
 // object ids non-empty snap the endpoint to that boundary object, otherwise
 // the depth is a free endpoint. All three ride the undo/redo chain.
 void addManualLink(qlonglong leftWell,const QString& leftObject,double leftDepth,
                    qlonglong rightWell,const QString& rightObject,double rightDepth);
 void removeLink(const QString& linkId);
 void setLinkControlOffset(const QString& linkId,double offset);
 bool canConfirmLink(const QString& linkId) const;
 void confirmLink(const QString& linkId);
 void makeTemplate(qlonglong well,const QString& name,double tolerance);
signals:
 void changed();
 void busyChanged(bool busy);
 void statusChanged(const QString &message);
 void saved();
 void classificationChanged(const QStringList &horizons);
 void boundarySelected(qlonglong well,const QString& boundary);
 void documentReplaced();
 void webResultReady(const QJsonObject &payload);
 void crosswellCompleted(const QJsonObject &report);
private:
 bool edit(const std::function<void(paleo::data::InterpretationDocument&)>& change);
 void bindWebWorkflow();
 void runCalculation(const QList<qlonglong>& wells,int mode,const QString& segment={},const QList<StratigraphyAssignment>& assignments={});
 struct State;
 std::unique_ptr<State> d;
};
