// 层：视图
#include "vdbpanelwiring.h"
#include "vdbbatchprogressdialog.h"
#include "vdbconnectiondialog.h"
#include "vdbdownloadpage.h"
#include "vdberrortext.h"
#include "vdbexchangedialog.h"
#include "vdbpreviewdialog.h"
#include "vdbprojectpicker.h"
#include "vdbreceiverdialog.h"
#include "vdbtransferspage.h"
#include "vdbuploadeditdialog.h"
#include "vdbuploadpage.h"
#include "../../services/vdbtransferstore.h"

#include <QPointer>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <memory>

namespace paleo::vdb {
namespace {

VdbLastSelection buildLastSelection(const VdbDownloadPage *page, const QVector<VdbResourceQuery> &queries) {
  VdbLastSelection last;
  last.package = page->currentPackageId();
  last.object = page->objectFilter();
  if (!queries.isEmpty()) {
    last.source = queries.first().source;
    last.workArea = queries.first().projectId;
    QSet<QString> ids;
    for (const auto &q : queries)
      for (const auto &id : q.typeIds) ids.insert(id);
    last.datasetIds = QStringList(ids.cbegin(), ids.cend());
    std::sort(last.datasetIds.begin(), last.datasetIds.end());
  }
  return last;
}

bool sameFilterSelection(const VdbLastSelection &a, const VdbLastSelection &b) {
  return a.source == b.source && a.package == b.package && a.workArea == b.workArea &&
         a.object == b.object && a.targetCrs == b.targetCrs && a.datasetIds == b.datasetIds;
}

int uniqueAuthorizedDatasetCount(const VdbCatalogSnapshot &snapshot) {
  QSet<QString> uniqueIds;
  for (const VdbDataset &dataset : snapshot.datasets) {
    const QString key = !dataset.typeId.isEmpty() ? dataset.typeId : dataset.typeCode;
    if (!key.isEmpty()) uniqueIds.insert(key);
  }
  for (const VdbDataset &dataset : snapshot.uploadDatasets) {
    const QString key = !dataset.typeId.isEmpty() ? dataset.typeId : dataset.typeCode;
    if (!key.isEmpty()) uniqueIds.insert(key);
  }
  return uniqueIds.isEmpty() ? qMax(snapshot.datasets.size(), snapshot.uploadDatasets.size()) : uniqueIds.size();
}

void presentDialog(QDialog *dlg) {
  if (!dlg) return;
  if (dlg->isMinimized()) dlg->showNormal();
  else dlg->show();
  dlg->raise();
  dlg->activateWindow();
}

class WiringState final : public QObject {
public:
  WiringState(const VdbExchangeDialogs &dialogs, VdbExchangeWorkflow *w, VdbPanelHost h, QObject *owner)
      : QObject(owner), workflow(w), host(std::move(h)),
        downloadDialog(dialogs.downloadDialog), uploadDialog(dialogs.uploadDialog),
        recordsDialog(dialogs.recordsDialog),
        download(dialogs.downloadPage ? dialogs.downloadPage
                                      : (dialogs.downloadDialog ? qobject_cast<VdbDownloadPage *>(dialogs.downloadDialog->page()) : nullptr)),
        upload(dialogs.uploadPage ? dialogs.uploadPage
                                  : (dialogs.uploadDialog ? qobject_cast<VdbUploadPage *>(dialogs.uploadDialog->page()) : nullptr)),
        records(dialogs.recordsPage ? dialogs.recordsPage
                                    : (dialogs.recordsDialog ? qobject_cast<VdbTransferRecordsPage *>(dialogs.recordsDialog->page()) : nullptr)) {}

  bool aliveUi() const { return downloadDialog || uploadDialog || recordsDialog; }

  QWidget *dialogParentFor(QWidget *preferred) const {
    if (preferred) return preferred->window();
    if (downloadDialog) return downloadDialog;
    if (uploadDialog) return uploadDialog;
    return recordsDialog;
  }

  void forEachDialog(const std::function<void(VdbExchangeDialog *)> &fn) const {
    for (VdbExchangeDialog *dlg : {downloadDialog.data(), uploadDialog.data(), recordsDialog.data()})
      if (dlg) fn(dlg);
  }

