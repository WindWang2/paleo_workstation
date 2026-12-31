// 层：视图
#include "paleotheme.h"
#include "paleoqlementine.h"

#include <QApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFontDatabase>
#include <QHeaderView>
#include <QList>
#include <QAbstractButton>
#include <QLabel>
#include <QProgressBar>
#include <QScrollArea>
#include <QStatusBar>
#include <QPalette>
#include <QPointer>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QTableView>
#include <QTableWidget>
#include <QListWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QSignalBlocker>
#include <cmath>
#include <utility>

// qrc 对象住在 paleo_ui_kit 共享库里——链接器不会自动拉入无引用的目标文件，
// 显式引用其初始化符号把字体资源钉进每个最终二进制。
static const bool kFontsResourceLinked = [] {
  Q_INIT_RESOURCE(paleo_fonts);
  return true;
}();

// DESIGN.md 唯一视觉权威；这里的字面量就是 token 的落地处，别处引用本头。
namespace
{
  // qrc 前缀 :/paleo/fonts（resources/paleo_fonts.qrc）。
  struct FontSpec
  {
    const char *path;
    const char *family;
  };
  const FontSpec kVendoredFonts[] = {
      {":/paleo/fonts/IBMPlexSansSC-Regular.otf", "IBM Plex Sans SC"},
      {":/paleo/fonts/IBMPlexSansSC-Medium.otf", "IBM Plex Sans SC"},
      {":/paleo/fonts/IBMPlexSansSC-SemiBold.otf", "IBM Plex Sans SC"},
      {":/paleo/fonts/IBMPlexSansSC-Bold.otf", "IBM Plex Sans SC"},
      {":/paleo/fonts/NotoSansSC-Regular.otf", "Noto Sans SC"},
      {":/paleo/fonts/NotoSansSC-Bold.otf", "Noto Sans SC"},
      {":/paleo/fonts/JetBrainsMono-Regular.ttf", "JetBrains Mono"},
      {":/paleo/fonts/JetBrainsMono-Bold.ttf", "JetBrains Mono"},
  };

  QColor hx(const char *hex) { return QColor(QLatin1String(hex)); }

  // 浅色 token 全集（DESIGN.md colors + status-tag 原值）。
  // statusTag*Text = 胶囊文字色：浅底下语义色原值不足 4.5:1（实测 warning
  // 2.1:1 / success 3.0:1 / error 3.7:1），用深色变体拉到 AA（4.5+）；
  // 暗色深底上语义色提亮值本身已 AA，文字 = 语义色。
  const PaleoTheme::ThemeTokens kLight = {
      /*.primary =*/hx("#1B73D0"),        /*.onPrimary =*/hx("#FFFFFF"),
      /*.primaryHover =*/hx("#1565B8"),   /*.primaryText =*/hx("#1B73D0"),
      /*.focusRing =*/hx("#1B73D0"),      /*.surface =*/hx("#FFFFFF"),
      /*.surfaceAlt =*/hx("#EDF1F5"),     /*.surfaceAltRaised =*/hx("#EDF1F5"),
      /*.border =*/hx("#DFE5EC"),         /*.text =*/hx("#24303E"),
      /*.textMuted =*/hx("#5D6E80"),      /*.textDisabled =*/hx("#9AA7B4"),
      /*.placeholder =*/hx("#5D6E80"),    /*.success =*/hx("#43A047"),
      /*.warning =*/hx("#F29900"),        /*.error =*/hx("#E53935"),
      /*.successBg =*/hx("#E8F5E9"),      /*.warningBg =*/hx("#FFF4E0"),
      /*.errorBg =*/hx("#FDEBEB"),        /*.successText =*/hx("#2E7D32"),
      /*.warningText =*/hx("#9A5B00"),    /*.errorText =*/hx("#C62828"),
  };

  // 暗色 token 全集（DESIGN.md 决策日志 2026-09-29 翻案条）：中性阶翻转、
  // 语义色提亮保对比度；primary 填充色不变，文字位主色/焦点环提亮为
  // #5FA5F0。surfaceAltRaised = 暗色下比 surfaceAlt 略浮起一档的面
  // （hover/选中底，对应浅色 surface-alt 与 border 的关系）。
  const PaleoTheme::ThemeTokens kDark = {
      /*.primary =*/hx("#1B73D0"),        /*.onPrimary =*/hx("#FFFFFF"),
      /*.primaryHover =*/hx("#2F82DD"),   /*.primaryText =*/hx("#5FA5F0"),
      /*.focusRing =*/hx("#5FA5F0"),      /*.surface =*/hx("#252C36"),
      /*.surfaceAlt =*/hx("#1B212A"),     /*.surfaceAltRaised =*/hx("#2A313B"),
      /*.border =*/hx("#3B4552"),         /*.text =*/hx("#E4EAF2"),
      /*.textMuted =*/hx("#A3B1BF"),      /*.textDisabled =*/hx("#66717E"),
      /*.placeholder =*/hx("#A3B1BF"),    /*.success =*/hx("#5CB860"),
      /*.warning =*/hx("#FFB74D"),        /*.error =*/hx("#F76A61"),
      /*.successBg =*/hx("#1F3524"),      /*.warningBg =*/hx("#3A2E15"),
      /*.errorBg =*/hx("#3A1D1D"),        /*.successText =*/hx("#5CB860"),
      /*.warningText =*/hx("#FFB74D"),    /*.errorText =*/hx("#F76A61"),
  };

