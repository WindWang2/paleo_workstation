// 层：功能
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <map>
#include <string>

namespace paleo::data {
class DataService;
struct CorrelationInputRequest;
struct DepthInfo;
struct InterpretationDocument;
struct WellInterpretation;
} // namespace paleo::data

namespace paleo::stratigraphy_seqref {

struct HorizonPick {
  double md = 0.0;
  int priority = 0;
  QString source;
};

struct ProjectManualWellSummary {
  long long wellId = 0;
  QString wellName;
  double wellheadX = 0.0;
  double wellheadY = 0.0;
  bool hasCoords = false;
  bool hasGr = false;
  int l4Count = 0;
  int l3Count = 0;
  QStringList readySegments;
};

bool isRegionalRole(const std::string &role);
double depthUnitScale(const paleo::data::DepthInfo &info);

void parseEnpingIntervalTops(const QString &rawName, const QString &trackName,
                             double topMd, double bottomMd, bool hasBottom,
                             int priority, std::map<std::string, HorizonPick> &picks);

bool seedMissingFrameworkBounds(paleo::data::DataService &service,
                                paleo::data::WellInterpretation &well,
                                bool preferGeologicalMember,
                                bool *seededOut = nullptr,
                                QStringList *seededRolesOut = nullptr);

bool readWellGrDepthRange(paleo::data::DataService &service,
                          const paleo::data::InterpretationDocument &doc,
                          long long wellId,
                          double *minMdOut, double *maxMdOut);

ProjectManualWellSummary inspectProjectManualCycles(paleo::data::DataService &service,
                                                    long long wellId);

QList<ProjectManualWellSummary> discoverProjectReferenceWells(
    paleo::data::DataService &service,
    const paleo::data::InterpretationDocument &doc,
    const QList<qlonglong> &targetIds);

bool importProjectManualCyclesIntoWell(paleo::data::DataService &service,
                                       paleo::data::WellInterpretation &well,
                                       bool overwriteAlgorithmOnly,
                                       int *importedL4Out = nullptr,
                                       int *importedL3Out = nullptr,
                                       QString *warnOut = nullptr);

bool ensureWellLoadedWithGr(paleo::data::DataService &service,
                            paleo::data::InterpretationDocument &doc,
                            long long wellId,
                            const paleo::data::CorrelationInputRequest &preferred,
                            const std::function<bool()> &cancel,
                            QString *errorOut = nullptr);

bool loadStandaloneWellWithGr(paleo::data::DataService &service,
                              long long wellId,
                              const paleo::data::CorrelationInputRequest &preferred,
                              const std::function<bool()> &cancel,
                              paleo::data::WellInterpretation &outWell,
                              QString *errorOut = nullptr);

} // namespace paleo::stratigraphy_seqref