  void pushConnected(bool connected, const QString &env, const QString &loginName, const QString &reason = {}) {
    forEachDialog([&](VdbExchangeDialog *dlg) { dlg->setConnected(connected, env, loginName, reason); });
    if (download) download->setConnected(connected);
    if (upload) upload->setConnected(connected);
  }

  void pushCatalog(const VdbCatalogSnapshot &snap) {
    const int count = uniqueAuthorizedDatasetCount(snap);
    forEachDialog([count](VdbExchangeDialog *dlg) { dlg->setAuthorizedDatasets(count); });
    if (download) download->setCatalog(snap);
    if (upload) upload->setCatalog(snap);
  }

  void pushProjectOpen(bool open, bool hasGeoref, const QString &crs) {
    if (download) download->setProjectOpen(open, hasGeoref, crs);
    if (upload) upload->setProjectOpen(open, hasGeoref, crs);
    if (records) records->setProjectOpen(open);
  }

  void pushBusy(bool busy, const QString &stage) {
    const bool downloadBusy = busy && activeDownloadJob > 0;
    const bool uploadBusy = busy && activeUploadJob > 0;
    forEachDialog([&](VdbExchangeDialog *dlg) { dlg->setBusy(busy, stage); });
    if (download) download->setBusy(downloadBusy);
    if (upload) upload->setBusy(uploadBusy);
  }

  bool isStaleJob(qint64 jobId) const {
    return jobId > 0 && jobEpochs.contains(jobId) && jobEpochs.value(jobId) != projectEpoch;
  }

  void dropStaleJob(qint64 jobId) {
    jobEpochs.remove(jobId);
    const bool hadActive = jobId == activeDownloadJob || jobId == activeUploadJob;
    if (jobId == activeDownloadJob) activeDownloadJob = 0;
    if (jobId == activeUploadJob) activeUploadJob = 0;
    if (hadActive) {
      const bool any = activeDownloadJob > 0 || activeUploadJob > 0;
      pushBusy(any, activeDownloadJob > 0 ? QObject::tr("下载并导入中")
                                          : (activeUploadJob > 0 ? QObject::tr("上传中") : QString()));
    }
  }

  void pushTransferCount(int count) {
    forEachDialog([count](VdbExchangeDialog *dlg) { dlg->setTransferCount(count); });
  }

  bool isUploadVisible() const {
    return uploadDialog && uploadDialog->isVisible();
  }

  void refreshCatalog() {
    if (!aliveUi() || !workflow || catalogInFlight) return;
    catalogInFlight = true;
    const int epoch = ++catalogEpoch;
    QPointer<WiringState> alive(this);
    workflow->loadCatalog([alive, epoch](const VdbCatalogSnapshot &snap, const VdbError &error) {
      if (!alive || !alive->aliveUi() || !alive->workflow || epoch != alive->catalogEpoch) return;
      alive->catalogInFlight = false;
      alive->applyCatalogResult(snap, error);
    });
  }

  void applyCatalogResult(const VdbCatalogSnapshot &snap, const VdbError &error) {
    if (!aliveUi() || !workflow) return;
    const QString env = vdbEnvironmentName(QUrl(workflow->settings().baseUrl));
    if (error.has()) {
      catalogLoaded = false;
      pushConnected(false, env, {}, vdbErrorText(error));
      return;
    }
    snapshot = snap;
    catalogLoaded = true;
    pushCatalog(snapshot);
    pushConnected(true, env, snapshot.loginName);
    refreshLocalUploadable();
  }

  void refreshLocalUploadable() {
    if (!aliveUi() || !workflow || !upload) return;
    if (!workflow->hasProject()) {
      upload->setUploadable({}, {});
      return;
    }
    const auto list = workflow->listUploadable();
    upload->setUploadable(list.valueOr(QVector<VdbExchangeWorkflow::Uploadable>()), list.message());
    upload->setLocalUploadable(workflow->prepareAllUploadable());
  }

