// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QStackedWidget;
class QTreeWidget;

// ViewOutlineHost — hosts the unified left "视图内容" outline tab.
// Index 0 always wraps the native QGIS LayerTreePanel so 2D map interaction
// and legacy findChild<QTreeView*>("layerTreeView") lookups keep working.
// Other view types display a dynamic structured outline tree or custom widget.
class PALEO_DOMAIN_UI_WELLS_EXPORT ViewOutlineHost : public QWidget {
  Q_OBJECT
public:
  explicit ViewOutlineHost(QWidget *layerTreeWidget, QWidget *parent = nullptr);

  using LiveOutlinePopulator = std::function<void(QTreeWidget *tree)>;

  void setActiveView(const QString &viewTypeId, const QString &viewTitle,
                     bool isCompositePane = false);
  QString activeViewTypeId() const { return m_activeViewTypeId; }
  bool isCompositePaneContext() const { return m_isCompositePane; }
  QTreeWidget *outlineTree() const { return m_outlineTree; }
  QString scopeHeaderText() const;
  void setCustomOutlineWidget(QWidget *widget);
  void registerLiveOutline(const QString &viewTypeId, LiveOutlinePopulator populator);
  void refreshActiveOutline();

signals:
  void activeViewChanged(const QString &viewTypeId, const QString &viewTitle,
                         bool isCompositePane);
  void outlineItemCheckedChanged(const QString &viewTypeId, const QString &itemKey,
                                 bool checked);
  void outlineItemClicked(const QString &viewTypeId, const QString &itemKey);
  void outlineItemDoubleClicked(const QString &viewTypeId, const QString &itemKey);

private:
  void rebuildOutline(const QString &viewTypeId);

  QLabel *m_scopeHeader = nullptr;
  QStackedWidget *m_stack = nullptr;
  QWidget *m_layerTreeWidget = nullptr;
  QTreeWidget *m_outlineTree = nullptr;
  QWidget *m_customWidget = nullptr;
  QHash<QString, LiveOutlinePopulator> m_liveOutlines;
  QString m_activeViewTypeId;
  bool m_isCompositePane = false;
};
