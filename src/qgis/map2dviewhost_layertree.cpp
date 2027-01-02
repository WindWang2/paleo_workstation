// 层：QGIS 封装
#include "map2dviewhost.h"
#include "qgislivelayerstylingwidget.h"
#include "qgisnativelayerops.h"
#include "qgisprojectservice.h"

#include <QAction>
#include <QComboBox>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaMethod>
#include <QPainter>
#include <QPointer>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <qgsapplication.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgslayertreemodel.h>
#include <qgslayertreeview.h>
#include <qgslayertreeviewdefaultactions.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmapthemecollection.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

#include <memory>

namespace {

bool nodeMatchesFilter(QgsLayerTreeLayer *node, const QString &needle) {
  if (!node)
    return false;
  if (needle.isEmpty())
    return true;
  if (node->name().contains(needle, Qt::CaseInsensitive))
    return true;
  if (QgsMapLayer *l = node->layer()) {
    if (l->name().contains(needle, Qt::CaseInsensitive) ||
        l->id().contains(needle, Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

bool applyFilterGroup(QgsLayerTreeView *view, QgsLayerTreeGroup *group, const QString &needle) {
  if (!view || !group || !view->layerTreeModel())
    return false;
  auto *model = view->layerTreeModel();
  bool anyVisible = false;
  const QModelIndex parentIdx = model->node2index(group);
  const auto children = group->children();
  for (int i = 0; i < children.size(); ++i) {
    QgsLayerTreeNode *child = children.at(i);
    bool visible = true;
    if (auto *sub = qobject_cast<QgsLayerTreeGroup *>(child)) {
      visible = needle.isEmpty() ? true : applyFilterGroup(view, sub, needle);
      if (needle.isEmpty())
        applyFilterGroup(view, sub, needle);
    } else if (auto *lyr = qobject_cast<QgsLayerTreeLayer *>(child)) {
      visible = nodeMatchesFilter(lyr, needle);
    }
    view->setRowHidden(i, parentIdx, !visible);
    if (visible)
      anyVisible = true;
  }
  return anyVisible;
}

void moveCurrentNode(QgsLayerTreeView *view, int targetRow) {
  if (!view)
    return;
  QgsLayerTreeNode *node = view->currentNode();
  QgsLayerTreeGroup *parent = node ? qobject_cast<QgsLayerTreeGroup *>(node->parent()) : nullptr;
  if (!node || !parent)
    return;
  const auto children = parent->children();
  const int from = static_cast<int>(children.indexOf(node));
  if (from < 0 || targetRow < 0 || targetRow >= children.size() || from == targetRow)
    return;
  QgsLayerTreeNode *clone = node->clone();
  parent->insertChildNode(targetRow > from ? targetRow + 1 : targetRow, clone);
  parent->removeChildNode(node);
  view->setCurrentNode(clone);
}

int currentNodeIndex(QgsLayerTreeView *view, int *outCount = nullptr) {
  if (!view)
    return -1;
  QgsLayerTreeNode *node = view->currentNode();
  QgsLayerTreeGroup *parent = node ? qobject_cast<QgsLayerTreeGroup *>(node->parent()) : nullptr;
  if (!node || !parent)
    return -1;
  const auto children = parent->children();
  if (outCount)
    *outCount = static_cast<int>(children.size());
  return static_cast<int>(children.indexOf(node));
}

void applyThemeVisibilityToMirror(QgsLayerTree *mirror, QgsProject *proj, const QString &themeName) {
  if (!mirror || !proj || !proj->mapThemeCollection())
    return;
  QSet<QString> visIds;
  for (QgsMapLayer *l : proj->mapThemeCollection()->mapThemeVisibleLayers(themeName)) {
    if (l)
      visIds.insert(l->id());
  }
  for (QgsLayerTreeLayer *n : mirror->findLayers()) {
    if (n)
      n->setItemVisibilityChecked(visIds.contains(n->layerId()));
  }
}

class Map2DQgisLayerTreeWidget final : public QWidget {
public:
  Map2DQgisLayerTreeWidget(Map2DViewHost *host,
                           QgisProjectService *projectSvc,
                           QgsMapCanvas *canvas,
                           QWidget *parent)
      : QWidget(parent), m_host(host), m_projectSvc(projectSvc), m_canvas(canvas) {
    setObjectName(QStringLiteral("map2dQgisLayerTreePanel"));
    setAutoFillBackground(false);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // 筛选行（对齐 LayerTreePanel / QGIS 图层树工具行）
    auto *filterBar = new QWidget(this);
    auto *fl = new QHBoxLayout(filterBar);
    fl->setContentsMargins(8, 4, 8, 4);
    fl->setSpacing(4);
    m_filterEdit = new QLineEdit(filterBar);
    m_filterEdit->setObjectName(QStringLiteral("map2dLayerFilterEdit"));
    m_filterEdit->setPlaceholderText(tr("筛选图层…"));
    m_filterEdit->setClearButtonEnabled(true);
    connect(m_filterEdit, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    fl->addWidget(m_filterEdit, 1);
    auto *toolsToggle = new QToolButton(filterBar);
    toolsToggle->setObjectName(QStringLiteral("map2dLayerToolsToggle"));
    toolsToggle->setText(QStringLiteral("⋯"));
    toolsToggle->setAutoRaise(true);
    toolsToggle->setCheckable(true);
    toolsToggle->setToolTip(tr("展开或收起 QGIS 图层管理工具栏"));
    fl->addWidget(toolsToggle);
    root->addWidget(filterBar);

    m_view = new QgsLayerTreeView(this);
    m_view->setObjectName(QStringLiteral("map2dLayerList"));
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);

    m_toolBar = buildToolbar(this);
    m_toolBar->setVisible(false);
    connect(toolsToggle, &QToolButton::toggled, m_toolBar, &QWidget::setVisible);
    root->addWidget(m_toolBar);
    root->addWidget(m_view, 1);

    root->addWidget(buildOpacityBar(this));

    connect(m_view, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pt) { showContextMenu(pt); });
    connect(m_view, &QAbstractItemView::doubleClicked, this,
            [this](const QModelIndex &idx) {
              if (QgsMapLayer *l = QgisNativeLayerOps::layerForTreeIndex(m_view, idx))
                openPropertiesFor(l);
            });
    connect(m_view, &QgsLayerTreeView::currentLayerChanged, this,
            [this](QgsMapLayer *) { syncStyleBar(); });
    if (m_host) {
      connect(m_host, &Map2DViewHost::mapThemeChanged, this, [this](const QString &) {
        rebindModel();
      });
      connect(m_host, &Map2DViewHost::layerListChanged, this, [this] {
        if (!m_syncingTheme && m_mirror && m_host && !m_host->activeMapTheme().isEmpty()) {
          const QSignalBlocker b(m_mirror.get());
          applyThemeVisibilityToMirror(m_mirror.get(), currentProject(), m_host->activeMapTheme());
        }
        applyFilter();
        syncStyleBar();
      });
    }
    if (!m_host && m_projectSvc) {
      connect(m_projectSvc, &QgisProjectService::projectOpened, this, [this] {
        rebindModel();
      });
    }
    rebindModel();
  }

  QgsLayerTreeView *treeView() const { return m_view; }

  ~Map2DQgisLayerTreeWidget() override {
    if (m_visConn)
      QObject::disconnect(m_visConn);
    delete m_view;
    m_view = nullptr;
    m_model.reset();
    m_mirror.reset();
  }

private:
  QgsProject *currentProject() const {
    return m_projectSvc ? m_projectSvc->project() : QgsProject::instance();
  }

  QWidget *buildToolbar(QWidget *parent) {
    auto *bar = new QWidget(parent);
    auto *hl = new QHBoxLayout(bar);
    hl->setContentsMargins(8, 4, 8, 4);
    hl->setSpacing(4);
    auto *acts = m_view->defaultActions();

    auto mkBtn = [bar](const QString &obj, QAction *act) {
      auto *b = new QToolButton(bar);
      b->setObjectName(obj);
      b->setDefaultAction(act);
      b->setAutoRaise(true);
      b->setToolButtonStyle(Qt::ToolButtonIconOnly);
      return b;
    };

    auto *newS2sBtn = new QToolButton(bar);
    newS2sBtn->setObjectName(QStringLiteral("map2dNewSourceSinkLayerBtn"));
    newS2sBtn->setIcon(QgsApplication::getThemeIcon(QStringLiteral("/mActionNewGeoPackageLayer.svg")));
    newS2sBtn->setToolTip(tr("新建源/汇图层（按当前地层单元）"));
    newS2sBtn->setAutoRaise(true);
    newS2sBtn->setPopupMode(QToolButton::InstantPopup);
    auto *newS2sMenu = new QMenu(newS2sBtn);
    connect(newS2sMenu->addAction(tr("新建源汇图层（源 + 汇）")), &QAction::triggered, this, [this] {
      if (m_host) m_host->notifyNewSourceSinkLayerRequested(QStringLiteral("all"));
    });
    connect(newS2sMenu->addAction(tr("新建源图层")), &QAction::triggered, this, [this] {
      if (m_host) m_host->notifyNewSourceSinkLayerRequested(QStringLiteral("sources"));
    });
    connect(newS2sMenu->addAction(tr("新建汇图层")), &QAction::triggered, this, [this] {
      if (m_host) m_host->notifyNewSourceSinkLayerRequested(QStringLiteral("sinks"));
    });
    newS2sBtn->setMenu(newS2sMenu);
    hl->addWidget(newS2sBtn);

    m_addGroupAct = acts->actionAddGroup(this);
    m_addGroupAct->setText(tr("添加组"));
    m_addGroupAct->setIcon(QgsApplication::getThemeIcon(QStringLiteral("/mActionAddGroup.svg")));
    hl->addWidget(mkBtn(QStringLiteral("map2dAddGroupBtn"), m_addGroupAct));

    m_removeAct = acts->actionRemoveGroupOrLayer(this);
    m_removeAct->setText(tr("移除"));
    m_removeAct->setIcon(QgsApplication::getThemeIcon(QStringLiteral("/mActionRemoveLayer.svg")));
    hl->addWidget(mkBtn(QStringLiteral("map2dRemoveLayerBtn"), m_removeAct));

    m_moveUpAct = new QAction(
        QgsApplication::getThemeIcon(QStringLiteral("/mActionArrowUp.svg")), tr("上移"), this);
    connect(m_moveUpAct, &QAction::triggered, this, [this] {
      const int idx = currentNodeIndex(m_view);
      if (idx > 0)
        moveCurrentNode(m_view, idx - 1);
    });
    hl->addWidget(mkBtn(QStringLiteral("map2dMoveUpBtn"), m_moveUpAct));

    m_moveDownAct = new QAction(
        QgsApplication::getThemeIcon(QStringLiteral("/mActionArrowDown.svg")), tr("下移"), this);
    connect(m_moveDownAct, &QAction::triggered, this, [this] {
      int cnt = 0;
      const int idx = currentNodeIndex(m_view, &cnt);
      if (idx >= 0 && idx + 1 < cnt)
        moveCurrentNode(m_view, idx + 1);
    });
    hl->addWidget(mkBtn(QStringLiteral("map2dMoveDownBtn"), m_moveDownAct));

    auto *expAct = new QAction(
        QgsApplication::getThemeIcon(QStringLiteral("/mActionExpandTree.svg")), tr("展开全部"), this);
    connect(expAct, &QAction::triggered, m_view, &QgsLayerTreeView::expandAllNodes);
    hl->addWidget(mkBtn(QStringLiteral("map2dExpandAllBtn"), expAct));

    auto *colAct = new QAction(
        QgsApplication::getThemeIcon(QStringLiteral("/mActionCollapseTree.svg")), tr("折叠全部"), this);
    connect(colAct, &QAction::triggered, m_view, &QgsLayerTreeView::collapseAllNodes);
    hl->addWidget(mkBtn(QStringLiteral("map2dCollapseAllBtn"), colAct));

    hl->addStretch(1);
    return bar;
  }

  QWidget *buildOpacityBar(QWidget *parent) {
    auto *bar = new QWidget(parent);
    auto *vl = new QHBoxLayout(bar);
    vl->setContentsMargins(8, 4, 8, 4);
    vl->setSpacing(4);
    auto *lbl = new QLabel(tr("不透明"), bar);
    vl->addWidget(lbl);
    m_opacitySlider = new QSlider(Qt::Horizontal, bar);
    m_opacitySlider->setObjectName(QStringLiteral("map2dLayerOpacitySlider"));
    m_opacitySlider->setRange(0, 100);
    m_opacitySlider->setValue(100);
    vl->addWidget(m_opacitySlider, 1);
    m_opacityVal = new QLabel(QStringLiteral("100%"), bar);
    vl->addWidget(m_opacityVal);
    m_blendCombo = new QComboBox(bar);
    m_blendCombo->setObjectName(QStringLiteral("map2dLayerBlendCombo"));
    m_blendCombo->addItem(tr("正常"), int(QPainter::CompositionMode_SourceOver));
    m_blendCombo->addItem(tr("正片叠底"), int(QPainter::CompositionMode_Multiply));
    m_blendCombo->addItem(tr("叠加"), int(QPainter::CompositionMode_Overlay));
    m_blendCombo->addItem(tr("滤色"), int(QPainter::CompositionMode_Screen));
    m_blendCombo->addItem(tr("变暗"), int(QPainter::CompositionMode_Darken));
    m_blendCombo->addItem(tr("变亮"), int(QPainter::CompositionMode_Lighten));
    vl->addWidget(m_blendCombo);
    connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int pct) {
      if (m_syncingStyle)
        return;
      m_opacityVal->setText(QStringLiteral("%1%").arg(pct));
      if (QgsMapLayer *l = m_view->currentLayer()) {
        l->setOpacity(pct / 100.0);
        if (m_canvas)
          m_canvas->refresh();
      }
    });
    connect(m_blendCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
      if (m_syncingStyle || idx < 0)
        return;
      if (QgsMapLayer *l = m_view->currentLayer()) {
        const auto mode = static_cast<QPainter::CompositionMode>(m_blendCombo->itemData(idx).toInt());
        if (auto *vl = qobject_cast<QgsVectorLayer *>(l))
          vl->setBlendMode(mode);
        else if (auto *rl = qobject_cast<QgsRasterLayer *>(l))
          rl->setBlendMode(mode);
        if (m_canvas)
          m_canvas->refresh();
      }
    });
    return bar;
  }

  void rebindModel() {
    if (m_visConn) {
      QObject::disconnect(m_visConn);
      m_visConn = {};
    }
    // 旧根的 destroyed 连接必须随重建断开：否则旧镜像析构会在新模型
    // 绑定之后把视图模型摘掉（切换主题后独立图层树空白）。
    if (m_rootDestroyedConn) {
      QObject::disconnect(m_rootDestroyedConn);
      m_rootDestroyedConn = {};
    }
    std::unique_ptr<QgsLayerTreeModel> oldModel = std::move(m_model);
    std::unique_ptr<QgsLayerTree> oldMirror = std::move(m_mirror);

    QgsProject *proj = currentProject();
    QgsLayerTree *projRoot = proj ? proj->layerTreeRoot() : nullptr;

    const QString theme = m_host ? m_host->activeMapTheme() : QString();
    const bool followMain = projRoot && (theme.isEmpty() || !proj->mapThemeCollection() ||
                                         !proj->mapThemeCollection()->hasMapTheme(theme));

    QgsLayerTree *targetRoot = projRoot;
    if (!projRoot) {
      m_mirror = std::make_unique<QgsLayerTree>();
      targetRoot = m_mirror.get();
    } else if (!followMain) {
      m_mirror.reset(projRoot->clone());
      applyThemeVisibilityToMirror(m_mirror.get(), proj, theme);
      targetRoot = m_mirror.get();
      m_visConn = connect(targetRoot, &QgsLayerTreeNode::visibilityChanged, this,
                          [this, proj, theme](QgsLayerTreeNode *node) {
                            if (m_syncingTheme || !m_host || !node)
                              return;
                            m_syncingTheme = true;
                            if (auto *lyr = qobject_cast<QgsLayerTreeLayer *>(node)) {
                              (void)m_host->setLayerVisible(lyr->layerId(), lyr->itemVisibilityChecked());
                            } else if (auto *grp = qobject_cast<QgsLayerTreeGroup *>(node)) {
                              for (QgsLayerTreeLayer *c : grp->findLayers())
                                if (c)
                                  (void)m_host->setLayerVisible(c->layerId(), c->isVisible());
                            }
                            m_syncingTheme = false;
                            Q_UNUSED(proj)
                            Q_UNUSED(theme)
                          });
    }

    m_model = std::make_unique<QgsLayerTreeModel>(targetRoot, nullptr);
    if (followMain) {
      m_model->setFlag(QgsLayerTreeModel::AllowNodeReorder);
      m_model->setFlag(QgsLayerTreeModel::AllowNodeRename);
    }
    m_model->setFlag(QgsLayerTreeModel::AllowNodeChangeVisibility);
    m_model->setFlag(QgsLayerTreeModel::AllowLegendChangeState);
    m_view->setModel(m_model.get());
    oldModel.reset();
    oldMirror.reset();
    m_view->expandAllNodes();

    // #1688：模型寿命不得超过根节点寿命。宿主控件经 ADS 停靠/延迟删除逃逸
    // 同步销毁时，工程可能先死——树的延迟布局定时器随后在空节点上 rowCount
    // 崩溃。根（或镜像）一死立即摘模型：节点虽已在树根析构里先行销毁，但
    // destroyed() 仍在同一线程同步发射，定时器没有插入窗口，摘绑后视图不再
    // 查询模型，崩溃路径封闭。
    m_rootDestroyedConn = QObject::connect(
        targetRoot, &QObject::destroyed, m_view,
        [view = QPointer<QgsLayerTreeView>(m_view), model = QPointer<QgsLayerTreeModel>(m_model.get())] {
          if (view && view->model() == model.data())
            view->QAbstractItemView::setModel(nullptr);
        });

    const QString lockedTip = tr("独立组合模式下仅调整图层显隐；切回「跟随主树」可管理组与顺序");
    for (QAction *a : {m_addGroupAct, m_removeAct, m_moveUpAct, m_moveDownAct}) {
      if (!a)
        continue;
      a->setEnabled(followMain);
      if (!followMain)
        a->setToolTip(lockedTip);
    }
    applyFilter();
    syncStyleBar();
  }

  void applyFilter() {
    QgsLayerTree *root = m_mirror ? m_mirror.get()
                                  : (currentProject() ? currentProject()->layerTreeRoot() : nullptr);
    if (root && m_filterEdit)
      applyFilterGroup(m_view, root, m_filterEdit->text().trimmed());
  }

  void syncStyleBar() {
    if (!m_opacitySlider || !m_blendCombo)
      return;
    m_syncingStyle = true;
    QgsMapLayer *l = m_view ? m_view->currentLayer() : nullptr;
    const bool ok = l != nullptr;
    m_opacitySlider->setEnabled(ok);
    m_blendCombo->setEnabled(ok);
    if (ok) {
      const int pct = qRound(qBound(0.0, l->opacity(), 1.0) * 100.0);
      m_opacitySlider->setValue(pct);
      m_opacityVal->setText(QStringLiteral("%1%").arg(pct));
      int mode = int(QPainter::CompositionMode_SourceOver);
      if (auto *vl = qobject_cast<QgsVectorLayer *>(l))
        mode = int(vl->blendMode());
      else if (auto *rl = qobject_cast<QgsRasterLayer *>(l))
        mode = int(rl->blendMode());
      const int idx = m_blendCombo->findData(mode);
      m_blendCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    } else {
      m_opacitySlider->setValue(100);
      m_opacityVal->setText(QStringLiteral("100%"));
      m_blendCombo->setCurrentIndex(0);
    }
    m_syncingStyle = false;
  }

  static QString layerKey(QgsMapLayer *l) {
    if (!l)
      return {};
    const QString paleoId = l->customProperty(QStringLiteral("paleoLayerId")).toString();
    return paleoId.isEmpty() ? l->id() : paleoId;
  }

  void openPropertiesFor(QgsMapLayer *l) {
    if (!l)
      return;
    const QString key = layerKey(l);
    if (m_host && m_host->hasLayerPropertiesListener()) {
      m_host->notifyLayerPropertiesRequested(key);
      return;
    }
    (void)QgisNativeLayerOps::openNativePropertiesDialog(l, m_canvas, m_view);
  }

  void showContextMenu(const QPoint &pt) {
    QMenu menu(m_view);
    menu.setToolTipsVisible(true);
    auto *acts = m_view->defaultActions();
    if (m_canvas) {
      menu.addAction(acts->actionZoomToLayers(m_canvas, &menu));
      menu.addAction(acts->actionZoomToSelection(m_canvas, &menu));
    }
    menu.addAction(acts->actionShowFeatureCount(&menu));
    menu.addSeparator();
    const bool followMain = !m_mirror;
    if (followMain) {
      menu.addAction(m_moveUpAct);
      menu.addAction(m_moveDownAct);
      auto *topAct = menu.addAction(tr("置顶（最上层）"));
      connect(topAct, &QAction::triggered, this, [this] {
        if (currentNodeIndex(m_view) > 0)
          moveCurrentNode(m_view, 0);
      });
      menu.addSeparator();
      auto *s2sSub = menu.addMenu(
          QgsApplication::getThemeIcon(QStringLiteral("/mActionNewGeoPackageLayer.svg")),
          tr("新建源汇图层"));
      connect(s2sSub->addAction(tr("新建源汇图层（源 + 汇）")), &QAction::triggered, this, [this] {
        if (m_host) m_host->notifyNewSourceSinkLayerRequested(QStringLiteral("all"));
      });
      connect(s2sSub->addAction(tr("新建源图层")), &QAction::triggered, this, [this] {
        if (m_host) m_host->notifyNewSourceSinkLayerRequested(QStringLiteral("sources"));
      });
      connect(s2sSub->addAction(tr("新建汇图层")), &QAction::triggered, this, [this] {
        if (m_host) m_host->notifyNewSourceSinkLayerRequested(QStringLiteral("sinks"));
      });
      menu.addAction(m_addGroupAct);
      menu.addAction(acts->actionRenameGroupOrLayer(&menu));
      menu.addAction(m_removeAct);
    }
    if (QgsMapLayer *l = m_view->currentLayer()) {
      menu.addSeparator();
      auto *propsAct = menu.addAction(tr("属性…"));
      propsAct->setObjectName(QStringLiteral("map2dLayerPropertiesAction"));
      connect(propsAct, &QAction::triggered, this, [this, l] { openPropertiesFor(l); });
      if (qobject_cast<QgsVectorLayer *>(l)) {
        auto *attrAct = menu.addAction(tr("打开属性表"));
        attrAct->setObjectName(QStringLiteral("map2dLayerAttributeTableAction"));
        connect(attrAct, &QAction::triggered, this, [this, l] {
          if (m_host)
            m_host->notifyAttributeTableRequested(layerKey(l));
        });
      }
      if (followMain) {
        auto *dupAct = menu.addAction(tr("复制图层"));
        dupAct->setObjectName(QStringLiteral("map2dDuplicateLayerAction"));
        connect(dupAct, &QAction::triggered, this, [this, l] {
          (void)QgisNativeLayerOps::duplicateLayer(currentProject(), m_view, l);
        });
      }
    }
    QgisNativeLayerOps::populateNativeLayerActions(
        &menu, m_view, m_canvas, currentProject(), m_view, followMain, /*includeStyleQml=*/true,
        {}, [this] {
          if (m_host)
            m_host->notifyLiveStylingRequested();
        }, m_projectSvc ? m_projectSvc->editingService() : nullptr);
    menu.addSeparator();
    auto *exp = menu.addAction(tr("展开全部"));
    connect(exp, &QAction::triggered, m_view, &QgsLayerTreeView::expandAllNodes);
    auto *col = menu.addAction(tr("折叠全部"));
    connect(col, &QAction::triggered, m_view, &QgsLayerTreeView::collapseAllNodes);
    menu.exec(m_view->viewport()->mapToGlobal(pt));
  }

  QPointer<Map2DViewHost> m_host;
  QPointer<QgisProjectService> m_projectSvc;
  QPointer<QgsMapCanvas> m_canvas;
  QLineEdit *m_filterEdit = nullptr;
  QWidget *m_toolBar = nullptr;
  QgsLayerTreeView *m_view = nullptr;
  std::unique_ptr<QgsLayerTree> m_mirror;
  std::unique_ptr<QgsLayerTreeModel> m_model;
  QAction *m_addGroupAct = nullptr;
  QAction *m_removeAct = nullptr;
  QAction *m_moveUpAct = nullptr;
  QAction *m_moveDownAct = nullptr;
  QSlider *m_opacitySlider = nullptr;
  QLabel *m_opacityVal = nullptr;
  QComboBox *m_blendCombo = nullptr;
  QMetaObject::Connection m_visConn;
  QMetaObject::Connection m_rootDestroyedConn;
  bool m_syncingTheme = false;
  bool m_syncingStyle = false;
};

} // namespace