  void refreshTransfers() {
    if (!aliveUi() || !workflow) return;
    auto *store = workflow->store();
    if (!workflow->hasProject() || !store || !store->isOpen()) {
      pushTransferCount(0);
      if (records) records->setTransfers({}, {});
      if (download) download->setTransfers({});
      if (upload) upload->setTransfers({});
      return;
    }
    const auto all = store->records();
    QStringList inFlight;
    for (const auto &rec : all)
      if (workflow->jobOfTransfer(rec.id) > 0) inFlight.append(rec.id);
    pushTransferCount(all.size());
    if (records) records->setTransfers(all, inFlight);
    if (download) download->setTransfers(all);
    if (upload) upload->setTransfers(all);
  }

  void refreshProject() {
    if (!aliveUi() || !workflow) return;
    // 每次工程生命周期变化都开新代次：在途作业的迟到回包不得写入新工程的页面。
    ++projectEpoch;
    const bool hadInFlight = activeDownloadJob > 0 || activeUploadJob > 0 || !jobEpochs.isEmpty();
    activeDownloadJob = 0;
    activeUploadJob = 0;
    if (hadInFlight) pushBusy(false, QString());
    const bool hasProject = workflow->hasProject();
    pushProjectOpen(hasProject, workflow->projectHasGeoreference(), workflow->projectCrs());
    if (!workflow->hasProject() && openPicker) {
      openPicker->close();
      openPicker.clear();
    }
    if (download) download->resetResults();
    refreshTransfers();
    if (catalogLoaded || isUploadVisible()) refreshLocalUploadable();
  }

  void runResourceQueries(const QVector<VdbResourceQuery> &queries) {
    if (!download || !workflow) return;
    if (queries.isEmpty()) {
      ++queryEpoch; // 使在途旧查询失效，避免迟到结果回填已清空的表
      download->setResources(VdbDownloadPage::Page{});
      return;
    }
    rememberSelection(buildLastSelection(download, queries));

    const int epoch = ++queryEpoch;
    struct Fanout {
      int remaining = 0;
      QVector<VdbResource> rows;
      qint64 knownTotal = 0;
      bool hasTotal = false;
      int maxPageCount = 0;
      bool mayHaveMore = false;
      VdbError firstError;
    };
    auto fan = std::make_shared<Fanout>();
    fan->remaining = queries.size();
    QPointer<WiringState> alive(this);

    for (const auto &q : queries) {
      workflow->loadResources(q, [alive, epoch, fan](const QVector<VdbResource> &rows, qint64 total,
                                                     const VdbError &err) {
        if (!alive || !alive->download || epoch != alive->queryEpoch) return;
        if (err.has() && !fan->firstError.has()) fan->firstError = err;
        else if (!err.has()) {
          fan->rows += rows;
          if (total >= 0) {
            fan->knownTotal += total;
            fan->hasTotal = true;
            const int pages = qMax(1, int((total + kVdbPageSize - 1) / kVdbPageSize));
            fan->maxPageCount = qMax(fan->maxPageCount, pages);
          } else if (rows.size() >= kVdbPageSize) {
            fan->mayHaveMore = true;
          }
        }
        if (--fan->remaining > 0) return;
        if (fan->firstError.has()) {
          alive->download->showError(vdbErrorText(fan->firstError));
          return;
        }
        VdbDownloadPage::Page merged;
        merged.rows = std::move(fan->rows);
        merged.total = fan->hasTotal ? fan->knownTotal : -1;
        merged.pageCount = fan->maxPageCount;
        merged.mayHaveMore = fan->mayHaveMore;
        alive->download->setResources(merged);
      });
    }
  }

  void rememberSelection(const VdbLastSelection &last, bool force = false) {
    if (!force && hasRemembered && sameFilterSelection(lastRemembered, last)) return;
    hasRemembered = true;
    lastRemembered = last;
    if (host.remember) host.remember(last);
    else if (workflow) workflow->rememberLastSelection(last);
  }

