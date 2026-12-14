// 层：功能
#include "vdbexchangeworkflow.h"

#include "../services/vdbgateway.h"

#include <QPointer>
#include <QSet>

#include <memory>

namespace paleo::vdb {

VdbError VdbExchangeWorkflow::catalogIdentity(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                              VdbCatalogSnapshot *snapshot) {
  VdbError error = gateway.authenticate();
  if (!error.has()) error = gateway.localUser(&snapshot->loginName);
  if (!error.has()) error = gateway.sources(&snapshot->sources);
  if (!error.has()) error = gateway.packages(1, 100, settings.software, &snapshot->packages);
  if (!error.has()) error = gateway.workAreas(1, 100, &snapshot->workAreas);
  return error;
}

VdbError VdbExchangeWorkflow::catalogDatasets(VdbGateway &gateway, bool upload, const QString &packageId,
                                              QVector<VdbDataset> *out) {
  return gateway.datasets(upload, packageId, out);
}

VdbError VdbExchangeWorkflow::catalogObjects(VdbGateway &gateway, const QString &bot, QVector<VdbChoice> *out) {
  return gateway.objects(bot, 1, 100, {}, out);
}

VdbError VdbExchangeWorkflow::catalogCoordinateSystems(VdbGateway &gateway, QVector<VdbCrs> *out) {
  return gateway.coordinateSystems(true, 1, 100, {}, out);
}

VdbError VdbExchangeWorkflow::catalogRelatedSoftware(VdbGateway &gateway, QVector<VdbChoice> *out) {
  return gateway.relatedSoftware(out);
}

VdbError VdbExchangeWorkflow::catalogReceivers(VdbGateway &gateway, QStringList *out) {
  return gateway.receivers(out);
}

VdbError VdbExchangeWorkflow::readCatalogSnapshot(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                                  VdbCatalogSnapshot *snapshot) {
  VdbError error = catalogIdentity(gateway, settings, snapshot);
  if (!error.has()) error = catalogDatasets(gateway, false, snapshot->lastSelection.package, &snapshot->datasets);
  // 上传侧的目录也留在快照里：上传页左栏的名字、授权情况都看它。
  if (!error.has())
    error = catalogDatasets(gateway, true, snapshot->lastSelection.package, &snapshot->uploadDatasets);
  QStringList bots;
  for (const auto &dataset : snapshot->datasets)
    if (!dataset.bot.isEmpty() && !bots.contains(dataset.bot)) bots.append(dataset.bot);
  for (const auto &dataset : snapshot->uploadDatasets)
    if (!dataset.bot.isEmpty() && !bots.contains(dataset.bot)) bots.append(dataset.bot);
  QSet<QString> seenObjects;
  for (const auto &bot : bots) {
    QVector<VdbChoice> rows;
    error = catalogObjects(gateway, bot, &rows);
    if (error.has()) break;
    for (const auto &row : rows) {
      const QString key = row.id.isEmpty() ? row.code + QLatin1Char('/') + row.name : row.id;
      if (seenObjects.contains(key)) continue;
      seenObjects.insert(key);
      snapshot->objects.append(row);
    }
  }
  if (!error.has()) error = catalogCoordinateSystems(gateway, &snapshot->coordinateSystems);
  if (error.has()) return error;
  // 上传页头的两份名单拿不到不算目录失败（下载不靠它们）：原因记在快照里，由上传页照实说。
  error = catalogRelatedSoftware(gateway, &snapshot->relatedSoftware);
  if (!error.has()) error = catalogReceivers(gateway, &snapshot->receivers);
  if (error.has()) {
    snapshot->directDeliveryError = error;
    snapshot->relatedSoftware.clear();
    snapshot->receivers.clear();
  }
  return {};
}

qint64 VdbExchangeWorkflow::applySettings(const VdbConnectionSettings &settings, bool save,
    const std::function<void(const VdbError &, const VdbCatalogSnapshot &)> &done) {
  QString validationError;
  if (!validateVdbConnectionSettings(settings, &validationError)) {
    const VdbError error{VdbErrorKind::Configuration, validationError};
    if (done) done(error, {});
    return 0;
  }
  auto snapshot = std::make_shared<VdbCatalogSnapshot>();
  snapshot->lastSelection = loadVdbLastSelection();
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, snapshot](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        const auto previous = gateway.settings();
        gateway.applySettings(settings);
        const auto error = alive->readCatalogSnapshot(gateway, settings, snapshot.get());
        gateway.applySettings(previous);
        return error;
      },
      [alive, settings, save, snapshot, done](const VdbError &error) {
        if (!alive) return;
        if (!error.has() && save) {
          saveVdbConnectionSettings(settings);
          alive->m_settings = settings;
          if (alive->m_engine) alive->m_engine->applySettings(settings);
          emit alive->settingsChanged();
        }
        if (done) done(error, *snapshot);
      });
  if (id <= 0 && done) done({VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")}, *snapshot);
  return id;
}

qint64 VdbExchangeWorkflow::loadCatalog(
    const std::function<void(const VdbCatalogSnapshot &, const VdbError &)> &done) {
  auto snapshot = std::make_shared<VdbCatalogSnapshot>();
  snapshot->lastSelection = loadVdbLastSelection();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, snapshot](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->readCatalogSnapshot(gateway, settings, snapshot.get());
      },
      [alive, done, snapshot](const VdbError &error) {
        if (alive && done) done(*snapshot, error);
      });
  if (id <= 0 && done) done(*snapshot, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

VdbError VdbExchangeWorkflow::resourcePage(VdbGateway &gateway, const VdbResourceQuery &query,
                                           QVector<VdbResource> *out, qint64 *total) {
  return gateway.resources(query, out, total);
}

qint64 VdbExchangeWorkflow::loadResources(const VdbResourceQuery &query,
    const std::function<void(const QVector<VdbResource> &, qint64, const VdbError &)> &done) {
  if (query.bot.trimmed().isEmpty() || query.typeIds.isEmpty()) {
    if (done) done({}, -1, {VdbErrorKind::InvalidInput, QStringLiteral("VDB resource query needs bot and typeIds")});
    return 0;
  }
  auto resources = std::make_shared<QVector<VdbResource>>();
  auto total = std::make_shared<qint64>(-1);
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, query, resources, total](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->resourcePage(gateway, query, resources.get(), total.get());
      },
      [alive, done, resources, total](const VdbError &error) {
        if (alive && done) done(*resources, *total, error);
      });
  if (id <= 0 && done)
    done(*resources, -1, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

} // namespace paleo::vdb
