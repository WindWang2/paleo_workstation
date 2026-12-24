// 层：功能
#include "analysisresultsync.h"
#include "../catalog/datacatalog.h"
#include "../catalog/datacatalog_api.h"
#include "../io/areamodel.h"
#include "services/projectdata.h"
#include "services/stratigraphicsubintervals.h"
#include "services/subintervalfactors.h"
#include "paleo_data/service.h"
#include <QFileInfo>
#include <algorithm>
#include <cmath>
#include <map>

QString ensureProjectAnalysisScheme(DataCatalog *catalog, const QString &projectDir, const QStringList &boundaries) {
  if (!catalog || catalog->refusesWrites() || boundaries.size() < 2 ||
      !QFileInfo::exists(paleo::area_model::directory(projectDir) + QStringLiteral("/data.sqlite"))) return {};
  paleo::data::DataService ds;
  QString error;
  if (!paleo::strat::openProjectDataService(projectDir, ds, &error)) return error;
  auto schemes = paleo::strat::listProjectSchemes(ds, &error);
  if (!error.isEmpty()) return error;
  bool hasSeismicDefault = false;
  for (const auto &choice : schemes)
    if (choice.id == QLatin1String("default"))
      hasSeismicDefault = true;
  if (!hasSeismicDefault) {
    std::vector<paleo::data::DataEntry> horizons;
    std::string hErr;
    if (ds.listData("horizons", 0, horizons, hErr) && horizons.size() >= 2) {
      paleo::data::SeismicStratigraphyBuildOptions buildOpts;
      paleo::data::SeismicStratigraphyBuildReport buildReport;
      std::string buildErr;
      if (ds.buildSeismicStratigraphicFramework(buildOpts, buildReport, buildErr) &&
          buildReport.intervalCount > 0) {
        schemes = paleo::strat::listProjectSchemes(ds, &error);
        if (!error.isEmpty()) return error;
      }
    }
  }
  if (!error.isEmpty()) return error;
  const std::string marker = "Paleo: project model analysis framework";
  paleo::data::StratigraphicScheme previous;
  if (!schemes.isEmpty()) {
    bool found = false;
    for (const auto &choice : schemes) if (choice.id == "project-default") {
      if (!paleo::strat::loadProjectScheme(ds, choice.id, choice.headRevision, previous, &error)) return error;
      found = true;
    }
    if (!found || previous.note != marker) return {};
  }
  ProjectDataFacade data;
  data.setCatalog(catalog, projectDir);
  paleo::strat::WellTopTable tops;
  for (const auto &well : data.wells()) {
    const auto values = data.topsForMapping(well.id, &error);
    if (!error.isEmpty()) return error;
    auto &row = tops[paleo::strat::stableWellKey(well.id)];
    for (const auto &top : values)
      if (boundaries.contains(top.horizon) && std::isfinite(top.md)) row.insert(top.horizon, top.md);
  }
  bool haveRange = false;
  for (const auto &row : tops) if (row.size() >= 2) haveRange = true;
  if (previous.id.empty() && !haveRange) return {};
  auto candidate = paleo::strat::draftScheme("project-default", QStringLiteral("工程默认"), boundaries, tops);
  candidate.note = marker;
  // The automatic well-top table has one occurrence per well and horizon pair.
  std::map<std::pair<long long, std::string>, std::string> occurrenceIds;
  for (const auto &old : previous.wellOccurrences)
    occurrenceIds.emplace(std::make_pair(old.wellId, old.interval.value), old.occurrenceId);
  for (auto &occurrence : candidate.wellOccurrences) {
    const auto id = occurrenceIds.find({occurrence.wellId, occurrence.interval.value});
    if (id != occurrenceIds.end()) occurrence.occurrenceId = id->second;
  }
  if (!previous.id.empty() && candidate.intervals.size() == previous.intervals.size()) {
    const bool same = std::all_of(candidate.intervals.begin(), candidate.intervals.end(), [&](const auto &interval) {
      paleo::data::SubIntervalResultBinding binding;
      binding.interval = interval.id;
      binding.aggregate = true;
      return paleo::data::framework::findInterval(previous, interval.id) &&
             paleo::data::framework::resultGeometryFingerprint(previous,binding) ==
             paleo::data::framework::resultGeometryFingerprint(candidate,binding);
    });
    if (same) return {};
  }
  paleo::data::StratigraphicScheme stored;
  std::vector<paleo::data::FrameworkIssue> issues;
  std::string detail;
  if (!ds.commitStratigraphicScheme(candidate, previous.revision.value, stored, issues, detail))
    return QString::fromStdString(detail);
  return {};
}
