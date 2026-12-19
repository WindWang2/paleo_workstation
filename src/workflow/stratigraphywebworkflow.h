// 层：功能
#pragma once
#include "domain/paleoexport.h"

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <functional>
#include <memory>

#include "domain/stratigraphywebtypes.h"

class PaleoTaskService;
class PaleoTask;
class PaleoProjectStore;

namespace metadata {
struct StratigraphyWebRecord;
}

class PALEO_DOMAIN_WORKFLOW_EXPORT StratigraphyWebWorkflow : public QObject {
  Q_OBJECT
public:
  explicit StratigraphyWebWorkflow(PaleoTaskService *tasks, QObject *parent = nullptr);
  ~StratigraphyWebWorkflow() override;

  void setProject(const QString &project, const QString &metaSqlitePath,
                  bool readOnly, PaleoProjectStore *projectStore = nullptr);
  void runClustering(const QList<qlonglong> &wellIds,
                     paleo::stratigraphy_web::ClusterMethod method,
                     int count, double sensitivity);
  void runSequence(const QList<qlonglong> &wellIds, qlonglong referenceWellId);
  void runCrosswell(const QList<qlonglong> &wellIds);
  bool isRunning() const;
  void cancel();
  metadata::StratigraphyWebRecord loadResult(const QString &interpretationId,
                                              const QString &revision,
                                              QString *error = nullptr) const;

signals:
  void busyChanged(bool busy);
  void statusChanged(const QString &message);
  void resultReady(const QJsonObject &payload);
  void documentChanged();

private:
  void start(const QString &title,
             const std::function<QJsonObject(PaleoTask *, const QString &)> &work);
  struct State;
  std::unique_ptr<State> d;
};
