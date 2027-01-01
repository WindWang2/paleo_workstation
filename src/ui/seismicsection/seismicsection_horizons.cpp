// 层：视图
#include "seismicsectioncanvas.h"
#include "seismicsectiondockwidget.h"
#include "sectionhorizoncontrols.h"
#include "sectionhorizonrender.h"
#include <QHBoxLayout>
#include <QTimer>
#include <algorithm>

namespace seismic {
void SeismicSectionCanvas::setHorizonOverlays(const SectionHorizons& horizons){
  m_horizons=horizons;update();emit horizonOverlaysChanged();
}
void SeismicSectionCanvas::setHorizonOverlaysVisible(bool visible){m_horizonsVisible=visible;update();}
void SeismicSectionCanvas::setSecondaryHorizonsVisible(bool visible){m_secondaryHorizonsVisible=visible;update();}
void SeismicSectionCanvas::setShowStrataBands(bool show){m_showStrataBands=show;update();}
void SeismicSectionCanvas::setStrataBandAlpha(double alpha){m_strataBandAlpha=std::clamp(alpha,0.05,0.55);update();}
void SeismicSectionCanvas::paintHorizonOverlays(QPainter& painter,const QRect& viewport){
  if(!m_horizonsVisible||!hasData()||m_orientation!=SectionOrientation::Vertical)return;
  paintSectionHorizons(painter,viewport,m_horizons,[this](int column,double time){
    return QPointF(traceToPixelX(column),timeToPixelY(time));
  },m_secondaryHorizonsVisible,nullptr,true,m_showStrataBands,m_strataBandAlpha);
}
void SeismicSectionDockWidget::showHorizonConnections(){
  if(m_horizonOverlayToggle && !m_horizonVisibilityChosen)
    m_horizonOverlayToggle->setChecked(true);
}
void SeismicSectionDockWidget::setupHorizonOverlayControl(QWidget *toolbar){
  auto *button=new SectionHorizonButton(toolbar);toolbar->layout()->addWidget(button);
  m_horizonOverlayToggle=button;
  auto *secondaryButton=new SecondaryHorizonButton(toolbar);toolbar->layout()->addWidget(secondaryButton);
  m_secondaryHorizonToggle=secondaryButton;
  connect(button,&QToolButton::toggled,this,[this](bool on){
    m_horizonVisibilityChosen=true;
    if(m_canvas)m_canvas->setHorizonOverlaysVisible(on);
  });
  connect(secondaryButton,&QToolButton::toggled,this,[this](bool on){
    if(m_canvas)m_canvas->setSecondaryHorizonsVisible(on);
    if(!on)return;
    if(m_horizonOverlayToggle && !m_horizonOverlayToggle->isChecked())
      m_horizonOverlayToggle->setChecked(true);
    if(m_canvas && m_canvas->orientation()==SectionOrientation::Vertical &&
       m_canvas->horizonOverlays().secondaryCount()==0 &&
       m_volume && m_volume->IsLoaded() && m_sliceType!=SgySliceType::Time &&
       m_sliceIndex>=0 && m_taskService && !m_secondaryFetchAttempted){
      m_secondaryFetchAttempted=true;
      extractSliceAsync(m_sliceType,m_sliceIndex);
    }
  });
  // setupUi constructs the canvas after this toolbar. Defer only connection setup.
  QTimer::singleShot(0,this,[this,button=QPointer<SectionHorizonButton>(button),
                             secondaryButton=QPointer<SecondaryHorizonButton>(secondaryButton)]{
    if(!m_canvas || !button)return;
    const auto sync=[this,button,secondaryButton]{
      const bool vertical=m_canvas->orientation()==SectionOrientation::Vertical;
      button->setOverlayStatus(m_canvas->horizonOverlays(),vertical);
      button->setEnabled(vertical);
      if(secondaryButton){
        secondaryButton->setOverlayStatus(m_canvas->horizonOverlays(),vertical);
        secondaryButton->setEnabled(vertical);
      }
    };
    connect(m_canvas,&SeismicSectionCanvas::horizonOverlaysChanged,button,sync);
    sync();
  });
}
}
