// 层：QGIS 封装
#include "qgisprocessingservice.h"
#include "qgiserrors_internal.h"

#include "../algorithms/paleoalgorithms.h"
#include "../metadata/paleoprojectstore.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <memory>

#include <qgsexception.h>
#include <qgsapplication.h>
#include <qgsprocessingalgorithm.h>
#include <qgsprocessingcontext.h>
#include <qgsprocessingfeedback.h>
#include <qgsprocessingparameters.h>
#include <qgsprocessingregistry.h>
#include <qgsproject.h>

namespace
{
using paleo::qgis_detail::setError;

  // §41.2 temp-then-merge: outputs a caller did not pin to a destination are
  // remapped into a process-wide temp pool (auto-removed at exit). Each run
  // gets its own subdirectory so concurrent / repeated runs never collide.
  // The merge step (PaleoProjectStore write queue) consumes the temp files.
  QString nextRunDir()
  {
    static QTemporaryDir s_tempPool;
    static std::atomic<unsigned long long> s_runCounter{0};
    const QString dir = s_tempPool.filePath(
      QStringLiteral("run%1").arg(s_runCounter.fetch_add(1)));
    QDir().mkpath(dir);
    return dir;
  }

} // namespace

QgisProcessingService::QgisProcessingService(PaleoProjectStore *store, QObject *parent)
  : QObject(parent)
  , m_store(store)
{
  // Paleo algorithms enter the registry only via PaleoProvider.
  // NOTE: algorithms/paleoalgorithms.cpp is another workstream's file — until
  // it is linked, targets that need this service shim PaleoProvider::
  // loadAlgorithms weakly (see tst_services2.cpp). After integration the real
  // implementation wins and loadAlgorithms populates the provider.
  QgsProcessingRegistry *reg = QgsApplication::processingRegistry();
  if (reg && !reg->providerById(QStringLiteral("paleo")))
    reg->addProvider(new PaleoProvider());
  setProject(QgsProject::instance());
}

void QgisProcessingService::setProject(QgsProject *project)
{
  disconnect(m_contextConnection);
  m_project = project;
  auto *source = project ? project : QgsProject::instance();
  const auto refresh = [this, source] {
    QMutexLocker lock(&m_contextMutex);
    m_transformSnapshot = source->transformContext();
  };
  refresh();
  m_contextConnection =
      connect(source, &QgsProject::transformContextChanged, this, refresh);
}

QgsProject *QgisProcessingService::project() const
{
  return m_project.data();
}

const QgsProcessingAlgorithm *QgisProcessingService::findAlgorithm(const QString &algorithmId) const
{
  return lookupAlgorithm(algorithmId);
}

namespace
{
class HookFeedback : public QgsProcessingFeedback
{
public:
  explicit HookFeedback(const QgisProcessingService::ProcessingHooks &hooks)
    : m_hooks(hooks)
  {
    // QgsFeedback::setProgress is not virtual. progressChanged fires on the
    // same thread, after the 0.1% bucket changes, before the caller checks
    // isCanceled().
    connect(this, &QgsFeedback::progressChanged, this, [this](double progress) {
      if (m_hooks.cancelled && m_hooks.cancelled())
        cancel();
      if (m_hooks.progress)
        m_hooks.progress(progress);
    });
  }

private:
  QgisProcessingService::ProcessingHooks m_hooks;
};
} // namespace

const QgsProcessingAlgorithm *QgisProcessingService::lookupAlgorithm(const QString &algorithmId) const
{
  QgsProcessingRegistry *reg = QgsApplication::processingRegistry();
  if (!reg)
    return nullptr;
  QMutexLocker lock(&m_registryMutex);
  return reg->algorithmById(algorithmId);
}