  void openUploadEdit(const QVector<int> &rows, bool batch) {
    if (!upload || !workflow || !aliveUi() || rows.isEmpty()) return;
    QVector<VdbExchangeWorkflow::UploadItemInput> allItems = upload->items();
    QVector<VdbExchangeWorkflow::UploadItemInput> targetItems;
    QSet<QString> botSet;
    for (int r : rows) {
      if (r < 0 || r >= allItems.size()) continue;
      targetItems.append(allItems.at(r));
      for (const QString &b : upload->authorizedBotsFor(allItems.at(r).dataset)) botSet.insert(b);
    }
    if (targetItems.isEmpty()) return;

    auto *dlg = new VdbUploadEditDialog(dialogParentFor(upload));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(true);
    QPointer<VdbUploadEditDialog> dlgPtr(dlg);
    QPointer<WiringState> alive(this);
    QObject::connect(dlg, &VdbUploadEditDialog::objectSearchRequested, dlg,
                     [alive, dlgPtr](const QString &bot, const QString &kw) {
                       if (!alive || !alive->workflow) return;
                       alive->workflow->loadObjects(bot, QString(), kw,
                                                    [dlgPtr](const QVector<VdbChoice> &choices, const VdbError &err) {
                                                      if (!dlgPtr) return;
                                                      if (err.has()) {
                                                        dlgPtr->showError(vdbErrorText(err));
                                                        return;
                                                      }
                                                      dlgPtr->setObjects(choices);
                                                    });
                     });
    QObject::connect(dlg, &VdbUploadEditDialog::workAreaSearchRequested, dlg, [alive, dlgPtr](const QString &kw) {
      if (!alive || !alive->workflow) return;
      alive->workflow->loadWorkAreas(kw, [dlgPtr](const QVector<VdbChoice> &choices, const VdbError &err) {
        if (!dlgPtr) return;
        if (err.has()) {
          dlgPtr->showError(vdbErrorText(err));
          return;
        }
        dlgPtr->setWorkAreas(choices);
      });
    });

    const QStringList bots(botSet.cbegin(), botSet.cend());
    if (batch) dlg->setBatchItems(targetItems, bots, snapshot.objects, snapshot.workAreas);
    else dlg->setSingleItem(targetItems.first(), bots, snapshot.objects, snapshot.workAreas);

    QObject::connect(dlg, &QDialog::accepted, dlg, [alive, dlgPtr, rows] {
      if (!alive || !alive->upload || !dlgPtr) return;
      auto currentItems = alive->upload->items();
      dlgPtr->applyTo(currentItems, rows);
      alive->upload->replaceItemsAt(rows, currentItems);
    });
    dlg->open();
  }

  void showPreviewFiles(const QVector<VdbPreviewFile> &files, const VdbError &err, QWidget *preferredParent) {
    if (!aliveUi()) return;
    auto *dlg = new VdbPreviewDialog(dialogParentFor(preferredParent));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(true);
    if (err.has() && files.isEmpty()) dlg->setFile(QObject::tr("预览"), {}, vdbErrorText(err));
    else dlg->setFiles(files);
    dlg->open();
  }

  void showBatchProgress(const VdbBatchProgressSnapshot &snap) {
    if (!aliveUi() || snap.total <= 1 || isStaleJob(snap.jobId)) return;
    QPointer<VdbBatchProgressDialog> &slot =
        snap.direction == VdbDirection::Download ? batchDownloadDialog : batchUploadDialog;
    qint64 &openedJob =
        snap.direction == VdbDirection::Download ? openedBatchDownloadJob : openedBatchUploadJob;
    if (!slot) {
      slot = new VdbBatchProgressDialog(snap.direction,
                                        dialogParentFor(snap.direction == VdbDirection::Download
                                                            ? static_cast<QWidget *>(download)
                                                            : static_cast<QWidget *>(upload)));
      QPointer<WiringState> alive(this);
      QObject::connect(slot, &VdbBatchProgressDialog::cancelRequested, slot, [alive](qint64 jobId) {
        if (alive && alive->workflow && jobId > 0) alive->workflow->cancel(jobId);
      });
    }
    slot->applySnapshot(snap);
    if (snap.jobId > 0 && openedJob != snap.jobId) {
      openedJob = snap.jobId;
      presentDialog(slot);
    }
  }

