// 层：功能
#include "vdbbatchprogress.h"

#include "../services/vdbgateway.h"

#include <QRegularExpression>
#include <QThread>

#include <atomic>
#include <memory>
#include <vector>

namespace paleo::vdb {

void runVdbParallelWorkers(int itemCount, int maxWorkers, const VdbConnectionSettings &settings,
                           const std::function<bool()> &cancelled,
                           const std::function<void(int index, VdbGateway &gateway)> &work) {
  if (itemCount <= 0 || !work) return;
  const int workerCount = qBound(1, maxWorkers, itemCount);
  if (workerCount == 1) {
    VdbGateway gateway;
    gateway.applySettings(settings);
    gateway.setCancelCheck(cancelled);
    for (int i = 0; i < itemCount; ++i) {
      if (cancelled && cancelled()) break;
      work(i, gateway);
    }
    gateway.setCancelCheck({});
    return;
  }
  std::atomic<int> cursor{0};
  std::vector<std::unique_ptr<QThread>> threads;
  threads.reserve(size_t(workerCount));
  for (int w = 0; w < workerCount; ++w) {
    std::unique_ptr<QThread> thread(QThread::create([&cursor, itemCount, settings, cancelled, &work] {
      VdbGateway gateway;
      gateway.applySettings(settings);
      gateway.setCancelCheck(cancelled);
      while (true) {
        if (cancelled && cancelled()) break;
        const int idx = cursor.fetch_add(1);
        if (idx >= itemCount) break;
        work(idx, gateway);
      }
      gateway.setCancelCheck({});
    }));
    thread->setObjectName(QStringLiteral("vdb-xfer-%1").arg(w + 1));
    thread->start(QThread::LowPriority);
    threads.push_back(std::move(thread));
  }
  for (const auto &thread : threads) thread->wait();
}

QString normalizeVdbCrs(const QString &crs) {
  const QString trimmed = crs.trimmed();
  if (trimmed.isEmpty()) return {};
  bool digits = true;
  for (const QChar c : trimmed) {
    if (!c.isDigit()) {
      digits = false;
      break;
    }
  }
  return digits ? QStringLiteral("EPSG:") + trimmed : trimmed;
}

bool isVdbWktCrs(const QString &crs) {
  const QString upper = crs.trimmed().toUpper();
  return upper.startsWith(QLatin1String("PROJCS[")) ||
         upper.startsWith(QLatin1String("GEOGCS[")) ||
         upper.startsWith(QLatin1String("PROJCRS[")) ||
         upper.startsWith(QLatin1String("GEOGCRS[")) ||
         upper.startsWith(QLatin1String("COMPD_CS[")) ||
         upper.startsWith(QLatin1String("COMPOUNDCRS["));
}

QString extractVdbEpsgCode(const QString &crs) {
  static const QRegularExpression kEpsg(QStringLiteral("^EPSG:(\\d+)$"),
                                        QRegularExpression::CaseInsensitiveOption);
  const QString normalized = normalizeVdbCrs(crs);
  const auto match = kEpsg.match(normalized);
  return match.hasMatch() ? match.captured(1) : QString();
}

QString resolveVdbWireCrs(VdbGateway &gateway, const QString &crs, QHash<QString, QString> *cache) {
  const QString normalized = normalizeVdbCrs(crs);
  if (normalized.isEmpty() || isVdbWktCrs(normalized)) return normalized;
  if (cache && cache->contains(normalized)) return cache->value(normalized);

  QString resolved = normalized;
  const QString epsgCode = extractVdbEpsgCode(normalized);
  if (!epsgCode.isEmpty()) {
    QVector<VdbCrs> matches;
    const VdbError err = gateway.coordinateSystems(true, 1, 20, epsgCode, &matches);
    if (!err.has()) {
      for (const VdbCrs &candidate : matches) {
        if (extractVdbEpsgCode(candidate.code) == epsgCode && !candidate.wkt.trimmed().isEmpty()) {
          resolved = candidate.wkt.trimmed();
          break;
        }
      }
    }
  }
  if (cache) cache->insert(normalized, resolved);
  return resolved;
}

bool VdbBatchProgressTracker::isTerminal(VdbBatchPhase phase) {
  return phase == VdbBatchPhase::Succeeded ||
         phase == VdbBatchPhase::Failed ||
         phase == VdbBatchPhase::Cancelled ||
         phase == VdbBatchPhase::NeedsReview;
}

void VdbBatchProgressTracker::init(VdbDirection direction, const QVector<VdbBatchItemProgress> &items) {
  const QMutexLocker lock(&m_mutex);
  m_direction = direction;
  m_items = items;
  m_phaseStartMs.fill(-1, items.size());
  m_indexByKey.clear();
  for (int i = 0; i < items.size(); ++i)
    m_indexByKey.insert(items.at(i).key, i);
  m_clock.start();
  m_started = true;
}

void VdbBatchProgressTracker::setJobId(qint64 jobId) {
  const QMutexLocker lock(&m_mutex);
  m_jobId = jobId;
}

void VdbBatchProgressTracker::setConcurrency(int concurrency) {
  const QMutexLocker lock(&m_mutex);
  m_concurrency = qMax(1, concurrency);
}

void VdbBatchProgressTracker::closePhaseTimer(int index, qint64 nowMs) {
  const qint64 startMs = m_phaseStartMs.at(index);
  if (startMs < 0) return;
  const qint64 delta = qMax<qint64>(0, nowMs - startMs);
  VdbBatchItemProgress &item = m_items[index];
  switch (item.phase) {
  case VdbBatchPhase::Submitting:
    item.submitMs = qMax<qint64>(0, item.submitMs) + delta;
    break;
  case VdbBatchPhase::Converting:
    item.convertMs = qMax<qint64>(0, item.convertMs) + delta;
    break;
  case VdbBatchPhase::Transferring:
    item.transferMs = qMax<qint64>(0, item.transferMs) + delta;
    break;
  case VdbBatchPhase::Importing:
    item.importMs = qMax<qint64>(0, item.importMs) + delta;
    break;
  default:
    break;
  }
  m_phaseStartMs[index] = -1;
}

void VdbBatchProgressTracker::setPhase(const QString &key, VdbBatchPhase phase, const QString &detail) {
  const QMutexLocker lock(&m_mutex);
  if (!m_started) {
    m_clock.start();
    m_started = true;
  }
  const int index = m_indexByKey.value(key, -1);
  if (index < 0) return;
  const qint64 nowMs = m_clock.elapsed();
  VdbBatchItemProgress &item = m_items[index];
  if (item.phase == phase) {
    if (!detail.isEmpty()) item.detail = detail;
    return;
  }
  closePhaseTimer(index, nowMs);
  item.phase = phase;
  if (!detail.isEmpty() || isTerminal(phase)) item.detail = detail;
  if (isTerminal(phase)) {
    item.totalMs = qMax<qint64>(0, nowMs);
  } else if (phase != VdbBatchPhase::Waiting) {
    m_phaseStartMs[index] = nowMs;
  }
}

void VdbBatchProgressTracker::setTransferBytes(const QString &key, qint64 done, qint64 total) {
  const QMutexLocker lock(&m_mutex);
  const int index = m_indexByKey.value(key, -1);
  if (index < 0) return;
  m_items[index].bytesDone = done;
  m_items[index].bytesTotal = total;
}

void VdbBatchProgressTracker::finishRemaining(VdbBatchPhase fallbackPhase, const QString &detail) {
  const QMutexLocker lock(&m_mutex);
  const qint64 nowMs = m_started ? m_clock.elapsed() : 0;
  for (int i = 0; i < m_items.size(); ++i) {
    if (isTerminal(m_items.at(i).phase)) continue;
    closePhaseTimer(i, nowMs);
    m_items[i].phase = fallbackPhase;
    m_items[i].totalMs = qMax<qint64>(0, nowMs);
    if (!detail.isEmpty()) m_items[i].detail = detail;
  }
}

VdbBatchProgressSnapshot VdbBatchProgressTracker::snapshot(bool finished, bool cancelled) const {
  const QMutexLocker lock(&m_mutex);
  VdbBatchProgressSnapshot snap;
  snap.direction = m_direction;
  snap.jobId = m_jobId;
  snap.finished = finished;
  snap.cancelled = cancelled;
  snap.total = m_items.size();
  snap.concurrency = m_concurrency;
  snap.elapsedMs = m_started ? m_clock.elapsed() : 0;
  snap.items = m_items;
  for (int i = 0; i < snap.items.size(); ++i) {
    VdbBatchItemProgress &item = snap.items[i];
    if (m_phaseStartMs.at(i) >= 0 && !finished) {
      const qint64 live = qMax<qint64>(0, snap.elapsedMs - m_phaseStartMs.at(i));
      switch (item.phase) {
      case VdbBatchPhase::Submitting: item.submitMs = qMax<qint64>(0, item.submitMs) + live; break;
      case VdbBatchPhase::Converting: item.convertMs = qMax<qint64>(0, item.convertMs) + live; break;
      case VdbBatchPhase::Transferring: item.transferMs = qMax<qint64>(0, item.transferMs) + live; break;
      case VdbBatchPhase::Importing: item.importMs = qMax<qint64>(0, item.importMs) + live; break;
      default: break;
      }
      item.totalMs = snap.elapsedMs;
    }
    if (isTerminal(item.phase)) ++snap.completed;
    if (item.phase == VdbBatchPhase::Succeeded) ++snap.succeeded;
    else if (item.phase == VdbBatchPhase::Failed) ++snap.failed;
    else if (item.phase == VdbBatchPhase::NeedsReview) ++snap.pendingReview;
  }
  return snap;
}

} // namespace paleo::vdb
