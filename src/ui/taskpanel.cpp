// 层：视图
#include "common/layouthelpers.h"
#include "common/screenfit.h"
#include "paleotheme_tokens.h"
#include "taskpanel.h"

#include "../metadata/paleoprojectstore.h"
#include "../services/paleotaskservice.h"
#include "../services/algorithmspec.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

TaskPanel::TaskPanel(PaleoProjectStore *store, PaleoTaskService *tasks,
                     QWidget *parent)
    : QWidget(parent)
    , m_store(store)
    , m_tasks(tasks)
{
  setObjectName(QStringLiteral("taskPanel"));
  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *topRow = new QHBoxLayout;
  auto *countLabel = new QLabel(this);
  countLabel->setObjectName(QStringLiteral("busyCountLabel"));
  topRow->addWidget(countLabel, 1);
  m_count = countLabel;
  auto *clearBtn = new QPushButton(tr("清除已完成"), this);
  clearBtn->setObjectName(QStringLiteral("clearFinishedBtn"));
  topRow->addWidget(clearBtn);
  lay->addLayout(topRow);

  auto *list = new QTreeWidget(this);
  list->setObjectName(QStringLiteral("busyList"));
  list->setAccessibleName(tr("任务列表"));
  list->setHeaderLabels({tr("图层"), tr("任务"),
                         tr("进度"), tr("剩余"),
                         tr("状态")});
  list->setRootIsDecorated(false);
  list->header()->setStretchLastSection(false);
  list->setColumnWidth(0, 160);
  list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  list->setColumnWidth(2, 120);
  list->setColumnWidth(3, 84);
  list->header()->setSectionResizeMode(4, QHeaderView::Fixed);
  list->setColumnWidth(4, 72);
  lay->addWidget(list, 1);
  m_list = list;
  list->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(list, &QWidget::customContextMenuRequested, this, [this, list](const QPoint &point) {
    auto *row = list->itemAt(point); if (!row || !m_tasks) return;
    qint64 id = 0;
    for (auto it = m_taskRows.cbegin(); it != m_taskRows.cend(); ++it) if (it.value() == row) { id = it.key(); break; }
    QPointer<PaleoTask> task;
    for (auto *candidate : m_tasks->tasks()) if (candidate->id() == id) { task = candidate; break; }
    if (!task) return;
    QMenu menu(this);
    auto *graph = menu.addAction(tr("查看关联资料图谱"));
    graph->setEnabled(!task->navigationContext().isEmpty() || !task->layerId().isEmpty());
    graph->setToolTip(tr("进入任务对应的资料、成果版本及生成证据"));
    if (menu.exec(list->viewport()->mapToGlobal(point)) == graph && task)
      emit graphRequested(task->navigationContext(), task->layerId(), task->session());
  });

  auto *empty = new QLabel(tr("（无运行中的任务）"), this);
  empty->setObjectName(QStringLiteral("busyEmptyHint"));
  lay->addWidget(empty);
  m_empty = empty;

  if (m_tasks)
  {
    connect(clearBtn, &QPushButton::clicked, m_tasks,
            &PaleoTaskService::clearFinished);
    connect(m_tasks, &PaleoTaskService::tasksChanged, this,
            [this] {
      if (!isVisible() || m_refreshPending) return;
      m_refreshPending = true;
      QTimer::singleShot(16, this, [this] {
        m_refreshPending = false;
        if (isVisible()) refresh();
      });
    });
  }
  else
    clearBtn->setVisible(false);

  // Poll: the busy registry is a plain hash with no change signal — a light
  // timer keeps the view honest without coupling the store to UI concerns.
  // 轮询只在面板可见时跑（底栏默认隐藏，藏着不浪费 500ms 一拍）；
  // showEvent/hideEvent 负责启停，重新可见时补一次 refresh。
  m_pollTimer = new QTimer(this);
  m_pollTimer->setInterval(500);
  connect(m_pollTimer, &QTimer::timeout, this, &TaskPanel::refresh);
  if (isVisible())
    m_pollTimer->start();

  refresh();
}

void TaskPanel::showEvent(QShowEvent *event)
{
  QWidget::showEvent(event);
  if (m_pollTimer && !m_pollTimer->isActive())
    m_pollTimer->start();
  refresh(); // 隐藏期间错过的变化一次性补齐
}

void TaskPanel::hideEvent(QHideEvent *event)
{
  if (m_pollTimer)
    m_pollTimer->stop();
  QWidget::hideEvent(event);
}

QTreeWidgetItem *TaskPanel::rowForTask(qint64 id)
{
  QTreeWidget *list = m_list;
  if (!list)
    return nullptr;
  auto it = m_taskRows.constFind(id);
  if (it != m_taskRows.constEnd())
    return it.value();
  auto *row = new QTreeWidgetItem;
  list->addTopLevelItem(row);
  m_taskRows.insert(id, row);
  return row;
}