  // DESIGN.md status-tag：浅色底 + 深色文字变体（AA）；暗色为深底 +
  // 提亮语义字。Neutral（未计算）用 surface-alt 底 + text-muted 字 +
  // border 描边——中性状态不占语义色。
  struct CapsuleColors
  {
    const QColor bg;
    const QColor fg;
    bool hasBorder; // Neutral 描边，其余无
  };
  CapsuleColors capsuleColors(PaleoTheme::CapsuleKind kind,
                              const PaleoTheme::ThemeTokens &t)
  {
    switch (kind)
    {
      case PaleoTheme::CapsuleKind::Success: return {t.successBg, t.successText, false};
      case PaleoTheme::CapsuleKind::Warning: return {t.warningBg, t.warningText, false};
      case PaleoTheme::CapsuleKind::Error: return {t.errorBg, t.errorText, false};
      case PaleoTheme::CapsuleKind::Neutral:
      default: return {t.surfaceAltRaised, t.textMuted, true};
    }
  }

  QString qssHex(const QColor &c)
  {
    // 统一大写 #RRGGBB——浅色历史值（#EDF1F5 等）全部大写，逐字节可比。
    return c.name().toUpper();
  }

  // currentTheme() 的可写落点（实现细节不出本 TU）。
  PaleoTheme::Theme &themeRef()
  {
    static PaleoTheme::Theme s_current = PaleoTheme::Theme::Light;
    return s_current;
  }

  // currentDensity() 的可写落点（同 themeRef 口径）。
  PaleoTheme::Density &densityRef()
  {
    static PaleoTheme::Density s_density = PaleoTheme::Density::Comfort;
    return s_density;
  }

  // 活体主题样式的注册表：换主题（palette 变更事件）时重跑 builder。
  // relay 挂在 qApp 上，对每个注册 widget 装 eventFilter。
  class ThemedStyleSheetRelay : public QObject
  {
    public:
      static ThemedStyleSheetRelay *instance()
      {
        // 故意堆分配、父到 qApp、不自行 delete：随 QApplication 析构单次
        // 销毁。函数局部 static 对象会在 qApp 死后再跑一次析构 → 双重释放。
        static ThemedStyleSheetRelay *relay = new ThemedStyleSheetRelay(qApp);
        return relay;
      }

      void registerWidget(QWidget *w,
                          const std::function<QString()> &builder)
      {
        prune();
        // 同一控件重复注册（如胶囊反复切换 kind）时原地替换 builder：
        // 不追加条目、不重复安装事件过滤器，避免 relay 列表与过滤器链无限增长。
        for (Entry &e : m_entries)
        {
          if (e.widget == w)
          {
            e.builder = builder;
            w->setStyleSheet(builder());
            return;
          }
        }
        m_entries.append({w, builder});
        w->installEventFilter(this);
        w->setStyleSheet(builder());
      }

      // widget 销毁（Destroy 类型事件）时清理。
      bool eventFilter(QObject *obj, QEvent *ev) override
      {
        if (ev->type() == QEvent::Destroy)
          prune();
        return QObject::eventFilter(obj, ev);
      }

      // 换主题后重算全部注册项。Qt6 实测：QApplication::setPalette 不给
      // 隐藏子控件发 ApplicationPaletteChange（事件只到顶层/不保证同步），
      // 所以由 applyTheme 显式直调——确定性优先于事件广播。
      void reapplyAll()
      {
        prune();
        for (const Entry &e : m_entries)
          if (e.widget)
            e.widget->setStyleSheet(e.builder());
      }

    private:
      ThemedStyleSheetRelay(QObject *parent) : QObject(parent) {}

      void prune()
      {
        for (int i = m_entries.size() - 1; i >= 0; --i)
          if (!m_entries.at(i).widget)
            m_entries.removeAt(i);
      }

      struct Entry
      {
        QPointer<QWidget> widget;
        std::function<QString()> builder;
      };
      QList<Entry> m_entries;
  };
} // namespace

namespace PaleoTheme
{
  Theme currentTheme() { return themeRef(); }

  const ThemeTokens &tokens(Theme theme)
  {
    return theme == Theme::Dark ? kDark : kLight;
  }

  QString metricStyleSheet(QString sheet, Theme theme)
  {
    const auto &t = tokens(theme);
    const std::pair<const char *, int> metrics[] = {
      {"{spacing.xs}", t.spacingXs}, {"{spacing.sm}", t.spacingSm},
      {"{spacing.md}", t.spacingMd}, {"{spacing.lg}", t.spacingLg},
      {"{spacing.xl}", t.spacingXl}, {"{spacing.2xl}", t.spacing2xl},
      {"{rounded.sm}", t.radiusSm}, {"{rounded.md}", t.radiusMd},
      {"{rounded.lg}", t.radiusLg}, {"{rounded.full}", t.radiusFull},
      {"{typography.body}", t.bodyPt}, {"{typography.label}", t.labelPt},
      {"{typography.title}", t.titlePt}, {"{typography.display}", t.displayPt},
      {"{typography.mono}", t.monoPt},
    };
    for (const auto &metric : metrics)
      sheet.replace(QLatin1String(metric.first), QString::number(metric.second));
    sheet.replace(QStringLiteral("{font.mono}"), monoFont().family());
    sheet.replace(QStringLiteral("{font.body}"), bodyFont().family());
    return sheet;
  }

  int chipRadius(const QFont &font)
  {
    const auto &t = tokens();
    // Two 1px border edges are raster geometry, not spacing tokens.
    return qMin(t.radiusFull, (QFontMetrics(font).height() + 2 * t.spacingXs + 2) / 2);
  }

