// 层：视图
#pragma once
#include "../../services/stratigraphyexport.h"
#include <QWidget>
class StratigraphyResultPlot:public QWidget {
public:
 using QWidget::QWidget;
 const paleo::data::InterpretationSeries* series=nullptr;
protected:
 void paintEvent(QPaintEvent*) override;
};
