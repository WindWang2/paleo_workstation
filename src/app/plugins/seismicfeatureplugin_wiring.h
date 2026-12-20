// 层：组装根
#pragma once

#include <QString>
#include <functional>

class QWidget;
class SeismicSectionMapOverlay;

namespace paleo::host {
class IPaleoAppContext;
class IPaleoShellHost;
} // namespace paleo::host

namespace paleo::seismicobj {
class SeismicSectionObjectController;
} // namespace paleo::seismicobj

namespace seismic {
class SeismicSectionCanvas;
class SeismicSectionDockWidget;
class SeismicSectionView;
} // namespace seismic

namespace paleo::app::plugins::detail {

seismic::SeismicSectionView *resolveActiveSectionView(
    QWidget *mw,
    paleo::seismicobj::SeismicSectionObjectController *controller);

seismic::SeismicSectionCanvas *resolveActiveSectionCanvas(
    QWidget *mw,
    seismic::SeismicSectionDockWidget *secDock,
    paleo::seismicobj::SeismicSectionObjectController *controller);

QString resolveActiveSectionId(
    QWidget *mw,
    paleo::seismicobj::SeismicSectionObjectController *controller);

void wireDataListSeismicSections(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay);

void wireOneStepSectionDraw(
    paleo::host::IPaleoAppContext &app,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay);

void wireMapOverlayLinkage(
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    SeismicSectionMapOverlay *overlay);

void bindProjectSectionTo3DCommand(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller);

void bindSectionExportAndEvidenceCommands(
    paleo::host::IPaleoAppContext &app,
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    std::function<seismic::SeismicSectionCanvas *()> resolveActiveCanvas);

void wireSeismicOutlineAndInspector(
    QWidget *mw,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller,
    seismic::SeismicSectionDockWidget *secDock,
    SeismicSectionMapOverlay *overlay);

void attachWindowSeismicSectionObjects(
    paleo::host::IPaleoAppContext &app,
    paleo::host::IPaleoShellHost &shell,
    paleo::seismicobj::SeismicSectionObjectController *controller);

} // namespace paleo::app::plugins::detail