  QColor dataHaloColor(const QColor &dataColor, Theme theme)
  {
    const auto luminance = [](const QColor &color) {
      const auto linear = [](double c) {
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
      };
      return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) +
             0.0722 * linear(color.blueF());
    };
    const auto &t = tokens(theme);
    const double a = luminance(dataColor), b = luminance(t.surface);
    const double contrast = (qMax(a, b) + 0.05) / (qMin(a, b) + 0.05);
    return contrast < 3.0 ? t.text : QColor();
  }

  bool ensureApplicationFonts()
  {
    // 切换主题会重入；同一字体不重复注册，避免字体库增长与重复解析 CJK。
    static const bool loaded = [] {
      bool all = true;
      for (const FontSpec &spec : kVendoredFonts) {
        const int id = QFontDatabase::addApplicationFont(QLatin1String(spec.path));
        if (id < 0 || !QFontDatabase::applicationFontFamilies(id).contains(QLatin1String(spec.family))) {
          all = false;
          qWarning("paleo: vendored font %s failed to register; using the fallback families", spec.path);
        }
      }
      if (all) qInfo("paleo: vendored fonts registered (IBM Plex Sans SC + Noto Sans SC + JetBrains Mono)");
      return all;
    }();
    return loaded;
  }

  QFont bodyFont(int pointSize)
  {
    QFont f;
    // DESIGN.md 退化链：vendor → 平台 CJK → 微软雅黑。
    f.setFamilies({QStringLiteral("IBM Plex Sans SC"), QStringLiteral("Noto Sans SC"),
                   QStringLiteral("Noto Sans CJK SC"),
                   QStringLiteral("Microsoft YaHei UI")});
    f.setPointSize(pointSize);
    return f;
  }

  QFont monoFont(int pointSize)
  {
    QFont f;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("IBM Plex Sans SC"), QStringLiteral("Noto Sans SC"),
                   QStringLiteral("Noto Sans CJK SC"), QStringLiteral("Microsoft YaHei UI"),
                   QStringLiteral("monospace")});
    f.setPointSize(pointSize);
    f.setStyleHint(QFont::TypeWriter);
    f.setFeature(QFont::Tag("tnum"), 1);
    return f;
  }

  QString focusRingStyleSheet(Theme theme)
  {
    // 2px 键盘焦点环（DESIGN.md focus-ring token，替代 Fusion 虚线框）。
    // QTableView/QTreeView 的环画在视口框上，避免与选区混淆。
    return QStringLiteral(
               "QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus,"
               "QTableView:focus, QTreeView:focus, QListView:focus, QListWidget:focus,"
               "QPushButton:focus, QToolButton:focus, QTabBar:focus,"
               "QSlider:focus, QCheckBox:focus, QRadioButton:focus,"
               "QTextEdit:focus, QPlainTextEdit:focus { border: 2px solid %1; }")
        .arg(qssHex(tokens(theme).focusRing));
  }

  QString capsuleStyleSheet(CapsuleKind kind, Theme theme)
  {
    const CapsuleColors c = capsuleColors(kind, tokens(theme));
    QString css = metricStyleSheet(QStringLiteral(
                      "background: %1; color: %2; border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.sm}px;"))
                      .arg(qssHex(c.bg), qssHex(c.fg));
    if (c.hasBorder)
      css += QStringLiteral(" border: 1px solid %1;").arg(qssHex(tokens(theme).border));
    return css;
  }

  QLabel *capsuleLabel(const QString &text, CapsuleKind kind, QWidget *parent, bool nativeRow)
  {
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("statusCapsule"));
    l->setProperty("capsuleKind", static_cast<int>(kind));
    if (nativeRow)
      l->setFont(bodyFont(tokens().labelPt)); // 标签层级，容纳既定 compact 行高与边框。
    // 活体注册：运行时切主题胶囊随 Relay 重算（不再停留构造时配色）。
    applyThemedStyleSheet(l, [kind, nativeRow] {
      QString style = capsuleStyleSheet(kind);
      // 表格既定行高拥有纵向留白；再次叠加胶囊 padding 会裁掉紧凑行的文字。
      if (nativeRow)
        style += metricStyleSheet(QStringLiteral(" padding: 0 {spacing.sm}px;"));
      return style;
    });
    l->setAlignment(Qt::AlignCenter);
    return l;
  }

  QPalette palette(Theme theme)
  {
    // DESIGN.md token 的 QPalette 落地：surface/surface-alt/text/
    // text-muted/primary。显式写 Active+Inactive+Disabled 三组——不写的组
    // 会继承系统 palette（暗色系统里浅色面板上出浅色字）。
    const ThemeTokens &t = tokens(theme);
    QPalette p;
    // 禁用态文本统一用 text-muted（与浅色历史行为一致——text-disabled 阶
    // 只用于显式 QSS）；禁用面 = 同角色的 active 值（旧浅色行为）。
    // 显式写 Active+Inactive+Disabled 三组，不写的组会继承系统 palette。
    const QColor disabledText = t.textMuted;
    const auto set = [&p](QPalette::ColorRole role, const QColor &active,
                          const QColor &disabled) {
      p.setColor(QPalette::Active, role, active);
      p.setColor(QPalette::Inactive, role, active);
      p.setColor(QPalette::Disabled, role, disabled);
    };
    set(QPalette::Window, t.surface, t.surface);
    set(QPalette::WindowText, t.text, disabledText);
    set(QPalette::Base, t.surface, t.surface);
    set(QPalette::AlternateBase, t.surfaceAltRaised, t.surfaceAltRaised);
    set(QPalette::Text, t.text, disabledText);
    set(QPalette::Button, t.surfaceAltRaised, t.surfaceAltRaised);
    set(QPalette::ButtonText, t.text, disabledText);
    set(QPalette::ToolTipBase, t.surface, t.surface);
    set(QPalette::ToolTipText, t.text, disabledText);
    set(QPalette::PlaceholderText, t.placeholder, disabledText);
    set(QPalette::Highlight, t.primary, t.primary.darker(theme == Theme::Dark ? 140 : 115));
    set(QPalette::HighlightedText, t.onPrimary, t.onPrimary);
    set(QPalette::Link, t.primaryText, disabledText);
    set(QPalette::LinkVisited, t.primaryHover, disabledText);
    set(QPalette::BrightText, t.error, disabledText);
    // Fusion 的原生箭头、分隔线与滚动条也读取这些角色，不能沿用系统灰阶。
    set(QPalette::Light, t.surface, t.surface);
    set(QPalette::Midlight, t.surfaceAltRaised, t.surfaceAltRaised);
    set(QPalette::Mid, t.border, t.border);
    set(QPalette::Dark, t.border, t.border);
    set(QPalette::Shadow, t.textMuted, t.textMuted);
    return p;
  }

  namespace
  {
    // 视图专用元数据位，与地质数据/编辑角色分离。
    constexpr int kItemTextColorRole = Qt::UserRole + 20929;
    QColor itemTextColor(ItemTextColor role)
    {
      const auto &t = tokens();
      switch (role)
      {
        case ItemTextColor::Muted: return t.textMuted;
        case ItemTextColor::Primary: return t.primaryText;
        case ItemTextColor::Success: return t.successText;
        case ItemTextColor::Warning: return t.warningText;
        case ItemTextColor::Error: return t.errorText;
        case ItemTextColor::Normal: return t.text;
      }
      return t.text;
    }
    void refreshItemTextColors()
    {
      for (QWidget *widget : QApplication::allWidgets())
      {
        if (auto *tree = qobject_cast<QTreeWidget *>(widget))
        {
          const QSignalBlocker blocker(tree);
          for (QTreeWidgetItemIterator it(tree); *it; ++it)
            for (int column = 0; column < tree->columnCount(); ++column)
            {
              const auto role = (*it)->data(column, kItemTextColorRole);
              if (role.isValid())
                (*it)->setForeground(column, itemTextColor(static_cast<ItemTextColor>(role.toInt())));
            }
        }
        else if (auto *list = qobject_cast<QListWidget *>(widget))
        {
          const QSignalBlocker blocker(list);
          for (int row = 0; row < list->count(); ++row)
          {
            auto *item = list->item(row);
            const auto role = item->data(kItemTextColorRole);
            if (role.isValid())
              item->setForeground(itemTextColor(static_cast<ItemTextColor>(role.toInt())));
          }
        }
        else if (auto *table = qobject_cast<QTableWidget *>(widget))
        {
          const QSignalBlocker blocker(table);
          for (int row = 0; row < table->rowCount(); ++row)
            for (int column = 0; column < table->columnCount(); ++column)
              if (auto *item = table->item(row, column))
              {
                const auto role = item->data(kItemTextColorRole);
                if (role.isValid())
                  item->setForeground(itemTextColor(static_cast<ItemTextColor>(role.toInt())));
              }
        }
      }
    }
    void refreshItemViewPalettes(Theme theme)
    {
      const QPalette pal = palette(theme);
      for (QWidget *widget : QApplication::allWidgets())
      {
        if (auto *view = qobject_cast<QAbstractItemView *>(widget))
        {
          view->setPalette(pal);
          if (QWidget *vp = view->viewport())
          {
            vp->setPalette(pal);
            vp->setBackgroundRole(QPalette::Base);
            vp->setAutoFillBackground(true);
            vp->update();
          }
          view->update();
        }
      }
    }
  }

  void setItemTextColor(QTreeWidgetItem *item, int column, ItemTextColor role)
  {
    const QSignalBlocker blocker(item->treeWidget());
    item->setData(column, kItemTextColorRole, static_cast<int>(role));
    item->setForeground(column, itemTextColor(role));
  }
  void setItemTextColor(QTableWidgetItem *item, ItemTextColor role)
  {
    const QSignalBlocker blocker(item->tableWidget());
    item->setData(kItemTextColorRole, static_cast<int>(role));
    item->setForeground(itemTextColor(role));
  }

  void setItemTextColor(QListWidgetItem *item, ItemTextColor role)
  {
    const QSignalBlocker blocker(item->listWidget());
    item->setData(kItemTextColorRole, static_cast<int>(role));
    item->setForeground(itemTextColor(role));
  }

  void applyTheme(Theme theme)
  {
    ensureApplicationFonts();
    // currentTheme 先落再换 style/palette：事件风暴里的活体样式重算读到新主题。
    themeRef() = theme;
    // P2：接入 Qlementine 原生风格，撤销应用级全局 QSS。
    detail::installQlementineStyle(theme, densityRef());
    // Qlementine::setTheme 会写入 standardPalette()；显式重设 PaleoTheme::palette
    // 保证 Base=surface、AlternateBase=surfaceAltRaised 以及三组状态色完全受控。
    QApplication::setPalette(palette(theme));
    QApplication::setFont(bodyFont());
    qApp->setStyleSheet(QString());
    ThemedStyleSheetRelay::instance()->reapplyAll();
    detail::reapplyWidgetRoles();
    refreshItemViewPalettes(theme);
    refreshItemTextColors();
  }

  void applyLightTheme() { applyTheme(Theme::Light); }
  void applyDarkTheme() { applyTheme(Theme::Dark); }
  bool isQlementineActive() { return detail::isQlementineStyleActive(); }

  void styleMutedCaption(QLabel *label) { detail::registerMutedCaption(label); }
  void styleSectionTitle(QLabel *label) { detail::registerSectionTitle(label); }
  void styleTextRole(QWidget *widget, TextRole role) { detail::registerTextRole(widget, role); }
  void styleToolButton(QToolButton *button, bool compact)
  {
    detail::registerToolButton(button, compact);
  }
  void styleSurfaceContainer(QWidget *widget, SurfaceRole role, bool bordered)
  {
    detail::registerSurfaceContainer(widget, role, bordered);
  }

  Theme themeFromSettings()
  {
    // 读自由、写克制（writeThemeToSettings 仅用户显式切换调用）。缺省浅色。
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    const QString v = s.value(QStringLiteral("ui/theme")).toString();
    return v == QLatin1String("dark") ? Theme::Dark : Theme::Light;
  }

  void writeThemeToSettings(Theme theme)
  {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    s.setValue(QStringLiteral("ui/theme"),
               theme == Theme::Dark ? QStringLiteral("dark") : QStringLiteral("light"));
  }

  QString toolButtonStyleSheet(Theme theme)
  {
    const ThemeTokens &t = tokens(theme);
    return metricStyleSheet(QStringLiteral(
        "QToolButton { background: %1; color: %2; border: 1px solid %3;"
        " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.sm}px; font-size: {typography.body}pt; }"
        "QToolButton:hover { background: %4; }"
        "QToolButton:pressed { background: %4; border-color: %5; }"
        "QToolButton:checked { background: %4; border-color: %5; color: %2; }"
        "QToolButton:disabled { color: %6; border-color: %3; background: %1; }"))
        .arg(qssHex(t.surface), qssHex(t.text), qssHex(t.border),
             qssHex(t.surfaceAltRaised), qssHex(t.textMuted), qssHex(t.textDisabled))
        + focusRingStyleSheet(theme);
  }

  QString itemViewStyleSheet(Theme theme, Density density)
  {
    const ThemeTokens &t = tokens(theme);
    // 树/列表行高走 padding；表行高走 verticalHeader（applyDensityToViewTree），
    // 不给 QTableView::item 加 padding 以免平移单元格内嵌件。
    return metricStyleSheet(QStringLiteral(
               "QAbstractItemView { alternate-background-color: %1; }"
               "QTreeView::item, QListView::item { padding: %2px {spacing.xs}px; }"
               "QAbstractItemView::item:hover { background: %1; }"
               "QAbstractItemView::item:selected { background: %3; color: %4; }"))
        .arg(qssHex(t.surfaceAltRaised))
        .arg(itemViewPaddingY(density))
        .arg(qssHex(t.primary))
        .arg(qssHex(t.onPrimary));
  }

  Density currentDensity() { return densityRef(); }

  Density densityFromSettings()
  {
    // 读自由、写克制（同 theme 口径）。缺省 comfort。
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    return s.value(QStringLiteral("ui/density")).toString() ==
                   QLatin1String("compact")
               ? Density::Compact
               : Density::Comfort;
  }

  void writeDensityToSettings(Density density)
  {
    QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
    s.setValue(QStringLiteral("ui/density"),
               density == Density::Compact ? QStringLiteral("compact")
                                           : QStringLiteral("comfort"));
  }

  int itemViewPaddingY(Density density)
  {
    return density == Density::Compact ? 1 : 3;
  }

  int tableRowHeight(Density density)
  {
    return density == Density::Compact ? 20 : 26;
  }

  void applyDensity(Density density)
  {
    densityRef() = density;
    detail::installQlementineStyle(themeRef(), density);
    QApplication::setPalette(palette(themeRef()));
    QApplication::setFont(bodyFont());
    qApp->setStyleSheet(QString());
    ThemedStyleSheetRelay::instance()->reapplyAll();
    detail::reapplyWidgetRoles();
    refreshItemViewPalettes(themeRef());
    refreshItemTextColors();
  }

  void applyDensityToViewTree(QWidget *root, Density density)
  {
    if (!root)
      return;
    const int rowH = tableRowHeight(density);
    const auto tables = root->findChildren<QTableView *>();
    for (QTableView *table : tables)
      if (QHeaderView *vh = table->verticalHeader())
      {
        // compact 档可低于样式缺省最小节高（21 左右）——密度是显式用户
        // 选择，最小值跟随下压，不回升到样式缺省。
        if (rowH < vh->minimumSectionSize())
          vh->setMinimumSectionSize(rowH);
        vh->setDefaultSectionSize(rowH);
      }
  }

  QString mutedCaptionStyleSheet(Theme theme)
  {
    return metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt;")).arg(qssHex(tokens(theme).textMuted));
  }

  QString sectionTitleStyleSheet(Theme theme)
  {
    return metricStyleSheet(QStringLiteral("font-size: {typography.title}pt; font-weight: 600; color: %1;"))
        .arg(qssHex(tokens(theme).text));
  }

  void applyThemedStyleSheet(QWidget *widget,
                             const std::function<QString()> &builder)
  {
    if (!widget || !builder)
      return;
    ThemedStyleSheetRelay::instance()->registerWidget(widget, builder);
  }

  void pinRenderEnvironment()
  {
    // 渲染回归（TODOS P1）：跨平台噪点 = 字体替换 + 平台样式 + palette 差异。
    // 与应用同一条路径钉死（Fusion + 主题 palette + vendor 字体）。缺省浅色
    // ——截图基线是浅色；暗色用例自行 applyDarkTheme 后再钉一次。
    applyLightTheme();
  }

  QString dockingStyleSheet(Theme theme)
  {
    const auto &t = tokens(theme);
    return QStringLiteral(
               "ads--CDockContainerWidget { background: %1; }"
               "ads--CDockSplitter::handle { background: %2; }"
               "ads--CDockAreaWidget { background: %3; border: none; }"
               "ads--CDockAreaTitleBar { background: %3; border: none; min-height: 32px; }"
               "ads--CDockAreaTabBar { background: %3; }"
               "ads--CDockWidgetTab { background: %3; border: none; border-right: 1px solid %2;"
               " padding: 0 %7px; min-height: 31px; max-height: 31px; }"
               "ads--CDockWidgetTab[activeTab=\"true\"] { background: %1;"
               " border-top: 2px solid %4; }"
               "ads--CDockWidgetTab QLabel { color: %5; }"
               "ads--CDockWidgetTab[activeTab=\"true\"] QLabel { color: %6; }"
               "ads--CDockWidgetTab[focused=\"true\"] { border-top-color: %4; }"
               "ads--CDockWidget { background: %1; border: none; }"
               "QScrollArea#dockWidgetScrollArea { padding: 0px; border: none; background: %1; }"
               "ads--CFloatingDockContainer { background: %1; }")
        .arg(t.surface.name(), t.border.name(), t.surfaceAlt.name(), t.primary.name(),
             t.textMuted.name(), t.text.name())
        .arg(t.spacingSm);
  }

  void applyDockingStyleSheet(QWidget *dockManager, Theme theme)
  {
    if (!dockManager)
      return;
    const QString css = dockingStyleSheet(theme);
    if (dockManager->styleSheet() != css)
      dockManager->setStyleSheet(css);
  }
} // namespace PaleoTheme

