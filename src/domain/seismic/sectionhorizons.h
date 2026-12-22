// 层：数据
#pragma once
#include <QString>
#include <QStringList>
#include <vector>

namespace seismic {
struct SectionHorizonCurve {
  QString id, name;
  std::vector<double> timesMs; // displayed column order; non-finite values break the line
  int level = 1;               // 1 = 一级地震层位，2 = 二级地震层位
  QString parentInterval;      // 二级层位所属一级层段（如 "T70–T72"）
};
struct SectionHorizonBand {
  QString id, name, topCurveId, bottomCurveId;
};
struct SectionHorizons {
  std::vector<SectionHorizonCurve> curves;
  QString schemeId, revision;
  QStringList warnings;
  std::vector<SectionHorizonBand> bands;

  size_t primaryCount() const {
    size_t count = 0;
    for (const auto &curve : curves) {
      if (curve.level != 2) ++count;
    }
    return count;
  }
  size_t secondaryCount() const {
    size_t count = 0;
    for (const auto &curve : curves) {
      if (curve.level == 2) ++count;
    }
    return count;
  }
};
}
