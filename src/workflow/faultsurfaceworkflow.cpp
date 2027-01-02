// 层：功能
#include "faultsurfaceworkflow.h"
#include "workflowerrors_internal.h"

#include "../io/atomicwrite.h"
#include "../io/vdb3dfaultrecords.h"
#include "../metadata/faultsetstore.h"
#include "../algorithms/faultsurface/worldsticksurface.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <limits>
#include "../algorithms/faultsurface/faultsurface.h"

namespace paleo::faultsurf {
namespace {

using paleo::workflow_detail::setError;
constexpr qint64 kMaxFaultJsonBytes = 64LL * 1024 * 1024;

} // namespace

FaultSurfaceProduceResult FaultSurfaceWorkflow::build(const paleo::fault::Fault &fault,
                                                      const SurveyFrame &frame) const
{
    FaultSurfaceProduceResult result;
    const SurfaceBuildResult built = buildFaultSurface(fault, frame);
    result.status = built.status;
    result.mesh = built.mesh;
    result.error = built.message;
    if (!built.ok())
        return result;
    const MeshTopology topo = validateMeshTopology(built.mesh);
    if (!topo.ok) {
        result.status = SurfaceBuildStatus::DegenerateMesh;
        result.error = topo.message;
        result.mesh = {};
        return result;
    }
    result.ok = true;
    return result;
}

FaultSurfaceProduceResult FaultSurfaceWorkflow::produce(const FaultSurfaceRequest &request,
                                                       DerivedAssetRegistrar &registrar) const
{
    FaultSurfaceProduceResult result = build(request.fault, request.frame);
    if (!result.ok)
        return result;
    if (request.parentVersionId.isEmpty()) {
        result.ok = false;
        result.error = QStringLiteral("缺少源 FaultSet 版本，拒绝登记断面");
        result.mesh = {};
        return result;
    }
    if (!registrar.isBound()) {
        result.ok = false;
        result.error = QStringLiteral("派生产物登记未绑定 catalog");
        result.mesh = {};
        return result;
    }

    const QString name = request.displayName.isEmpty()
                             ? (request.fault.name.isEmpty() ? request.fault.id : request.fault.name)
                             : request.displayName;
    QString stageErr;
    const DerivedStaging staging =
        registrar.stage(QStringLiteral("fault_surface"), name, QStringLiteral("fault-surface.json"), &stageErr);
    if (!staging.isValid()) {
        result.ok = false;
        result.error = stageErr;
        result.mesh = {};
        return result;
    }

    // 原子整写：短写/半截 JSON 不得被当成落盘成功（与 faciesclassify 的
    // writeJsonAtomic 口径一致）。
    QString writeErr;
    if (!paleo::writeJsonAtomic(staging.absolutePath,
                                QJsonDocument(QJsonObject::fromVariantMap(result.mesh.toMap())),
                                &writeErr, QJsonDocument::Compact)) {
        // stage 已建、写盘失败：清掉已产生的 staging 文件，不留孤儿字节。
        QFile::remove(staging.absolutePath);
        result.ok = false;
        result.error = writeErr.isEmpty() ? QStringLiteral("无法写入断面 %1").arg(staging.absolutePath)
                                          : writeErr;
        result.mesh = {};
        return result;
    }

    QVariantMap extra;
    extra.insert(QStringLiteral("faultId"), request.fault.id);
    extra.insert(QStringLiteral("vertices"), result.mesh.vertices.size());
    extra.insert(QStringLiteral("triangles"), result.mesh.triangles.size());
    const QString source = request.sourceUri.isEmpty()
                               ? QStringLiteral("fault-surface:%1").arg(request.fault.id)
                               : request.sourceUri;
    QString commitErr;
    if (!registrar.commit(staging, {request.parentVersionId}, source, extra, &commitErr)) {
        // 登记失败：清掉本次 stage 自己写出的文件（catalog 未引用它）。
        QFile::remove(staging.absolutePath);
        result.ok = false;
        result.error = commitErr;
        result.versionId.clear();
        result.mesh = {};
        return result;
    }
    result.versionId = staging.versionId;
    result.relativePath = staging.relativePath;
    return result;
}

bool FaultSurfaceWorkflow::saveToStore(FaultSetStore &store, paleo::fault::FaultSet &set, const QString &faultId,
                                       const paleo::fault::FaultSurfaceMesh &mesh, QString *error) const
{
    if (!set.setSurface(faultId, mesh)) {
        setError(error, QStringLiteral("断层 %1 不在 FaultSet 中").arg(faultId));
        return false;
    }
    return store.save(set, error);
}

namespace {
WorldFaultLoadResult buildWorldFaultFromRaw(const paleo::io::vdbrecords::Vdb3DFaultData &raw,
                                            double maxStickGap)
{
    WorldFaultLoadResult out;
    QVector<WorldFaultStick> sticks;
    sticks.reserve(raw.sticks.size());
    for (const auto &s : raw.sticks) {
        WorldFaultStick ws;
        ws.stickId = s.stickId;
        ws.points.reserve(s.points.size());
        for (const auto &p : s.points)
            ws.points.append({p.x, p.y, p.z});
        sticks.append(std::move(ws));
    }
    const SurfaceBuildResult built = buildFaultSurfaceFromWorldSticks(sticks, maxStickGap);
    out.status = built.status;
    out.error = built.message;
    if (!built.ok())
        return out;
    out.ok = true;
    out.faultName = raw.faultName;
    out.surveyName = raw.surveyName;
    out.stickCount = built.mesh.stickOrder.size();
    out.pointCount = built.mesh.vertices.size();
    if (!built.mesh.vertices.isEmpty()) {
        double xMin = std::numeric_limits<double>::max();
        double xMax = std::numeric_limits<double>::lowest();
        double yMin = std::numeric_limits<double>::max();
        double yMax = std::numeric_limits<double>::lowest();
        double zMin = std::numeric_limits<double>::max();
        double zMax = std::numeric_limits<double>::lowest();
        for (const auto &v : built.mesh.vertices) {
            xMin = std::min(xMin, v.x);
            xMax = std::max(xMax, v.x);
            yMin = std::min(yMin, v.y);
            yMax = std::max(yMax, v.y);
            zMin = std::min(zMin, v.z);
            zMax = std::max(zMax, v.z);
        }
        out.xMin = xMin; out.xMax = xMax;
        out.yMin = yMin; out.yMax = yMax;
        out.zMin = zMin; out.zMax = zMax;
    }
    out.mesh = built.mesh;
    return out;
}
} // namespace

WorldFaultLoadResult FaultSurfaceWorkflow::loadWorldFaultJson(const QString &jsonPath, double maxStickGap) const
{
    WorldFaultLoadResult out;
    QFile f(jsonPath);
    if (!f.open(QIODevice::ReadOnly)) {
        out.status = SurfaceBuildStatus::BadSection;
        out.error = QStringLiteral("无法打开三维断层文件：%1").arg(jsonPath);
        return out;
    }
    if (f.size() > kMaxFaultJsonBytes) {
        out.status = SurfaceBuildStatus::BadSection;
        out.error = QStringLiteral("三维断层文件过大：%1").arg(jsonPath);
        return out;
    }
    const auto parsed = paleo::io::vdbrecords::parseVdb3DFaultJson(f.readAll());
    if (!parsed) {
        out.status = SurfaceBuildStatus::BadSection;
        out.error = parsed.message();
        return out;
    }
    return buildWorldFaultFromRaw(parsed.value(), maxStickGap);
}

QVector<WorldFaultLoadResult> FaultSurfaceWorkflow::loadWorldFaultJsonMulti(const QString &jsonPath,
                                                                            double maxStickGap) const
{
    QVector<WorldFaultLoadResult> results;
    QFile f(jsonPath);
    if (!f.open(QIODevice::ReadOnly)) {
        WorldFaultLoadResult err;
        err.status = SurfaceBuildStatus::BadSection;
        err.error = QStringLiteral("无法打开三维断层文件：%1").arg(jsonPath);
        results.append(std::move(err));
        return results;
    }
    if (f.size() > kMaxFaultJsonBytes) {
        WorldFaultLoadResult err;
        err.status = SurfaceBuildStatus::BadSection;
        err.error = QStringLiteral("三维断层文件过大：%1").arg(jsonPath);
        results.append(std::move(err));
        return results;
    }
    const auto parsed = paleo::io::vdbrecords::parseVdb3DFaultJsonMulti(f.readAll());
    if (!parsed) {
        WorldFaultLoadResult err;
        err.status = SurfaceBuildStatus::BadSection;
        err.error = parsed.message();
        results.append(std::move(err));
        return results;
    }
    results.reserve(parsed.value().size());
    for (const auto &raw : parsed.value())
        results.append(buildWorldFaultFromRaw(raw, maxStickGap));
    return results;
}

QVector<QPair<double, double>> FaultSurfaceWorkflow::sectionCut(const paleo::fault::FaultSurfaceMesh &mesh,
                                                                const SurveyFrame &frame,
                                                                const paleo::fault::FaultSectionRef &section,
                                                                QString *error) const
{
    const SectionCut cut = intersectSurfaceWithSection(mesh, frame, section);
    if (!cut.ok()) {
        setError(error, cut.message);
        return {};
    }
    QVector<QPair<double, double>> points;
    points.reserve(cut.hits.size());
    for (const SectionHit &hit : cut.hits)
        points.append({hit.traceFrac, hit.sample});
    return points;
}

} // namespace paleo::faultsurf