namespace PaleoTheme {
QColor sectionHorizonColor(const QString &name) {
  static const QColor colors[]={QColor(QStringLiteral("#C83C32")),QColor(QStringLiteral("#A27800")),
    QColor(QStringLiteral("#18796B")),QColor(QStringLiteral("#744D9B")),
    QColor(QStringLiteral("#285EAA")),QColor(QStringLiteral("#8B5839"))};
  quint32 hash=2166136261u;
  // Stable across sessions, unlike a process-randomized qHash or result order.
  for(const auto c:name.trimmed().toUpper()){hash^=c.unicode();hash*=16777619u;}
  return colors[hash%6];
}
QColor cyclePolarityColor(int direction) {
  if (direction > 0) return hx("#F2A7B6");
  if (direction < 0) return hx("#4A86B8");
  return hx("#DBE3E7");
}
QColor cycleStrokeColor(bool selected) {
  return selected ? hx("#13769F") : hx("#839BA6");
}
QColor crosswellDraftColor(const QString &level) {
  return level == QLatin1String("L3") ? hx("#9B2C34") : hx("#BD4147");
}
QColor dashboardSeriesColor(int index)
{
  static const QColor kSeries[] = {
      QColor(QStringLiteral("#1B73D0")), // 0: 测井/主蓝
      QColor(QStringLiteral("#0D9488")), // 1: 井位/测区青绿
      QColor(QStringLiteral("#7C3AED")), // 2: 资料资产/分层靛紫
      QColor(QStringLiteral("#059669")), // 3: 古地理成果翠绿
      QColor(QStringLiteral("#D97706")), // 4: 层位/工作流琥珀
      QColor(QStringLiteral("#E11D48")), // 5: 断层玫瑰红
      QColor(QStringLiteral("#2563EB")), // 6: 沉积相钴蓝
      QColor(QStringLiteral("#4F46E5")), // 7: 地震体靛蓝
  };
  const int n = static_cast<int>(std::size(kSeries));
  return kSeries[((index % n) + n) % n];
}

QColor crosswellManualColor() {
  return hx("#3D7E89");
}
}