  QPointer<VdbExchangeWorkflow> workflow;
  VdbPanelHost host;
  QPointer<VdbExchangeDialog> downloadDialog;
  QPointer<VdbExchangeDialog> uploadDialog;
  QPointer<VdbExchangeDialog> recordsDialog;
  QPointer<VdbDownloadPage> download;
  QPointer<VdbUploadPage> upload;
  QPointer<VdbTransferRecordsPage> records;
  QPointer<VdbProjectPicker> openPicker;
  QPointer<VdbBatchProgressDialog> batchDownloadDialog;
  QPointer<VdbBatchProgressDialog> batchUploadDialog;

  VdbCatalogSnapshot snapshot;
  VdbLastSelection lastRemembered;
  bool hasRemembered = false;
  bool catalogLoaded = false;
  bool catalogInFlight = false;
  int catalogEpoch = 0;
  int packageEpoch = 0;
  int datasetEpoch = 0;
  int objectEpoch = 0;
  int uploadDatasetEpoch = 0;
  int queryEpoch = 0;
  qint64 activeDownloadJob = 0;
  qint64 activeUploadJob = 0;
  int projectEpoch = 0;
  QHash<qint64, int> jobEpochs; // 发起作业时的工程代次；代次不符的迟到回包丢弃
  qint64 openedBatchDownloadJob = 0;
  qint64 openedBatchUploadJob = 0;
};

void connectWorkflowSignals(WiringState *state) {
  QPointer<WiringState> alive(state);
  QObject::connect(state->workflow, &VdbExchangeWorkflow::settingsChanged, state, [alive] {
    if (!alive) return;
    alive->catalogLoaded = false;
    alive->catalogInFlight = false;
    ++alive->queryEpoch;
    if (alive->download) alive->download->setResources(VdbDownloadPage::Page{});
    alive->refreshCatalog();
  });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::projectChanged, state, [alive] {
    if (alive) alive->refreshProject();
  });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::transfersChanged, state, [alive] {
    if (alive) alive->refreshTransfers();
  });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::downloadProgress, state,
                   [alive](qint64 jobId, int completed, int total, int succeeded, int failed, const QString &detail) {
                     if (!alive || !alive->download) return;
                     if (alive->isStaleJob(jobId)) return;
                     if (alive->activeDownloadJob == 0 || jobId == alive->activeDownloadJob)
                       alive->download->setDownloadProgress(completed, total, succeeded, failed, detail);
                   });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::downloadBatchProgress, state,
                   [alive](const VdbBatchProgressSnapshot &snap) {
                     if (alive) alive->showBatchProgress(snap);
                   });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::uploadBatchProgress, state,
                   [alive](const VdbBatchProgressSnapshot &snap) {
                     if (alive) alive->showBatchProgress(snap);
                   });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::downloadFinished, state,
                   [alive](qint64 jobId, const QVector<VdbDownloadResult> &results) {
                     if (!alive) return;
                     if (alive->isStaleJob(jobId)) {
                       alive->dropStaleJob(jobId);
                       return;
                     }
                     alive->jobEpochs.remove(jobId);
                     if (jobId == alive->activeDownloadJob || alive->activeDownloadJob == 0) {
                       alive->activeDownloadJob = 0;
                       alive->pushBusy(alive->activeUploadJob > 0,
                                       alive->activeUploadJob > 0 ? QObject::tr("上传中") : QString());
                     }
                     if (alive->download) alive->download->setResults(results);
                     if (alive->host.finished) alive->host.finished(results);
                     alive->refreshTransfers();
                     if (alive->isUploadVisible()) alive->refreshLocalUploadable();
                   });
  QObject::connect(state->workflow, &VdbExchangeWorkflow::uploadFinished, state,
                   [alive](qint64 jobId, const QVector<VdbUploadResult> &results) {
                     if (!alive) return;
                     if (alive->isStaleJob(jobId)) {
                       alive->dropStaleJob(jobId);
                       return;
                     }
                     alive->jobEpochs.remove(jobId);
                     if (jobId == alive->activeUploadJob || alive->activeUploadJob == 0) {
                       alive->activeUploadJob = 0;
                       alive->pushBusy(alive->activeDownloadJob > 0,
                                       alive->activeDownloadJob > 0 ? QObject::tr("下载并导入中") : QString());
                     }
                     if (alive->upload) alive->upload->finishRun(results);
                     if (alive->host.uploaded) alive->host.uploaded(results);
                     alive->refreshTransfers();
                   });
}

