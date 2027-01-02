// 层：QGIS 封装
#include "editgesturejournal.h"

#include <QCoreApplication>
#include <QPointer>
#include <QTimer>
#include <QUndoStack>

#include <qgsproject.h>
#include <qgsvectorlayer.h>
#include <qgsvectorlayereditbuffer.h>

namespace
{

struct tr_
{
  static QString text(const char *source) { return QCoreApplication::translate("QgisEditGestureJournal", source); }
};

// One layer's contribution to a gesture: a contiguous run of `count` edit
// commands in the layer's undo stack.
struct Member
{
  QPointer<QgsVectorLayer> layer;
  QPointer<QgsVectorLayerEditBuffer> buffer;
  QString name;
  QString id;
  int count = 0;
  int undoneRun = 0; // commands the journal's undo step actually moved (redo compares against this)

  bool sameBuffer() const { return layer && buffer && layer->editBuffer() == buffer; }
  bool live() const { return sameBuffer() && layer->isEditable() && !layer->readOnly(); }
};

struct Group
{
  QList<Member> members;
  QString title;
  bool stepping = false;
};

bool stackContains(const QUndoStack *stack, const QUndoCommand *command)
{
  if (!stack || !command)
    return false;
  for (int i = 0; i < stack->count(); ++i)
    if (stack->command(i) == command)
      return true;
  return false;
}

// A no-op child tagging a finished edit command as part of a multi-command
// gesture. Owned by the command: when undo-limit trimming destroys the command
// the marker dies with it, so no stale indices can survive.
class Marker final : public QUndoCommand
{
public:
  explicit Marker(const std::shared_ptr<Group> &group, QUndoCommand *parent)
    : QUndoCommand(parent), group(group) {}
  std::shared_ptr<Group> group;
};

const Marker *markerOf(const QUndoCommand *command)
{
  if (!command || !command->childCount())
    return nullptr;
  return dynamic_cast<const Marker *>(command->child(command->childCount() - 1));
}

// The adjacent command in the step direction carries a marker -> its group.
std::shared_ptr<Group> adjacentGroup(QgsVectorLayer *layer, bool undo)
{
  if (!layer || !layer->isEditable())
    return {};
  auto *stack = layer->undoStack();
  const int slot = stack->index() - (undo ? 1 : 0);
  if (slot < 0 || slot >= stack->count())
    return {};
  const auto *marker = markerOf(stack->command(slot));
  return marker ? marker->group : nullptr;
}

// Count consecutive commands carrying this group's marker starting at the
// boundary slot in the step direction.
int adjacentRun(QUndoStack *stack, bool undo, const std::shared_ptr<Group> &group)
{
  int run = 0;
  int slot = stack->index() - (undo ? 1 : 0);
  while (slot >= 0 && slot < stack->count())
  {
    const auto *marker = markerOf(stack->command(slot));
    if (!marker || marker->group != group)
      break;
    ++run;
    slot += undo ? -1 : 1;
  }
  return run;
}

// Effective number of commands to move for one member, or -1 on conflict.
// A run shorter than member.count is still complete when undo-limit trimming
// has dropped the rest and the run reaches the boundary of the stack in the
// step direction (undo: the bottom, redo: the top).
int effectiveRun(const Member &member, bool undo, const std::shared_ptr<Group> &group)
{
  auto *stack = member.layer->undoStack();
  if (adjacentGroup(member.layer, undo) != group)
    return -1;
  const int run = adjacentRun(stack, undo, group);
  // redo compares with what the undo step actually moved (trimmed blocks undo fewer)
  const int expected = undo ? member.count : (member.undoneRun > 0 ? member.undoneRun : member.count);
  if (run == expected)
    return run;
  if (run == 0)
    return -1;
  // undo of a trimmed block is complete when the run reaches the bottom of the stack
  if (undo && run == stack->index())
    return run;
  return -1;
}

// Every member layer must still have its complete contiguous block adjacent.
QString conflict(const std::shared_ptr<Group> &group, bool undo)
{
  for (const auto &member : group->members)
  {
    if (!member.live() || member.layer->isEditCommandActive())
      return QCoreApplication::translate("QgisEditGestureJournal",
                                         "图层「%1」的编辑状态已改变，无法整组撤销或重做").arg(member.name);
    if (effectiveRun(member, undo, group) < 0)
      return QCoreApplication::translate("QgisEditGestureJournal",
                                         "图层「%1」的编辑历史已改变，无法整组撤销或重做").arg(member.name);
  }
  return {};
}

} // namespace

