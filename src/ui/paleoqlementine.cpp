// 层：视图
#include "paleoqlementine.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QListView>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionSpinBox>
#include <QStyleOptionViewItem>
#include <QToolButton>
#include <QWidget>

#include <oclero/qlementine/resources/ResourceInitialization.hpp>
#include <oclero/qlementine/style/QlementineStyle.hpp>
#include <oclero/qlementine/style/Theme.hpp>

namespace
{
  // Qt >= 6.9（本机 6.11.3）中 QComboBox::view() 惰性创建弹出容器：容器构造期间
  // updateStyleSettings -> ensurePolished 会把 itemView 的 Polish 送进
  // QlementineStyle::polish -> polishComboBoxPopup，新建的 ComboboxItemViewFilter
  // 在构造函数里调 fixViewGeometry -> view()，此时 d->container 尚未赋值导致无限递归栈溢出。
  class ComboBoxPopupPolishDeferFilter final : public QObject
  {
  public:
    explicit ComboBoxPopupPolishDeferFilter(QObject *parent) : QObject(parent) {}

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
      if (event->type() != QEvent::Polish)
        return QObject::eventFilter(watched, event);
      auto *view = qobject_cast<QAbstractItemView *>(watched);
      auto *popup = view ? view->parentWidget() : nullptr;
      if (!popup || !popup->inherits("QComboBoxPrivateContainer"))
        return QObject::eventFilter(watched, event);
      QMetaObject::invokeMethod(view, [view] {
        if (auto *style = view->style())
          style->polish(view);
      }, Qt::QueuedConnection);
      return true;
    }
  };

  void disableQtUiAnimations()
  {
    // DESIGN.md Motion: minimal-functional（Qlementine polish(QApplication*) 会开启这 5 项）。
    QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
    QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
    QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);
  }

  constexpr int kSpinStepperWidth = 20;
  constexpr int kComboArrowZoneWidth = 24;
  constexpr qreal kChevronHalfWidth = 4.0;
  constexpr qreal kChevronHalfHeight = 2.25;
  constexpr qreal kSpinChevronHalfWidth = 3.0;
  constexpr qreal kSpinChevronHalfHeight = 1.75;
  constexpr qreal kStrokeHairline = 1.0;
  constexpr qreal kChevronPenWidth = 1.5;

  bool isInItemViewViewport(const QWidget *w)
  {
    const QWidget *parent = w ? w->parentWidget() : nullptr;
    const QWidget *grandParent = parent ? parent->parentWidget() : nullptr;
    return grandParent && qobject_cast<const QAbstractItemView *>(grandParent) != nullptr;
  }

  void drawChevronIndicator(QPainter *p, const QRect &rect, const QColor &color,
                            bool pointUp, qreal halfW = kChevronHalfWidth,
                            qreal halfH = kChevronHalfHeight)
  {
    const QPointF c = QRectF(rect).center();
    const qreal dir = pointUp ? -1.0 : 1.0;
    QPainterPath path;
    path.moveTo(c.x() - halfW, c.y() - dir * halfH);
    path.lineTo(c.x(), c.y() + dir * halfH);
    path.lineTo(c.x() + halfW, c.y() - dir * halfH);
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(color, kChevronPenWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->drawPath(path);
    p->restore();
  }

  QColor alphaColor(QColor c, int alpha) { c.setAlpha(alpha); return c; }
  bool isMultiLineItemText(const QString &text) { return text.contains(QLatin1Char('\n')) || text.contains(QChar::LineSeparator); }
  QStringList splitItemLines(QString text) { text.replace(QChar::LineSeparator, QLatin1Char('\n')); return text.split(QLatin1Char('\n')); }

  QColor inputBorderColor(const PaleoTheme::ThemeTokens &k, bool dark,
                          bool enabled, bool focused, bool hovered)
  {
    if (!enabled)
      return alphaColor(k.border, 140);
    if (focused)
      return k.primary;
    if (hovered)
      return dark ? k.border.lighter(130) : k.border.darker(118);
    return k.border;
  }

  void drawModernBox(QPainter *p, const QRect &rect, const QColor &bg,
                     const QColor &border, qreal radius)
  {
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    const QRectF rf = QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5);
    p->setBrush(bg);
    p->setPen(border.isValid() && border.alpha() > 0
                  ? QPen(border, kStrokeHairline)
                  : Qt::NoPen);
    p->drawRoundedRect(rf, radius, radius);
    p->restore();
  }

  // Qlementine v1.6.0 + Qt 6.11 下 ADS/widget repolish 触发 unpolish 会踩到失效的
  // eventFilter 指针；polish 本身幂等，因此 unpolish 退回 QCommonStyle 实现。
  class SafeQlementineStyle final : public oclero::qlementine::QlementineStyle
  {
  public:
    using QlementineStyle::QlementineStyle;

    void polish(QApplication *app) override
    {
      QlementineStyle::polish(app);
      disableQtUiAnimations();
      if (app)
        app->setFont(PaleoTheme::bodyFont());
    }

    void unpolish(QWidget *w) override { QCommonStyle::unpolish(w); }
    void unpolish(QApplication *app) override { QCommonStyle::unpolish(app); }

    void drawPrimitive(PrimitiveElement pe, const QStyleOption *opt,
                       QPainter *p, const QWidget *w) const override
    {
      if (pe == PE_IndicatorTabTearRight || pe == PE_IndicatorTabTearLeft)
        return;

      if (pe == PE_PanelLineEdit && w)
      {
        const QWidget *parent = w->parentWidget();
        if (qobject_cast<const QComboBox *>(parent) ||
            qobject_cast<const QAbstractSpinBox *>(parent))
          return;
      }

      if (pe == PE_FrameButtonBevel)
      {
        if (const auto *optBtn = qstyleoption_cast<const QStyleOptionButton *>(opt))
        {
          if (!optBtn->features.testFlag(QStyleOptionButton::Flat))
          {
            const auto &k = PaleoTheme::tokens();
            const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;
            const bool enabled = optBtn->state.testFlag(State_Enabled);
            const bool hovered = enabled && optBtn->state.testFlag(State_MouseOver);
            const bool pressed = enabled && optBtn->state.testFlag(State_Sunken);
            const bool checked = optBtn->state.testFlag(State_On);
            const bool isDefault = optBtn->features.testFlag(QStyleOptionButton::DefaultButton);
            const qreal radius = k.radiusSm;

            QColor bg = k.surfaceAlt;
            QColor border = k.border;
            if (!enabled) { bg = k.surfaceAlt; border = alphaColor(k.border, 145); }
            else if (isDefault) {
              bg = pressed ? k.primary.darker(112) : (hovered ? k.primaryHover : k.primary);
              border = pressed ? k.primary.darker(120) : (hovered ? k.primaryHover : k.primary.darker(110));
            } else if (checked) { bg = alphaColor(k.primary, dark ? 56 : 28); border = k.primary; }
            else if (pressed) { bg = dark ? k.surfaceAlt.darker(115) : k.border; border = k.primary; }
            else if (hovered) { bg = k.surfaceAltRaised; border = dark ? k.border.lighter(130) : k.border.darker(118); }
            drawModernBox(p, optBtn->rect, bg, border, radius);
            return;
          }
        }
      }

      QlementineStyle::drawPrimitive(pe, opt, p, w);
    }

    void drawControl(ControlElement ce, const QStyleOption *opt,
                     QPainter *p, const QWidget *w) const override
    {
      if (ce == CE_PushButtonLabel)
      {
        if (const auto *optBtn = qstyleoption_cast<const QStyleOptionButton *>(opt))
        {
          if (!optBtn->state.testFlag(State_Enabled) &&
              optBtn->features.testFlag(QStyleOptionButton::DefaultButton))
          {
            QStyleOptionButton adjusted(*optBtn);
            adjusted.features.setFlag(QStyleOptionButton::DefaultButton, false);
            QlementineStyle::drawControl(ce, &adjusted, p, w);
            return;
          }
        }
      }

      if (ce == CE_ComboBoxLabel)
      {
        if (const auto *optCb = qstyleoption_cast<const QStyleOptionComboBox *>(opt))
        {
          if (optCb->editable)
            return;
          drawComboBoxContent(optCb, p, w);
          return;
        }
      }

      if (ce == CE_ItemViewItem)
      {
        if (const auto *optItem = qstyleoption_cast<const QStyleOptionViewItem *>(opt))
        {
          if (isMultiLineItemText(optItem->text))
          {
            drawMultiLineItemViewItem(optItem, p, w);
            return;
          }
        }
      }

      QlementineStyle::drawControl(ce, opt, p, w);
    }

    void drawComplexControl(ComplexControl cc, const QStyleOptionComplex *opt,
                            QPainter *p, const QWidget *w) const override
    {
      if (cc == CC_ComboBox)
      {
        if (const auto *optCb = qstyleoption_cast<const QStyleOptionComboBox *>(opt))
        {
          drawModernComboBox(optCb, p, w);
          return;
        }
      }

      if (cc == CC_SpinBox)
      {
        if (const auto *optSb = qstyleoption_cast<const QStyleOptionSpinBox *>(opt))
        {
          drawModernSpinBox(optSb, p, w);
          return;
        }
      }

      QlementineStyle::drawComplexControl(cc, opt, p, w);
    }

    QRect subControlRect(ComplexControl cc, const QStyleOptionComplex *opt,
                         SubControl sc, const QWidget *w) const override
    {
      if (cc == CC_ComboBox)
      {
        if (const auto *optCb = qstyleoption_cast<const QStyleOptionComboBox *>(opt))
        {
          if (sc == SC_ComboBoxArrow)
          {
            const QRect &r = optCb->rect;
            return QRect(r.x() + r.width() - kComboArrowZoneWidth, r.y(),
                         kComboArrowZoneWidth, r.height());
          }
          if (sc == SC_ComboBoxEditField && optCb->editable)
          {
            const QRect &r = optCb->rect;
            const int rightPad = kComboArrowZoneWidth + 2;
            const int wField = qMax(0, r.width() - rightPad - 2);
            return QRect(r.x() + 2, r.y() + 2, wField, qMax(0, r.height() - 4));
          }
        }
      }

      if (cc == CC_SpinBox)
      {
        if (const auto *optSb = qstyleoption_cast<const QStyleOptionSpinBox *>(opt))
        {
          const bool hasButtons = optSb->buttonSymbols != QAbstractSpinBox::NoButtons;
          const QRect &r = optSb->rect;
          if (sc == SC_SpinBoxUp)
          {
            if (!hasButtons)
              return QRect();
            const int halfH = r.height() / 2;
            return QRect(r.x() + r.width() - kSpinStepperWidth, r.y() + 1,
                         kSpinStepperWidth - 1, qMax(0, halfH - 1));
          }
          if (sc == SC_SpinBoxDown)
          {
            if (!hasButtons)
              return QRect();
            const int halfH = r.height() / 2;
            return QRect(r.x() + r.width() - kSpinStepperWidth, r.y() + halfH,
                         kSpinStepperWidth - 1, qMax(0, r.height() - halfH - 1));
          }
          if (sc == SC_SpinBoxEditField)
          {
            const int rightPad = hasButtons ? kSpinStepperWidth + 2 : 2;
            return QRect(r.x() + 2, r.y() + 2,
                         qMax(0, r.width() - rightPad - 2), qMax(0, r.height() - 4));
          }
        }
      }

      return QlementineStyle::subControlRect(cc, opt, sc, w);
    }

    QSize sizeFromContents(ContentsType ct, const QStyleOption *opt,
                           const QSize &contentSize, const QWidget *widget) const override
    {
      // QlementineStyle v1.6.0 在 CT_ItemViewItem / CT_PushButton 等分支未判空 widget
      //（QgsLocatorResultsView::recalculateSize 会传 nullptr 触发崩溃）。
      if (!widget)
        return QCommonStyle::sizeFromContents(ct, opt, contentSize, widget);

      if (ct == CT_SpinBox)
      {
        if (const auto *optSb = qstyleoption_cast<const QStyleOptionSpinBox *>(opt))
        {
          const bool isDateTimeEdit = qobject_cast<const QDateTimeEdit *>(widget) != nullptr;
          if (!isDateTimeEdit)
          {
            const auto &k = PaleoTheme::tokens();
            const bool hasButtons = optSb->buttonSymbols != QAbstractSpinBox::NoButtons;
            const int buttonW = hasButtons ? kSpinStepperWidth : 0;
            const int borderW = optSb->frame ? pixelMetric(PM_SpinBoxFrameWidth, opt, widget) : 0;
            const int h = (PaleoTheme::currentDensity() == PaleoTheme::Density::Compact) ? 24 : 28;
            return QSize(contentSize.width() + buttonW + 2 * borderW + k.spacingXs, h);
          }
        }
      }

      if (ct == CT_ItemViewItem)
      {
        if (const auto *optItem = qstyleoption_cast<const QStyleOptionViewItem *>(opt))
        {
          if (isMultiLineItemText(optItem->text))
          {
            const auto &k = PaleoTheme::tokens();
            const QSize base = QlementineStyle::sizeFromContents(ct, opt, contentSize, widget);
            const QStringList lines = splitItemLines(optItem->text);
            const QFontMetrics fm(optItem->font);
            const QFontMetrics subFm(PaleoTheme::bodyFont(k.labelPt));
            int maxLineW = 0;
            for (int i = 0; i < lines.size(); ++i)
            {
              const int lw = (i == 0 ? fm : subFm).horizontalAdvance(lines.at(i));
              if (lw > maxLineW)
                maxLineW = lw;
            }
            const bool hasIcon = optItem->features.testFlag(QStyleOptionViewItem::HasDecoration) &&
                                 !optItem->icon.isNull();
            const bool hasCheck = optItem->features.testFlag(QStyleOptionViewItem::HasCheckIndicator);
            const int iconW = hasIcon ? optItem->decorationSize.width() + k.spacingSm : 0;
            const int checkW = hasCheck ? 16 + k.spacingSm : 0;
            const int hPad = k.spacingSm * 2;
            const int lineH = fm.height() + qMax(0, lines.size() - 1) * (subFm.height() + 2);
            const int neededH = qMax(base.height(), lineH + k.spacingSm * 2);
            const int neededW = maxLineW + hPad + iconW + checkW;
            return QSize(neededW, neededH);
          }
        }
      }

      return QlementineStyle::sizeFromContents(ct, opt, contentSize, widget);
    }

    QRect subElementRect(SubElement se, const QStyleOption *opt,
                         const QWidget *widget) const override
    {
      // QlementineStyle v1.6.0 在 SE_ItemViewItemText 遇到空文本单元格返回 QRect{}，
      // 会导致 QStyledItemDelegate::updateEditorGeometry 把 QTableWidget::setCellWidget
      // 的几何压成 0×0。
      const QRect r = QlementineStyle::subElementRect(se, opt, widget);
      if (se == SE_ItemViewItemDecoration && !r.isEmpty())
      {
        const auto *optItem = qstyleoption_cast<const QStyleOptionViewItem *>(opt);
        if (optItem && !optItem->rect.isEmpty() && (r.top() < optItem->rect.top() || r.bottom() > optItem->rect.bottom()))
        {
          const int maxH = optItem->rect.height(), h = qMin(r.height(), maxH);
          const int w = r.height() > maxH ? qMax(1, qRound(r.width() * qreal(maxH) / r.height())) : r.width();
          return QRect(r.x(), optItem->rect.y() + (maxH - h) / 2, w, h);
        }
      }
      if (se == SE_ItemViewItemText && r.isEmpty())
      {
        if (const auto *optItem = qstyleoption_cast<const QStyleOptionViewItem *>(opt))
        {
          if (!optItem->rect.isEmpty() && optItem->text.isEmpty())
            return QCommonStyle::subElementRect(se, opt, widget);
        }
      }
      return r;
    }

  private:
    void drawModernComboBox(const QStyleOptionComboBox *optCb,
                            QPainter *p, const QWidget *w) const
    {
      const auto &k = PaleoTheme::tokens();
      const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;
      const bool cellEditor = isInItemViewViewport(w);
      const bool enabled = optCb->state.testFlag(State_Enabled);
      const bool popupOpen = optCb->state.testFlag(State_On);
      const auto *cb = qobject_cast<const QComboBox *>(w);
      const bool childHasFocus = cb && cb->isEditable() && cb->lineEdit() && cb->lineEdit()->hasFocus();
      const bool focused = enabled && (popupOpen || optCb->state.testFlag(State_HasFocus) || childHasFocus);
      const bool hovered = enabled && optCb->state.testFlag(State_MouseOver);
      const qreal radius = cellEditor ? 0.0 : qreal(k.radiusSm);

      const QColor bg = enabled ? k.surface : k.surfaceAlt;
      const QColor border = optCb->frame
                                ? inputBorderColor(k, dark, enabled, focused, hovered)
                                : QColor();
      drawModernBox(p, optCb->rect, bg, border, radius);

      if (optCb->editable)
      {
        const QRect arrowRect = subControlRect(CC_ComboBox, optCb, SC_ComboBoxArrow, w);
        if (qobject_cast<const QDateTimeEdit *>(w))
        {
          QStyleOptionComboBox calendarOpt(*optCb);
          QlementineStyle::drawComplexControl(CC_ComboBox, &calendarOpt, p, w);
          return;
        }
        const QColor fg = enabled ? (hovered || focused ? k.text : k.textMuted) : k.textDisabled;
        drawChevronIndicator(p, arrowRect, fg, popupOpen);
      }
    }

    void drawComboBoxContent(const QStyleOptionComboBox *optCb,
                             QPainter *p, const QWidget *w) const
    {
      const auto &k = PaleoTheme::tokens();
      const bool enabled = optCb->state.testFlag(State_Enabled);
      const bool popupOpen = optCb->state.testFlag(State_On);
      const bool hovered = enabled && optCb->state.testFlag(State_MouseOver);
      const int leftPad = k.spacingSm;
      const QRect arrowRect = subControlRect(CC_ComboBox, optCb, SC_ComboBoxArrow, w);
      const QRect contentRect = optCb->rect.adjusted(leftPad, 0, -kComboArrowZoneWidth, 0);

      int availX = contentRect.x();
      int availW = contentRect.width();
      if (!optCb->currentIcon.isNull() && availW > 0)
      {
        const QSize sz = optCb->iconSize.isValid() ? optCb->iconSize : QSize(16, 16);
        const QPixmap pm = optCb->currentIcon.pixmap(sz, enabled ? QIcon::Normal : QIcon::Disabled);
        if (!pm.isNull())
        {
          const qreal dpr = pm.devicePixelRatio() > 0 ? pm.devicePixelRatio() : 1.0;
          const int pw = qRound(pm.width() / dpr);
          const int ph = qRound(pm.height() / dpr);
          const int py = contentRect.y() + (contentRect.height() - ph) / 2;
          p->drawPixmap(QRect(availX, py, pw, ph), pm);
          availX += pw + k.spacingXs;
          availW -= pw + k.spacingXs;
        }
      }

      if (availW > 0 && !optCb->currentText.isEmpty())
      {
        const QString elided = optCb->fontMetrics.elidedText(
            optCb->currentText, Qt::ElideRight, availW, Qt::TextSingleLine);
        p->save();
        p->setFont(w ? w->font() : PaleoTheme::bodyFont(k.bodyPt));
        p->setPen(enabled ? k.text : k.textDisabled);
        p->drawText(QRect(availX, contentRect.y(), availW, contentRect.height()),
                    Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine | Qt::TextHideMnemonic,
                    elided);
        p->restore();
      }

      const QColor fg = enabled ? (hovered || popupOpen ? k.text : k.textMuted) : k.textDisabled;
      drawChevronIndicator(p, arrowRect, fg, popupOpen);
    }

    void drawModernSpinBox(const QStyleOptionSpinBox *optSb,
                           QPainter *p, const QWidget *w) const
    {
      const auto &k = PaleoTheme::tokens();
      const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;
      const bool cellEditor = isInItemViewViewport(w);
      const bool enabled = optSb->state.testFlag(State_Enabled);
      const bool proxyFocus = w && w->focusProxy() && w->focusProxy()->hasFocus();
      const bool focused = enabled && (optSb->state.testFlag(State_HasFocus) || proxyFocus);
      const bool hovered = enabled && optSb->state.testFlag(State_MouseOver);
      const qreal radius = cellEditor ? 0.0 : qreal(k.radiusSm);

      const QColor bg = enabled ? k.surface : k.surfaceAlt;
      const QColor border = optSb->frame
                                ? inputBorderColor(k, dark, enabled, focused, hovered)
                                : QColor();
      drawModernBox(p, optSb->rect, bg, border, radius);

      if (optSb->buttonSymbols == QAbstractSpinBox::NoButtons)
        return;

      const QRect upRect = subControlRect(CC_SpinBox, optSb, SC_SpinBoxUp, w);
      const QRect downRect = subControlRect(CC_SpinBox, optSb, SC_SpinBoxDown, w);
      const bool upEn = enabled && optSb->stepEnabled.testFlag(QAbstractSpinBox::StepUpEnabled);
      const bool dnEn = enabled && optSb->stepEnabled.testFlag(QAbstractSpinBox::StepDownEnabled);
      const bool upHov = upEn && optSb->activeSubControls.testFlag(SC_SpinBoxUp);
      const bool dnHov = dnEn && optSb->activeSubControls.testFlag(SC_SpinBoxDown);
      const bool sunken = optSb->state.testFlag(State_Sunken);

      p->save();
      p->setRenderHint(QPainter::Antialiasing, true);
      if (upRect.isValid() && upHov)
      {
        p->fillRect(upRect, sunken ? k.border : k.surfaceAlt);
      }
      if (downRect.isValid() && dnHov)
      {
        p->fillRect(downRect, sunken ? k.border : k.surfaceAlt);
      }
      if (upRect.isValid() && downRect.isValid())
      {
        const qreal divX = optSb->rect.x() + optSb->rect.width() - kSpinStepperWidth + 0.5;
        p->setPen(QPen(alphaColor(k.border, enabled ? 200 : 120), kStrokeHairline));
        p->drawLine(QPointF(divX, optSb->rect.y() + 1.0),
                    QPointF(divX, optSb->rect.y() + optSb->rect.height() - 1.0));
        const qreal midY = optSb->rect.y() + optSb->rect.height() / 2.0;
        p->drawLine(QPointF(divX, midY),
                    QPointF(optSb->rect.x() + optSb->rect.width() - 1.0, midY));
      }
      p->restore();

      if (upRect.isValid())
        drawChevronIndicator(p, upRect, upEn ? (upHov ? k.text : k.textMuted) : k.textDisabled,
                             true, kSpinChevronHalfWidth, kSpinChevronHalfHeight);
      if (downRect.isValid())
        drawChevronIndicator(p, downRect, dnEn ? (dnHov ? k.text : k.textMuted) : k.textDisabled,
                             false, kSpinChevronHalfWidth, kSpinChevronHalfHeight);
    }

    void drawMultiLineItemViewItem(const QStyleOptionViewItem *optItem,
                                   QPainter *p, const QWidget *w) const
    {
      drawPrimitive(PE_PanelItemViewItem, optItem, p, w);
      const auto &k = PaleoTheme::tokens();
      const bool selected = optItem->state.testFlag(State_Selected);
      const bool focused = selected && w && w->hasFocus();
      const bool enabled = optItem->state.testFlag(State_Enabled);

      const QRect checkRect = subElementRect(SE_ItemViewItemCheckIndicator, optItem, w);
      if (optItem->features.testFlag(QStyleOptionViewItem::HasCheckIndicator) && checkRect.isValid())
      {
        QStyleOptionViewItem checkOpt(*optItem);
        checkOpt.rect = checkRect;
        checkOpt.state.setFlag(State_MouseOver, false);
        checkOpt.state.setFlag(State_Sunken, false);
        drawPrimitive(PE_IndicatorItemViewItemCheck, &checkOpt, p, w);
      }

      const QRect iconRect = subElementRect(SE_ItemViewItemDecoration, optItem, w);
      if (optItem->features.testFlag(QStyleOptionViewItem::HasDecoration) &&
          !optItem->icon.isNull() && iconRect.isValid())
      {
        optItem->icon.paint(p, iconRect, Qt::AlignCenter,
                            enabled ? (selected ? QIcon::Selected : QIcon::Normal) : QIcon::Disabled);
      }

      const QRect textRect = subElementRect(SE_ItemViewItemText, optItem, w);
      if (!textRect.isValid() || textRect.width() <= 0)
        return;

      const QStringList lines = splitItemLines(optItem->text);
      QFont primaryFont = optItem->font;
      primaryFont.setWeight(QFont::Medium);
      const QFont subFont = PaleoTheme::bodyFont(k.labelPt);
      const QFontMetrics primaryFm(primaryFont);
      const QFontMetrics subFm(subFont);
      const int mainLh = primaryFm.height() + 2;
      const int subLh = subFm.height() + 2;
      const int totalH = mainLh + qMax(0, lines.size() - 1) * subLh;
      int y = optItem->rect.y() + qMax(0, (optItem->rect.height() - totalH) / 2);

      const QColor mainColor = !enabled ? k.textDisabled
                                        : (focused ? k.onPrimary : k.text);
      const QColor subColor = !enabled ? k.textDisabled
                                       : (focused ? alphaColor(k.onPrimary, 215) : k.textMuted);

      p->save();
      p->setClipRect(optItem->rect);
      for (int i = 0; i < lines.size(); ++i)
      {
        const bool first = (i == 0);
        const QFont &f = first ? primaryFont : subFont;
        const QFontMetrics &fm = first ? primaryFm : subFm;
        const int lh = first ? mainLh : subLh;
        const QString elided = fm.elidedText(lines.at(i), Qt::ElideRight,
                                             textRect.width(), Qt::TextSingleLine);
        p->setFont(f);
        p->setPen(first ? mainColor : subColor);
        p->drawText(QRect(textRect.x(), y, textRect.width(), lh),
                    Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, elided);
        y += lh;
      }
      p->restore();
    }
  };

  oclero::qlementine::Theme buildQlementineTheme(PaleoTheme::Theme theme,
                                                 PaleoTheme::Density density)
  {
    const auto &k = PaleoTheme::tokens(theme);
    const bool dark = (theme == PaleoTheme::Theme::Dark);
    const bool compact = (density == PaleoTheme::Density::Compact);

    auto q = dark ? oclero::qlementine::Theme::makeDark()
                  : oclero::qlementine::Theme::makeLight();
    q.meta.name = dark ? QStringLiteral("paleo-dark") : QStringLiteral("paleo-light");

    q.backgroundColorMain1 = k.surface;
    q.backgroundColorMain2 = k.surface;
    q.backgroundColorMain3 = k.surfaceAlt;
    q.backgroundColorMain4 = k.surfaceAltRaised;
    q.backgroundColorWorkspace = k.surfaceAlt;
    q.backgroundColorTabBar = k.surfaceAlt;

    q.neutralColor = k.surfaceAlt;
    q.neutralColorHovered = k.surfaceAltRaised;
    q.neutralColorPressed = k.border;
    q.neutralColorDisabled = k.surfaceAlt;

    q.primaryColor = k.primary;
    q.primaryColorHovered = k.primaryHover;
    q.primaryColorPressed = k.primary;
    q.primaryColorDisabled = k.surfaceAlt;
    q.primaryColorForeground = k.onPrimary;
    q.primaryColorForegroundHovered = k.onPrimary;
    q.primaryColorForegroundPressed = k.onPrimary;
    q.primaryAlternativeColor = k.primaryText;
    q.primaryAlternativeColorHovered = k.primaryHover;
    q.primaryAlternativeColorPressed = k.primaryText;

    q.secondaryColor = k.text;
    q.secondaryColorDisabled = k.textDisabled;
    q.secondaryColorForeground = k.text;
    q.secondaryAlternativeColor = k.textMuted;
    q.secondaryAlternativeColorDisabled = k.textDisabled;

    q.statusColorSuccess = k.success;
    q.statusColorWarning = k.warning;
    q.statusColorError = k.error;
    q.statusColorForeground = k.onPrimary;

    q.borderColor = k.border;
    q.borderColorHovered = dark ? k.border.lighter(125) : k.border.darker(115);
    q.borderColorPressed = k.primary;
    q.focusColor = k.focusRing;

    q.palette = PaleoTheme::palette(theme);

    // 保留 pointSize，避免覆盖 DPI 缩放。
    q.useSystemFonts = false;
    q.fontSize = qRound(k.bodyPt * 96.0 / 72.0);
    q.fontSizeS1 = qRound(k.labelPt * 96.0 / 72.0);
    q.fontSizeMonospace = qRound(k.monoPt * 96.0 / 72.0);
    q.fontRegular = PaleoTheme::bodyFont(k.bodyPt);
    q.fontBold = q.fontRegular;
    q.fontBold.setWeight(QFont::DemiBold);
    q.fontCaption = PaleoTheme::bodyFont(k.labelPt);
    q.fontH5 = q.fontBold;
    q.fontH5.setPointSize(k.titlePt);
    q.fontMonospace = PaleoTheme::monoFont(k.monoPt);

    q.animationDuration = 0;
    q.focusAnimationDuration = 0;
    q.sliderAnimationDuration = 0;
    q.borderRadius = k.radiusSm;
    q.controlHeightLarge = compact ? 24 : 28;
    q.controlHeightMedium = compact ? 22 : 24;
    q.controlHeightSmall = compact ? 18 : 20;
    q.spacing = compact ? k.spacingXs : k.spacingSm;
    q.iconSize = QSize(16, 16);
    q.iconSizeMedium = QSize(20, 20);
    q.tabBarTabMaxWidth = 220;
    return q;
  }

  QColor colorForTextRole(PaleoTheme::TextRole role, const PaleoTheme::ThemeTokens &t)
  {
    switch (role)
    {
      case PaleoTheme::TextRole::Muted: return t.textMuted;
      case PaleoTheme::TextRole::Disabled: return t.textDisabled;
      case PaleoTheme::TextRole::Primary: return t.primaryText;
      case PaleoTheme::TextRole::Success: return t.successText;
      case PaleoTheme::TextRole::Warning: return t.warningText;
      case PaleoTheme::TextRole::Error: return t.errorText;
      case PaleoTheme::TextRole::Normal:
      default: return t.text;
    }
  }

  QColor colorForSurfaceRole(PaleoTheme::SurfaceRole role, const PaleoTheme::ThemeTokens &t)
  {
    switch (role)
    {
      case PaleoTheme::SurfaceRole::SurfaceAlt: return t.surfaceAlt;
      case PaleoTheme::SurfaceRole::SurfaceAltRaised: return t.surfaceAltRaised;
      case PaleoTheme::SurfaceRole::Surface:
      default: return t.surface;
    }
  }

  enum class RoleKind
  {
    MutedCaption,
    SectionTitle,
    Text,
    ToolButton,
    SurfaceContainer
  };

  struct RoleEntry
  {
    QPointer<QWidget> widget;
    RoleKind kind = RoleKind::MutedCaption;
    PaleoTheme::TextRole textRole = PaleoTheme::TextRole::Normal;
    PaleoTheme::SurfaceRole surfaceRole = PaleoTheme::SurfaceRole::Surface;
    bool flag = false; // compact (ToolButton) or bordered (SurfaceContainer)
  };

  void applyRoleEntry(const RoleEntry &e)
  {
    QWidget *w = e.widget.data();
    if (!w)
      return;
    const auto &t = PaleoTheme::tokens();
    switch (e.kind)
    {
      case RoleKind::MutedCaption:
      {
        w->setFont(PaleoTheme::bodyFont(t.labelPt));
        QPalette pal = w->palette();
        pal.setColor(QPalette::Active, QPalette::WindowText, t.textMuted);
        pal.setColor(QPalette::Inactive, QPalette::WindowText, t.textMuted);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::Text, t.textMuted);
        pal.setColor(QPalette::Inactive, QPalette::Text, t.textMuted);
        pal.setColor(QPalette::Disabled, QPalette::Text, t.textDisabled);
        w->setPalette(pal);
        w->update();
        break;
      }
      case RoleKind::SectionTitle:
      {
        QFont f = PaleoTheme::bodyFont(t.titlePt);
        f.setWeight(QFont::DemiBold);
        w->setFont(f);
        QPalette pal = w->palette();
        pal.setColor(QPalette::Active, QPalette::WindowText, t.text);
        pal.setColor(QPalette::Inactive, QPalette::WindowText, t.text);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::Text, t.text);
        pal.setColor(QPalette::Inactive, QPalette::Text, t.text);
        pal.setColor(QPalette::Disabled, QPalette::Text, t.textDisabled);
        w->setPalette(pal);
        w->update();
        break;
      }
      case RoleKind::Text:
      {
        const QColor c = colorForTextRole(e.textRole, t);
        QPalette pal = w->palette();
        pal.setColor(QPalette::Active, QPalette::WindowText, c);
        pal.setColor(QPalette::Inactive, QPalette::WindowText, c);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::Text, c);
        pal.setColor(QPalette::Inactive, QPalette::Text, c);
        pal.setColor(QPalette::Disabled, QPalette::Text, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::ButtonText, c);
        pal.setColor(QPalette::Inactive, QPalette::ButtonText, c);
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, t.textDisabled);
        w->setPalette(pal);
        break;
      }
      case RoleKind::ToolButton:
      {
        w->setFont(PaleoTheme::bodyFont(t.bodyPt));
        QPalette pal = w->palette();
        pal.setColor(QPalette::Active, QPalette::ButtonText, t.text);
        pal.setColor(QPalette::Inactive, QPalette::ButtonText, t.text);
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::WindowText, t.text);
        pal.setColor(QPalette::Inactive, QPalette::WindowText, t.text);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::Text, t.text);
        pal.setColor(QPalette::Inactive, QPalette::Text, t.text);
        pal.setColor(QPalette::Disabled, QPalette::Text, t.textDisabled);
        w->setPalette(pal);
        if (auto *btn = qobject_cast<QToolButton *>(w))
          btn->setAutoRaise(e.flag);
        w->update();
        break;
      }
      case RoleKind::SurfaceContainer:
      {
        const QColor bg = colorForSurfaceRole(e.surfaceRole, t);
        QPalette pal = w->palette();
        pal.setColor(QPalette::Active, QPalette::Window, bg);
        pal.setColor(QPalette::Inactive, QPalette::Window, bg);
        pal.setColor(QPalette::Disabled, QPalette::Window, bg);
        pal.setColor(QPalette::Active, QPalette::Base, bg);
        pal.setColor(QPalette::Inactive, QPalette::Base, bg);
        pal.setColor(QPalette::Disabled, QPalette::Base, bg);
        pal.setColor(QPalette::Active, QPalette::WindowText, t.text);
        pal.setColor(QPalette::Inactive, QPalette::WindowText, t.text);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, t.textDisabled);
        pal.setColor(QPalette::Active, QPalette::Text, t.text);
        pal.setColor(QPalette::Inactive, QPalette::Text, t.text);
        pal.setColor(QPalette::Disabled, QPalette::Text, t.textDisabled);
        w->setPalette(pal);
        w->setAutoFillBackground(true);
        if (e.flag)
        {
          if (auto *frame = qobject_cast<QFrame *>(w))
            frame->setFrameShape(QFrame::StyledPanel);
        }
        w->update();
        break;
      }
    }
  }

  class ThemedWidgetRoleRelay final : public QObject
  {
  public:
    static ThemedWidgetRoleRelay *instance()
    {
      static ThemedWidgetRoleRelay *relay = new ThemedWidgetRoleRelay(qApp);
      return relay;
    }

    void upsert(const RoleEntry &entry)
    {
      if (!entry.widget)
        return;
      entry.widget->setStyleSheet(QString());
      for (int i = m_entries.size() - 1; i >= 0; --i)
      {
        if (!m_entries.at(i).widget)
          m_entries.removeAt(i);
        else if (m_entries.at(i).widget == entry.widget && m_entries.at(i).kind == entry.kind)
        {
          m_entries[i] = entry;
          applyRoleEntry(m_entries[i]);
          return;
        }
      }
      entry.widget->installEventFilter(this);
      m_entries.append(entry);
      applyRoleEntry(entry);
    }

    void reapplyAll()
    {
      for (int i = m_entries.size() - 1; i >= 0; --i)
      {
        if (!m_entries.at(i).widget)
          m_entries.removeAt(i);
        else
          applyRoleEntry(m_entries.at(i));
      }
    }

  protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
      if (ev->type() == QEvent::Destroy)
      {
        for (int i = m_entries.size() - 1; i >= 0; --i)
          if (!m_entries.at(i).widget || m_entries.at(i).widget == obj)
            m_entries.removeAt(i);
      }
      return QObject::eventFilter(obj, ev);
    }

  private:
    explicit ThemedWidgetRoleRelay(QObject *parent) : QObject(parent) {}
    QList<RoleEntry> m_entries;
  };
} // namespace

