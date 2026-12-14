// 层：视图
#include "vdbwidgets.h"

#include "../paleotheme.h"

#include <QPushButton>
#include <QStackedWidget>

namespace paleo::vdb {

void vdbMarkPrimaryButton(QPushButton *button) {
  button->setDefault(true);
  button->setAutoDefault(true);
  PaleoTheme::applyThemedStyleSheet(button, [] {
    const auto &t = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QPushButton { background: %1; color: %2; border: 1px solid %1;"
               " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.md}px; font-weight: 600; }"
               "QPushButton:hover { background: %3; border-color: %3; }"
               "QPushButton:disabled { background: %4; color: %5; border-color: %4; }"))
        .arg(t.primary.name().toUpper(), t.onPrimary.name().toUpper(),
             t.primaryHover.name().toUpper(), t.surfaceAltRaised.name().toUpper(),
             t.textDisabled.name().toUpper()) + PaleoTheme::focusRingStyleSheet();
  });
}

int vdbAvailableWidth(const QWidget *page, const QWidget *scrollHost) {
  if (scrollHost) return scrollHost->width();
  if (const auto *frame = qobject_cast<const QStackedWidget *>(page->parentWidget()))
    return frame->contentsRect().width();
  return page->width();
}

} // namespace paleo::vdb
