// 层：功能
#include "stratigraphyworkflow_state.h"
#include "stratigraphywebworkflow.h"
#include "stratigraphywebadapter.h"
#include "metadata/stratigraphywebstore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace {

const paleo::data::InterpretationBoundary *findBoundary(
    const paleo::data::InterpretationDocument &document, qlonglong wellId,
    const QString &boundaryId) {
  for (const auto &well : document.wells)
    if (well.wellId == wellId)
      for (const auto &boundary : well.boundaries)
        if (boundary.id == boundaryId.toStdString())
          return &boundary;
  return nullptr;
}

} // namespace

void StratigraphyWorkflow::bindWebWorkflow() {
  d->web.reset();
  d->web = std::make_unique<StratigraphyWebWorkflow>(d->tasks, this);
  connect(d->web.get(), &StratigraphyWebWorkflow::busyChanged, this,
          [this](bool busy) { emit busyChanged(busy); });
  connect(d->web.get(), &StratigraphyWebWorkflow::statusChanged, this,
          [this](const QString &message) { emit statusChanged(message); });
  connect(d->web.get(), &StratigraphyWebWorkflow::resultReady, this,
          [this](const QJsonObject &payload) {
            d->webResult = payload;
            emit webResultReady(payload);
          });
  connect(d->web.get(), &StratigraphyWebWorkflow::documentChanged, this, [this] {
    if (!d->project.isEmpty())
      setProject(d->project, d->readOnly);
  });
  if (!d->project.isEmpty())
    d->web->setProject(d->project,
                       d->project + QStringLiteral("/artifacts/metadata/project.sqlite"),
                       d->readOnly);
}

void StratigraphyWorkflow::runWebClustering(const QList<qlonglong> &wellIds,
                                            paleo::stratigraphy_web::ClusterMethod method,
                                            int count, double sensitivity) {
  if (d->dirty) {
    emit statusChanged(tr("请先保存当前人工修订，再运行 Web 聚类"));
    return;
  }
  if (d->web)
    d->web->runClustering(wellIds, method, count, sensitivity);
}

void StratigraphyWorkflow::runWebSequence(const QList<qlonglong> &wellIds,
                                          qlonglong referenceWellId) {
  if (d->dirty) {
    emit statusChanged(tr("请先保存当前人工修订，再运行 Web 层序"));
    return;
  }
  if (d->web)
    d->web->runSequence(wellIds, referenceWellId);
}

void StratigraphyWorkflow::runWebCrosswell(const QList<qlonglong> &wellIds) {
  if (d->dirty) {
    emit statusChanged(tr("请先保存当前人工修订，再运行 Web 连井"));
    return;
  }
  if (d->web)
    d->web->runCrosswell(wellIds);
}

bool StratigraphyWorkflow::isWebRunning() const {
  return d->web && d->web->isRunning();
}

QJsonObject StratigraphyWorkflow::webResult() const {
  return d->webResult;
}

metadata::StratigraphyWebRecord StratigraphyWorkflow::loadWebResult(
    const QString &interpretationId, const QString &revision, QString *error) const {
  if (!d->web)
    return {};
  return d->web->loadResult(interpretationId, revision, error);
}

