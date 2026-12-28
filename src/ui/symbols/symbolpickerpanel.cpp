// 层：视图
#include "../paleotheme_tokens.h"
#include "symbolpickerpanel.h"
#include "../paleotheme_tokens.h"

#include "../../qgis/geopatterns.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QVariant>
#include <QVBoxLayout>

// ui/symbols/symbolpickerpanel.cpp — 三族浏览网格（IconMode 缩略 + 词面），
// 过滤框实时收窄；选中即发 patternPicked（不直接改图层——分层契约）。

namespace
{
  QIcon swatchIconFor(const QString &id, SymbolPickerPanel::Family family)
  {
    const auto previewFamily =
        family == SymbolPickerPanel::Family::Lithology
            ? GeoPatterns::PreviewFamily::Lithology
            : family == SymbolPickerPanel::Family::Facies
                  ? GeoPatterns::PreviewFamily::Facies
                  : GeoPatterns::PreviewFamily::LineStyle;
    return QIcon(QPixmap::fromImage(GeoPatterns::previewImage(previewFamily, id)));
  }

  QVariantList definitionsFor(SymbolPickerPanel::Family family)
  {
    switch (family)
    {
      case SymbolPickerPanel::Family::Lithology:
        return GeoPatterns::lithologyDefinitions();
      case SymbolPickerPanel::Family::Facies:
        return GeoPatterns::faciesDefinitions();
      case SymbolPickerPanel::Family::LineStyle:
        return GeoPatterns::lineStyleDefinitions();
    }
    return {};
  }
} // namespace

SymbolPickerPanel::SymbolPickerPanel(Family family, QWidget *parent)
  : QWidget(parent), m_family(family)
{
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm);
  layout->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *filterRow = new QHBoxLayout();
  auto *filterLabel = new QLabel(tr("过滤："), this);
  m_filter = new QLineEdit(this);
  m_filter->setPlaceholderText(tr("词面或语义代码"));
  m_filter->setClearButtonEnabled(true);
  filterRow->addWidget(filterLabel);
  filterRow->addWidget(m_filter, 1);
  layout->addLayout(filterRow);

  m_grid = new QListWidget(this);
  m_grid->setObjectName(QStringLiteral("symbolGrid"));
  m_grid->setViewMode(QListWidget::IconMode);
  m_grid->setIconSize(QSize(44, 44));
  m_grid->setResizeMode(QListWidget::Adjust);
  m_grid->setMovement(QListWidget::Static);
  m_grid->setWordWrap(true);
  layout->addWidget(m_grid, 1);

  connect(m_filter, &QLineEdit::textChanged, this, &SymbolPickerPanel::rebuild);
  connect(m_grid, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
    const QString id = item ? item->data(Qt::UserRole).toString() : QString();
    if (!id.isEmpty())
      emit patternPicked(id);
  });
  connect(m_grid, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
    const QString id = item ? item->data(Qt::UserRole).toString() : QString();
    if (!id.isEmpty())
      emit patternPicked(id);
  });

  rebuild();
}

void SymbolPickerPanel::setFilter(const QString &text)
{
  m_filter->setText(text);
}

QString SymbolPickerPanel::filter() const
{
  return m_filter->text();
}

QString SymbolPickerPanel::selectedPatternId() const
{
  QListWidgetItem *current = m_grid->currentItem();
  return current ? current->data(Qt::UserRole).toString() : QString();
}

void SymbolPickerPanel::rebuild()
{
  const QString needle = m_filter->text().trimmed();
  m_grid->clear();
  int shown = 0;
  for (const QVariant &v : definitionsFor(m_family))
  {
    const QVariantMap def = v.toMap();
    const QString id = def.value(QStringLiteral("id")).toString();
    const QString title = def.value(QStringLiteral("title")).toString();
    if (!needle.isEmpty() && !title.contains(needle, Qt::CaseInsensitive) &&
        !id.contains(needle, Qt::CaseInsensitive))
      continue;
    auto *item = new QListWidgetItem(swatchIconFor(id, m_family), title, m_grid);
    item->setData(Qt::UserRole, id);
    item->setToolTip(title);
    ++shown;
  }
  if (shown > 0)
    return;
  const QString text = needle.isEmpty() ? tr("这一族没有符号")
                                        : tr("无匹配 — 换个关键词试试");
  auto *empty = new QListWidgetItem(text, m_grid);
  empty->setFlags(Qt::NoItemFlags);
  empty->setToolTip(text);
}