void connectDialogsAndWorkflow(WiringState *state) {
  QPointer<WiringState> alive(state);
  state->forEachDialog([state, alive](VdbExchangeDialog *dlg) {
    QPointer<VdbExchangeDialog> dlgPtr(dlg);
    QObject::connect(dlg, &VdbExchangeDialog::shown, state, [alive] {
      if (alive && !alive->catalogLoaded) alive->refreshCatalog();
    });
    QObject::connect(dlg, &VdbExchangeDialog::settingsRequested, state, [alive, dlgPtr] {
      if (alive && alive->workflow && dlgPtr) openVdbConnectionDialog(alive->workflow, dlgPtr);
    });
    QObject::connect(dlg, &VdbExchangeDialog::recordsRequested, state, [alive] {
      if (alive && alive->recordsDialog) presentDialog(alive->recordsDialog);
    });
  });
  if (state->uploadDialog) {
    QObject::connect(state->uploadDialog, &VdbExchangeDialog::shown, state, [alive] {
      if (alive) alive->refreshLocalUploadable();
    });
  }
  connectWorkflowSignals(state);
}

void connectDownloadPage(WiringState *state) {
  auto *dl = state->download.data();
  if (!dl) return;
  QPointer<WiringState> alive(state);
  QObject::connect(dl, &VdbDownloadPage::packagesRequested, state,
                   [alive](int page, int size, const QString &sw, const QString &creator) {
                     if (!alive || !alive->workflow) return;
                     const int epoch = ++alive->packageEpoch;
                     alive->workflow->loadPackages(
                         page, size, sw, creator,
                         [alive, epoch, page, size](const QVector<VdbPackage> &pkgs, qint64 total, const VdbError &err) {
                           if (!alive || !alive->download || epoch != alive->packageEpoch) return;
                           if (!err.has()) alive->download->setPackages(pkgs, total, page, size);
                           else alive->download->showError(vdbErrorText(err));
                         });
                   });
  QObject::connect(dl, &VdbDownloadPage::packageSelected, state, [alive](const QString &pkgId) {
    if (!alive || !alive->workflow || !alive->download) return;
    const int epoch = ++alive->datasetEpoch;
    if (pkgId.isEmpty()) {
      alive->download->setDatasets({}); // 空包：清空数据集树与资源列表
      return;
    }
    alive->workflow->loadDatasets(false, pkgId, {}, [alive, epoch](const QVector<VdbDataset> &ds, const VdbError &err) {
      if (!alive || !alive->download || epoch != alive->datasetEpoch) return;
      if (err.has()) {
        alive->download->setDatasets({}); // 加载失败不留旧包数据集
        alive->download->showError(vdbErrorText(err));
        return;
      }
      alive->download->setDatasets(ds);
    });
  });
  QObject::connect(dl, &VdbDownloadPage::objectsRequested, state,
                   [alive](const QString &bot, const QString &projectId, const QString &kw) {
                     if (!alive || !alive->workflow) return;
                     const int epoch = ++alive->objectEpoch;
                     alive->workflow->loadObjects(
                         bot, projectId, kw, [alive, epoch](const QVector<VdbChoice> &objs, const VdbError &err) {
                           if (!alive || !alive->download || epoch != alive->objectEpoch) return;
                           if (err.has()) {
                             ++alive->queryEpoch; // 丢掉按上一组对象发出的资源查询
                             alive->download->setObjects({});
                             alive->download->showError(vdbErrorText(err));
                             return;
                           }
                           alive->download->setObjects(objs);
                         });
                   });
  QObject::connect(dl, &VdbDownloadPage::filtersChanged, state, [alive](const QVector<VdbResourceQuery> &queries) {
    if (alive) alive->runResourceQueries(queries);
  });
  QObject::connect(dl, &VdbDownloadPage::previewRequested, state, [alive](const VdbDownloadRequest &req) {
    if (!alive || !alive->workflow) return;
    alive->workflow->previewDownloads(req, [alive](const QVector<VdbPreviewFile> &files, const VdbError &err) {
      if (alive) alive->showPreviewFiles(files, err, alive->download);
    });
  });
  QObject::connect(dl, &VdbDownloadPage::downloadRequested, state, [alive](const VdbDownloadRequest &req) {
    if (!alive || !alive->workflow || !alive->download || !alive->aliveUi()) return;
    // 下载只刷新包，保留已记住的筛选（空 queries 重建会清掉来源/工区/数据集）。
    if (alive->hasRemembered) {
      VdbLastSelection last = alive->lastRemembered;
      last.package = alive->download->currentPackageId();
      alive->rememberSelection(last, true);
    } else {
      alive->rememberSelection(buildLastSelection(alive->download, {}), true);
    }
    const qint64 id = alive->workflow->downloadAndImport(req);
    if (id > 0) {
      alive->activeDownloadJob = id;
      alive->jobEpochs.insert(id, alive->projectEpoch);
      alive->pushBusy(true, QObject::tr("下载并导入中"));
      alive->refreshTransfers();
    }
  });
  QObject::connect(dl, &VdbDownloadPage::cancelDownloadRequested, state, [alive] {
    if (alive && alive->workflow && alive->activeDownloadJob > 0)
      alive->workflow->cancel(alive->activeDownloadJob);
  });
  QObject::connect(dl, &VdbDownloadPage::locateRequested, state, [alive](const QString &assetId) {
    if (alive && alive->host.locate) alive->host.locate(assetId);
  });
}