struct QgisEditGestureJournal::Impl
{
  struct Pending
  {
    QPointer<QgsVectorLayer> layer;
    QPointer<QgsVectorLayerEditBuffer> buffer;
    const QUndoCommand *command = nullptr;
    QString title;
    QString name;
    QString id;
  };

  QgisEditGestureJournal *q = nullptr;
  QPointer<QgsProject> project;
  Guard guard;
  QList<Pending> open;
  bool closeScheduled = false;
  bool suppressing = false; // commands from undo/redo or rejection must not open a gesture
  QHash<QgsVectorLayer *, QMetaObject::Connection> commandConnections;
  QHash<QgsVectorLayer *, QMetaObject::Connection> startConnections;
  QHash<QgsVectorLayer *, QMetaObject::Connection> stopConnections;
  QList<QMetaObject::Connection> projectConnections;
  QHash<QgsVectorLayer *, QMetaObject::Connection> destroyedConnections;

  void unwatchAll();
  void watchLayer(QgsVectorLayer *layer);
  void forgetLayer(QgsVectorLayer *layer);
  void attach(QgsVectorLayer *layer);
  void detach(QgsVectorLayer *layer);
  void onCommandEnded(QgsVectorLayer *layer);
  void closeGesture();
};

void QgisEditGestureJournal::Impl::unwatchAll()
{
  for (const auto &connection : projectConnections)
    QObject::disconnect(connection);
  projectConnections.clear();
  for (const auto &connection : destroyedConnections)
    QObject::disconnect(connection);
  destroyedConnections.clear();
  for (const auto &connection : commandConnections)
    QObject::disconnect(connection);
  commandConnections.clear();
  for (const auto &connection : startConnections)
    QObject::disconnect(connection);
  startConnections.clear();
  for (const auto &connection : stopConnections)
    QObject::disconnect(connection);
  stopConnections.clear();
  open.clear();
  closeScheduled = false;
}

void QgisEditGestureJournal::Impl::watchLayer(QgsVectorLayer *layer)
{
  if (!layer || startConnections.contains(layer))
    return;
  startConnections.insert(layer, QObject::connect(layer, &QgsVectorLayer::editingStarted, q, [this, layer] { attach(layer); }));
  stopConnections.insert(layer, QObject::connect(layer, &QgsVectorLayer::editingStopped, q, [this, layer] { detach(layer); }));
  destroyedConnections.insert(layer, QObject::connect(layer, &QObject::destroyed, q, [this, layer] { forgetLayer(layer); }));
  if (layer->isEditable())
    attach(layer);
}

// 图层销毁：清掉全部以裸指针为键的连接记录。否则同地址新 QgsVectorLayer
// 被 watchLayer 的 contains() 早退跳过，手势日志对该层静默失效；destroyed
// 连接列表也会无界累积。
void QgisEditGestureJournal::Impl::forgetLayer(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  detach(layer);
  if (startConnections.contains(layer))
    QObject::disconnect(startConnections.take(layer));
  if (stopConnections.contains(layer))
    QObject::disconnect(stopConnections.take(layer));
  if (destroyedConnections.contains(layer))
    QObject::disconnect(destroyedConnections.take(layer));
}

void QgisEditGestureJournal::Impl::attach(QgsVectorLayer *layer)
{
  if (!layer || commandConnections.contains(layer))
    return;
  commandConnections.insert(layer, QObject::connect(layer, &QgsVectorLayer::editCommandEnded, q, [this, layer] { onCommandEnded(layer); }));
}

void QgisEditGestureJournal::Impl::detach(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  if (commandConnections.contains(layer))
  {
    QObject::disconnect(commandConnections.take(layer));
  }
  // Drop open-gesture entries of the layer; the gesture closes over the rest.
  for (int i = open.size() - 1; i >= 0; --i)
    if (open[i].layer == layer)
      open.removeAt(i);
}

void QgisEditGestureJournal::Impl::onCommandEnded(QgsVectorLayer *layer)
{
  if (suppressing || !layer || !layer->isEditable())
    return;
  auto *stack = layer->undoStack();
  const int slot = stack->index() - 1;
  if (slot < 0 || slot >= stack->count())
    return;
  const QUndoCommand *command = stack->command(slot);
  // 空宏（begin/end 之间没有任何写入）不入手势。
  if (!command || command->childCount() == 0)
    return;
  open.append({layer, layer->editBuffer(), command, command->text(), layer->name(), layer->id()});
  if (!closeScheduled)
  {
    closeScheduled = true;
    QTimer::singleShot(0, q, [this] { closeGesture(); });
  }
}

