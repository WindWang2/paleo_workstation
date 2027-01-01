// 层：数据
#pragma once
namespace paleo::data { struct ModelChangeHead; }
#include <QList>
#include <QString>
#include <functional>
class DataCatalog;

namespace paleo::area_model {
struct OrphanStagingInfo {
  QString path;
  qint64 bytes = 0;
};
// The prepared root is an operation-owned .paleo-area-* project, never a source directory.
// Success means the model is published; its backup remains until projection completes.
bool publishPreparedModel(const QString &project, const QString &stagingProject,
                          const paleo::data::ModelChangeHead &expected, QString *error);
bool hasPendingModelPublication(const QString &project);
// Scans sibling .paleo-area-* directories not referenced by any active publication intent
// and not currently locked by a live import or model write lease.
QList<OrphanStagingInfo> scanOrphanModelStaging(const QString &project);
int cleanupOrphanModelStaging(const QString &project, qint64 *freedBytes = nullptr);
// The callback must durably project model changes, including its Catalog watermark.
// Recovery never reparses an original source and never overwrites a conflicting model.
bool recoverModelPublication(const QString &project,
    const std::function<bool(QString *)> &projectChanges, QString *error);
bool recoverModelPublication(DataCatalog &catalog, QString *error);
}
