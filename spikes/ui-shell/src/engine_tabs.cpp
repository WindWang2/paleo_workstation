// P0 对照组：今天 app 的模型 —— QMainWindow（作为子控件）+ 中央 QTabWidget
// + QDockWidget 侧面板；分屏 = QSplitter 里再放一个 QTabWidget；
// 浮动 = 独立顶层 QWidget 宿主；存档 = 自写 JSON + QMainWindow::saveState。
#include "dockengine.h"

#include <QApplication>
#include <QDockWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// QObject 必须为首基类：浮动宿主事件过滤 + connect 上下文都需要它。
class TabsEngine final : public QObject, public IDockEngine {
public:
  explicit TabsEngine(QWidget *parent) {
    mw_ = new QMainWindow(parent);
    mw_->setWindowFlags(Qt::Widget); // 作为普通子控件嵌进外壳
    mw_->setDockNestingEnabled(true);
    split_ = new QSplitter(Qt::Horizontal, mw_);
    split_->setChildrenCollapsible(false);
    mainGroup_ = newGroup();
    split_->addWidget(mainGroup_);
    mw_->setCentralWidget(split_);
  }

  QString name() const override { return QStringLiteral("tabs"); }
  QWidget *root() const override { return mw_; }

  void addView(const QString &id, const QString &title, const QIcon &icon,
               QWidget *content) override {
    views_[id] = {content, title, icon};
    content->setProperty("paleo.viewId", id);
    mainGroup_->addTab(content, icon, title);
  }