void QgisEditGestureJournal::Impl::closeGesture()
{
  closeScheduled = false;
  if (open.isEmpty())
    return;

  // 手势期间图层可能已被移除，或 commitChanges()/rollBack() 在销毁 editBuffer
  // 之前已清空 undoStack（删除 QUndoCommand 对象并触发 indexChanged → flush）：
  // 必须确认 command 指针仍存在于当前栈中，严禁解引用已释放的 QUndoCommand。
  QList<Pending> entries;
  for (const auto &entry : std::exchange(open, {}))
    if (entry.layer && entry.layer->editBuffer() == entry.buffer &&
        stackContains(entry.layer->undoStack(), entry.command))
      entries.append(entry);
  if (entries.isEmpty())
    return;

  // 守卫：任一图层拒绝则整组撤回。
  QString rejection;
  QSet<QString> guarded;
  for (const auto &entry : entries)
  {
    if (!entry.layer || guarded.contains(entry.id))
      continue;
    guarded.insert(entry.id);
    if (guard)
    {
      const QString reason = guard(entry.layer);
      if (!reason.isEmpty())
      {
        rejection = reason;
        break;
      }
    }
  }

  if (!rejection.isEmpty())
  {
    suppressing = true;
    // 逆序撤回每个图层属于本手势的命令，并清掉重做项（topologygesture 的
    // obsolete-command 技巧）。
    for (int i = entries.size() - 1; i >= 0; --i)
    {
      const auto &entry = entries[i];
      if (!entry.layer || entry.layer->editBuffer() != entry.buffer)
        continue;
      auto *stack = entry.layer->undoStack();
      if (stack->index() > 0 && stack->command(stack->index() - 1) == entry.command)
      {
        stack->undo();
        if (entry.layer && entry.layer->editBuffer() == entry.buffer)
        {
          auto *trim = new QUndoCommand;
          trim->setObsolete(true);
          stack->push(trim);
        }
      }
    }
    suppressing = false;
    q->notifyGestureRejected(rejection);
    return;
  }

  const int commandCount = static_cast<int>(entries.size());
  if (commandCount > 1)
  {
    auto group = std::make_shared<Group>();
    group->title = entries.first().title;
    // 归并每个图层的命令数。
    QHash<QString, int> memberIndex;
    for (const auto &entry : entries)
    {
      auto it = memberIndex.constFind(entry.id);
      if (it == memberIndex.constEnd())
      {
        memberIndex.insert(entry.id, group->members.size());
        group->members.append({entry.layer, entry.buffer, entry.name, entry.id, 1});
      }
      else
      {
        group->members[it.value()].count += 1;
      }
    }
    // 逐图层把「本手势第一条命令的位置 → 栈顶」的连续区间全部打标：
    // 手势期间压入的裸命令（不经 editCommandEnded 的直接 push）若落在区间
    // 中间而不纳入，则 run != count，整组永远无法撤销。
    for (auto &member : group->members)
    {
      if (!member.layer)
        continue;
      auto *stack = member.layer->undoStack();
      int lowSlot = -1;
      for (const auto &entry : entries)
      {
        if (entry.id != member.id || !entry.command)
          continue;
        for (int slot = 0; slot < stack->count(); ++slot)
          if (stack->command(slot) == entry.command)
          {
            if (lowSlot < 0 || slot < lowSlot)
              lowSlot = slot;
            break;
          }
      }
      if (lowSlot < 0)
        continue;
      for (int slot = lowSlot; slot < stack->count(); ++slot)
        if (!markerOf(stack->command(slot)))
          new Marker(group, const_cast<QUndoCommand *>(stack->command(slot)));
      member.count = stack->count() - lowSlot;
    }

    QStringList layerIds;
    for (const auto &member : group->members)
      layerIds << member.id;
    q->notifyGestureCommitted(layerIds, group->title);
  }
  else
  {
    q->notifyGestureCommitted({entries.first().id}, entries.first().title);
  }
}

void QgisEditGestureJournal::notifyGestureCommitted(const QStringList &layerIds, const QString &title)
{
  emit gestureCommitted(layerIds, title);
}

void QgisEditGestureJournal::notifyGestureRejected(const QString &reason)
{
  emit gestureRejected(reason);
}