QVariantMap QgisProcessingService::run(const QString &algorithmId, const QVariantMap &parameters, QString *error,
                                       const ProcessingHooks &hooks)
{
  const QgsProcessingAlgorithm *alg = lookupAlgorithm(algorithmId);
  if (!alg)
  {
    setError(error, tr("no processing algorithm registered as '%1'").arg(algorithmId));
    return QVariantMap();
  }
  // #779：声明不可后台执行的算法（NoThreading）在 worker 线程里跑会碰主线程
  // 独有对象（工程、层选择、非线程安全外部依赖）。此时把整段 run 搬到主线程
  // ——run() 的「同步阻塞」契约不变（调用方阻塞到主线程跑完），前提是主线程
  // 事件循环在转（应用 UI 主循环与测试壳的 qWait 均满足）。已在主线程、或无
  // QCoreApplication 可投递（诊断壳）时按当前线程执行。
  const bool needsMainThread = alg->flags() & Qgis::ProcessingAlgorithmFlag::NoThreading;
  const QCoreApplication *app = QCoreApplication::instance();
  if (needsMainThread && app && QThread::currentThread() != app->thread())
  {
    const QString &id = algorithmId;
    const QVariantMap params = parameters;
    const ProcessingHooks copied = hooks;
    QVariantMap marshaled;
    QMetaObject::invokeMethod(const_cast<QCoreApplication *>(app),
                              [this, &marshaled, id, params, error, copied] {
                                marshaled = runBlocking(id, params, error, copied);
                              },
                              Qt::BlockingQueuedConnection);
    return marshaled;
  }
  return runBlocking(algorithmId, parameters, error, hooks);
}

QVariantMap QgisProcessingService::runBlocking(const QString &algorithmId, const QVariantMap &parameters,
                                               QString *error, const ProcessingHooks &hooks)
{
  const QgsProcessingAlgorithm *alg = lookupAlgorithm(algorithmId);
  if (!alg)
  {
    setError(error, tr("no processing algorithm registered as '%1'").arg(algorithmId));
    return QVariantMap();
  }
  // Workers use an owner-thread snapshot, even when the project has since changed.
  QgsCoordinateTransformContext transform;
  {
    QMutexLocker lock(&m_contextMutex);
    transform = m_transformSnapshot;
  }
  return runAlgorithm(*alg, algorithmId, parameters, transform, error, hooks);
}

QVariantMap QgisProcessingService::runFrozenConstraintIdw(const QVariantMap &parameters, QString *error,
                                                         const ProcessingHooks &hooks)
{
  const ConstraintIDWAlgorithm algorithm;
  return runAlgorithm(algorithm, QStringLiteral("paleo:paleo_constraint_idw"), parameters, {}, error, hooks);
}

