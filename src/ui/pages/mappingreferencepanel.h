// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QHash>
#include <QList>
#include <QVariantList>
#include <QVariantMap>
#include <QWidget>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;
class QHBoxLayout;
class QScrollArea;
class QgsMapCanvas;
class QgsMapLayer;
class QgsProject;
class PaleoDecorationManager;
class ReferenceView;
namespace paleo::workbench { class MappingReferencePanelRegistry; }

// 私有参考画布，不接管主图图层、编辑目标或地图工具；来源由宿主编排。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT MappingReferencePanel : public QWidget
{
  Q_OBJECT
public:
  MappingReferencePanel(QgsMapCanvas *mainCanvas, QgsProject *project,
                        QWidget *parent = nullptr,
                        paleo::workbench::MappingReferencePanelRegistry *registry = nullptr);
  ~MappingReferencePanel() override;
  void setSources(const QVariantList &sources, const QString &activeHorizon);
  void selectSource(const QString &id);
  QString sourceId() const;
  bool hasReference() const;
  QString compactTabTitle() const;
  QString sourceDescription() const;
  void setMapOnly(bool mapOnly);
  // 接管独立图层，关闭/换源前停止渲染；metadata 为已保存版本的 extra。
  void setReference(QgsMapLayer *layer, const QVariantMap &metadata);
  void clearReference(const QString &message = {});
  void setViewActive(bool active);
  void setRemoveHint(bool lastView); // D-12：#547 允许关最后视图——仅换提示，不改可点性
  // #746：画布按需创建——首次选证据前返回 nullptr（面板不再为空视图常驻一套
  // canvas + 装饰器）。调用方须先 setReference()。
  QgsMapCanvas *canvas() const;

signals:
  void referenceRequested(const QString &layerId);
  void sourceChosen(const QString &layerId);
  void removeViewRequested();
  void referenceChanged(const QString &title, const QString &versionId);
  // #746：画布延迟创建——宿主要在拿到控件后补装滚轮/尺寸过滤器。
  void viewCreated(QWidget *view);

private:
  void ensureView();
  void refreshSources();
  void updateCaption();
  void updateLink();
  static QString category(const QVariantMap &row);
  QVariantMap selectedSource() const;

  QgsMapCanvas *m_mainCanvas = nullptr;
  QgsProject *m_project = nullptr;
  QWidget *m_viewHost = nullptr; // 画布容器：ensureView() 时才装入控件
  QWidget *m_toolbar = nullptr;
  bool m_mapOnly = false;
  PaleoDecorationManager *m_decor = nullptr;
  QToolButton *m_clusterLegendButton = nullptr;
  QListWidget *m_clusterLegend = nullptr;
  ReferenceView *m_view = nullptr;
  QComboBox *m_sources = nullptr;
  QToolButton *m_remove = nullptr;
  QToolButton *m_linked = nullptr;
  QLabel *m_empty = nullptr;
  QLabel *m_caption = nullptr;
  QVariantList m_rows;
  QVariantMap m_metadata;
  QString m_activeHorizon;
  bool m_active = false;
};

// 单一停靠面板的内容：内部视图可增减，每个视图独立选择证据。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT MappingEvidencePanel : public QWidget
{
  Q_OBJECT
public:
  MappingEvidencePanel(QgsMapCanvas *mainCanvas, QgsProject *project,
                       QWidget *parent = nullptr,
                       paleo::workbench::MappingReferencePanelRegistry *registry = nullptr);
  void setSources(const QVariantList &sources, const QString &activeHorizon);
  void clearReferences(const QString &message = {});
  void setViewActive(bool active);
  MappingReferencePanel *addView();
  MappingReferencePanel *showSource(const QString &id);
  QList<MappingReferencePanel *> views() const { return m_views; }
  // 每个证据视图宽度可独立调整（拖动右缘手柄）；0 表示按「一屏约四个」的默认宽度。
  // persist=true 时按视图序号写入 QSettings，下次打开沿用。
  void setViewWidth(MappingReferencePanel *view, int width, bool persist = false);
  int viewWidth(MappingReferencePanel *view) const;
  int visibleViewCount() const; // 当前视口内（至少部分）可见的视图数
  static constexpr int kDefaultViewCount = 2;
  void enableCompactDock();
  void setInWorkspace(bool inWorkspace);
  void setMapOnly(bool mapOnly);
  void reloadProjectLayout();
  bool compact() const { return m_compact; }
  // #875：视图最窄/最矮按字体推导（随 DPI/字号缩放），不再是硬 260/200 像素。
  int minViewWidth() const;
  int minViewHeight() const;
  // #746：给定视口宽可并排放下的默认视图数（≥1，≤kDefaultViewCount）。
  int fittingViewCount(int viewportWidth) const;
  static constexpr int kMaxViewWidth = 4000;
  QSize sizeHint() const override;

signals:
  void compactChanged(bool compact);
  void workspaceViewChanged();
  void workspaceRequested();
  void sourceChosen(const QString &layerId);
  void legendCreated();
  void lastViewRemoved();
  void referenceRequested(MappingReferencePanel *view, const QString &layerId);

private:
  void refreshDockSources();
  void restoreDockLayout(const QString &widthKey);
  void saveDockSources();
  void setCompact(bool compact);
  void removeView(MappingReferencePanel *view);
  void layoutViews();
  void updateViewSizes();
  void reveal(MappingReferencePanel *view);
  int defaultViewWidth() const;
  void saveWidths();
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  // #746：首次可见时按视口宽补足默认视图数 max(1, 视口/最窄视图)，上限 kDefaultViewCount；
  // 用户手动增删视图后不再自动补。
  void fillDefaultViews();
  bool m_autoFill = true;
  QgsMapCanvas *m_mainCanvas; // 非拥有；宿主与现有参考画布共享生命周期。
  QgsProject *m_project;
  bool m_dockMode = false;
  bool m_inWorkspace = false;
  bool m_mapOnly = false;
  QWidget *m_toolbar = nullptr;
  bool m_compact = false;
  bool m_restoring = false;
  QComboBox *m_picker = nullptr;
  QPushButton *m_add = nullptr;
  QToolButton *m_workspaceButton = nullptr;
  QString m_widthKey;
  QStringList m_pendingSources;
  QScrollArea *m_scroll;
  QHBoxLayout *m_row;
  QLabel *m_count;
  QLabel *m_emptyHint = nullptr; // D-12：全部视图关闭后的空态引导
  QList<MappingReferencePanel *> m_views;
  paleo::workbench::MappingReferencePanelRegistry *m_registry = nullptr;
  QList<QWidget *> m_handles;                    // 与 m_views 一一对应的右缘拖动手柄
  QHash<MappingReferencePanel *, int> m_widths;  // 用户指定宽度；缺省走默认宽度
  QList<int> m_savedWidths;                      // QSettings 中按序号保存的宽度
  QVariantList m_sources;
  QString m_horizon;
  bool m_active = false;
};