bool Map2DViewHost::hasLayerPropertiesListener() const {
  return isSignalConnected(QMetaMethod::fromSignal(&Map2DViewHost::layerPropertiesRequested));
}

void Map2DViewHost::notifyLayerPropertiesRequested(const QString &layerId) {
  emit layerPropertiesRequested(layerId);
}

void Map2DViewHost::notifyAttributeTableRequested(const QString &layerId) {
  emit attributeTableRequested(layerId);
}

void Map2DViewHost::notifyNewSourceSinkLayerRequested(const QString &kind) {
  emit newSourceSinkLayerRequested(kind);
}

void Map2DViewHost::notifyLiveStylingRequested() {
  emit liveStylingRequested();
}

QWidget *Map2DViewHost::createLayerTreeWidget(QWidget *parent) {
  auto *w = new Map2DQgisLayerTreeWidget(this, m_projectSvc, m_canvas, parent);
  m_layerTreeView = w->treeView();
  if (auto *live = qobject_cast<QgisLiveLayerStylingWidget *>(m_liveStyling))
    live->bindLayerTreeView(m_layerTreeView);
  return w;
}

QWidget *Map2DViewHost::createLiveStylingWidget(QWidget *parent) {
  auto *w = new QgisLiveLayerStylingWidget(parent);
  w->setObjectName(QStringLiteral("map2dLiveStylingWidget"));
  w->setCanvasWidget(m_canvas);
  w->setMessageBar(m_messageBar);
  if (m_layerTreeView)
    w->bindLayerTreeView(m_layerTreeView);
  connect(w, &QgisLiveLayerStylingWidget::fullPropertiesRequested,
          this, &Map2DViewHost::layerPropertiesRequested);
  connect(w, &QgisLiveLayerStylingWidget::closeRequested,
          this, &Map2DViewHost::liveStylingCloseRequested);
  m_liveStyling = w;
  return w;
}
