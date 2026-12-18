// 层：视图
#pragma once

#include "domain/seismic/seismicsectionobject.h"

#include <functional>

class QWidget;

namespace seismic {
class SeismicSectionDockWidget;
}

namespace paleo::seismicobj {

class SeismicSectionObjectController;
class SeismicSectionObjectPanel;

// 地震剖面一级对象面板与剖面画布/Dock 的窄接线（归属 paleo_ui_seismic，避免占用主窗壳 paleo_ui_shell）。
void wireSeismicSectionObjectDock(
    QWidget *dialogParent,
    SeismicSectionObjectController *controller,
    seismic::SeismicSectionDockWidget *secDock,
    SeismicSectionObjectPanel *panel,
    const std::function<void(const SeismicSectionObject &)> &focusSectionOnMap = {});

} // namespace paleo::seismicobj
