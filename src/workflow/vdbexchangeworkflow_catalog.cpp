// 层：功能
#include "vdbexchangeworkflow.h"

#include "../services/vdbgateway.h"

#include <QPointer>
#include <QSet>

#include <algorithm>
#include <memory>

namespace paleo::vdb {
namespace {

void flattenDeptUsers(const QVector<VdbDeptNode> &nodes, QSet<QString> &seen, QStringList &out) {
  for (const VdbDeptNode &node : nodes) {
    for (const VdbDeptUser &user : node.users) {
      if (!user.username.isEmpty() && !seen.contains(user.username)) {
        seen.insert(user.username);
        out.append(user.username);
      }
    }
    flattenDeptUsers(node.children, seen, out);
  }
}

VdbDeptNode fallbackDeptTree(const QStringList &usernames) {
  VdbDeptNode root;
  root.id = QStringLiteral("default");
  root.name = QStringLiteral("默认组织");
  for (const QString &name : usernames) {
    if (name.isEmpty()) continue;
    root.users.append({name, name, name, root.id});
  }
  return root;
}

} // namespace

VdbError VdbExchangeWorkflow::catalogIdentity(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                              VdbCatalogSnapshot *snapshot) {
  snapshot->currentSoftware = settings.software.trimmed();
  VdbError error = gateway.authenticate();
  if (!error.has()) {
    const VdbError userErr = gateway.localUser(&snapshot->loginName);
    // 本机取票代理未提供 V2.2 /decryptTicket（HTTP 404/405）时保留空用户名，
    // 继续由随后的 sources/workAreas 实连校验鉴权有效性；其余错误仍照常阻断。
    if (userErr.has() && !(userErr.kind == VdbErrorKind::Network &&
                           (userErr.httpStatus == 404 || userErr.httpStatus == 405))) {
      error = userErr;
    } else if (userErr.has()) {
      snapshot->loginName.clear();
    }
  }
  if (!error.has()) error = gateway.sources(&snapshot->sources);
  if (!error.has()) error = catalogWorkAreas(gateway, QString(), &snapshot->workAreas);
  return error;
}

VdbError VdbExchangeWorkflow::catalogPackages(VdbGateway &gateway, int current, int size, const QString &software,
                                              const QString &creator, QVector<VdbPackage> *out, qint64 *total) {
  return gateway.packages(current, size, software, creator, out, total);
}

VdbError VdbExchangeWorkflow::catalogProjects(VdbGateway &gateway, int current, int size, const QString &name,
                                              QVector<VdbProject> *out, qint64 *total) {
  return gateway.projects(current, size, name, out, total);
}

VdbError VdbExchangeWorkflow::catalogWorkAreas(VdbGateway &gateway, const QString &keyword, QVector<VdbChoice> *out) {
  return gateway.workAreas(1, 100, keyword, out);
}

VdbError VdbExchangeWorkflow::catalogDatasets(VdbGateway &gateway, bool upload, const QString &packageId,
                                              QVector<VdbDataset> *out) {
  return gateway.datasets(upload, packageId, out);
}

VdbError VdbExchangeWorkflow::catalogDatasetsForSoftware(VdbGateway &gateway, bool upload, const QString &packageId,
                                                         const QString &relatedSoftwareId, QVector<VdbDataset> *out) {
  if (relatedSoftwareId.isEmpty()) return catalogDatasets(gateway, upload, packageId, out);
  return gateway.datasets(upload, packageId, relatedSoftwareId, out);
}

VdbError VdbExchangeWorkflow::catalogObjects(VdbGateway &gateway, const QString &bot, QVector<VdbChoice> *out) {
  return gateway.objects(bot, 1, 100, {}, out);
}

VdbError VdbExchangeWorkflow::catalogObjectsFor(VdbGateway &gateway, const QString &bot, const QString &projectId,
                                                const QString &keyword, QVector<VdbChoice> *out) {
  if (projectId.isEmpty() && keyword.isEmpty()) return catalogObjects(gateway, bot, out);
  return gateway.objects(bot, 1, 100, projectId, keyword, out);
}

VdbError VdbExchangeWorkflow::catalogCoordinateSystems(VdbGateway &gateway, QVector<VdbCrs> *out) {
  return gateway.coordinateSystems(false, 1, 100, {}, out);
}

VdbError VdbExchangeWorkflow::catalogCoordinateSystemsQuery(VdbGateway &gateway, bool byCode, const QString &keyword,
                                                            QVector<VdbCrs> *out) {
  if (!byCode && keyword.isEmpty()) return catalogCoordinateSystems(gateway, out);
  return gateway.coordinateSystems(byCode, 1, 100, keyword, out);
}

VdbError VdbExchangeWorkflow::catalogRelatedSoftware(VdbGateway &gateway, QVector<VdbChoice> *out) {
  return gateway.relatedSoftware(out);
}

VdbError VdbExchangeWorkflow::catalogReceivers(VdbGateway &gateway, QStringList *out) {
  return gateway.receivers(out);
}

VdbError VdbExchangeWorkflow::catalogDeptTree(VdbGateway &gateway, QVector<VdbDeptNode> *out) {
  return gateway.deptTree(out);
}

VdbError VdbExchangeWorkflow::readCatalogSnapshot(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                                  VdbCatalogSnapshot *snapshot) {
  VdbError error = catalogIdentity(gateway, settings, snapshot);
  if (error.has()) return error;
  // 按视频 1 读取默认第 1 页（每页 15 条）数据上传记录；若测试假平台没提供则不阻断。
  if (snapshot->packages.isEmpty()) {
    const VdbError pkgErr = catalogPackages(gateway, 1, 15, QString(), QString(),
                                            &snapshot->packages, &snapshot->packagesTotal);
    if (pkgErr.has() &&
        (pkgErr.kind == VdbErrorKind::Authentication || pkgErr.kind == VdbErrorKind::Network))
      return pkgErr;
  }
  if (snapshot->projects.isEmpty()) {
    QVector<VdbProject> projects;
    if (!catalogProjects(gateway, 1, 100, QString(), &projects, nullptr).has())
      snapshot->projects = std::move(projects);
  }
  QString packageId = snapshot->lastSelection.package;
  if (!snapshot->packages.isEmpty()) {
    const bool hasLast = !packageId.isEmpty() && std::any_of(snapshot->packages.cbegin(), snapshot->packages.cend(),
                                                             [&](const VdbPackage &p) { return p.id == packageId; });
    if (!hasLast) packageId = snapshot->packages.first().id;
  }
  error = catalogDatasets(gateway, false, packageId, &snapshot->datasets);
  // 上传侧的目录也留在快照里：上传页左栏的名字、授权情况都看它。
  if (!error.has())
    error = catalogDatasets(gateway, true, {}, &snapshot->uploadDatasets);
  QStringList bots;
  const auto collectBots = [&bots](const QVector<VdbDataset> &list) {
    for (const auto &dataset : list) {
      if (!dataset.bot.isEmpty() && !bots.contains(dataset.bot)) bots.append(dataset.bot);
      for (const QString &b : dataset.bots)
        if (!b.isEmpty() && !bots.contains(b)) bots.append(b);
    }
  };
  collectBots(snapshot->datasets);
  collectBots(snapshot->uploadDatasets);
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
  if (!error.has()) {
    VdbError treeErr = catalogDeptTree(gateway, &snapshot->deptTree);
    if (!treeErr.has() && !snapshot->deptTree.isEmpty()) {
      QSet<QString> seen;
      flattenDeptUsers(snapshot->deptTree, seen, snapshot->receivers);
    } else {
      error = catalogReceivers(gateway, &snapshot->receivers);
      if (!error.has() && !snapshot->receivers.isEmpty())
        snapshot->deptTree = {fallbackDeptTree(snapshot->receivers)};
    }
  }
  if (error.has()) {
    snapshot->directDeliveryError = error;
    snapshot->relatedSoftware.clear();
    snapshot->deptTree.clear();
    snapshot->receivers.clear();
  }
  return {};
}

qint64 VdbExchangeWorkflow::applySettings(const VdbConnectionSettings &settings, bool save,
    const std::function<void(const VdbError &, const VdbCatalogSnapshot &)> &done) {
  const paleo::VoidResult validation = validateVdbConnectionSettings(settings);
  if (!validation) {
    const VdbError error{VdbErrorKind::Configuration, validation.message()};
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
          alive->notifySettingsChanged();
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

qint64 VdbExchangeWorkflow::loadPackages(int current, int size, const QString &software, const QString &creator,
    const std::function<void(const QVector<VdbPackage> &, qint64, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbPackage>>();
  auto total = std::make_shared<qint64>(0);
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, current, size, software, creator, rows, total](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->catalogPackages(gateway, current, size, software, creator, rows.get(), total.get());
      },
      [alive, done, rows, total](const VdbError &error) {
        if (alive && done) done(*rows, *total, error);
      });
  if (id <= 0 && done) done(*rows, 0, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadDatasets(bool upload, const QString &packageId, const QString &relatedSoftwareId,
    const std::function<void(const QVector<VdbDataset> &, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbDataset>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, upload, packageId, relatedSoftwareId, rows](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->catalogDatasetsForSoftware(gateway, upload, packageId, relatedSoftwareId, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadObjects(const QString &bot, const QString &projectId, const QString &keyword,
    const std::function<void(const QVector<VdbChoice> &, const VdbError &)> &done) {
  if (bot.trimmed().isEmpty()) {
    if (done) done({}, {});
    return 0;
  }
  auto rows = std::make_shared<QVector<VdbChoice>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, bot, projectId, keyword, rows](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->catalogObjectsFor(gateway, bot, projectId, keyword, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::loadWorkAreas(const QString &keyword,
    const std::function<void(const QVector<VdbChoice> &, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbChoice>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, keyword, rows](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->catalogWorkAreas(gateway, keyword, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
  return id;
}

qint64 VdbExchangeWorkflow::searchCoordinateSystems(bool byCode, const QString &keyword,
    const std::function<void(const QVector<VdbCrs> &, const VdbError &)> &done) {
  auto rows = std::make_shared<QVector<VdbCrs>>();
  const auto settings = m_settings;
  const auto alive = QPointer<VdbExchangeWorkflow>(this);
  const qint64 id = postTrackedJob(VdbLane::Interactive,
      [alive, settings, byCode, keyword, rows](VdbGateway &gateway, const VdbJobContext &) {
        if (!alive) return VdbError{VdbErrorKind::Configuration, QStringLiteral("VDB workflow is closed")};
        gateway.applySettings(settings);
        return alive->catalogCoordinateSystemsQuery(gateway, byCode, keyword, rows.get());
      },
      [alive, done, rows](const VdbError &error) {
        if (alive && done) done(*rows, error);
      });
  if (id <= 0 && done) done(*rows, {VdbErrorKind::Configuration, tr("VDB 引擎未接受作业")});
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
