// 层：视图
#include "paleoqlementine.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QLabel>
#include <QList>
#include <QMetaObject>
#include <QPalette>
#include <QPointer>
#include <QStyle>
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

    QSize sizeFromContents(ContentsType ct, const QStyleOption *opt,
                           const QSize &contentSize, const QWidget *widget) const override
    {
      // QlementineStyle v1.6.0 在 CT_ItemViewItem / CT_PushButton 等分支未判空 widget
      //（QgsLocatorResultsView::recalculateSize 会传 nullptr 触发崩溃）。
      if (!widget)
        return QCommonStyle::sizeFromContents(ct, opt, contentSize, widget);
      return QlementineStyle::sizeFromContents(ct, opt, contentSize, widget);
    }

    QRect subElementRect(SubElement se, const QStyleOption *opt,
                         const QWidget *widget) const override
    {
      // QlementineStyle v1.6.0 在 SE_ItemViewItemText 遇到空文本单元格返回 QRect{}，
      // 会导致 QStyledItemDelegate::updateEditorGeometry 把 QTableWidget::setCellWidget
      // 的几何压成 0×0。
      const QRect r = QlementineStyle::subElementRect(se, opt, widget);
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
    q.primaryColorDisabled = dark ? k.primary.darker(150) : k.primary.lighter(160);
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
