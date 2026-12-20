// 层：视图
#pragma once

#include <QString>

#include <array>

namespace paleo::stratigraphy_ui {

// Default regional framework boundary roles and segment scopes shared across
// StratigraphyPage controls, resource picker, preview, and sequence dialogs.
inline constexpr std::array<const char *, 4> kRegionalBoundaries = {
    "T70", "T72", "T73", "T80"};

inline constexpr std::array<const char *, 3> kSegmentScopes = {
    "E12", "E3", "E4"};

inline bool isRegionalBoundary(const QString &role) {
  for (const char *candidate : kRegionalBoundaries) {
    if (role == QLatin1String(candidate))
      return true;
  }
  return false;
}

} // namespace paleo::stratigraphy_ui
