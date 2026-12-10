// 层：数据
// services/capabilityspec.cpp — 见 capabilityspec.h。算法参数仍只读 AlgorithmSpec。
#include "capabilityspec.h"
#include "pythoncapabilityspec.h"
#include "pythonanalysiscapabilityspec.h"
#include "pythonanalysis.h"
#include "pythongeneratedspec.h"
#include "pythonnumerictablespec.h"
#include "pythonseismictracespec.h"
#include "pythontableoutputspec.h"
#include "pythongeneratedoutputspec.h"
#include "unitonnxcapabilityspec.h"
#include "geostaticapabilityspec.h"
#include "petrophyscapabilityspec.h"
#include "traceinversioncapabilityspec.h"
#include "synthetictracecapabilityspec.h"
#include "curveexpressioncapabilityspec.h"
#include "wellclustercapabilityspec.h"

namespace {

CapabilitySpec make(const QString &id, CapabilityKind kind, const QString &algorithmId, CapabilityExposure exposure,
                    const QString &reason, const QStringList &aliases, const QStringList &shapes) {
  CapabilitySpec spec;
  spec.capabilityId = id;
  spec.contractVersion = 1;
  spec.kind = kind;
  spec.algorithmId = algorithmId;
  spec.algorithmContractVersion = 1;
  spec.exposure = exposure;
  spec.exposureReason = reason;
  spec.aliases = aliases;
  spec.operatorShapes = shapes;
  spec.publishEffect = exposure == CapabilityExposure::Callable ? QStringLiteral("optional") : QStringLiteral("none");
  spec.cancelSupported = exposure == CapabilityExposure::Callable;
  spec.resumeSupported = false;
  spec.restartable = true;
  return spec;
}

CapabilitySpec wellFaciesAdapter() {
  auto spec=make(QStringLiteral("wellfacies.predict"),CapabilityKind::Compute,{},CapabilityExposure::LegacyAdapter,
    QStringLiteral("typed v2 external adapter; resume original durable job or cached result only; native DAG unavailable"),
    {QStringLiteral("paleo.well_facies_prediction")},{});
  spec.contractVersion=2;
  spec.cancelSupported=false; // Local cancellation cannot prove rollback at an external endpoint.
  spec.resumeSupported=true;
  spec.restartable=false;
  return spec;
}

// #986：1:1 算法能力不再手抄。身份/版本/暴露面/别名由 AlgorithmSpec.capability
// 给出，算法版本、取消/恢复语义从算法本体继承；publishEffect/operatorShapes
// 的默认值按 exposure 与 executionShape 推导。
QVector<CapabilitySpec> algorithmDrivenCapabilities() {
  QVector<CapabilitySpec> unordered;
  for (const AlgorithmSpec &algorithm : AlgorithmSpecRegistry::allSpecsProjection()) {
    const AlgorithmCapabilityBinding &binding = algorithm.capability;
    if (binding.capabilityId.isEmpty())
      continue;
    CapabilitySpec spec;
    spec.capabilityId = binding.capabilityId;
    spec.contractVersion = binding.contractVersion;
    spec.kind = binding.kind;
    spec.algorithmId = algorithm.id;
    spec.algorithmContractVersion = algorithm.contractVersion;
    spec.exposure = binding.exposure;
    spec.exposureReason = binding.exposureReason;
    spec.aliases = binding.aliases;
    spec.publishEffect = binding.publishEffect.isEmpty()
                             ? (binding.exposure == CapabilityExposure::Callable ? QStringLiteral("optional")
                                                                                   : QStringLiteral("none"))
                             : binding.publishEffect;
    spec.cancelSupported = algorithm.cancelSupported;
    spec.resumeSupported = algorithm.resumeSupported;
    spec.restartable = binding.restartable;
    spec.operatorShapes = binding.operatorShapes;
    if (spec.operatorShapes.isEmpty() && algorithm.executionShape != AlgorithmExecutionShape::Unspecified)
      spec.operatorShapes = {executionShapeName(algorithm.executionShape)};
    spec.executionEffects = binding.executionEffects;
    unordered.append(spec);
  }

  // 目录顺序是既有 agent/UI 可见面；它不属于算法契约本体。前五条保持
  // 原 capabilityspec.cpp 手抄表顺序，未来新增绑定按注册表顺序排在后。
  const QStringList historicalOrder = {
    QStringLiteral("depth.convert_batch"),
    QStringLiteral("seismic.attributes.compute"),
    QStringLiteral("constraint.idw"),
    QStringLiteral("facies.draft.publish"),
    QStringLiteral("singlefactor.contours"),
  };
  QVector<CapabilitySpec> rows;
  for (const QString &id : historicalOrder) {
    for (int i = 0; i < unordered.size(); ++i) {
      if (unordered.at(i).capabilityId == id) {
        rows.append(unordered.at(i));
        unordered.removeAt(i);
        break;
      }
    }
  }
  for (const CapabilitySpec &spec : unordered)
    rows.append(spec);
  return rows;
}

const QVector<CapabilitySpec> &table() {
  static const QVector<CapabilitySpec> specs = [] {
    QVector<CapabilitySpec> rows = algorithmDrivenCapabilities();
    // I1 地统计原子：引用 geostat v2 精确算法契约（显式变差参数；旧 v1
    // 保持 UI 语义不动）。工厂与语义见 services/geostaticapabilityspec。
    rows.append(paleo::geostat_atom::krigingCapabilitySpec());
    rows.append(paleo::geostat_atom::sgsCapabilitySpec());
    rows.append(wellFaciesAdapter());
    rows.append(paleo::python::summaryCapabilitySpec());
    rows.append(paleo::python::analysisCapabilitySpec(paleo::python::AnalysisKind::WellQuality));
    rows.append(paleo::python::analysisCapabilitySpec(paleo::python::AnalysisKind::AttributeCorrelation));
    rows.append(paleo::python::generatedCapabilitySpec());
    rows.append(paleo::python::numericTableCapabilitySpec());
    rows.append(paleo::python::seismicTraceCapabilitySpec());
    rows.append(paleo::python::tableOutputsCapabilitySpec());
    rows.append(paleo::python::generatedOutputsCapabilitySpec());
    rows.append(paleo::unitOnnxCapabilitySpec());
    rows.append(paleo::petrophys_atom::petrophysCurveCapabilitySpec());
    rows.append(paleo::trace_inversion_atom::traceRelativeInversionCapabilitySpec());
    rows.append(paleo::synthetic_atom::syntheticTraceCapabilitySpec());
    rows.append(paleo::curve_expr_atom::curveExpressionCapabilitySpec());
    rows.append(paleo::well_cluster::wellClusterCapabilitySpec());
    return rows;
  }();
  return specs;
}


} // namespace