// Graph-specific presentation, approved by the 2026-10-24 visual correction.
namespace PaleoTheme {
QColor graphColor(int category) {
  static const QColor colors[] = {hx("#ED7F89"), hx("#9B87CD"), hx("#63CBA8"),
                           hx("#F2B94B"), hx("#5ABDD2"), hx("#ECA06C")};
  return colors[qBound(0, category, 5)];
}
QColor graphInkColor() { return hx("#1F2937"); }
QColor graphCanvasColor() {
  return currentTheme() == Theme::Dark ? hx("#1B212A") : hx("#FBFCFE");
}
QString graphSurfaceStyleSheet() {
  const auto &t = tokens();
  return QStringLiteral(
      "#dataGraphToolBar { background: %1; border: none; }"
      "#dataGraphToolBar QComboBox, #dataGraphToolBar QSpinBox { background: %1; border: 1px solid %2; border-radius: 8px; padding: 6px 10px; }"
      "#dataGraphToolBar QComboBox::drop-down { border: none; background: transparent; width: 20px; }"
      "#dataGraphToolBar QLineEdit { background: %1; border: 1px solid %2; border-radius: 10px; padding: 8px 12px; }"
      "#dataGraphToolBar QToolButton, #dataGraphZoomControls QToolButton { border: none; border-radius: 8px; padding: 7px; background: transparent; }"
      "#dataGraphToolBar QToolButton:hover, #dataGraphZoomControls QToolButton:hover { background: %3; }"
      "QFrame#dataGraphDetailsPanel, QFrame#dataGraphRelationsPanel, #dataGraphZoomControls, #dataGraphSummary { background: %1; border: 1px solid %2; border-radius: 12px; }"
      "#dataGraphSummary { padding: 10px 16px; color: %4; }"
      "#dataGraphNodeDetails, #dataGraphRelations { border: none; background: transparent; }"
      "#dataGraphRelations QHeaderView::section { background: %1; border: none; border-bottom: 1px solid %2; padding: 8px 4px; color: %4; }"
      "#dataGraphDetailsPanel QPushButton, #dataGraphRelationsPanel QPushButton { border: 1px solid %2; border-radius: 8px; padding: 8px; background: %1; }"
      "#dataGraphDetailsPanel QPushButton:hover, #dataGraphRelationsPanel QPushButton:hover { background: %3; }"
      "#dataGraphDetailsPanel QToolButton, #dataGraphRelationsPanel QToolButton { border: none; background: transparent; padding: 4px; color: %4; }"
      "#dataGraphDetailsPanel QLabel, #dataGraphRelationsPanel QLabel { background: transparent; border: none; }"
      "#dataGraphRelationsPanel QScrollBar:vertical, #dataGraphDetailsPanel QScrollBar:vertical { background: transparent; width: 6px; margin: 0px; }"
      "#dataGraphRelationsPanel QScrollBar::handle:vertical, #dataGraphDetailsPanel QScrollBar::handle:vertical { background: %4; min-height: 24px; border-radius: 3px; }"
      "#dataGraphRelationsPanel QScrollBar::add-line:vertical, #dataGraphRelationsPanel QScrollBar::sub-line:vertical, #dataGraphDetailsPanel QScrollBar::add-line:vertical, #dataGraphDetailsPanel QScrollBar::sub-line:vertical { height: 0px; border: none; }"
      "#dataGraphRelationsPanel QScrollBar::add-page:vertical, #dataGraphRelationsPanel QScrollBar::sub-page:vertical, #dataGraphDetailsPanel QScrollBar::add-page:vertical, #dataGraphDetailsPanel QScrollBar::sub-page:vertical { background: transparent; }")
      .arg(t.surface.name(), t.border.name(), t.surfaceAlt.name(), t.textMuted.name());
}

void styleCompactBorderedButton(QWidget *button, bool pill, bool tightPadding) {
  if (!button) return;
  applyThemedStyleSheet(button, [pill, tightPadding] {
    const auto &t = tokens();
    const QString radius = pill ? QString::number(chipRadius(bodyFont(t.labelPt)))
                                : QStringLiteral("{rounded.sm}");
    const QString pad = tightPadding ? QStringLiteral("{spacing.xs}px {spacing.xs}px")
                                     : QStringLiteral("{spacing.xs}px {spacing.sm}px");
    const QString bg = (pill ? t.surfaceAlt : t.surface).name().toUpper();
    return metricStyleSheet(
        QStringLiteral(
            "QAbstractButton { background: %1; color: %2; border: 1px solid %3;"
            " border-radius: %4px; font-size: {typography.label}pt;"
            " padding: %5; min-height: 0; }"
            "QAbstractButton:hover { background: %6; border-color: %3; }"
            "QAbstractButton:checked { background: %7; color: %8;"
            " border-color: %7; font-weight: 600; }"
            "QAbstractButton:disabled { color: %9; background: %10; }")
            .arg(bg, t.text.name().toUpper(), t.border.name().toUpper(), radius, pad,
                 t.surfaceAltRaised.name().toUpper(), t.primary.name().toUpper(),
                 t.onPrimary.name().toUpper(), t.textMuted.name().toUpper(),
                 t.surfaceAlt.name().toUpper()));
  });
}

void styleCardFrame(QWidget *card, const QString &objectName) {
  if (!card) return;
  applyThemedStyleSheet(card, [objectName] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
        "QFrame#%1 { background: %2; border: 1px solid %3; border-radius: {rounded.md}px; }"))
        .arg(objectName, t.surface.name().toUpper(), t.border.name().toUpper());
  });
}

