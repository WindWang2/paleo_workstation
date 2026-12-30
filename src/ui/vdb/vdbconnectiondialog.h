// 层：视图
#pragma once
#include "../paleodialog.h"
#include "../../domain/vdbtypes.h"
namespace paleo::vdb { class VdbExchangeWorkflow; }
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class VdbConnectionDialog : public PaleoDialog {
  Q_OBJECT
public:
  VdbConnectionDialog(const paleo::vdb::VdbConnectionSettings &settings, QWidget *parent = nullptr);
  paleo::vdb::VdbConnectionSettings settings() const;
  void setBusy(bool busy);
  void showError(const QString &error);
  void showVerified(const QString &summary);
signals:
  void applyRequested(bool save);
private:
  void applyPreset(int index);
  void syncTlsFieldsState();
  void reject() override;
  void closeEvent(QCloseEvent *event) override;
  QComboBox *m_environment = nullptr;
  QLineEdit *m_software = nullptr;
  QLineEdit *m_softwareVersion = nullptr;
  QLineEdit *m_baseUrl = nullptr;
  QLineEdit *m_trustAnchor = nullptr;
  QPushButton *m_trustAnchorBrowse = nullptr;
  QLineEdit *m_intermediateCa = nullptr;
  QPushButton *m_intermediateCaBrowse = nullptr;
  QSpinBox *m_helperPort = nullptr;
  QSpinBox *m_timeout = nullptr;
  QCheckBox *m_entryEnabled = nullptr;
  QLabel *m_error = nullptr;
  QPushButton *m_verify = nullptr;
  QPushButton *m_save = nullptr;
  bool m_busy = false;
};
void openVdbConnectionDialog(paleo::vdb::VdbExchangeWorkflow *workflow, QWidget *parent);
