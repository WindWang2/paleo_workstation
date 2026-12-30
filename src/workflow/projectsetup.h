// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include "../domain/projectsetup.h"
#include "../domain/result.h"
#include <QObject>
#include <QPointer>
#include <atomic>
#include <memory>
class FolderImportWorkflow;
class QgisProjectService;
class QgisLayerService;
class PaleoTaskService;
class PALEO_DOMAIN_WORKFLOW_EXPORT ProjectSetupWorkflow : public QObject
{
  Q_OBJECT
public:
  ProjectSetupWorkflow(QgisProjectService *project, FolderImportWorkflow *imports, QObject *parent = nullptr);
  ~ProjectSetupWorkflow() override;
  static ProjectSetupSources discover(const QString &root);
  static bool containsProject(const QString &root);
  static QString defaultProjectDirectory();
  static QString defaultProjectVolume();
  static bool checkProjectLocation(const QString &path, QString *error, const QString &sourceRoot = {},
                                   const QString &requiredRoot = {});
  void setRequiredProjectRoot(const QString &root) { m_requiredRoot = root; }
  QString requiredProjectRoot() const { return m_requiredRoot; }
  void scan(const ProjectSetupSources &sources);
  bool create(const QString &path, const ProjectSetupSources &sources, const ProjectSetupPreview &preview, QString *error);
  bool applySources(const ProjectSetupSources &sources, const ProjectSetupPreview &input, QString *error);
  bool hasPendingModelPublication() const;
  paleo::VoidResult retryPendingModelPublication();
  ProjectSetupSources currentSources() const;
  void setMapImportServices(QgisLayerService *layers, PaleoTaskService *tasks);
signals:
  void previewReady(const ProjectSetupPreview &preview);
  void projectHorizonsChanged();
  void finished(const QString &summary, bool success);
private:
  void importAreaSources(const ProjectSetupSources &sources, const ProjectSetupPreview &preview, quint64 session);
  void importCatalogSources(const ProjectSetupSources &sources, const ProjectSetupPreview &preview, quint64 session);
  void importMaps(const ProjectSetupSources &sources, const ProjectSetupPreview &preview,
                  quint64 session, const QString &summary, bool success, int group = 0);
  QPointer<QgisProjectService> m_project;
  QPointer<FolderImportWorkflow> m_imports;
  QPointer<QgisLayerService> m_mapLayers;
  QPointer<PaleoTaskService> m_mapTasks;
  std::shared_ptr<std::atomic_bool> m_stop;
  std::shared_ptr<std::atomic_bool> m_areaStop;
  QString m_requiredRoot;
  quint64 m_areaGeneration = 0;
  quint64 m_generation = 0;
};