void styleSegmentedTabBar(QWidget *bar, const QString &objectName) {
  if (!bar) return;
  applyThemedStyleSheet(bar, [objectName] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
        "QWidget#%1 { background: %2; border-radius: {rounded.sm}px; }"
        "QWidget#%1 QPushButton { background: transparent; color: %3;"
        " border: 1px solid transparent; border-radius: {rounded.sm}px;"
        " font-size: {typography.label}pt; padding: {spacing.xs}px 0; min-height: 0; }"
        "QWidget#%1 QPushButton:hover { background: %4; color: %5; }"
        "QWidget#%1 QPushButton:checked { background: %6; color: %5;"
        " border: 1px solid %7; font-weight: 600; }"))
        .arg(objectName, t.surfaceAlt.name().toUpper(), t.textMuted.name().toUpper(),
             t.surfaceAltRaised.name().toUpper(), t.text.name().toUpper(),
             t.surface.name().toUpper(), t.border.name().toUpper());
  });
}

void styleSubtleHoverSplitter(QWidget *splitter, const QString &objectName) {
  if (!splitter) return;
  applyThemedStyleSheet(splitter, [objectName] {
    const auto &tk = tokens();
    return QStringLiteral(
               "QSplitter#%1::handle { background: transparent; }"
               "QSplitter#%1::handle:hover { background: %2; }")
        .arg(objectName, tk.primary.name());
  });
}