QString capabilityExposureName(CapabilityExposure exposure) {
  switch (exposure) {
  case CapabilityExposure::Internal:
    return QStringLiteral("internal");
  case CapabilityExposure::LegacyAdapter:
    return QStringLiteral("legacy-adapter");
  case CapabilityExposure::Callable:
    return QStringLiteral("callable");
  case CapabilityExposure::Unavailable:
    return QStringLiteral("unavailable");
  }
  return QStringLiteral("unavailable");
}

QString executionShapeName(AlgorithmExecutionShape shape) {
  switch (shape) {
  case AlgorithmExecutionShape::Scalar:
    return QStringLiteral("scalar");
  case AlgorithmExecutionShape::Batch:
    return QStringLiteral("batch");
  case AlgorithmExecutionShape::FiniteHalo:
    return QStringLiteral("finite-halo");
  case AlgorithmExecutionShape::WholeTrace:
    return QStringLiteral("whole-trace");
  case AlgorithmExecutionShape::Reduction:
    return QStringLiteral("reduction");
  case AlgorithmExecutionShape::GlobalNode:
    return QStringLiteral("global");
  case AlgorithmExecutionShape::Unspecified:
    break;
  }
  return QStringLiteral("unspecified");
}

QVector<CapabilitySpec> CapabilityRegistry::all() { return table(); }
unsigned CapabilityRegistry::executionEffects(const QString &id,int version) { return spec(id,version).executionEffects; }

CapabilitySpec CapabilityRegistry::spec(const QString &capabilityId, int contractVersion) {
  for (const CapabilitySpec &spec : table()) {
    if (spec.capabilityId == capabilityId && spec.contractVersion == contractVersion)
      return spec;
  }
  return {};
}

bool CapabilityRegistry::contains(const QString &capabilityId) {
  for(const auto &spec:table())if(spec.capabilityId==capabilityId)return true;
  return false;
}

QString CapabilityRegistry::resolveAlias(const QString &name, QString *code) {
  QString found;
  int hits = 0;
  for (const CapabilitySpec &spec : table()) {
    if (spec.capabilityId == name || spec.aliases.contains(name)) {
      ++hits;
      found = spec.capabilityId;
    }
  }
  if (hits > 1) {
    if (code)
      *code = QStringLiteral("alias_collision");
    return {};
  }
  if (hits == 0) {
    if (code)
      *code = QStringLiteral("unknown_capability");
    return {};
  }
  if (code)
    code->clear();
  return found;
}

QStringList CapabilityRegistry::aliasCollisions() {
  QHash<QString, int> counts;
  for (const CapabilitySpec &spec : table()) {
    counts[spec.capabilityId] += 1;
    for (const QString &alias : spec.aliases)
      counts[alias] += 1;
  }
  QStringList collisions;
  for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
    if (it.value() > 1)
      collisions.append(it.key());
  }
  collisions.sort();
  return collisions;
}

CapabilityExposure CapabilityRegistry::exposureForAlgorithm(const QString &algorithmId, QString *reason) {
  for (const CapabilitySpec &spec : table()) {
    // 版本精确：能力行引用的算法版本须等于该算法的默认版本（spec(id) 首项），
    // 才算「该算法对 Agent 可调用」——同 id 的其他 exact-version 描述（如 I1
    // 的 geostat v2）只经其能力行暴露，不把旧版本算法标成 callable。
    if (spec.algorithmId == algorithmId &&
        spec.algorithmContractVersion == AlgorithmSpecRegistry::spec(algorithmId).contractVersion) {
      if (reason)
        *reason = spec.exposureReason;
      return spec.exposure;
    }
  }
  const AlgorithmSpec algorithm = AlgorithmSpecRegistry::spec(algorithmId);
  if (algorithm.id.isEmpty()) {
    if (reason)
      *reason = QStringLiteral("not registered");
    return CapabilityExposure::Unavailable;
  }
  if (algorithm.engine == QLatin1String("processing")) {
    if (reason)
      *reason = QStringLiteral("processing entry remains; public capability gate is not opened");
    return CapabilityExposure::LegacyAdapter;
  }
  if (reason)
    *reason = QStringLiteral("typed native entry; not a public capability");
  return CapabilityExposure::Internal;
}

QStringList CapabilityRegistry::callableIds() {
  QStringList ids;
  for (const CapabilitySpec &spec : table()) {
    if (spec.exposure == CapabilityExposure::Callable)
      ids.append(spec.capabilityId);
  }
  return ids;
}
