// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "domain/seismic/seismicsectionobject.h"

#include <QImage>
#include <QString>

namespace seismic {

struct SectionPresentationOptions {
  bool includeInsetMap = true;
  bool includeAnnotationTable = true;
  int dpi = 200;
  double canvasScale = 2.0;
};

// Exports a presentation-ready seismic section figure (PNG / SVG / PDF) with
// header metadata, optional corner inset locator map (A—A' + North arrow + scale bar),
// and optional bottom point-marker & zone annotation table.
PALEO_DOMAIN_UI_SEISMIC_EXPORT paleo::VoidResult exportSectionPresentation(
    const paleo::seismicobj::SeismicSectionObject &section,
    const paleo::seismicobj::SeismicSectionCollection &allSections,
    const QImage &sectionImage,
    const QString &outputPath,
    const SectionPresentationOptions &options = {});

} // namespace seismic