void styleInteractionBanner(QWidget *banner,
                            const QString &bannerObjectName,
                            const QString &stopObjectName) {
  if (!banner) return;
  applyThemedStyleSheet(banner, [bannerObjectName, stopObjectName] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
        "QWidget#%1 { background: %2; border: 1px solid %3; border-radius: {rounded.sm}px; }"
        "QToolButton#%4 { background: %2; color: %5; border: 1px solid %3;"
        " border-radius: {rounded.sm}px; padding: {spacing.xs}px {spacing.sm}px; min-height: 0; }"
        "QToolButton#%4:hover { background: %6; }"))
        .arg(bannerObjectName, t.surface.name().toUpper(), t.border.name().toUpper(),
             stopObjectName, t.text.name().toUpper(), t.surfaceAltRaised.name().toUpper());
  });
}

void styleDropZoneOverlay(QWidget *overlay) {
  if (!overlay) return;
  applyThemedStyleSheet(overlay, [] {
    const auto &t = tokens();
    QColor fill = t.primary;
    fill.setAlpha(58);
    return metricStyleSheet(QStringLiteral(
        "QLabel { background: %1; border: 2px solid %2;"
        " border-radius: {rounded.sm}px; color: %3;"
        " font-weight: 600; font-size: {typography.body}pt; }"))
        .arg(fill.name(QColor::HexArgb), t.primary.name(), t.text.name());
  });
}

void setCapsuleKind(QLabel *label, CapsuleKind kind) {
  if (!label) return;
  label->setProperty("capsuleKind", static_cast<int>(kind));
  applyThemedStyleSheet(label, [kind] { return capsuleStyleSheet(kind); });
}

void styleDashboardScrollArea(QScrollArea *scroll, QWidget *body) {
  if (scroll) {
    applyThemedStyleSheet(scroll, [] {
      const auto &t = tokens();
      return QStringLiteral(
                 "QScrollArea#dashboardScroll, QScrollArea#dashboardScroll > QWidget,"
                 " QWidget#dashboardBody { background: %1; border: none; }")
          .arg(t.surfaceAlt.name());
    });
  }
  if (body) styleSurfaceContainer(body, SurfaceRole::SurfaceAlt);
}

