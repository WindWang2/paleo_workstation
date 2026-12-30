// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "ui/paleodialog.h"
#include <QVariantMap>
class QListWidget;
class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
class PALEO_DOMAIN_UI_SEISMIC_EXPORT TimeDepthAlignmentDialog : public PaleoDialog {
  Q_OBJECT
public:
  explicit TimeDepthAlignmentDialog(const QVariantMap &options,QWidget *parent=nullptr);
  void setMessage(const QString &message);
signals:
  void saveRequested(const QVariantMap &selection);
  void interpretationRequested();
private:
  void updateSave();
  QListWidget *m_sources;
  QComboBox *m_unit,*m_type,*m_sign,*m_volume;
  QLineEdit *m_reference;
  QLabel *m_message;
  QPushButton *m_save;
  bool m_writable=false;
};
