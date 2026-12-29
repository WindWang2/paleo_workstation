// 层：QGIS 封装
#include "evidencemapiface.h"

#include <atomic>

namespace paleo::qgis {
namespace {

std::atomic<EvidenceMapFactory> s_evidenceFactory{nullptr};

class NullEvidenceMapPresenter final : public EvidenceMapPresenter {
public:
  explicit NullEvidenceMapPresenter(QObject *parent = nullptr)
    : EvidenceMapPresenter(parent) {}

  void clear() override {}
  void bindLayerObject(QObject *) override {}
  paleo::Result<qint64> findFeatureId(const QString &) override {
    return paleo::Result<qint64>::error(QStringLiteral("evidence.adapter_unavailable"),
                                        tr("地图适配器不可用"));
  }
  paleo::VoidResult presentFeature(const QString &, bool) override {
    return paleo::VoidResult::error(QStringLiteral("evidence.adapter_unavailable"),
                                    tr("地图适配器不可用"));
  }
  paleo::VoidResult presentLayerObject(QObject *, bool) override {
    return paleo::VoidResult::error(QStringLiteral("evidence.adapter_unavailable"),
                                    tr("地图适配器不可用"));
  }
  paleo::VoidResult presentPoint(double, double, const QString &, bool) override {
    return paleo::VoidResult::error(QStringLiteral("evidence.adapter_unavailable"),
                                    tr("地图适配器不可用"));
  }
  QVariantMap spatialCandidatesForLayer(QObject *, const QVariantMap &,
                                        const QString &, int) override {
    return {{"state", "unknown"}, {"scope", "spatial_candidates"},
            {"features", QVariantList{}}, {"unresolved", QVariantList{}},
            {"truncated", false}};
  }
};

} // namespace

void installEvidenceMapFactory(EvidenceMapFactory factory) {
  s_evidenceFactory.store(factory, std::memory_order_release);
}

EvidenceMapPresenter *createEvidenceMapPresenter(QObject *canvasOwner, QObject *parent) {
  if (const auto factory = s_evidenceFactory.load(std::memory_order_acquire))
    if (auto *presenter = factory(canvasOwner, parent))
      return presenter;
  return new NullEvidenceMapPresenter(parent);
}

} // namespace paleo::qgis