QVariantMap QgisProcessingService::runAlgorithm(const QgsProcessingAlgorithm &algorithm,
                                                const QString &algorithmId, const QVariantMap &parameters,
                                                const QgsCoordinateTransformContext &transform, QString *error,
                                                const ProcessingHooks &hooks)
{
  // create() (not createInstance()): it additionally runs initAlgorithm(),
  // which is what installs the parameter definitions we inspect below.
  // #419：initAlgorithm() 可抛异常——与下方 run() 同口径捕获，不穿透进
  // worker 线程顶层。
  std::unique_ptr<QgsProcessingAlgorithm> instance;
  try
  {
    instance.reset(algorithm.create());
  }
  catch (const QgsProcessingException &e)
  {
    setError(error, tr("algorithm '%1' init raised an exception: %2").arg(algorithmId, e.what()));
    return QVariantMap();
  }
  catch (...)
  {
    setError(error, tr("algorithm '%1' init raised an unexpected exception").arg(algorithmId));
    return QVariantMap();
  }
  if (!instance)
  {
    setError(error, tr("algorithm '%1' could not create an instance").arg(algorithmId));
    return QVariantMap();
  }

  // Temp-then-merge contract: remap every destination parameter the caller did
  // not specify into this run's temp dir. Callers merge outputs into
  // project.gpkg through PaleoProjectStore::enqueueWrite afterwards — task
  // code never writes into the gpkg directly.
  QVariantMap params = parameters;
  const QString runDir = nextRunDir();
  const QgsProcessingParameterDefinitions destDefs = instance->destinationParameterDefinitions();
  for (const QgsProcessingParameterDefinition *def : destDefs)
  {
    if (params.contains(def->name()))
      continue; // caller-specified destination wins

    const auto *destDef = static_cast<const QgsProcessingDestinationParameter *>(def);
    const QString ext = destDef->defaultFileExtension();
    QString path = QDir(runDir).filePath(
      ext.isEmpty() ? def->name() : def->name() + QStringLiteral(".") + ext);
    if (ext.isEmpty())
      QDir().mkpath(path); // folder destination: create, don't name a file
    params.insert(def->name(), path);
  }

  QgsProcessingContext context;
  context.setTransformContext(transform);
  HookFeedback feedback(hooks);
  if (hooks.cancelled && hooks.cancelled())
  {
    setError(error, tr("已取消"));
    return QVariantMap();
  }
  bool ok = false;
  QVariantMap results;
  try
  {
    // Synchronous (blocking) run on the CALLER's thread. #235-2：实际契约——
    // ConstraintWorkflow 在 worker 线程调用（constraintfactorjobs），依赖冻结
    // URI 快照 + worker 上独立建层 + nextRunDir 原子计数这一 QGIS 授权的后台
    // 处理形态；调用方不得传入主线程拥有的图层对象。context 在 run 起点注入
    // 工程 transformContext（见上）——需要 CRS 变换的算法由此拿到真实变换。
    results = instance->run(params, context, &feedback, &ok);
  }
  catch (const QgsProcessingException &e)
  {
    setError(error, tr("algorithm '%1' raised an exception: %2").arg(algorithmId, e.what()));
    return QVariantMap();
  }
  catch (...)
  {
    setError(error, tr("algorithm '%1' raised an unexpected exception").arg(algorithmId));
    return QVariantMap();
  }

  if (!ok)
  {
    const QString log = feedback.textLog().trimmed();
    setError(error, tr("algorithm '%1' failed%2")
                      .arg(algorithmId, log.isEmpty() ? QString() : QStringLiteral(": %1").arg(log)));
    return QVariantMap();
  }
  return results;
}

bool QgisProcessingService::algorithmRequiresParameter(const QString &algorithmId, const QString &name) const
{
  QMutexLocker lock(&m_registryMutex);
  const auto *registry = QgsApplication::processingRegistry();
  const auto *algorithm = registry ? registry->algorithmById(algorithmId) : nullptr;
  const auto *parameter = algorithm ? algorithm->parameterDefinition(name) : nullptr;
  return parameter && !parameter->flags().testFlag(Qgis::ProcessingParameterFlag::Optional);
}

QStringList QgisProcessingService::paleoAlgorithmIds() const
{
  QStringList ids;
  QgsProcessingRegistry *reg = QgsApplication::processingRegistry();
  if (!reg)
    return ids;

  // Registry ids are "providerId:algName"; the paleo provider's ids are
  // "paleo:<name>". A bare "paleo_*" prefix is also accepted so algorithms
  // registered under another provider still surface if named in-namespace.
  // 枚举与 algorithmById 同锁（#779）：provider 增删与枚举并发即遍历中被改表。
  QList<const QgsProcessingAlgorithm *> algs;
  {
    QMutexLocker lock(&m_registryMutex);
    algs = reg->algorithms();
  }
  for (const QgsProcessingAlgorithm *alg : algs)
  {
    const QString id = alg->id();
    if (id.startsWith(QStringLiteral("paleo:")) || id.startsWith(QStringLiteral("paleo_")))
      ids << id;
  }
  ids.sort();
  return ids;
}

QStringList QgisProcessingService::algorithmIds() const
{
  QStringList ids;
  QgsProcessingRegistry *reg = QgsApplication::processingRegistry();
  if (!reg)
    return ids;
  const QList<const QgsProcessingAlgorithm *> algs = [&] {
    QMutexLocker lock(&m_registryMutex);
    return reg->algorithms();
  }();
  for (const QgsProcessingAlgorithm *alg : algs)
    ids << alg->id();
  ids.removeDuplicates();
  ids.sort();
  return ids;
}

