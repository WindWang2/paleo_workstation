// 层：视图
#pragma once
#include "domain/horizonhierarchy.h"
#include "domain/seismic/sectionhorizons.h"
#include "ui/paleotheme_tokens.h"
#include "sectionhorizonbands.h"
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <functional>

namespace seismic {
// Pure drawing: time/column conversion comes from the owning view's existing axes.
inline void paintSectionHorizons(QPainter& painter,const QRectF& clip,const SectionHorizons& overlay,
                                 const std::function<QPointF(int,double)>& pixelAt,
                                 bool showSecondary=false,const QSet<QString>* hiddenIds=nullptr,
                                 bool showPrimary=true,bool showBands=true,double bandAlpha=0.22){
  painter.save();painter.setClipRect(clip,Qt::IntersectClip);painter.setRenderHint(QPainter::Antialiasing);
  const auto& ink=PaleoTheme::tokens(PaleoTheme::Theme::Light);
  auto font=PaleoTheme::bodyFont();font.setPointSize(PaleoTheme::tokens().labelPt);painter.setFont(font);
  QVector<QRectF> labels;
  QVector<HorizonBandLabel> bandLabels;
  if(showBands)paintSectionHorizonBands(painter,clip,overlay,pixelAt,bandLabels,bandAlpha);
  const auto paintCurve=[&](const SectionHorizonCurve& curve,bool secondary){
    QPainterPath path;bool connected=false,haveLabel=false;QPointF anchor;
    for(size_t col=0;col<curve.timesMs.size();++col){
      const double time=curve.timesMs[col];
      if(!std::isfinite(time)){connected=false;continue;}
      const auto point=pixelAt(int(col),time);
      if(!std::isfinite(point.x())||!std::isfinite(point.y())){connected=false;continue;}
      if(connected)path.lineTo(point);else path.moveTo(point);
      connected=true;
      if(!haveLabel&&clip.contains(point)){anchor=point;haveLabel=true;}
    }
    const QString colorKey=secondary&&!curve.parentInterval.isEmpty()?curve.parentInterval:curve.name;
    auto color=PaleoTheme::sectionHorizonColor(colorKey);
    if(secondary)color.setAlphaF(.85f);
    QPen line(color,secondary?1.0:1.6,secondary?Qt::DashLine:Qt::SolidLine);
    line.setCosmetic(true);
    auto halo=line;halo.setStyle(Qt::SolidLine);
    auto paper=ink.onPrimary;paper.setAlphaF(secondary?.50f:.65f);halo.setColor(paper);
    halo.setWidthF(line.widthF()+(secondary?0.8:1.0));
    painter.strokePath(path,halo);painter.strokePath(path,line);
    if(!haveLabel)return;
    const QString rawLabel=secondary?paleo::horizon::shortHorizonDisplayName(curve.name):curve.name;
    const auto text=painter.fontMetrics().elidedText(rawLabel,Qt::ElideRight,std::max(1,int(clip.width()/2)));
    const double width=painter.fontMetrics().horizontalAdvance(text)+6,height=painter.fontMetrics().height()+2;
    const double left=std::clamp(anchor.x()+4,clip.left(),std::max(clip.left(),clip.right()-width));
    QRectF badge(left,std::clamp(anchor.y()-height,clip.top(),std::max(clip.top(),clip.bottom()-height)),width,height);
    if(std::any_of(labels.begin(),labels.end(),[&](const auto& other){return other.intersects(badge);}))return;
    labels.append(badge);
    auto pill=ink.surface;if(secondary)pill.setAlphaF(.82f);
    painter.fillRect(badge,pill);
    painter.setPen(secondary?ink.textMuted:ink.text);
    painter.drawText(badge,Qt::AlignCenter,text);
  };
  // 先绘制一级层位并优先占用标注位，避免二级细虚线标签遮挡一级主界线。
  if(showPrimary){
    for(const auto& curve:overlay.curves){
      if(curve.level!=2&&(!hiddenIds||!hiddenIds->contains(curve.id)))paintCurve(curve,false);
    }
  }
  if(showSecondary){
    for(const auto& curve:overlay.curves){
      if(curve.level==2&&(!hiddenIds||!hiddenIds->contains(curve.id)))paintCurve(curve,true);
    }
  }
  if(showBands)paintSectionHorizonBandLabels(painter,bandLabels,labels);
  painter.restore();
}
}