namespace PaleoTheme::detail
{
  void installQlementineStyle(Theme theme, Density density)
  {
    if (!qApp)
      return;
    static const bool resourcesReady = [] {
      oclero::qlementine::resources::initializeResources();
      return true;
    }();
    Q_UNUSED(resourcesReady);

    static bool filterInstalled = false;
    if (!filterInstalled)
    {
      qApp->installEventFilter(new ComboBoxPopupPolishDeferFilter(qApp));
      filterInstalled = true;
    }

    auto *existing = dynamic_cast<SafeQlementineStyle *>(QApplication::style());
    if (!existing)
    {
      existing = new SafeQlementineStyle(qApp);
      existing->setAnimationsEnabled(false);
      QApplication::setStyle(existing);
    }
    existing->setAnimationsEnabled(false);
    existing->setTheme(buildQlementineTheme(theme, density));
    disableQtUiAnimations();
  }

  bool isQlementineStyleActive()
  {
    return qApp && dynamic_cast<SafeQlementineStyle *>(QApplication::style()) != nullptr;
  }

  void reapplyWidgetRoles()
  {
    if (qApp)
      ThemedWidgetRoleRelay::instance()->reapplyAll();
  }

  void registerMutedCaption(QLabel *label)
  {
    if (!label)
      return;
    RoleEntry e;
    e.widget = label;
    e.kind = RoleKind::MutedCaption;
    ThemedWidgetRoleRelay::instance()->upsert(e);
  }

  void registerSectionTitle(QLabel *label)
  {
    if (!label)
      return;
    RoleEntry e;
    e.widget = label;
    e.kind = RoleKind::SectionTitle;
    ThemedWidgetRoleRelay::instance()->upsert(e);
  }

  void registerTextRole(QWidget *widget, TextRole role)
  {
    if (!widget)
      return;
    RoleEntry e;
    e.widget = widget;
    e.kind = RoleKind::Text;
    e.textRole = role;
    ThemedWidgetRoleRelay::instance()->upsert(e);
  }

  void registerToolButton(QToolButton *button, bool compact)
  {
    if (!button)
      return;
    RoleEntry e;
    e.widget = button;
    e.kind = RoleKind::ToolButton;
    e.flag = compact;
    ThemedWidgetRoleRelay::instance()->upsert(e);
  }

  void registerSurfaceContainer(QWidget *widget, SurfaceRole role, bool bordered)
  {
    if (!widget)
      return;
    RoleEntry e;
    e.widget = widget;
    e.kind = RoleKind::SurfaceContainer;
    e.surfaceRole = role;
    e.flag = bordered;
    ThemedWidgetRoleRelay::instance()->upsert(e);
  }
} // namespace PaleoTheme::detail
