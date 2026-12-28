// 层：组装根
#pragma once

#include "../../services/host/ipaleofeatureplugin.h"
#include "../../ui/host/iprojectsaveparticipant.h"

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QVector>

#include <memory>
#include <unordered_map>

class QWidget;
class StratigraphyPage;
class StratigraphyWorkflow;

namespace paleo::app::plugins {

// Runtime feature plugin owning the Stratigraphy & Well-Correlation domain
// (StratigraphyWorkflow, StratigraphyPage, StratigraphyCorrView, and edit/export services).
class StratigraphyFeaturePlugin final : public QObject, public paleo::host::IPaleoFeaturePlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID PALEO_FEATURE_PLUGIN_IID)
  Q_INTERFACES(paleo::host::IPaleoFeaturePlugin)

public:
  explicit StratigraphyFeaturePlugin(QObject *parent = nullptr);
  ~StratigraphyFeaturePlugin() override;

  QString pluginId() const override;
  QString displayName() const override;
  QStringList dependsOn() const override;
  paleo::host::PluginShellDeclaration shellDeclaration() const override;

  paleo::VoidResult initialize(paleo::host::IPaleoAppContext &app) override;
  paleo::VoidResult attachWindow(paleo::host::IPaleoShellHost &shell) override;
  void detachWindow(paleo::host::IPaleoShellHost &shell) override;
  void shutdown() override;

private:
  class SaveParticipant final : public paleo::host::IProjectSaveParticipant {
  public:
    explicit SaveParticipant(QPointer<StratigraphyWorkflow> wf);
    bool isBusy() const override;
    QString busyWarningTitle() const override;
    QString busyWarningText() const override;
    bool hasUnsavedChanges() const override;
    bool savePendingChanges(QString *error) override;

  private:
    QPointer<StratigraphyWorkflow> m_workflow;
  };

  struct WindowAttachment {
    QPointer<StratigraphyPage> page;
    std::unique_ptr<SaveParticipant> saveParticipant;
    QVector<int> shellHookHandles;
    QVector<QMetaObject::Connection> connections;
    bool registeredViewFactory = false;
  };

  paleo::host::IPaleoAppContext *m_app = nullptr;
  QPointer<StratigraphyWorkflow> m_workflow;
  QVector<int> m_appHookHandles;
  QVector<QMetaObject::Connection> m_appConnections;
  bool m_projectReadOnly = false;
  std::unordered_map<QWidget *, WindowAttachment> m_attachments;
};

} // namespace paleo::app::plugins