QgisEditGestureJournal::QgisEditGestureJournal(QObject *parent)
  : QObject(parent), m(new Impl)
{
  m->q = this;
}

QgisEditGestureJournal::~QgisEditGestureJournal() = default;

void QgisEditGestureJournal::watchProject(QgsProject *project)
{
  if (m->project == project)
    return;
  // 切换项目：旧项目的图层连接与未关闭手势条目全部失效。
  m->unwatchAll();
  m->project = project;
  if (!project)
    return;
  m->projectConnections << connect(project, &QgsProject::layersAdded, this, [this](const QList<QgsMapLayer *> &layers) {
    for (QgsMapLayer *layer : layers)
      if (auto *vlayer = qobject_cast<QgsVectorLayer *>(layer))
        m->watchLayer(vlayer);
  });
  const auto layers = project->mapLayers().values();
  for (QgsMapLayer *layer : layers)
    if (auto *vlayer = qobject_cast<QgsVectorLayer *>(layer))
      m->watchLayer(vlayer);
}

void QgisEditGestureJournal::setGuard(Guard guard) { m->guard = std::move(guard); }

void QgisEditGestureJournal::flush()
{
  if (m->open.isEmpty())
    return;
  // Do not run guards/undo while any participating layer is still inside a
  // QUndoStack macro (e.g. editCommandEnded firing before endMacro completes).
  for (const auto &entry : std::as_const(m->open))
    if (entry.layer && entry.layer->isEditCommandActive())
      return;
  m->closeGesture();
  m->closeScheduled = false;
}

std::optional<QgisEditGestureJournal::Step> QgisEditGestureJournal::peek(QgsVectorLayer *layer, bool undo) const
{
  if (!m->open.isEmpty())
    return {};
  const auto group = adjacentGroup(layer, undo);
  if (!group)
    return {};
  const QString reason = conflict(group, undo);
  if (!reason.isEmpty() || group->stepping)
    return Step{false, reason};
  QString text = group->title;
  if (group->members.size() > 1)
    text = QCoreApplication::translate("QgisEditGestureJournal", "%1（%2 个图层）")
             .arg(group->title)
             .arg(group->members.size());
  return Step{true, text};
}

std::optional<QgisEditGestureJournal::Step> QgisEditGestureJournal::describe(QgsVectorLayer *layer, bool undo)
{
  flush();
  return peek(layer, undo);
}

paleo::Result<bool> QgisEditGestureJournal::step(QgsVectorLayer *layer, bool undo)
{
  flush();
  const auto group = adjacentGroup(layer, undo);
  if (!group || group->stepping)
    return paleo::Result<bool>::ok(false);
  const QString reason = conflict(group, undo);
  if (!reason.isEmpty())
    return paleo::Result<bool>::error(QStringLiteral("editgesture.step_conflict"), reason);
  group->stepping = true;
  m->suppressing = true;
  QList<Member> moved;
  int movedCommands = 0;
  bool failed = false;
  for (auto &member : group->members)
  {
    const int run = member.live() ? effectiveRun(member, undo, group) : -1;
    if (run < 0)
    {
      failed = true;
      break;
    }
    for (int i = 0; i < run; ++i)
    {
      if (undo) member.layer->undoStack()->undo();
      else member.layer->undoStack()->redo();
    }
    Member movedMember = member;
    movedMember.count = run;
    moved.append(movedMember);
    movedCommands += run;
  }
  if (!failed)
  {
    // 记录本步实际移动的命令数：重做与之对齐（裁剪过的块移动得更少）；
    // 失败回滚后净效果为零，不得记录。
    for (const auto &movedMember : std::as_const(moved))
      for (auto &member : group->members)
        if (member.id == movedMember.id)
          member.undoneRun = undo ? movedMember.count : 0;
  }
  if (failed)
  {
    // 已移动的块按逆序移回。
    for (auto it = moved.crbegin(); it != moved.crend(); ++it)
    {
      if (!it->live())
        continue;
      for (int i = 0; i < it->count; ++i)
      {
        if (undo) it->layer->undoStack()->redo();
        else it->layer->undoStack()->undo();
      }
    }
    m->suppressing = false;
    group->stepping = false;
    return paleo::Result<bool>::error(
        QStringLiteral("editgesture.step_state_changed"),
        QCoreApplication::translate("QgisEditGestureJournal", "跨层编辑状态已变化，请重新检查图层"));
  }
  m->suppressing = false;
  group->stepping = false;
  return paleo::Result<bool>::ok(true);
}