paleo::data::InterpretationClustering StratigraphyWorkflow::previewWebClustering(
    const QList<qlonglong> &wellIds, paleo::stratigraphy_web::ClusterMethod method,
    int count, double sensitivity) {
  if (!canEdit())
    return {};
  try {
    auto preview = d->document;
    const std::vector<long long> ids(wellIds.begin(), wellIds.end());
    // 聚类是流程第一步，不依赖加载/划分状态：直接从数据服务捕获曲线输入，
    // 覆写到预览副本——文档未加载的井也能聚；已有解释的井保留旋回证据。
    {
      paleo::data::DataService service;
      std::string openError;
      bool opened = service.openProjectReadOnly(d->path.toStdString(), openError);
      if (!opened) {
        // 只读打开在 WAL/锁场景可能失败——回退读写打开（捕获本身不写库），
        // 并把真实情况显式报出，不再静默跳过。
        const std::string roError = openError;
        openError.clear();
        opened = service.openProject(d->path.toStdString(), openError);
        if (!opened)
          emit statusChanged(tr("无法打开工区数据存储：%1；只读打开也失败：%2")
                                 .arg(QString::fromStdString(openError))
                                 .arg(QString::fromStdString(roError)));
      }
      if (opened) {
        // 逐井隔离捕获：captureCorrelationInputs 是全有或全无的——一口无资料
        // 井会让整批失败；逐井 capture 让坏井跳过、好井照聚。
        std::vector<paleo::data::CorrelationWellInput> capturedInputs;
        QStringList failedWells;
        for (long long id : ids) {
          const auto onePlan = paleo::stratigraphy::planQuickInputs(service, {id}, d->preferred);
          paleo::data::CorrelationInputSnapshot one;
          std::string captureError;
          if (service.captureCorrelationInputs(onePlan.request, one, captureError, {})) {
            for (auto &w : one.wells)
              capturedInputs.push_back(std::move(w));
          } else {
            QString name = QString::number(id);
            for (const auto &summary : onePlan.wellSummaries)
              if (summary.wellId == id)
                name = QString::fromStdString(summary.name);
            failedWells.append(name + QStringLiteral("(") +
                               QString::fromStdString(captureError).left(40) + QStringLiteral(")"));
          }
        }
        d->lastCaptureFailures = failedWells;
        {
          for (const auto &input : capturedInputs) {
            auto found = std::find_if(preview.wells.begin(), preview.wells.end(),
                [&](const auto &w) { return w.wellId == input.wellId; });
            if (found != preview.wells.end())
              found->input = input;
            else {
              paleo::data::WellInterpretation well;
              well.wellId = input.wellId;
              well.input = input;
              preview.wells.push_back(std::move(well));
            }
          }
        }
      }
    }
    const auto runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    // 证据为空时给出可操作提示，而非裸抛矩阵错误——引导用户排查资料。
    {
      size_t usable = 0;
      for (const auto &well : preview.wells)
        for (long long id : ids)
          if (well.wellId == id && !well.input.log.axis.empty())
            ++usable;
      if (usable < 2) {
        QString detail;
        if (!d->lastCaptureFailures.isEmpty())
          detail = tr("；捕获失败：") + d->lastCaptureFailures.join(tr("、")).left(200);
        emit statusChanged(tr("可聚类的井不足（%1 口有曲线资料，至少需要 2 口）——请检查所选井是否已导入测井曲线%2").arg(usable).arg(detail));
        return {};
      }
    }
    paleo::stratigraphy_web::computeClustering(preview, ids, method, count,
                                               sensitivity, runId);
    return preview.clusterings.back();
  } catch (const std::exception &error) {
    emit statusChanged(QString::fromUtf8(error.what()));
    return {};
  }
}

QPair<double, double> StratigraphyWorkflow::boundaryDragRange(
    qlonglong wellId, const QString &boundaryId) const {
  const auto *boundary = findBoundary(d->document, wellId, boundaryId);
  if (!boundary || !std::isfinite(boundary->md))
    return {};
  std::vector<double> depths;
  for (const auto &well : d->document.wells)
    if (well.wellId == wellId)
      for (const auto &candidate : well.boundaries)
        if (std::isfinite(candidate.md) && !candidate.role.starts_with("candidate:"))
          depths.push_back(candidate.md);
  std::sort(depths.begin(), depths.end());
  depths.erase(std::unique(depths.begin(), depths.end()), depths.end());
  double lower = boundary->md - 1000.0;
  double upper = boundary->md + 1000.0;
  for (double depth : depths) {
    if (depth < boundary->md)
      lower = std::max(lower, depth);
    else if (depth > boundary->md)
      upper = std::min(upper, depth);
  }
  return {lower + 2.0, upper - 2.0};
}

void StratigraphyWorkflow::moveBoundaryWithSnap(qlonglong wellId,
                                                const QString &boundaryId,
                                                double md, bool freePlacement) {
  double finalDepth = md;
  if (!freePlacement) {
    const auto *boundary = findBoundary(d->document, wellId, boundaryId);
    if (boundary) {
      const auto evidence = QJsonDocument::fromJson(
          QByteArray::fromStdString(boundary->evidenceJson)).object();
      const auto alternatives = evidence.value("alternatives").toArray();
      double bestDistance = 6.0;
      double bestProbability = -1.0;
      for (const auto &value : alternatives) {
        const auto candidate = value.toObject();
        const double depth = candidate.value("depth").toDouble();
        const double probability = candidate.value("probability").toDouble();
        const double distance = std::abs(depth - md);
        if (distance <= bestDistance + 1e-9 &&
            (distance < bestDistance - 1e-9 ||
             (std::abs(distance - bestDistance) <= 1e-9 &&
              probability > bestProbability))) {
          bestDistance = distance;
          bestProbability = probability;
          finalDepth = depth;
        }
      }
    }
  }
  const auto range = boundaryDragRange(wellId, boundaryId);
  if (range.second > range.first)
    finalDepth = std::clamp(finalDepth, range.first, range.second);
  moveBoundary(wellId, boundaryId, finalDepth);
}
