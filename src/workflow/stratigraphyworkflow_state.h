// 层：功能
#pragma once
#include "stratigraphyworkflow.h"
#include "../services/paleotaskservice.h"
#include <paleo_stratigraphy/quick_workflow.h>
#include <QPointer>

class StratigraphyWebWorkflow;

struct StratigraphyWorkflow::State {
  PaleoTaskService *tasks = nullptr;
  QPointer<PaleoTask> task;
  QString path;
  QString project;
  quint64 generation = 0;
  bool readOnly = false;
  bool dirty = false;
  quint64 revision = 0;
  quint64 savedRevision = 0;
  quint64 nextRevision = 0;
  QString documentError; // #828：打开工程读取解释失败的原因（空 = 无失败）
  QList<StratigraphyWell> wells;
  paleo::data::InterpretationDocument document;
  paleo::data::CorrelationInputRequest preferred;
  QStringList lastCaptureFailures;
  bool previewRunning = false; // 聚类预览同步捕获循环的重入闸
  struct Geometry {
    struct Well {
      long long id;
      std::vector<paleo::data::InterpretationBoundary> boundaries;
      std::vector<paleo::data::InterpretationCycle> cycles;
      std::vector<std::string> warnings;
      std::vector<std::pair<std::string, std::string>> seriesStates;
    };
    std::vector<Well> wells;
    // crosswell-links/v1: document-level persistent links ride the same
    // undo/redo snapshots as the well geometry they reference.
    std::vector<paleo::data::InterpretationLink> links;
    quint64 revision = 0;
  };
  std::vector<Geometry> history;
  std::vector<Geometry> future;
  std::unique_ptr<StratigraphyWebWorkflow> web;
  QJsonObject webResult;
  Geometry geometry() const;
  void restore(const Geometry &state);
  void markSaved() {
    savedRevision = revision;
    dirty = false;
  }
  void advanceRevision() {
    revision = ++nextRevision;
    dirty = (revision != savedRevision);
  }
  void remember() {
    history.push_back(geometry());
    if (history.size() > 100)
      history.erase(history.begin());
    future.clear();
    advanceRevision();
  }
};
