// 层：功能
#include "capabilitygateway.h"

namespace paleo::capability {

FrozenIdwResult runFrozenConstraintIdw(const FrozenIdwJob &job) {
  return paleo::qgis::runFrozenConstraintIdw(job);
}

} // namespace paleo::capability
