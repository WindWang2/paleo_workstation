// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QWidget>
class OfficePreviewSession;
class PaleoTaskService;
class QLabel;
class QPushButton;
class WebViewPanel;

class PALEO_DOMAIN_UI_WORKSPACE_EXPORT OfficePreviewWidget : public QWidget
{
  Q_OBJECT
public:
  explicit OfficePreviewWidget(const QString &path,
                               const QString &expectedSha = {},
                               QWidget *parent = nullptr,
                               PaleoTaskService *tasks = nullptr, const QString &projectDir = {});
  ~OfficePreviewWidget() override;
  void showMessage(const QString &text, bool error = false);
signals:
  void editSaved(const QString &path);
  void previewClosed();
private:
  void open();
  QString m_path, m_sha, m_projectDir;
  OfficePreviewSession *m_session;
  WebViewPanel *m_web;
  QLabel *m_status;
  QPushButton *m_retry;
  bool m_statusIsError = false;
};