  void addPanel(const QString &id, const QString &title, QWidget *content, Side side,
                int extent) override {
    auto *dock = new QDockWidget(title, mw_);
    dock->setObjectName(QStringLiteral("panel.") + id);
    dock->setWidget(content);
    dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable |
                      QDockWidget::DockWidgetClosable);
    const auto area = side == Side::Left   ? Qt::LeftDockWidgetArea
                      : side == Side::Right ? Qt::RightDockWidgetArea
                                            : Qt::BottomDockWidgetArea;
    mw_->addDockWidget(area, dock);
    panels_[id] = dock;
    // resizeDocks 要等 dock 进入布局后才定得准。
    QTimer::singleShot(0, mw_, [this, dock, extent, side] {
      if (dock && dock->isVisible())
        mw_->resizeDocks({dock}, {extent},
                         side == Side::Bottom ? Qt::Vertical : Qt::Horizontal);
    });
  }

  void activate(const QString &id) override {
    const auto v = views_.value(id);
    if (!v.w)
      return;
    if (auto *host = floats_.value(id)) {
      host->showNormal();
      host->raise();
      host->activateWindow();
      return;
    }
    if (auto *g = groupOf(v.w))
      g->setCurrentWidget(v.w);
  }

  bool isCurrent(const QString &id) const override {
    const auto v = views_.value(id);
    if (!v.w)
      return false;
    if (floats_.contains(id))
      return true; // 浮动宿主只有这一页
    const auto *g = groupOf(v.w);
    return g && g->currentWidget() == v.w;
  }

  bool isFloating(const QString &id) const override { return floats_.contains(id); }

  void floatView(const QString &id, const QRect &globalGeometry) override {
    const auto v = views_.value(id);
    if (!v.w || floats_.contains(id))
      return;
    detach(id);
    auto *host = new QWidget(nullptr, Qt::Window);
    host->setAttribute(Qt::WA_QuitOnClose, false);
    host->setWindowTitle(v.title);
    auto *lay = new QVBoxLayout(host);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(v.w);
    host->installEventFilter(this);
    host->setProperty("paleo.viewId", id);
    host->setGeometry(globalGeometry);
    host->show();
    v.w->show();
    floats_[id] = host;
  }

  void splitView(const QString &id, const QString &referenceId, Qt::Edge edge) override {
    const auto v = views_.value(id), ref = views_.value(referenceId);
    if (!v.w || !ref.w)
      return;
    auto *refGroup = groupOf(ref.w);
    if (!refGroup)
      return;
    detach(id);
    const Qt::Orientation o = (edge == Qt::LeftEdge || edge == Qt::RightEdge)
                                  ? Qt::Horizontal
                                  : Qt::Vertical;
    const bool after = (edge == Qt::RightEdge || edge == Qt::BottomEdge);
    auto *ng = newGroup();
    ng->addTab(v.w, v.icon, v.title);
    auto *ps = qobject_cast<QSplitter *>(refGroup->parentWidget());
    if (ps && ps->orientation() == o) {
      ps->insertWidget(ps->indexOf(refGroup) + (after ? 1 : 0), ng);
    } else {
      // refGroup 所在的 split 方向不符：包一层目标方向的 splitter。
      auto *ns = new QSplitter(o);
      ns->setChildrenCollapsible(false);
      if (ps) {
        const int idx = ps->indexOf(refGroup);
        ps->insertWidget(idx, ns); // ns 顶替 refGroup 的槽位
        ns->addWidget(refGroup);
      } else {
        // refGroup 直接在根上（不会发生：根恒为 splitter）。
        split_->insertWidget(0, ns);
        ns->addWidget(refGroup);
      }
      ns->insertWidget(after ? 1 : 0, ng);
      ns->setSizes({1000, 1000});
    }
    ng->setCurrentWidget(v.w);
    emitCurrent(v.w);
  }

  void dockToCenter(const QString &id) override {
    const auto v = views_.value(id);
    if (!v.w)
      return;
    detach(id);
    mainGroup_->addTab(v.w, v.icon, v.title);
    mainGroup_->setCurrentWidget(v.w);
    emitCurrent(v.w);
  }

  void setPanelVisible(const QString &id, bool visible) override {
    if (auto *d = panels_.value(id))
      d->setVisible(visible);
  }
  bool isPanelVisible(const QString &id) const override {
    const auto *d = panels_.value(id);
    return d && d->isVisible();
  }

  QByteArray saveLayout() const override {
    const auto groups = orderedGroups();
    QJsonObject out;
    out[QStringLiteral("mw")] = QString::fromLatin1(mw_->saveState().toBase64());
    QJsonArray garr;
    QJsonObject currents;
    for (auto *g : groups) {
      QJsonArray ids;
      for (int i = 0; i < g->count(); ++i)
        ids.append(g->widget(i)->property("paleo.viewId").toString());
      garr.append(ids);
      if (auto *cur = g->currentWidget())
        currents[QString::number(groups.indexOf(g))] =
            cur->property("paleo.viewId").toString();
    }
    out[QStringLiteral("groups")] = garr;
    out[QStringLiteral("currents")] = currents;
    // 每个非主组记录它相对「序列表里前一组」的边，恢复时重放 splitView。
    QJsonArray edges;
    for (int i = 1; i < groups.size(); ++i) {
      auto *g = groups[i];
      auto *ps = qobject_cast<QSplitter *>(g->parentWidget());
      if (!ps)
        continue;
      const int idx = ps->indexOf(g);
      if (idx <= 0)
        continue;
      const QStringList before = leafIds(ps->widget(idx - 1));
      if (before.isEmpty() || g->count() == 0)
        continue;
      QJsonObject e;
      e[QStringLiteral("ref")] = before.last();
      e[QStringLiteral("id")] = g->widget(0)->property("paleo.viewId").toString();
      e[QStringLiteral("edge")] = ps->orientation() == Qt::Horizontal
                                      ? QStringLiteral("right")
                                      : QStringLiteral("bottom");
      edges.append(e);
    }
    out[QStringLiteral("edges")] = edges;
    QJsonObject fl;
    for (auto it = floats_.cbegin(); it != floats_.cend(); ++it) {
      const QRect r = it.value()->frameGeometry();
      fl[it.key()] = QJsonArray{r.x(), r.y(), r.width(), r.height()};
    }
    out[QStringLiteral("floats")] = fl;
    return QJsonDocument(out).toJson(QJsonDocument::Compact);
  }

  bool restoreLayout(const QByteArray &state) override {
    const auto doc = QJsonDocument::fromJson(state);
    if (!doc.isObject())
      return false;
    const auto obj = doc.object();
    // 1) 全部回主组
    for (auto it = views_.cbegin(); it != views_.cend(); ++it) {
      const QString id = it.key();
      const auto v = it.value();
      if (floats_.contains(id)) {
        floats_[id]->removeEventFilter(this);
        floats_[id]->deleteLater();
        floats_.remove(id);
      }
      if (auto *g = groupOf(v.w); g && g != mainGroup_) {
        g->removeTab(g->indexOf(v.w));
        pruneEmpty(g);
      }
      if (mainGroup_->indexOf(v.w) < 0)
        mainGroup_->addTab(v.w, v.icon, v.title);
      v.w->setVisible(true);
    }
    // 2) 组序重排 + 分组（先按存档 tab 序摊回各组）
    const auto groups = obj.value(QStringLiteral("groups")).toArray();
    QList<QTabWidget *> live{mainGroup_};
    for (int gi = 0; gi < groups.size(); ++gi) {
      const auto ids = groups[gi].toArray();
      if (gi == 0) {
        // 主组内重排
        for (int i = 0; i < ids.size(); ++i) {
          const auto v = views_.value(ids[i].toString());
          const int cur = mainGroup_->indexOf(v.w);
          if (cur >= 0 && cur != i) {
            v.w->setVisible(false);
            mainGroup_->removeTab(cur);
            mainGroup_->insertTab(i, v.w, v.icon, v.title);
            v.w->setVisible(true);
          }
        }
        continue;
      }
      auto *g = (gi < live.size()) ? live[gi] : nullptr;
      if (!g) {
        g = newGroup();
        split_->addWidget(g);
        live.append(g);
      }
      for (const auto &jv : ids) {
        const auto v = views_.value(jv.toString());
        if (!v.w)
          continue;
        if (auto *src = groupOf(v.w))
          src->removeTab(src->indexOf(v.w));
        g->addTab(v.w, v.icon, v.title);
        v.w->setVisible(true);
      }
    }
    // 3) 边关系重放：尽量还原主组右侧/下侧的摆放。
    for (const auto &ev : obj.value(QStringLiteral("edges")).toArray()) {
      const auto e = ev.toObject();
      const auto v = views_.value(e.value(QStringLiteral("id")).toString());
      const auto ref = views_.value(e.value(QStringLiteral("ref")).toString());
      if (!v.w || !ref.w)
        continue;
      // 目标已在正确的非主组时跳过；否则重放 split。
      auto *g = groupOf(v.w);
      if (g == mainGroup_ || !g)
        splitView(e.value(QStringLiteral("id")).toString(),
                  e.value(QStringLiteral("ref")).toString(),
                  e.value(QStringLiteral("edge")).toString() == QLatin1String("bottom")
                      ? Qt::BottomEdge
                      : Qt::RightEdge);
    }
    // 4) 浮动
    const auto fl = obj.value(QStringLiteral("floats")).toObject();
    for (auto it = fl.begin(); it != fl.end(); ++it) {
      const auto a = it.value().toArray();
      if (a.size() == 4)
        floatView(it.key(), QRect(a[0].toInt(), a[1].toInt(), a[2].toInt(), a[3].toInt()));
    }
    // 5) 前置页
    const auto currents = obj.value(QStringLiteral("currents")).toObject();
    for (auto it = currents.begin(); it != currents.end(); ++it)
      activate(it.value().toString());
    // 6) 面板（QMainWindow 自己的存档）
    const QByteArray mwState =
        QByteArray::fromBase64(obj.value(QStringLiteral("mw")).toString().toLatin1());
    if (!mwState.isEmpty())
      mw_->restoreState(mwState);
    return true;
  }

