// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include "workspacedashboardsnapshot.h"

#include <QColor>
#include <QFrame>
#include <QIcon>
#include <QPushButton>
#include <QString>
#include <QVector>
#include <QWidget>
#include <array>

namespace paleo::dashboard {

enum class DashboardIconKind {
  Workspace,
  Well,
  Survey,
  Assets,
  PaleoMap,
  Map,
  Refresh,
  Import,
  DataGraph,
  OpenProject,
  NewProject,
  ShieldOk,
  ShieldWarn,
  ShieldError,
  Checklist,
  History,
  Layout,
  Horizon,
  Document,
  Reset,
  ArrowRight,
};

// 生成 2x HiDPI 抗锯齿线性矢量 QIcon（零外部位图依赖）。
PALEO_DOMAIN_UI_WORKSPACE_EXPORT QIcon dashboardIcon(DashboardIconKind kind,
                                                     int logicalSize = 16,
                                                     const QColor &color = QColor());

// 彩色柔和圆角底块 + 居中矢量图标徽章。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardIconBadge : public QWidget {
  Q_OBJECT
public:
  explicit DashboardIconBadge(DashboardIconKind kind, const QColor &accent,
                              int boxSize = 36, int iconSize = 18,
                              QWidget *parent = nullptr);
  void setKindAndAccent(DashboardIconKind kind, const QColor &accent);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  DashboardIconKind m_kind;
  QColor m_accent;
  int m_boxSize;
  int m_iconSize;
};

// 4px 纤细现代圆角迷你进度条（用于 KPI 卡底部的占比直观可视化）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardMiniBar : public QWidget {
  Q_OBJECT
public:
  explicit DashboardMiniBar(const QColor &accent, QWidget *parent = nullptr);
  void setFraction(double ratio);
  void setAccent(const QColor &accent);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  QColor m_accent;
  double m_ratio = 0.0;
};

// 工区成果完备度环形仪表盘（Donut Ring + 中心百分比与已覆盖环节数）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardCompletionRingWidget : public QWidget {
  Q_OBJECT
public:
  explicit DashboardCompletionRingWidget(QWidget *parent = nullptr);
  void setProgress(int completedSlots, int totalSlots, int horizonCount);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  int m_completed = 0;
  int m_total = 0;
  int m_horizonCount = 0;
};

// 单个层位的 5 环节可视化状态点阵芯片（实心绿勾 = 已有，柔和虚线圆角框 = 待补齐）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardStageDotsWidget : public QWidget {
  Q_OBJECT
public:
  explicit DashboardStageDotsWidget(const std::array<bool, 5> &present,
                                    const QString &horizonLabel,
                                    QWidget *parent = nullptr);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  std::array<bool, 5> m_present{false, false, false, false, false};
};

// 层位矩阵顶部的 5 环节图例与色标说明条。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardMatrixLegendWidget : public QWidget {
  Q_OBJECT
public:
  explicit DashboardMatrixLegendWidget(QWidget *parent = nullptr);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;
};

// 工区资产构成水平柱状图（带分类圆点、彩色比例条、右对齐等宽数量与占比）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardAssetChartWidget : public QWidget {
  Q_OBJECT
public:
  explicit DashboardAssetChartWidget(QWidget *parent = nullptr);
  void setBreakdown(const QVector<WorkspaceDashboardAssetTypeStat> &items, int totalAssets);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  QVector<WorkspaceDashboardAssetTypeStat> m_items;
  int m_totalAssets = 0;
};

// 带 QPainter 线框布局缩略图的预设切换按钮（继承 QPushButton 保持测试与无障碍兼容）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardLayoutPresetButton : public QPushButton {
  Q_OBJECT
public:
  explicit DashboardLayoutPresetButton(const QString &presetId, const QString &label,
                                       QWidget *parent = nullptr);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  QString m_presetId;
  QString m_label;
};

// 居中空态的极简地质等值线 + 坐标网格 + 井位矢量插画。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT DashboardEmptyIllustrationWidget : public QWidget {
  Q_OBJECT
public:
  explicit DashboardEmptyIllustrationWidget(QWidget *parent = nullptr);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;
};

} // namespace paleo::dashboard
