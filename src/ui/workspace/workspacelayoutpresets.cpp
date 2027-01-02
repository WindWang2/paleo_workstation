// 层：视图
#include "workspacelayoutpresets.h"

#include "compositeviewtab.h"
#include "ui/host/activeviewtracker.h"
#include "ui/host/ipaleoview.h"
#include "ui/workspacedockdocuments.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>
#include <QWidget>

namespace paleo::workspace {
namespace {

QString trPreset(const char *text)
{
  return QCoreApplication::translate("WorkspaceLayoutPresets", text);
}

QString firstLeafIdOf(const ViewLayoutNode &node)
{
  if (node.kind == ViewLayoutNode::NodeKind::Leaf) return node.viewInstanceId;
  if (node.first) {
    const QString id = firstLeafIdOf(*node.first);
    if (!id.isEmpty()) return id;
  }
  if (node.second) return firstLeafIdOf(*node.second);
  return {};
}

bool isInterpretationView(const QString &viewId, QWidget *content)
{
  if (viewId == QLatin1String("surface:compose") || viewId == QLatin1String("surface:data"))
    return false;
  if (viewId == QLatin1String("surface:correlation")) return true;
  if (auto *pv = dynamic_cast<IPaleoView *>(content)) {
    const QString vt = pv->viewTypeId();
    if (vt == QLatin1String(ViewTypeIds::kSeismicSection) ||
        vt == QLatin1String(ViewTypeIds::kSeismic3D) ||
        vt == QLatin1String(ViewTypeIds::kWellComposite) ||
        vt == QLatin1String(ViewTypeIds::kWellSection) ||
        vt == QLatin1String(ViewTypeIds::kStratigraphyCorr)) {
      return true;
    }
  }
  const QString low = viewId.toLower();
  return low.contains(QLatin1String("seismic")) || low.contains(QLatin1String("section")) ||
         low.contains(QLatin1String("well")) || low.contains(QLatin1String("stratigraphy")) ||
         low.contains(QLatin1String("correlation")) || low.contains(QLatin1String("3d")) ||
         low.contains(QLatin1String("profile")) || low.startsWith(QLatin1String("composite:"));
}

bool isDataTableView(const QString &viewId, QWidget *content)
{
  if (viewId == QLatin1String("surface:compose") || viewId == QLatin1String("surface:data"))
    return false;
  if (auto *pv = dynamic_cast<IPaleoView *>(content)) {
    const QString vt = pv->viewTypeId();
    if (vt == QLatin1String(ViewTypeIds::kTable)) return true;
  }
  const QString low = viewId.toLower();
  return low.contains(QLatin1String("table")) || low.contains(QLatin1String("attr")) ||
         low.contains(QLatin1String("data")) || low.contains(QLatin1String("preview")) ||
         low.contains(QLatin1String("grid"));
}

QString resolvePrimaryDataViewId(paleo::docking::DockHost *host)
{
  if (!host) return {};
  if (host->hasView(QStringLiteral("surface:data")))
    return QStringLiteral("surface:data");
  if (host->hasView(QStringLiteral("preview:project_dashboard")))
    return QStringLiteral("preview:project_dashboard");
  QString firstPreview;
  QString firstTable;
  for (const QString &id : host->viewIds()) {
    if (id == QLatin1String("surface:compose")) continue;
    QWidget *w = host->viewContent(id);
    if (auto *pv = dynamic_cast<IPaleoView *>(w);
        pv && pv->viewTypeId() == QLatin1String(ViewTypeIds::kDashboard)) {
      return id;
    }
    if (firstPreview.isEmpty() && id.startsWith(QLatin1String("preview:")))
      firstPreview = id;
    if (firstTable.isEmpty() && isDataTableView(id, w))
      firstTable = id;
  }
  return !firstPreview.isEmpty() ? firstPreview : firstTable;
}

void applyShellVisibility(const WorkspaceLayoutPresets::ShellControls &shell,
                          bool sidebar, bool inspector, bool bottom)
{
  if (shell.setSidebarVisible) shell.setSidebarVisible(sidebar);
  if (shell.setInspectorVisible) shell.setInspectorVisible(inspector);
  if (shell.setBottomVisible) shell.setBottomVisible(bottom);
}

void syncFocusToHost(WorkspaceDockDocuments *docs, const QString &viewId)
{
  if (!docs || !docs->dockHost() || viewId.isEmpty() || !docs->dockHost()->hasView(viewId))
    return;
  docs->dockHost()->activateView(viewId);
  if (auto *tracker = docs->activeViewTracker(); tracker && tracker->contains(viewId))
    tracker->setActiveView(viewId);
}

QString firstMappedDocId(const ViewLayoutNode &node, const QHash<QString, QString> &leafToDoc)
{
  if (node.kind == ViewLayoutNode::NodeKind::Leaf) return leafToDoc.value(node.viewInstanceId);
  if (node.first) {
    const QString id = firstMappedDocId(*node.first, leafToDoc);
    if (!id.isEmpty()) return id;
  }
  if (node.second) return firstMappedDocId(*node.second, leafToDoc);
  return {};
}

void applyLayoutTreeSplits(paleo::docking::DockHost *host,
                           const ViewLayoutNode &node,
                           const QHash<QString, QString> &leafToDoc)
{
  if (!host || node.kind != ViewLayoutNode::NodeKind::Split) return;
  const QString anchorA = node.first ? firstMappedDocId(*node.first, leafToDoc) : QString();
  const QString anchorB = node.second ? firstMappedDocId(*node.second, leafToDoc) : QString();
  if (!anchorA.isEmpty() && !anchorB.isEmpty() && anchorA != anchorB &&
      host->hasView(anchorA) && host->hasView(anchorB)) {
    const auto side = node.orientation == Qt::Horizontal ? paleo::docking::DockSide::Right
                                                         : paleo::docking::DockSide::Bottom;
    host->splitView(anchorB, anchorA, side);
  }
  if (node.first) applyLayoutTreeSplits(host, *node.first, leafToDoc);
  if (node.second) applyLayoutTreeSplits(host, *node.second, leafToDoc);
  if (!anchorA.isEmpty() && !anchorB.isEmpty() && anchorA != anchorB)
    host->setSplitRatio(anchorA, anchorB, node.ratio);
}

QString materializeNode(
    paleo::docking::DockHost *host,
    const ViewLayoutNode &node,
    const std::function<NativeDockLeaf(const ViewLayoutNode &)> &leafFactory,
    const QString &refId,
    paleo::docking::DockSide side,
    QHash<QString, QString> &createdByLeafId,
    QStringList &orderedIds)
{
  auto ensureLeaf = [&](const ViewLayoutNode &leafNode, const QString &anchor,
                        paleo::docking::DockSide s) -> QString {
    if (const auto it = createdByLeafId.constFind(leafNode.viewInstanceId);
        it != createdByLeafId.cend()) {
      return it.value();
    }
    const NativeDockLeaf built = leafFactory(leafNode);
    if (built.viewId.isEmpty() || !built.content) return {};
    if (!host->hasView(built.viewId)) {
      const QString title = built.title.isEmpty() ? built.viewId : built.title;
      if (anchor.isEmpty() || !host->hasView(anchor))
        host->addView(built.viewId, title, built.content, {}, built.closable, true, true, true);
      else
        host->splitNewView(built.viewId, title, built.content, anchor, s, {}, built.closable, true);
      orderedIds.append(built.viewId);
    } else if (built.content != host->viewContent(built.viewId) && !built.content->parent()) {
      delete built.content;  // 目标 id 已存在，工厂新建的控件未被接管，释放以免泄漏
    }
    createdByLeafId.insert(leafNode.viewInstanceId, built.viewId);
    return built.viewId;
  };

  if (node.kind == ViewLayoutNode::NodeKind::Leaf) return ensureLeaf(node, refId, side);

  const auto childSide = node.orientation == Qt::Horizontal ? paleo::docking::DockSide::Right
                                                            : paleo::docking::DockSide::Bottom;
  const QString anchorA =
      node.first ? materializeNode(host, *node.first, leafFactory, refId, side, createdByLeafId, orderedIds)
                 : QString();
  const QString anchorB =
      node.second ? materializeNode(host, *node.second, leafFactory,
                                    anchorA.isEmpty() ? refId : anchorA,
                                    anchorA.isEmpty() ? side : childSide,
                                    createdByLeafId, orderedIds)
                  : QString();
  if (!anchorA.isEmpty() && !anchorB.isEmpty() && anchorA != anchorB)
    host->setSplitRatio(anchorA, anchorB, node.ratio);
  return !anchorA.isEmpty() ? anchorA : anchorB;
}

} // namespace

QList<WorkspaceLayoutPreset> WorkspaceLayoutPresets::builtinPresets()
{
  return {
      {QString::fromLatin1(WorkspaceLayoutPresetIds::kSingleMap),
       trPreset("单图专注"),
       trPreset("主地图居中独占焦点并收起侧栏，专注二维编图与成图检查")},
      {QString::fromLatin1(WorkspaceLayoutPresetIds::kMapDataSplit),
       trPreset("地图 + 数据对照"),
       trPreset("左侧主地图、右侧数据工作区并排对照，便于图数联动核查")},
      {QString::fromLatin1(WorkspaceLayoutPresetIds::kGeologyInterpret),
       trPreset("综合地质解释"),
       trPreset("主地图在左、剖面/三维/连井解释视图在右、数据/属性表底部联动")},
      {QString::fromLatin1(WorkspaceLayoutPresetIds::kDataAnalysis),
       trPreset("数据与属性分析"),
       trPreset("以数据工作区和属性表为主焦点，主地图折叠停靠于侧边")},
  };
}

QString WorkspaceLayoutPresets::normalizePresetId(const QString &presetId)
{
  const QString id = presetId.trimmed();
  if (id == QLatin1String("single_map") || id == QLatin1String(WorkspaceLayoutPresetIds::kSingleMap))
    return QString::fromLatin1(WorkspaceLayoutPresetIds::kSingleMap);
  if (id == QLatin1String("map_data_split") || id == QLatin1String(WorkspaceLayoutPresetIds::kMapDataSplit))
    return QString::fromLatin1(WorkspaceLayoutPresetIds::kMapDataSplit);
  if (id == QLatin1String("geology_interpret") || id == QLatin1String(WorkspaceLayoutPresetIds::kGeologyInterpret))
    return QString::fromLatin1(WorkspaceLayoutPresetIds::kGeologyInterpret);
  if (id == QLatin1String("data_analysis") || id == QLatin1String(WorkspaceLayoutPresetIds::kDataAnalysis))
    return QString::fromLatin1(WorkspaceLayoutPresetIds::kDataAnalysis);
  if (id == QLatin1String("reset_default") || id == QLatin1String(WorkspaceLayoutPresetIds::kResetDefault))
    return QString::fromLatin1(WorkspaceLayoutPresetIds::kResetDefault);
  return {};
}

bool WorkspaceLayoutPresets::isLayoutPresetId(const QString &presetId)
{
  return !normalizePresetId(presetId).isEmpty();
}

bool WorkspaceLayoutPresets::resetDefaultLayout(WorkspaceDockDocuments *docs,
                                                const ShellControls &shell)
{
  if (!docs || !docs->dockHost() || !docs->isNativeDockMode()) return false;  // legacy 模式不改动布局与侧栏
  auto *host = docs->dockHost();
  docs->redockAllDocuments();
  if (shell.ensureComposeSurface && !host->hasView(QStringLiteral("surface:compose")))
    shell.ensureComposeSurface();
  applyShellVisibility(shell, true, false, false);
  const QString focusId = host->hasView(QStringLiteral("surface:compose"))
                              ? QStringLiteral("surface:compose")
                              : host->viewIds().value(0);
  syncFocusToHost(docs, focusId);
  return true;
}

bool WorkspaceLayoutPresets::applyPreset(WorkspaceDockDocuments *docs,
                                         const QString &presetId,
                                         const ShellControls &shell)
{
  const QString norm = normalizePresetId(presetId);
  if (norm.isEmpty() || !docs || !docs->dockHost() || !docs->isNativeDockMode()) return false;
  if (norm == QLatin1String(WorkspaceLayoutPresetIds::kResetDefault))
    return resetDefaultLayout(docs, shell);

  auto *host = docs->dockHost();
  const QString composeId = QStringLiteral("surface:compose");
  const QString dataId = QStringLiteral("surface:data");

  // 每次切换预设前先归一化为标签态（取消组最大化并收回浮窗），保证结果幂等且可预期。
  docs->redockAllDocuments();

  if (norm == QLatin1String(WorkspaceLayoutPresetIds::kSingleMap)) {
    if (shell.ensureComposeSurface && !host->hasView(composeId)) shell.ensureComposeSurface();
    applyShellVisibility(shell, false, false, false);
    const QString focus = host->hasView(composeId) ? composeId : host->viewIds().value(0);
    syncFocusToHost(docs, focus);
    return !focus.isEmpty();
  }

  if (norm == QLatin1String(WorkspaceLayoutPresetIds::kMapDataSplit)) {
    if (shell.ensureComposeSurface && !host->hasView(composeId)) shell.ensureComposeSurface();
    if (shell.ensureDataSurface && resolvePrimaryDataViewId(host).isEmpty()) shell.ensureDataSurface();
    const QString dataViewId = resolvePrimaryDataViewId(host);
    applyShellVisibility(shell, true, false, false);
    if (host->hasView(composeId) && !dataViewId.isEmpty() && dataViewId != composeId) {
      docs->splitView(dataViewId, paleo::docking::DockSide::Right, composeId);
      host->setSplitRatio(composeId, dataViewId, 0.56);
      syncFocusToHost(docs, composeId);
      return true;
    }
    const QString fallback = host->hasView(composeId)
                                 ? composeId
                                 : (!dataViewId.isEmpty() ? dataViewId : host->viewIds().value(0));
    syncFocusToHost(docs, fallback);
    return !fallback.isEmpty();
  }

  if (norm == QLatin1String(WorkspaceLayoutPresetIds::kGeologyInterpret)) {
    if (shell.ensureComposeSurface && !host->hasView(composeId)) shell.ensureComposeSurface();
    if (shell.ensureDataSurface && resolvePrimaryDataViewId(host).isEmpty()) shell.ensureDataSurface();
    const QString dataViewId = resolvePrimaryDataViewId(host);
    applyShellVisibility(shell, true, true, false);

    QStringList interpretIds;
    QStringList tableIds;
    for (const QString &id : host->viewIds()) {
      QWidget *w = host->viewContent(id);
      if (isInterpretationView(id, w)) interpretIds.append(id);
      else if (isDataTableView(id, w)) tableIds.append(id);
    }

    const QString leftAnchor = host->hasView(composeId) ? composeId : host->viewIds().value(0);
    if (!interpretIds.isEmpty()) {
      const QString primaryInterp = interpretIds.first();
      if (!leftAnchor.isEmpty() && primaryInterp != leftAnchor) {
        docs->splitView(primaryInterp, paleo::docking::DockSide::Right, leftAnchor);
        host->setSplitRatio(leftAnchor, primaryInterp, 0.50);
      }
      for (int i = 1; i < interpretIds.size(); ++i)
        docs->splitView(interpretIds.at(i), paleo::docking::DockSide::Center, primaryInterp);

      QString bottomAnchor;
      if (!dataViewId.isEmpty() && dataViewId != leftAnchor && dataViewId != primaryInterp) {
        docs->splitView(dataViewId, paleo::docking::DockSide::Bottom, primaryInterp);
        host->setSplitRatio(primaryInterp, dataViewId, 0.64);
        bottomAnchor = dataViewId;
      } else if (!tableIds.isEmpty()) {
        docs->splitView(tableIds.first(), paleo::docking::DockSide::Bottom, primaryInterp);
        host->setSplitRatio(primaryInterp, tableIds.first(), 0.64);
        bottomAnchor = tableIds.first();
      }
      if (!bottomAnchor.isEmpty()) {
        for (const QString &tid : std::as_const(tableIds)) {
          if (tid != bottomAnchor)
            docs->splitView(tid, paleo::docking::DockSide::Center, bottomAnchor);
        }
      }
      syncFocusToHost(docs, primaryInterp);
      return true;
    }

    // 无已开解释视图时优雅降级为「地图 + 数据分屏」，不报错。
    if (host->hasView(composeId) && !dataViewId.isEmpty() && dataViewId != composeId) {
      docs->splitView(dataViewId, paleo::docking::DockSide::Right, composeId);
      host->setSplitRatio(composeId, dataViewId, 0.55);
      for (const QString &tid : std::as_const(tableIds))
        if (tid != dataViewId)
          docs->splitView(tid, paleo::docking::DockSide::Center, dataViewId);
      syncFocusToHost(docs, composeId);
      return true;
    }
    syncFocusToHost(docs, leftAnchor);
    return !leftAnchor.isEmpty();
  }

  if (norm == QLatin1String(WorkspaceLayoutPresetIds::kDataAnalysis)) {
    if (shell.ensureDataSurface && resolvePrimaryDataViewId(host).isEmpty()) shell.ensureDataSurface();
    const QString dataViewId = resolvePrimaryDataViewId(host);
    applyShellVisibility(shell, true, true, false);

    QStringList tableIds;
    for (const QString &id : host->viewIds()) {
      if (isDataTableView(id, host->viewContent(id))) tableIds.append(id);
    }

    const QString primaryData = !dataViewId.isEmpty()
                                    ? dataViewId
                                    : (!tableIds.isEmpty() ? tableIds.first() : host->viewIds().value(0));
    if (primaryData.isEmpty()) return false;

    if (!tableIds.isEmpty()) {
      const QString firstTable = tableIds.first();
      if (firstTable != primaryData) {
        docs->splitView(firstTable, paleo::docking::DockSide::Right, primaryData);
        host->setSplitRatio(primaryData, firstTable, 0.48);
      }
      for (int i = 1; i < tableIds.size(); ++i)
        docs->splitView(tableIds.at(i), paleo::docking::DockSide::Center, firstTable);
    }

    // 主地图停靠于左侧窄栏（25%），确保数据与属性表占据主工作区焦点。
    if (host->hasView(composeId) && composeId != primaryData) {
      docs->splitView(composeId, paleo::docking::DockSide::Left, primaryData);
      host->setSplitRatio(composeId, primaryData, 0.25);
    }
    syncFocusToHost(docs, primaryData);
    return true;
  }

  return false;
}

QStringList WorkspaceLayoutPresets::materializeLayoutTreeToDockHost(
    paleo::docking::DockHost *host,
    const ViewLayoutNode &root,
    const std::function<NativeDockLeaf(const ViewLayoutNode &leaf)> &leafFactory,
    const QString &anchorViewId,
    paleo::docking::DockSide anchorSide)
{
  if (!host || !leafFactory || root.leafCount() == 0) return {};
  QHash<QString, QString> createdByLeafId;
  QStringList orderedIds;
  materializeNode(host, root, leafFactory, anchorViewId, anchorSide, createdByLeafId, orderedIds);
  if (!orderedIds.isEmpty()) host->activateView(orderedIds.first());
  return orderedIds;
}

QStringList WorkspaceLayoutPresets::migrateCompositeTabToNativeDock(
    CompositeViewTab *tab,
    WorkspaceDockDocuments *docs,
    const QString &compositeDocId)
{
  if (!tab || !docs || !docs->isNativeDockMode() || !docs->dockHost()) return {};
  const ViewLayoutNode layout = tab->currentLayout();
  const auto panes = tab->takePanesForNativeDock();
  if (panes.isEmpty()) return {};

  // 取出全部子视图后再关闭空复合标签壳（子视图已脱离父控件，不会被销毁）。
  if (!compositeDocId.isEmpty() && docs->isDocumentOpen(compositeDocId))
    docs->closeDocument(compositeDocId, false);

  auto *host = docs->dockHost();
  QHash<QString, QString> leafToDoc;
  QStringList migratedIds;

  auto uniqueDocId = [docs, host](const QString &base) {
    QString candidate = base.isEmpty() ? QStringLiteral("view") : base;
    if (!docs->isDocumentOpen(candidate) && !host->hasView(candidate)) return candidate;
    for (int n = 2; n < 1000; ++n) {
      const QString next = QStringLiteral("%1-%2").arg(candidate).arg(n);
      if (!docs->isDocumentOpen(next) && !host->hasView(next)) return next;
    }
    return candidate;
  };

  for (const auto &pane : panes) {
    if (!pane.content) continue;
    const QString docId = uniqueDocId(pane.instanceId);
    const QString title = pane.title.isEmpty() ? docId : pane.title;
    if (docs->adoptDocument(docId, pane.content, title, true)) {
      if (!pane.viewTypeId.isEmpty()) docs->setDocumentViewType(docId, pane.viewTypeId);
      leafToDoc.insert(pane.instanceId, docId);
      migratedIds.append(docId);
    }
  }
  if (migratedIds.isEmpty()) return {};

  applyLayoutTreeSplits(host, layout, leafToDoc);
  const QString firstId = firstLeafIdOf(layout);
  const QString focusId = leafToDoc.value(firstId, migratedIds.first());
  syncFocusToHost(docs, focusId);
  return migratedIds;
}

bool WorkspaceLayoutPresets::applyLayoutTreeForDocs(WorkspaceDockDocuments *docs,
                                                    const ViewLayoutNode &root,
                                                    const QHash<QString, QString> &leafToDoc)
{
  if (!docs || !docs->dockHost() || !docs->isNativeDockMode() || leafToDoc.isEmpty())
    return false;
  auto *host = docs->dockHost();
  applyLayoutTreeSplits(host, root, leafToDoc);
  const QString firstId = firstLeafIdOf(root);
  const QString fallback = leafToDoc.constBegin().value();
  const QString focusId = leafToDoc.value(firstId, fallback);
  syncFocusToHost(docs, focusId);
  return true;
}

} // namespace paleo::workspace
