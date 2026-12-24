// 层：视图
#include "mappingworkbenchpage.h"
#include "pageshared.h"
#include "../paleotheme.h"
#include "../../workflow/mappingworkbench.h"
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

// 与综合计算输入分开的参考入口：只发命令，面板选择不会改输入勾选。
void MappingWorkbenchPage::buildReferenceEntry(QWidget *body, QVBoxLayout *layout)
{
  auto *hint = new QLabel(tr("选择地震相、测井相、单因素图或参考相图与主图对照。可添加多个参考视图。"), body);
  hint->setWordWrap(true);
  hint->hide(); // 说明移入参考入口 tooltip，避免任务侧栏重复长文。
  for (const auto &entry : {qMakePair(QStringLiteral("referencePanel"), tr("打开参考证据")),
                            qMakePair(QStringLiteral("references"), tr("对照勾选的输入"))}) {
    if (m_mode == "compose" && entry.first == "references") continue;
    auto *button = new QPushButton(entry.second, body);
    button->setObjectName(QStringLiteral("workbench.") + entry.first);
    button->setAccessibleName(entry.second);
    button->setToolTip(entry.first == QLatin1String("referencePanel")
        ? hint->text() : entry.second);
    layout->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, name = entry.first] { issue(name); });
  }
  if (m_mode != QLatin1String("compose") || !m_workbench) return;
  auto *chip = new QPushButton(body);
  chip->setObjectName(QStringLiteral("workbench.overlaySourceSinkRef"));
  chip->setToolTip(tr("将当前层段/单元的源汇系统以只读参考图层叠加到 06_Reference/SourceSink，不打断相面编辑"));
  PaleoTheme::applyThemedStyleSheet(chip, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: %4px; padding: %5px %6px; text-align: left; }"
        "QPushButton:hover { border-color: %2; }")
        .arg(t.surfaceAlt.name(), t.primaryText.name(), t.border.name())
        .arg(t.radiusMd).arg(t.spacingXs).arg(t.spacingSm);
  });
  chip->hide();
  layout->addWidget(chip);
  const auto refreshChip = [this, chip] {
    if (!m_workbench) { chip->hide(); return; }
    const auto cands = m_workbench->sourceSinkCandidatesForCurrentScope(m_horizon);
    if (cands.isEmpty()) {
      chip->setProperty("sourceSinkLayerId", QString());
      chip->hide();
      return;
    }
    const auto row = cands.first().toMap();
    const QString unitPath = row.value(QStringLiteral("unit_path")).toString();
    const QString label = unitPath.isEmpty() ? row.value(QStringLiteral("name")).toString() : unitPath;
    const bool overlaid = row.value(QStringLiteral("already_overlaid")).toBool();
    chip->setProperty("sourceSinkLayerId", row.value(QStringLiteral("id")).toString());
    chip->setText(overlaid ? tr("已叠加源汇参考 · %1").arg(label)
                           : tr("叠加源汇参考 · %1").arg(label));
    chip->setAccessibleName(chip->text());
    chip->show();
  };
  connect(chip, &QPushButton::clicked, this, [this, chip] {
    const QString layerId = chip->property("sourceSinkLayerId").toString();
    if (!layerId.isEmpty())
      emit commandRequested(QStringLiteral("overlaySourceSinkRef"),
                            QVariantMap{{QStringLiteral("horizon"), m_horizon},
                                        {QStringLiteral("layer"), layerId}});
  });
  connect(this, &MappingWorkbenchPage::horizonChanged, chip, refreshChip);
  connect(m_workbench, &MappingWorkbench::changed, chip, refreshChip);
  refreshChip();
}
