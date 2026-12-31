// 层：QGIS 封装
#include "sourcesinkbridge.h"
#include "constraintcrs.h"

#include <qgscoordinatereferencesystem.h>
#include <qgsproject.h>

#include <atomic>
#include <cmath>

namespace SourceSink
{
namespace
{
std::atomic<const SourceSinkGuiHooks *> s_hooks{nullptr};

class NullSourceSinkSession final : public SourceSinkSessionBridge
{
public:
  explicit NullSourceSinkSession(QObject *parent = nullptr) : SourceSinkSessionBridge(parent) {}

  void setEditingService(QgisEditingService *editingSvc) override { m_editingSvc = editingSvc; }
  QgisEditingService *editingService() const override { return m_editingSvc; }
  void setManagedEditStarter(std::function<bool(const QString &)>) override {}

  bool attachObject(const QString &, const QString &, const QString &, QObject *, bool) override
  {
    return false;
  }
  paleo::VoidResult detach(bool) override { return paleo::VoidResult::ok({}); }
  bool isAttached() const override { return false; }
  QString unitId() const override { return {}; }
  QString sourcesLayerId() const override { return {}; }
  QString sinksLayerId() const override { return {}; }
  paleo::VoidResult setReadOnly(bool readOnly) override
  {
    m_readOnly = readOnly;
    return paleo::VoidResult::ok({});
  }
  bool isReadOnly() const override { return m_readOnly; }
  paleo::VoidResult addSourceFeature(const SourceFeature &) override { return unavailable(); }
  paleo::VoidResult updateSourceAzimuth(const QString &, double) override
  {
    return unavailable();
  }
  paleo::VoidResult updateSourceAttributes(const SourceFeature &) override
  {
    return unavailable();
  }
  paleo::VoidResult updateSourceProvenance(const QString &,
                                           const SourceOriginProvenance &) override
  {
    return unavailable();
  }
  paleo::VoidResult updateSourceGeometryAndProvenance(const SourceFeature &) override
  {
    return unavailable();
  }
  paleo::VoidResult addSinkFeature(const SinkFeature &) override { return unavailable(); }
  paleo::VoidResult updateSinkProvenance(const QString &, const SinkOriginProvenance &) override
  {
    return unavailable();
  }
  paleo::VoidResult removeFeature(const QString &) override { return unavailable(); }
  bool hasProvenanceFields() const override { return false; }
  bool hasSinkProvenanceFields() const override { return false; }
  bool readLiveFeatures(QVector<SourceFeature> *, QVector<SinkFeature> *) const override
  {
    return false;
  }
  paleo::VoidResult flushToGpkg(bool) override { return unavailable(); }
  bool canUndoSources() const override { return false; }
  bool canUndoSinks() const override { return false; }
  bool undoSources() override { return false; }
  bool undoSinks() override { return false; }
  bool setActiveLayerForCapture(bool) override { return false; }

private:
  static paleo::VoidResult unavailable()
  {
    return paleo::VoidResult::error(QStringLiteral("sourcesink.gui_bridge_unavailable"),
                                    tr("源汇画布会话不可用"));
  }
  QgisEditingService *m_editingSvc = nullptr;
  bool m_readOnly = false;
};
} // namespace

void installSourceSinkGuiHooks(const SourceSinkGuiHooks *hooks)
{
  s_hooks.store(hooks, std::memory_order_release);
}

paleo::Result<QPointF> transformPointToLocalGridHeadless(
    const QPointF &srcPoint, const QString &sourceCrsWkt)
{
  if (!std::isfinite(srcPoint.x()) || !std::isfinite(srcPoint.y()))
    return paleo::Result<QPointF>::error(QStringLiteral("sourcesink.invalid_point"),
                                         QStringLiteral("源点坐标无效"));
  const QgsCoordinateReferenceSystem srcCrs = QgsCoordinateReferenceSystem::fromWkt(sourceCrsWkt);
  const QString wktIn = pointToWkt(srcPoint);
  QString wktOut;
  QString crsErr;
  const QgsCoordinateTransformContext ctx = QgsProject::instance()
                                                ? QgsProject::instance()->transformContext()
                                                : QgsCoordinateTransformContext();
  if (!paleo::constraintcrs::toStoreWkt(wktIn, srcCrs, ctx, &wktOut, &crsErr))
    return paleo::Result<QPointF>::error(QStringLiteral("sourcesink.crs_transform_failed"), crsErr);
  return wktToPoint(wktOut);
}

paleo::Result<LoadedLayerIds> loadIntoProjectHeadless(
    const QString &gpkgPath, const QString &title, const QString &unitId,
    QObject *canvasCtl, QgisLayerService *layerSvc, bool asReference)
{
  if (const auto *h = s_hooks.load(std::memory_order_acquire); h && h->loadIntoProject)
    return h->loadIntoProject(gpkgPath, title, unitId, canvasCtl, layerSvc, asReference);
  return paleo::Result<LoadedLayerIds>::error(
      QStringLiteral("sourcesink.gui_bridge_unavailable"),
      QObject::tr("源汇图层加载器不可用（paleo_data_gis_gui 未加载）"));
}

bool removeFromProjectHeadless(const QString &unitId, QObject *canvasCtl)
{
  if (const auto *h = s_hooks.load(std::memory_order_acquire); h && h->removeFromProject)
    return h->removeFromProject(unitId, canvasCtl);
  return false;
}

paleo::Result<QVector<SelectedFaciesSinkSeed>> extractSinksFromSelectedFaciesHeadless(
    QObject *canvasCtl, const DataCatalog *catalog,
    const QString &projectDir, const QString &localGridCrsWkt)
{
  if (const auto *h = s_hooks.load(std::memory_order_acquire);
      h && h->extractSinksFromSelectedFacies)
    return h->extractSinksFromSelectedFacies(canvasCtl, catalog, projectDir, localGridCrsWkt);
  return paleo::Result<QVector<SelectedFaciesSinkSeed>>::error(
      QStringLiteral("sourcesink.gui_bridge_unavailable"),
      QObject::tr("相面提取汇适配器不可用（paleo_data_gis_gui 未加载）"));
}

SourceSinkSessionBridge *createSourceSinkSession(QObject *parent)
{
  if (const auto *h = s_hooks.load(std::memory_order_acquire); h && h->createSession)
    if (auto *session = h->createSession(parent))
      return session;
  return new NullSourceSinkSession(parent);
}

} // namespace SourceSink