void connectUploadPage(WiringState *state) {
  auto *up = state->upload.data();
  if (!up) return;
  QPointer<WiringState> alive(state);
  QObject::connect(up, &VdbUploadPage::pickRequested, state, [alive] {
    if (!alive || !alive->workflow || !alive->aliveUi() || !alive->upload) return;
    if (alive->openPicker) {
      alive->openPicker->raise();
      alive->openPicker->activateWindow();
      return;
    }
    auto *picker = new VdbProjectPicker(alive->dialogParentFor(alive->upload));
    alive->openPicker = picker;
    picker->setAttribute(Qt::WA_DeleteOnClose);
    picker->setModal(true);
    const auto uploadable = alive->workflow->listUploadable();
    picker->setUploadable(uploadable.valueOr(QVector<VdbExchangeWorkflow::Uploadable>()), uploadable.message());
    QObject::connect(picker, &VdbProjectPicker::picked, picker,
                     [alive](const QVector<VdbExchangeWorkflow::Uploadable> &chosen) {
                       if (!alive || !alive->workflow || !alive->upload) return;
                       const auto prep = alive->workflow->prepareUpload(chosen);
                       alive->upload->addItems(prep.items, prep.refused + prep.blockers);
                     });
    picker->open();
  });
  QObject::connect(up, &VdbUploadPage::receiverSoftwareChanged, state, [alive](const QString &swId) {
    if (!alive || !alive->workflow || !alive->upload) return;
    const int epoch = ++alive->uploadDatasetEpoch;
    if (swId.isEmpty()) {
      alive->upload->setUploadDatasets(alive->snapshot.uploadDatasets);
      return;
    }
    alive->workflow->loadDatasets(true, {}, swId, [alive, epoch](const QVector<VdbDataset> &ds, const VdbError &err) {
      if (!alive || !alive->upload || epoch != alive->uploadDatasetEpoch) return;
      if (err.has()) {
        alive->upload->setUploadDatasets({});
        alive->upload->showError(vdbErrorText(err));
        return;
      }
      alive->upload->setUploadDatasets(ds);
    });
  });
  QObject::connect(up, &VdbUploadPage::receiversRequested, state, [alive](const QStringList &current) {
    if (!alive || !alive->aliveUi() || !alive->upload) return;
    auto *dlg = new VdbReceiverDialog(alive->dialogParentFor(alive->upload));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(true);
    if (!alive->snapshot.deptTree.isEmpty()) dlg->setDeptTree(alive->snapshot.deptTree, current);
    else dlg->setReceivers(alive->snapshot.receivers, current);
    QPointer<VdbReceiverDialog> dlgPtr(dlg);
    QObject::connect(dlg, &QDialog::accepted, dlg, [alive, dlgPtr] {
      if (alive && alive->upload && dlgPtr)
        alive->upload->setReceivers(dlgPtr->selected(), dlgPtr->selectedDisplayNames());
    });
    dlg->open();
  });
  QObject::connect(up, &VdbUploadPage::editItemRequested, state, [alive](int row) {
    if (alive) alive->openUploadEdit({row}, false);
  });
  QObject::connect(up, &VdbUploadPage::batchEditRequested, state, [alive](const QVector<int> &rows) {
    if (alive) alive->openUploadEdit(rows, true);
  });
  QObject::connect(up, &VdbUploadPage::previewBatchRequested, state,
                   [alive](const QVector<VdbExchangeWorkflow::UploadItemInput> &items) {
                     if (alive && alive->workflow)
                       alive->showPreviewFiles(alive->workflow->previewUploads(items), {}, alive->upload);
                   });
  QObject::connect(up, &VdbUploadPage::uploadRequested, state,
                   [alive](const QVector<VdbExchangeWorkflow::UploadItemInput> &items,
                           const QString &sw, const QStringList &recs) {
                     if (!alive || !alive->workflow || !alive->aliveUi()) return;
                     const qint64 id = alive->workflow->upload(items, sw, recs, true);
                     if (id > 0) {
                       alive->activeUploadJob = id;
                       alive->jobEpochs.insert(id, alive->projectEpoch);
                       alive->pushBusy(true, QObject::tr("上传中"));
                       alive->refreshTransfers();
                     }
                   });
  QObject::connect(up, &VdbUploadPage::cancelUploadRequested, state, [alive] {
    if (alive && alive->workflow && alive->activeUploadJob > 0)
      alive->workflow->cancel(alive->activeUploadJob);
  });
}

