// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include "../services/previewdoc_types.h"
#include "../domain/wellcompositemodel.h"
#include <QObject>
#include <QPointer>
#include <atomic>
#include <memory>
class QTemporaryDir;
class PaleoTaskService;
namespace paleo::document {class DocumentSession;}

struct XmlPreviewData {
  WellComposite::ComprehensiveWellData chart;
  WorkbookPreview table;
  bool chartOk = false;
  QString chartError;
  QString interpretationSummary;
};
Q_DECLARE_METATYPE(XmlPreviewData)

class PALEO_DOMAIN_WORKFLOW_EXPORT XmlPreviewSession : public QObject {
  Q_OBJECT
public:
  explicit XmlPreviewSession(QObject *parent = nullptr) : QObject(parent) {}
  ~XmlPreviewSession() override {
    if (m_verificationCancelled)
      m_verificationCancelled->store(true);
  }
  void setTaskService(PaleoTaskService *tasks) { m_tasks = tasks; }
  void setDocumentSession(paleo::document::DocumentSession *session,const QString &wellId);
  void open(const QString &path, const QString &expectedSha = QString(),
            const QString &modelProject = QString(), qlonglong modelSource = 0,
            qlonglong modelWell = 0, bool readOnly = false);
  // 只按数据基座井号读取井道图，不读源文件。在任务池里跑，不占用界面线程。
  void openModelWell(const QString &modelProject, qlonglong modelWell, const QString &wellName);
signals:
  void ready(const XmlPreviewData &data);
private:
  PaleoTaskService *m_tasks = nullptr;
  QPointer<paleo::document::DocumentSession> m_document;
  QMetaObject::Connection m_documentConn;
  QString m_wellId;
  std::shared_ptr<QTemporaryDir> m_directory;
  std::shared_ptr<std::atomic_bool> m_verificationCancelled;
  quint64 m_generation = 0;
  quint64 m_activeRequest = 0;
};
