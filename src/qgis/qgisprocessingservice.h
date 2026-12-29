// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <qgscoordinatetransformcontext.h>

class QgsProject;

class QgsProcessingContext;
class QgsProcessingFeedback;
class QgsProcessingAlgorithm;
class PaleoProjectStore;

// qgis/ — QgisProcessingService runs QgsProcessingAlgorithms (headless core).
// Interactive QGIS 4.2 algorithm dialogs live in qgisprocessingdialog.h.
// §41.2 contract: algorithm outputs go to a TEMP destination; on success the
// result is merged/committed through PaleoProjectStore (temp-then-merge,
// never direct-to-gpkg inside task code).
class PALEO_DATA_GIS_EXPORT QgisProcessingService : public QObject
{
  Q_OBJECT
  public:
    explicit QgisProcessingService(PaleoProjectStore *store, QObject *parent = nullptr);

    // Algorithm dialogs and output layers enumerate this project. Null falls
    // back to QgsProject::instance() for tests that use the singleton.
    void setProject(QgsProject *project);
    QgsProject *project() const;
    const QgsProcessingAlgorithm *findAlgorithm(const QString &algorithmId) const;

    // 任务线程可在计算过程中请求取消，并把 0–100 的进度送回界面。
    struct ProcessingHooks
    {
        std::function<bool()> cancelled;
        std::function<void(double)> progress;
    };

    // Synchronous run (tests + small tasks). Returns algorithm outputs map.
    QVariantMap run(const QString &algorithmId, const QVariantMap &parameters, QString *error = nullptr,
                    const ProcessingHooks &hooks = {});

    // Inputs are private layers built on the calling thread with an explicit
    // common CRS. This path does not bind a project or consult the registry.
    static QVariantMap runFrozenConstraintIdw(const QVariantMap &parameters, QString *error,
                                             const ProcessingHooks &hooks);

    // List available paleo:* algorithm ids.
    QStringList paleoAlgorithmIds() const;

    // All registered algorithm ids ("provider:alg"), sorted — for algorithm
    // pickers that need the full Processing registry, not just paleo:*.
    QStringList algorithmIds() const;
    bool algorithmRequiresParameter(const QString &algorithmId, const QString &name) const;

  private:
    // #779：processing registry 的读（algorithmById / algorithms）与写
    // （addProvider / addAlgorithm）没有内部锁，而 run() 会被 worker 线程调用
    // （constraintfactorjobs / MappingWorkbench 转面）。注册表访问一律走这把
    // 锁，避免与启动期/设置面的注册表写入并发。
    const QgsProcessingAlgorithm *lookupAlgorithm(const QString &algorithmId) const;
    // 真正干活的同步 run（在调用者线程执行）；run() 只负责线程路由。
    QVariantMap runBlocking(const QString &algorithmId, const QVariantMap &parameters, QString *error,
                            const ProcessingHooks &hooks);
    static QVariantMap runAlgorithm(const QgsProcessingAlgorithm &algorithm, const QString &algorithmId,
                                    const QVariantMap &parameters, const QgsCoordinateTransformContext &transform,
                                    QString *error, const ProcessingHooks &hooks);

    QMutex m_contextMutex;
    mutable QMutex m_registryMutex;
    QgsCoordinateTransformContext m_transformSnapshot;
    QMetaObject::Connection m_contextConnection;
    PaleoProjectStore *m_store;
    QPointer<QgsProject> m_project;
};
