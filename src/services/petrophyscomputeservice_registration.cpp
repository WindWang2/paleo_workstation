// 层：数据
#include "petrophyscomputeservice.h"
#include "petrophyscomputeservice_internal.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

#include "../catalog/datacatalog_write.h"

#include <algorithm>
#include <cmath>

namespace paleo::petrophys
{
namespace
{

QString sha256OfFile(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return QString();
  QCryptographicHash h(QCryptographicHash::Sha256);
  if (!h.addData(&f))
    return QString();
  return QString::fromLatin1(h.result().toHex());
}

QVariantMap statsToMap(const CurveStats &s)
{
  QVariantMap m;
  m.insert(QStringLiteral("n"), s.n);
  m.insert(QStringLiteral("valid"), s.valid);
  m.insert(QStringLiteral("nulls"), s.nulls);
  m.insert(QStringLiteral("nullRate"), s.nullRate);
  m.insert(QStringLiteral("min"), s.min);
  m.insert(QStringLiteral("max"), s.max);
  m.insert(QStringLiteral("mean"), s.mean);
  m.insert(QStringLiteral("stddev"), s.stddev);
  return m;
}

QVariantMap paramsToMap(const PetroPhysTaskService::BatchRequest &req)
{
  const PetroPhysTaskService::FormulaParams &p = req.params;
  QVariantMap m;
  const auto put = [&m](const char *k, double v) {
    if (!std::isnan(v))
      m.insert(QString::fromLatin1(k), v);
  };
  put("grMin", p.grMin);
  put("grMax", p.grMax);
  put("rhoMa", p.rhoMa);
  put("rhoFluid", p.rhoFluid);
  m.insert(QStringLiteral("grAutoBaseline"), p.grAutoBaseline);
  m.insert(QStringLiteral("neutronInPercent"), p.neutronInPercent);
  put("dtMa", p.dtMa);
  put("dtFluid", p.dtFluid);
  put("cpFactor", p.cpFactor);
  put("archieA", p.archieA);
  put("archieM", p.archieM);
  put("archieN", p.archieN);
  put("rw", p.rw);
  if (!p.swPorosityMnemonic.isEmpty())
    m.insert(QStringLiteral("swPorosityMnemonic"), p.swPorosityMnemonic);
  if (req.formula == PetroPhysTaskService::Formula::Expression)
    m.insert(QStringLiteral("expression"), req.expression);
  return m;
}

Result<QString> catalogRegistrationFailure(const VoidResult &failure,
                                           const char *step,
                                           const QString &wellId)
{
  // catalog 的 operation/id/code 是恢复事实，原样透传；wellId 是本服务边界
  // 的输入事实。message 加旧接口已有的步骤前缀仅为 legacy shim 文案兼容，
  // 不是分类机制。
  QVariantMap context = failure.context();
  context.insert(QStringLiteral("wellId"), wellId);
  return Result<QString>::error(
      failure.code(),
      QStringLiteral("%1: %2").arg(QString::fromLatin1(step), failure.message()),
      context);
}

} // namespace

paleo::Result<QString> PetroPhysTaskService::registerComputedCurveAssetResult(
    DataCatalog *catalog, const WellRef &well, const BatchRequest &req,
    const WellResult &r)
{
  if (!catalog)
  {
    QVariantMap context;
    context.insert(QStringLiteral("operation"), QStringLiteral("registerComputedCurveAsset"));
    context.insert(QStringLiteral("wellId"), well.wellId);
    return Result<QString>::error(
        QStringLiteral("catalog_not_open"), QStringLiteral("无 catalog"), context);
  }
  // #157：资产身份 = 公式 + 输出助记符 + 井。同井同公式换助记符（VSH→VSHX）
  // 是另一条曲线，不能挤进同一资产把前者顶掉。
  const QString id = QStringLiteral("petrophys_%1_%2_%3")
                         .arg(formulaKey(req.formula),
                              detail::sanitizeToken(req.outputMnemonic.trimmed().toLower()),
                              detail::sanitizeToken(well.wellId));
  const CatalogEntity ent = catalog->entityById(well.wellId);
  const QString wellName = ent.id.isEmpty() ? well.wellId : ent.name;

  CatalogAsset asset;
  asset.id = id;
  asset.type = QStringLiteral("well_log");
  asset.format = QStringLiteral("las");
  asset.displayName = QStringLiteral("%1 · %2（%3）")
                          .arg(req.outputMnemonic, wellName, formulaName(req.formula));
  if (catalog->assetById(id).id.isEmpty())
  {
    const VoidResult write = catalog->addAssetResult(asset);
    if (!write)
      return catalogRegistrationFailure(write, "addAsset", well.wellId);
  }

  CatalogVersion v;
  v.id = QStringLiteral("ver_") + QUuid::createUuid().toString(QUuid::WithoutBraces);
  v.assetId = id;
  v.stage = QStringLiteral("DERIVED");
  // #157：同资产重算 = 新版本，版本号单调递增（不再恒为 1）。
  int maxVersion = 0;
  for (const CatalogVersion &old : catalog->versionsForAsset(id))
    maxVersion = std::max(maxVersion, old.versionNumber);
  v.versionNumber = maxVersion + 1;
  v.managed = false; // 外链产物文件（seismic 派生资产同例），sha256 为凭
  v.path = QFileInfo(r.productPath).absoluteFilePath();
  v.sourceUri = well.lasPath;
  v.fileName = QFileInfo(r.productPath).fileName();
  v.sha256 = sha256OfFile(r.productPath);
  if (!well.sourceVersionId.isEmpty())
    v.parentVersionIds = QStringList{well.sourceVersionId};
  QVariantMap extra;
  extra.insert(QStringLiteral("origin"), QStringLiteral("petrophysics"));
  extra.insert(QStringLiteral("formula"), formulaKey(req.formula));
  extra.insert(QStringLiteral("mnemonic"), req.outputMnemonic);
  extra.insert(QStringLiteral("params"), paramsToMap(req));
  extra.insert(QStringLiteral("stats"), statsToMap(r.stats));
  extra.insert(QStringLiteral("anomalyCount"), r.anomalies.size());
  if (req.qcBandEnabled)
  {
    extra.insert(QStringLiteral("qcLo"), req.qcLo);
    extra.insert(QStringLiteral("qcHi"), req.qcHi);
  }
  if (!std::isnan(r.grBaselineMin))
  {
    extra.insert(QStringLiteral("grBaselineMin"), r.grBaselineMin);
    extra.insert(QStringLiteral("grBaselineMax"), r.grBaselineMax);
  }
  extra.insert(QStringLiteral("parseMs"), r.parseMs);
  extra.insert(QStringLiteral("computeMs"), r.computeMs);
  v.extra = extra;
  {
    const VoidResult write = catalog->addVersionResult(v);
    if (!write)
      return catalogRegistrationFailure(write, "addVersion", well.wellId);
  }

  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.assetId = id;
  link.role = QStringLiteral("well_log");
  link.isPrimary = false;
  link.ordinal = 0;
  if (ent.id.isEmpty())
  {
    // 井实体不在库（理论不该发生——resolveWellLas 已滤）：未决链接如实留痕
    link.unresolved = true;
    link.note = QStringLiteral("petrophysics: unknown well %1").arg(well.wellId);
  }
  else
  {
    link.entityId = well.wellId;
    link.note = QStringLiteral("petrophysics derived");
  }
  // #157：重算只加版本——同 (井, 资产, 角色) 的链接已在就不再重复累积。
  bool linked = false;
  for (const EntityAssetLink &l : catalog->linksForAsset(id))
    if (l.entityType == link.entityType && l.entityId == link.entityId && l.role == link.role &&
        l.unresolved == link.unresolved)
      linked = true;
  if (!linked)
  {
    const VoidResult write = catalog->addLinkResult(link);
    if (!write)
      return catalogRegistrationFailure(write, "addLink", well.wellId);
  }
  return Result<QString>::ok(id);
}

QString PetroPhysTaskService::registerComputedCurveAsset(DataCatalog *catalog,
                                                         const WellRef &well,
                                                         const BatchRequest &req,
                                                         const WellResult &r,
                                                         QString *error)
{
  const Result<QString> result =
      registerComputedCurveAssetResult(catalog, well, req, r);
  if (!result)
  {
    if (error)
      *error = result.message();
    return QString();
  }
  return result.value();
}

} // namespace paleo::petrophys
