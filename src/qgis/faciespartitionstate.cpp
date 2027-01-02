// 层：QGIS 封装
#include "faciespartitionstate.h"

#include "../io/atomicwrite.h"
#include "../metadata/managedpath.h"

#include <QAtomicInt>
#include <QCryptographicHash>
#include <QObject>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>

namespace {
constexpr qint64 kMaxFootprintBytes = 16 * 1024 * 1024;
bool fail(QString *error, const QString &text) { if (error) *error = text; return false; }
}

// #535：跨层状态访问器的唯一实现处。键名与契约见 faciespartitionstate.h。
namespace FaciesPartitionState {
bool isPartition(const QgsVectorLayer *v) {
  return v && v->geometryType() == Qgis::GeometryType::Polygon &&
      v->customProperty(kRequireTopology).toBool();
}
void setRequireTopology(QgsVectorLayer *v, bool on) {
  if (v) v->setCustomProperty(kRequireTopology, on);
}
QVariantList schema(const QgsVectorLayer *v) { return v->customProperty(kSchema).toList(); }
void setSchema(QgsVectorLayer *v, const QVariantList &rows) {
  if (v) v->setCustomProperty(kSchema, rows);
}
QString frozenFootprint(const QgsVectorLayer *v) { return v->customProperty(kFrozenFootprint).toString(); }
bool hasFrozenFootprint(const QgsVectorLayer *v) { return v->customProperty(kFrozenFootprint).isValid(); }
void setFrozenFootprint(QgsVectorLayer *v, const QString &base64Wkb) {
  if (v) v->setCustomProperty(kFrozenFootprint, base64Wkb);
}
QString operation(const QgsVectorLayer *v) { return v->property(kOperation).toString(); }
void setOperation(QgsVectorLayer *v, const QString &kind) { v->setProperty(kOperation, kind); }
QString evidenceFailure(const QgsVectorLayer *v) { return v->property(kEvidenceFailure).toString(); }
void setEvidenceFailure(QgsVectorLayer *v, const QString &reason) {
  v->setProperty(kEvidenceFailure, reason.isEmpty() ? QVariant() : QVariant(reason));
}
QVariantMap evidenceFailures(const QgsVectorLayer *v) { return v->property(kEvidenceFailures).toMap(); }
void setEvidenceFailures(QgsVectorLayer *v, const QVariantMap &failures) {
  v->setProperty(kEvidenceFailures, failures.isEmpty() ? QVariant() : QVariant(failures));
}
bool commitRejected(const QgsVectorLayer *v) { return v->property(kCommitRejected).toBool(); }
void setCommitRejected(QgsVectorLayer *v, bool rejected) {
  v->setProperty(kCommitRejected, rejected ? QVariant(true) : QVariant());
}
QObject *workbenchBinding(const QObject *observer) {
  return observer ? observer->property(kWorkbenchBinding).value<QObject *>() : nullptr;
}
void setWorkbenchBinding(QObject *observer, QObject *workbench) {
  if (observer) observer->setProperty(kWorkbenchBinding, QVariant::fromValue(workbench));
}
QString bindingSignature(const QgsVectorLayer *v) {
  return v ? v->property(kBindingSignature).toString() : QString();
}
void setBindingSignature(QgsVectorLayer *v, const QString &signature) {
  if (v) v->setProperty(kBindingSignature, signature);
}
// P5 W6：loadFootprint 调用计数（诊断 oracle，供绑定签名回归断言）。
QAtomicInt g_footprintReads{0};
int footprintReadCount() {
  return g_footprintReads.loadAcquire();
}
QVariantMap saveFootprint(const QString &projectDir, const QString &workingPath,
                          const QString &base64Wkb, QString *error) {
  if (base64Wkb.isEmpty()) return {};
  const auto bytes = QByteArray::fromBase64(base64Wkb.toLatin1());
  const auto relative = footprintSidecarPath(workingPath);
  // working_path 来自 version.extra（工程数据可控）：先按工程内受管路径校验，
  // 拒绝绝对路径/.. 等越界拼接，再落盘。
  const auto target = paleo::managedpath::resolveManagedPath(projectDir, relative);
  if (target.isEmpty()) {
    fail(error, QObject::tr("无法写入相图覆盖范围文件：%1").arg(relative));
    return {};
  }
  // 原子整写并校验（旧实现忽略 write() 返回值，磁盘满时留半截 WKB 却照常
  // 登记摘要）。
  QString writeErr;
  if (!paleo::writeFileAtomic(target, bytes, &writeErr,
                              /*mkdirs=*/true)) {
    fail(error, QObject::tr("无法写入相图覆盖范围文件：%1").arg(writeErr));
    return {};
  }
  QgsGeometry geometry; geometry.fromWkb(bytes);
  const auto box = geometry.boundingBox();
  // 可读摘要：bbox / 面积 / 部件数 / sha256——脱离 GEOS 序列化格式也能看懂。
  QVariantMap summary{{"bbox", QVariantList{box.xMinimum(), box.yMinimum(),
                                            box.xMaximum(), box.yMaximum()}},
                      {"area", geometry.area()},
                      {"parts", geometry.isMultipart() ? geometry.asGeometryCollection().size() : 1},
                      {"sha256", QString::fromLatin1(
                                     QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())}};
  return {{QString::fromLatin1(kFootprintPathKey), relative},
          {QString::fromLatin1(kFootprintSummaryKey), summary}};
}
QString loadFootprint(const QString &projectDir, const QVariantMap &extra) {
  g_footprintReads.fetchAndAddRelease(1); // P5 W6：诊断 oracle
  const auto relative = extra.value(QString::fromLatin1(kFootprintPathKey)).toString();
  if (!relative.isEmpty()) {
    // partition_footprint_path 来自 version.extra（不可信）：只读工程内受管
    // 相对路径，并加大小闸防整读任意大文件/OOM。
    const auto target = paleo::managedpath::resolveManagedPath(projectDir, relative);
    if (!target.isEmpty()) {
      QFile file(target);
      if (file.open(QIODevice::ReadOnly) && file.size() <= kMaxFootprintBytes)
        return QString::fromLatin1(file.readAll().toBase64());
    }
  }
  // 读取兼容：#540 子项 2 之前的版本把 WKB base64 直接钉在 extra 里。
  return extra.value(QString::fromLatin1(kLegacyFootprintWkbKey)).toString();
}
} // namespace FaciesPartitionState