void connectRecordsPage(WiringState *state) {
  auto *rec = state->records.data();
  if (!rec) return;
  QPointer<WiringState> alive(state);
  QObject::connect(rec, &VdbTransferRecordsPage::cancelRequested, state, [alive](const QString &id) {
    if (!alive || !alive->workflow) return;
    const qint64 job = alive->workflow->jobOfTransfer(id);
    if (job > 0) alive->workflow->cancel(job);
  });
  QObject::connect(rec, &VdbTransferRecordsPage::retryRequested, state, [alive](const QString &id) {
    if (alive && alive->workflow) {
      const qint64 job = alive->workflow->retryUpload({id});
      if (job > 0) alive->jobEpochs.insert(job, alive->projectEpoch);
    }
  });
  QObject::connect(rec, &VdbTransferRecordsPage::reviewRequested, state, [alive](const QString &id, bool received) {
    if (alive && alive->workflow) {
      const qint64 job = alive->workflow->resolveNeedsReview(id, received);
      if (job > 0) alive->jobEpochs.insert(job, alive->projectEpoch);
    }
  });
}

} // namespace

void connectVdbDialogs(const VdbExchangeDialogs &dialogs, VdbExchangeWorkflow *workflow,
                       const VdbPanelHost &host, QObject *owner) {
  if (!workflow) return;
  QObject *parent = owner ? owner
                          : static_cast<QObject *>(dialogs.downloadDialog
                                                       ? dialogs.downloadDialog
                                                       : (dialogs.uploadDialog ? dialogs.uploadDialog : dialogs.recordsDialog));
  if (!parent) return;
  auto *state = new WiringState(dialogs, workflow, host, parent);
  if (!state->aliveUi()) {
    delete state;
    return;
  }
  connectDialogsAndWorkflow(state);
  connectDownloadPage(state);
  connectUploadPage(state);
  connectRecordsPage(state);
  state->refreshProject();
}

} // namespace paleo::vdb
