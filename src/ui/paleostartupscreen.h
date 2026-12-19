// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QWidget>

class QLabel;

// Startup presentation only. The composition root supplies real loading stages.
class PALEO_SHELL_EXPORT PaleoStartupScreen : public QWidget
{
  Q_OBJECT
public:
  explicit PaleoStartupScreen();
  void setStage(const QString &text);

private:
  QLabel *m_stage = nullptr;
};