void styleDashboardHeroCard(QWidget *card, const QString &objectName) {
  if (!card) return;
  applyThemedStyleSheet(card, [objectName] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
               "QFrame#%1 { background: %2; border: 1px solid %3; "
               "border-top: 3px solid %4; border-radius: {rounded.md}px; }"))
        .arg(objectName, t.surface.name(), t.border.name(), t.primary.name());
  });
}

void styleDashboardCard(QWidget *card, bool clickable) {
  if (!card) return;
  card->setProperty("dashboardCard", true);
  card->setProperty("dashboardClickable", clickable);
  applyThemedStyleSheet(card, [clickable] {
    const auto &t = tokens();
    if (!clickable) {
      return metricStyleSheet(QStringLiteral(
                 "QFrame[dashboardCard=\"true\"] { background: %1; border: 1px solid %2; "
                 "border-radius: {rounded.md}px; }"))
          .arg(t.surface.name(), t.border.name());
    }
    return metricStyleSheet(QStringLiteral(
               "QFrame[dashboardClickable=\"true\"] { background: %1; border: 1px solid %2; "
               "border-radius: {rounded.md}px; }"
               "QFrame[dashboardClickable=\"true\"]:hover { background: %3; border-color: %4; }"))
        .arg(t.surface.name(), t.border.name(), t.surfaceAltRaised.name(), t.primary.name());
  });
}

void styleDashboardProgressBar(QProgressBar *bar) {
  if (!bar) return;
  applyThemedStyleSheet(bar, [] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
               "QProgressBar { border: none; background: %1; border-radius: {rounded.sm}px; }"
               "QProgressBar::chunk { background: %2; border-radius: {rounded.sm}px; }"))
        .arg(t.surfaceAlt.name(), t.success.name());
  });
}

void styleDashboardTitle(QLabel *label, bool hero) {
  if (!label) return;
  applyThemedStyleSheet(label, [hero] {
    const auto &t = tokens();
    if (!hero) return sectionTitleStyleSheet();
    return metricStyleSheet(QStringLiteral(
               "color: %1; font-size: {typography.display}pt; font-weight: 600;"))
        .arg(t.text.name());
  });
}

void styleDashboardActionTile(QAbstractButton *button) {
  if (!button) return;
  applyThemedStyleSheet(button, [] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
               "QAbstractButton { background: %1; color: %2; border: 1px solid %3; "
               "border-radius: {rounded.sm}px; padding: {spacing.sm}px {spacing.md}px; "
               "text-align: left; font-weight: 500; }"
               "QAbstractButton:hover { background: %4; border-color: %5; color: %2; }"
               "QAbstractButton:disabled { color: %6; border-color: %3; background: %7; }"))
        .arg(t.surfaceAlt.name(), t.text.name(), t.border.name(),
             t.surfaceAltRaised.name(), t.primary.name(), t.textMuted.name(), t.surface.name());
  });
}

void styleDashboardEmptyCard(QWidget *card, const QString &objectName) {
  if (!card) return;
  applyThemedStyleSheet(card, [objectName] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
               "QFrame#%1 { background: %2; border: 1px dashed %3; "
               "border-radius: {rounded.md}px; }"))
        .arg(objectName, t.surface.name(), t.border.name());
  });
}

void styleStatusBar(QStatusBar *bar) {
  if (!bar) return;
  bar->setFixedHeight(26);
  bar->setContentsMargins(0, 0, 0, 0);
  applyThemedStyleSheet(bar, [] {
    const auto &t = tokens();
    return metricStyleSheet(QStringLiteral(
               "QStatusBar { background: %1; border-top: 1px solid %2; color: %3; "
               "font-size: {typography.body}pt; font-weight: 400; "
               "padding-left: {spacing.sm}px; padding-right: {spacing.sm}px; }"
               "QStatusBar::item { border: none; margin: 0px; padding: 0px; }"
               "QStatusBar QLabel { color: %4; background: transparent; border: none; "
               "font-size: {typography.body}pt; font-weight: 400; "
               "padding: 0px {spacing.xs}px; margin: 0px; }"
               "QStatusBar QLabel[statusRole=\"muted\"] { color: %3; }"
               "QStatusBar QToolButton, QStatusBar QPushButton { color: %4; background: transparent; "
               "border: 1px solid transparent; border-radius: {rounded.sm}px; "
               "font-size: {typography.body}pt; font-weight: 400; "
               "padding: 0px {spacing.xs}px; margin: 0px; }"
               "QStatusBar QToolButton:hover, QStatusBar QPushButton:hover { "
               "background: %5; border-color: %2; }"
               "QStatusBar QToolButton:disabled, QStatusBar QPushButton:disabled { color: %6; }"
               "QStatusBar QToolButton[popupMode=\"1\"] { padding-right: 14px; }"
               "QStatusBar QToolButton::menu-button { border: none; width: 12px; }"
               "QStatusBar QToolButton[statusTone=\"muted\"] { color: %3; }"
               "QStatusBar QToolButton[statusTone=\"warning\"] { color: %7; font-weight: 500; }"
               "QStatusBar QToolButton[statusTone=\"warning\"]:hover { "
               "background: %8; border-color: %9; }"
               "QStatusBar QFrame[statusSeparator=\"true\"] { background: %2; border: none; "
               "min-width: 1px; max-width: 1px; min-height: 12px; max-height: 12px; "
               "margin: 0px {spacing.xs}px; }"
               "QStatusBar QProgressBar { border: none; background: %10; border-radius: 3px; "
               "min-height: 6px; max-height: 6px; margin: 0px {spacing.xs}px; }"
               "QStatusBar QProgressBar::chunk { background: %11; border-radius: 3px; }"))
        .arg(t.surface.name(), t.border.name(), t.textMuted.name(), t.text.name(),
             t.surfaceAltRaised.name(), t.textDisabled.name(), t.warningText.name(),
             t.warningBg.name(), t.warning.name(), t.surfaceAlt.name(), t.primary.name());
  });
}
}