void TaskPanel::updateTaskRow(QTreeWidgetItem *row, PaleoTask *task)
{
  QTreeWidget *list = m_list;
  if (!row || !task || !list)
    return;

  row->setText(0, task->layerId().isEmpty() ? QStringLiteral("—")
                                          : task->layerId());
  row->setText(1, task->title() + (task->detailText().isEmpty()
                                    ? QString() : "\n" + task->detailText()));
  {
    QString tip = task->detailText();
    const QString algId =
        task->navigationContext().value( QStringLiteral( "algorithm_id" ) ).toString();
    if ( !algId.isEmpty() )
    {
      const QString ports = AlgorithmSpecRegistry::portSummaryText( algId );
      if ( !ports.isEmpty() )
      {
        if ( tip.isEmpty() )
          tip = ports;
        else
          tip += QStringLiteral( "\n" ) + ports;
      }
    }
    row->setToolTip( 1, tip );
  }

  row->setText(3, task->running() ? task->etaText() : QString());

  // Progress column: indeterminate tasks get a marquee bar.
  auto *bar = qobject_cast<QProgressBar *>(list->itemWidget(row, 2));
  if (!bar)
  {
    bar = new QProgressBar(list);
    bar->setObjectName(QStringLiteral("taskProgress"));
    bar->setTextVisible(true);
    list->setItemWidget(row, 2, bar);
  }
  const int pct = task->percent();
  if (pct < 0 && task->running())
  {
    bar->setRange(0, 0);
  }
  else
  {
    bar->setRange(0, 100);
    bar->setValue(pct);
  }

  // Status column: running → cancel button; finished → plain state text.
  // 运行中的 detailText 放 tooltip——与单元格 widget（取消按钮）同列
  // setText 会被按钮遮挡，二者不能同格共存。
  if (task->running())
  {
    auto *cell = list->itemWidget(row, 4);
    auto *btn = cell ? cell->findChild<QPushButton *>(QStringLiteral("taskCancelBtn")) : nullptr;
    if (!btn)
    {
      auto *wrap = new QWidget(list);
      auto *hl = new QHBoxLayout(wrap);
      hl->setContentsMargins(PaleoTheme::tokens().spacingXs, 0, PaleoTheme::tokens().spacingXs, 0);
      hl->setAlignment(Qt::AlignCenter);
      btn = new QPushButton(tr("取消"), wrap);
      btn->setObjectName(QStringLiteral("taskCancelBtn"));
      paleo::ui::compactButton(btn);
      paleo::ui::fitWidthAtLeast(btn, 56);
      hl->addWidget(btn);
      list->setItemWidget(row, 4, wrap);
      connect(btn, &QPushButton::clicked, task,
              &PaleoTask::requestCancel);
      connect(btn, &QPushButton::clicked, btn, [btn]() {
        btn->setEnabled(false);
        btn->setText(tr("取消中"));
      });
    }
    btn->setEnabled(task->cancellable() && !task->cancelRequested());
    btn->setText(task->cancelRequested() ? tr("取消中")
                 : task->cancellable()   ? tr("取消")
                                         : tr("提交中"));
    const QString detail = task->detailText();
    row->setText(4, QString()); // 清掉终态/旧文本，避免在按钮底下残影
    row->setToolTip(4, detail);
    btn->setToolTip(detail);
  }
  else
  {
    list->removeItemWidget(row, 4);
    switch (task->state())
    {
    case PaleoTask::State::Succeeded:
      row->setText(4, tr("完成"));
      break;
    case PaleoTask::State::Failed:
      row->setText(4, task->errorText().isEmpty() ? tr("失败")
                                                  : tr("失败：%1").arg(task->errorText()));
      break;
    case PaleoTask::State::Cancelled:
      row->setText(4, tr("已取消"));
      break;
    default:
      break;
    }
  }
}

void TaskPanel::rebuildBusyRows()
{
  QTreeWidget *list = m_list;
  if (!list)
    return;

  // Busy entries owned by a service task ("task-N" id) are shown on the task
  // row itself — skip them here to avoid double rows.
  QSet<QString> taskOwned;
  if (m_tasks)
    for (const PaleoTask *t : m_tasks->tasks())
      taskOwned.insert(QStringLiteral("task-%1").arg(t->id()));

  const QVector<PaleoProjectStore::BusyEntry> busy =
      m_store ? m_store->busyLayers()
              : QVector<PaleoProjectStore::BusyEntry>();
  QSet<QString> seen;
  int unowned = 0;
  for (const auto &e : busy)
  {
    if (taskOwned.contains(e.taskId))
      continue;
    ++unowned;
    seen.insert(e.layerId);
    auto *row = m_busyRows.value(e.layerId, nullptr);
    if (!row)
    {
      row = new QTreeWidgetItem;
      list->addTopLevelItem(row);
      m_busyRows.insert(e.layerId, row);
    }
    row->setText(0, e.layerId);
    row->setText(1, e.taskId);
    row->setText(4, e.reason);
  }
  for (auto it = m_busyRows.begin(); it != m_busyRows.end();)
    if (!seen.contains(it.key()))
    {
      delete it.value();
      it = m_busyRows.erase(it);
    }
    else
      ++it;

  QLabel *count = m_count;
  if (count)
    count->setText(tr("忙图层：%1").arg(unowned));
}

void TaskPanel::refresh()
{
  QTreeWidget *list = m_list;
  QLabel *empty = m_empty;
  if (!list || !empty)
    return;

  QSet<qint64> seenTasks;
  if (m_tasks)
    for (PaleoTask *t : m_tasks->tasks())
    {
      seenTasks.insert(t->id());
      updateTaskRow(rowForTask(t->id()), t);
    }
  for (auto it = m_taskRows.begin(); it != m_taskRows.end();)
    if (!seenTasks.contains(it.key()))
    {
      delete it.value();
      it = m_taskRows.erase(it);
    }
    else
      ++it;

  rebuildBusyRows();
  empty->setVisible(list->topLevelItemCount() == 0);
}
