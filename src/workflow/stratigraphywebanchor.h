// 层：功能
#pragma once

#include <QString>

#include <map>
#include <optional>
#include <set>
#include <vector>

#include "algorithms/stratigraphy/sequence_orchestration.h"
// #970: complete paleo_data types arrive through the sanctioned SDK service
// entry, never a direct paleo_data include in workflow-layer headers.
#include <paleo_stratigraphy/core.h>

namespace paleo::stratigraphy_web {

// Anchor-segment orchestration plan mirroring interpretation_workspace
// adapters._cycle_context: framework endpoints, protected interior anchors,
// continuous-chain validation and object reuse context.
struct AnchoredSequencePlan {
  std::vector<SequenceAnchor> anchors;
  bool bottomIsObservedLimit = false;
  double topMd = 0.0;
  double endMd = 0.0;
  std::vector<paleo::data::InterpretationCycle> existing;
  std::vector<std::string> existingChainBoundaryIds;
  std::map<int, std::string> anchorBoundaryIds;
  std::set<std::string> otherLevelEndpointIds;
  std::vector<std::string> replaceCycleIds;
};

std::optional<AnchoredSequencePlan> buildAnchoredSequencePlan(
    const paleo::data::WellInterpretation &well, int templateCount, int level,
    std::string *error);

void applyAnchoredSequence(paleo::data::WellInterpretation &well,
                           const OrchestratedSequence &orchestrated,
                           const AnchoredSequencePlan &plan,
                           const QString &runId);

} // namespace paleo::stratigraphy_web