protected:
  // 浮动宿主的 close：内容回主组，不丢视图。
  bool eventFilter(QObject *o, QEvent *e) override {
    if (e->type() == QEvent::Close) {
      const QString id = o->property("paleo.viewId").toString();
      if (floats_.contains(id)) {
        e->ignore();
        dockToCenter(id);
        return true;
      }
    }
    return QObject::eventFilter(o, e);
  }

private:
  struct V {
    QWidget *w = nullptr;
    QString title;
    QIcon icon;
  };

  QTabWidget *newGroup() {
    auto *t = new QTabWidget;
    t->setDocumentMode(true);
    t->setMovable(true);
    t->setElideMode(Qt::ElideRight);
    t->setUsesScrollButtons(true);
    t->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    connect(t, &QTabWidget::currentChanged, this, [this, t](int) {
      if (auto *w = t->currentWidget())
        emitCurrent(w);
    });
    return t;
  }

  QTabWidget *groupOf(QWidget *w) const {
    // addTab reparente le contenu dans le QStackedWidget interne du QTabWidget :
    // le parent direct n'est jamais le QTabWidget — il faut remonter la chaîne.
    for (auto *p = w ? w->parentWidget() : nullptr; p; p = p->parentWidget())
      if (auto *g = qobject_cast<QTabWidget *>(p))
        return g;
    return nullptr;
  }

  void emitCurrent(QWidget *w) {
    if (onCurrentViewChanged && w)
      onCurrentViewChanged(w->property("paleo.viewId").toString());
  }

  // 把视图从标签组/浮动宿主摘出（不销毁）；空组收编。
  void detach(const QString &id) {
    const auto v = views_.value(id);
    if (!v.w)
      return;
    if (auto *host = floats_.value(id)) {
      host->removeEventFilter(this);
      v.w->setParent(split_);
      host->deleteLater();
      floats_.remove(id);
      return;
    }
    if (auto *g = groupOf(v.w)) {
      g->removeTab(g->indexOf(v.w));
      // removeTab reparente v.w au groupe g lui-même : sans cette ligne,
      // le delete g de pruneEmpty détruit le contenu (addTab sur pointeur
      // mort -> AV dans QLayout::addChildWidget).
      v.w->setParent(mw_);
      v.w->hide();
      pruneEmpty(g);
    }
  }

  void pruneEmpty(QTabWidget *g) {
    if (g == mainGroup_ || g->count() > 0)
      return;
    auto *ps = qobject_cast<QSplitter *>(g->parentWidget());
    // 立即删：deleteLater 会让下方 count() 读到陈旧值，空壳 splitter 摊不平。
    delete g;
    // 只剩一个孩子的非根 splitter 摊平，避免空壳。
    while (ps && ps != split_ && ps->count() == 1) {
      QWidget *child = ps->widget(0);
      auto *pps = qobject_cast<QSplitter *>(ps->parentWidget());
      const int idx = pps ? pps->indexOf(ps) : 0;
      child->setParent(pps);
      if (pps)
        pps->insertWidget(idx, child);
      delete ps;
      ps = pps;
    }
  }

  // 布局序遍历（左→右、上→下）收集所有标签组，主组恒为第一个。
  void collect(QWidget *w, QList<QTabWidget *> &out) const {
    if (auto *t = qobject_cast<QTabWidget *>(w)) {
      out.append(t);
      return;
    }
    if (auto *s = qobject_cast<QSplitter *>(w))
      for (int i = 0; i < s->count(); ++i)
        collect(s->widget(i), out);
  }
  QList<QTabWidget *> orderedGroups() const {
    QList<QTabWidget *> out;
    collect(split_, out);
    out.removeAll(mainGroup_);
    out.prepend(mainGroup_);
    return out;
  }

  QStringList leafIds(QWidget *w) const {
    QStringList out;
    if (auto *t = qobject_cast<QTabWidget *>(w)) {
      for (int i = 0; i < t->count(); ++i)
        out.append(t->widget(i)->property("paleo.viewId").toString());
    } else if (auto *s = qobject_cast<QSplitter *>(w)) {
      for (int i = 0; i < s->count(); ++i)
        out += leafIds(s->widget(i));
    }
    return out;
  }

  QMainWindow *mw_ = nullptr;
  QSplitter *split_ = nullptr;
  QTabWidget *mainGroup_ = nullptr;
  QHash<QString, V> views_;
  QHash<QString, QDockWidget *> panels_;
  QHash<QString, QWidget *> floats_; // id -> 顶层宿主
};

} // namespace

// 各引擎的 TU 内工厂；createDockEngine 只按名字分发。
std::unique_ptr<IDockEngine> createAdsDockEngine(QWidget *parent);
std::unique_ptr<IDockEngine> createKddwDockEngine(QWidget *parent);

static std::unique_ptr<IDockEngine> createTabsDockEngine(QWidget *parent) {
  return std::make_unique<TabsEngine>(parent);
}

std::unique_ptr<IDockEngine> createDockEngine(const QString &name, QWidget *parent) {
  if (name == QLatin1String("ads"))
    return createAdsDockEngine(parent);
  if (name == QLatin1String("kddw"))
    return createKddwDockEngine(parent);
  return createTabsDockEngine(parent);
}
