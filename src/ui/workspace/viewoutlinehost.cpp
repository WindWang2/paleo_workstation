// 层：视图
#include "ui/workspace/viewoutlinehost.h"

#include "services/workspace/viewdescriptor.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QLabel>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace ViewTypeIds = paleo::workspace::ViewTypeIds;

ViewOutlineHost::ViewOutlineHost(QWidget *layerTreeWidget, QWidget *parent)
    : QWidget(parent), m_layerTreeWidget(layerTreeWidget) {
  setObjectName(QStringLiteral("viewOutlineHost"));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  m_scopeHeader = new QLabel(tr("内容 · 二维地图"), this);
  m_scopeHeader->setObjectName(QStringLiteral("outlineScopeHeader"));
  m_scopeHeader->setMinimumHeight(m_scopeHeader->fontMetrics().height() +
                                  PaleoTheme::tokens().spacingSm);
  PaleoTheme::applyThemedStyleSheet(m_scopeHeader, [] {
    return PaleoTheme::mutedCaptionStyleSheet() +
           PaleoTheme::metricStyleSheet(QStringLiteral(
               " QLabel { padding: {spacing.xs}px {spacing.sm}px; }"));
  });
  layout->addWidget(m_scopeHeader);

  m_stack = new QStackedWidget(this);
  m_stack->setObjectName(QStringLiteral("viewOutlineStack"));

  if (m_layerTreeWidget) {
    m_layerTreeWidget->setParent(m_stack);
    m_stack->addWidget(m_layerTreeWidget); // index 0
  } else {
    auto *fallback = new QLabel(tr("未打开工程"), m_stack);
    fallback->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    const int pad = PaleoTheme::tokens().spacingSm;
    fallback->setContentsMargins(pad, pad, pad, pad);
    m_stack->addWidget(fallback); // index 0
  }

  m_outlineTree = new QTreeWidget(m_stack);
  m_outlineTree->setObjectName(QStringLiteral("viewOutlineTree"));
  m_outlineTree->setAccessibleName(tr("视图内容大纲"));
  m_outlineTree->setHeaderHidden(true);
  m_outlineTree->setIndentation(PaleoTheme::tokens().spacingMd - 2);
  m_outlineTree->setIconSize(PaleoIcons::toolbarSize());
  m_stack->addWidget(m_outlineTree); // index 1

  connect(m_outlineTree, &QTreeWidget::itemChanged, this,
          [this](QTreeWidgetItem *item, int column) {
            if (!item || column != 0) return;
            const QString key = item->data(0, Qt::UserRole + 1).toString();
            if (!key.isEmpty()) {
              emit outlineItemCheckedChanged(m_activeViewTypeId, key,
                                             item->checkState(0) == Qt::Checked);
            }
          });
  connect(m_outlineTree, &QTreeWidget::itemClicked, this,
          [this](QTreeWidgetItem *item, int column) {
            if (!item || column != 0) return;
            const QString key = item->data(0, Qt::UserRole + 1).toString();
            if (!key.isEmpty()) emit outlineItemClicked(m_activeViewTypeId, key);
          });
  connect(m_outlineTree, &QTreeWidget::itemDoubleClicked, this,
          [this](QTreeWidgetItem *item, int column) {
            if (!item || column != 0) return;
            const QString key = item->data(0, Qt::UserRole + 1).toString();
            if (!key.isEmpty()) emit outlineItemDoubleClicked(m_activeViewTypeId, key);
          });

  layout->addWidget(m_stack, 1);

  m_activeViewTypeId = QString::fromLatin1(ViewTypeIds::kMap2D);
  m_stack->setCurrentIndex(0);
}

QString ViewOutlineHost::scopeHeaderText() const {
  return m_scopeHeader ? m_scopeHeader->text() : QString();
}

void ViewOutlineHost::setCustomOutlineWidget(QWidget *widget) {
  if (m_customWidget) {
    m_stack->removeWidget(m_customWidget);
    m_customWidget->deleteLater();
    m_customWidget = nullptr;
  }
  if (!widget) {
    if (m_stack->currentIndex() >= 2) {
      m_stack->setCurrentIndex(0);
    }
    return;
  }
  m_customWidget = widget;
  m_customWidget->setParent(m_stack);
  const int idx = m_stack->addWidget(m_customWidget);
  m_stack->setCurrentIndex(idx);
}

void ViewOutlineHost::registerLiveOutline(const QString &viewTypeId,
                                          LiveOutlinePopulator populator) {
  const QString key = viewTypeId.trimmed();
  if (key.isEmpty()) return;
  if (populator) {
    m_liveOutlines.insert(key, std::move(populator));
  } else {
    m_liveOutlines.remove(key);
  }
  if (m_activeViewTypeId == key && key != QLatin1String(ViewTypeIds::kMap2D)) {
    rebuildOutline(key);
  }
}

void ViewOutlineHost::refreshActiveOutline() {
  if (m_activeViewTypeId.isEmpty() || m_activeViewTypeId == QLatin1String(ViewTypeIds::kMap2D)) {
    return;
  }
  rebuildOutline(m_activeViewTypeId);
}

void ViewOutlineHost::setActiveView(const QString &viewTypeId, const QString &viewTitle,
                                    bool isCompositePane) {
  const QString effectiveType = viewTypeId.trimmed().isEmpty()
                                    ? QString::fromLatin1(ViewTypeIds::kMap2D)
                                    : viewTypeId.trimmed();
  const QString display = viewTitle.trimmed().isEmpty() ? tr("二维地图") : viewTitle.trimmed();

  m_activeViewTypeId = effectiveType;
  m_isCompositePane = isCompositePane;

  if (m_scopeHeader) {
    m_scopeHeader->setText(isCompositePane ? tr("内容 · 组合 / %1").arg(display)
                                           : tr("内容 · %1").arg(display));
  }

  if (effectiveType == QLatin1String(ViewTypeIds::kMap2D)) {
    m_stack->setCurrentIndex(0);
    emit activeViewChanged(effectiveType, display, isCompositePane);
    return;
  }

  rebuildOutline(effectiveType);
  m_stack->setCurrentIndex(1);
  emit activeViewChanged(effectiveType, display, isCompositePane);
}

void ViewOutlineHost::rebuildOutline(const QString &viewTypeId) {
  if (!m_outlineTree) {
    return;
  }
  const QSignalBlocker block(m_outlineTree);
  m_outlineTree->clear();

  if (auto it = m_liveOutlines.constFind(viewTypeId); it != m_liveOutlines.constEnd() && it.value()) {
    it.value()(m_outlineTree);
    m_outlineTree->expandAll();
    return;
  }

  // 未注册实时大纲时不填假井/表分组：那些条目没有键，点击会被丢掉。
  const QString emptyText = tr("此视图没有实时大纲");
  auto *empty = new QTreeWidgetItem(m_outlineTree, QStringList{emptyText});
  empty->setFlags(Qt::NoItemFlags);
  empty->setToolTip(0, emptyText);
  PaleoTheme::setItemTextColor(empty, 0, PaleoTheme::ItemTextColor::Muted);
}
