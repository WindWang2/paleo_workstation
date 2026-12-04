// 层：视图
#include "seismicsectioncanvas.h"
#include "seismicsectiondockwidget.h"
#include "sectionhorizoncontrols.h"
#include "sectionhorizonrender.h"
#include <QHBoxLayout>
#include <QTimer>

namespace seismic {
void SeismicSectionCanvas::setHorizonOverlays(const SectionHorizons& horizons){
  m_horizons=horizons;update();emit horizonOverlaysChanged();
}
void SeismicSectionCanvas::setHorizonOverlaysVisible(bool visible){m_horizonsVisible=visible;update();}
void SeismicSectionCanvas::paintHorizonOverlays(QPainter& painter,const QRect& viewport){
  if(!m_horizonsVisible||!hasData()||m_orientation!=SectionOrientation::Vertical)return;
  paintSectionHorizons(painter,viewport,m_horizons,[this](int column,double time){return QPointF(traceToPixelX(column),timeToPixelY(time));});
}
void SeismicSectionDockWidget::showHorizonConnections(){
  if(m_horizonOverlayToggle && !m_horizonVisibilityChosen)
    m_horizonOverlayToggle->setChecked(true);
}
void SeismicSectionDockWidget::setupHorizonOverlayControl(QWidget *toolbar){
  auto *button=new SectionHorizonButton(toolbar);toolbar->layout()->addWidget(button);
  m_horizonOverlayToggle=button;
  connect(button,&QToolButton::toggled,this,[this](bool on){
    m_horizonVisibilityChosen=true;
    if(m_canvas)m_canvas->setHorizonOverlaysVisible(on);
  });
  // setupUi constructs the canvas after this toolbar. Defer only connection setup.
  QTimer::singleShot(0,this,[this,button=QPointer<SectionHorizonButton>(button)]{
    if(!m_canvas || !button)return;
    connect(m_canvas,&SeismicSectionCanvas::horizonOverlaysChanged,button,[this,button]{
      button->setOverlayStatus(m_canvas->horizonOverlays());button->setEnabled(m_canvas->orientation()==SectionOrientation::Vertical);
    });
    button->setOverlayStatus(m_canvas->horizonOverlays());
  });
}
}
