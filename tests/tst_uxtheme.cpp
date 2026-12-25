#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QGroupBox>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QRawFont>
#include <QSignalSpy>
#include <QGridLayout>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTextLayout>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QScopeGuard>
#include <QPainter>
#include <QPalette>
#include <QSettings>
#include <QTemporaryDir>
#include <QStyle>
#include <QStyleFactory>
#include <QHeaderView>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWidget>

#include "../src/ui/paleotheme.h"
#include "../src/ui/paleoribbon.h"
#include "../src/ui/paleostartupscreen.h"
#include "../src/ui/layers/layertreepanel.h"
#include <SARibbon.h>
#include <qgslayertreeview.h>
#include "../src/ui/paleoviewport.h"
#include "../src/ui/pages/pageshared.h"
#include "../src/ui/paleoemptystate.h"
#include "../src/ui/paleoicons.h"
#include <QTreeWidget>
#include <QListWidget>
#include "../src/ui/datapreview/previewhistogramwidget.h"
#include "../src/ui/datapreview/previewprofilepanel.h"
#include "../src/ui/seismic3d/seismic3dfallback.h"
#include "../src/ui/wellcomposite/hiddentrackbar.h"

// wave3/ux-consistency T32 — DESIGN.md token 的代码出口（PaleoTheme）契约：
// vendor 字体注册、mono/正文字体、2px #1B73D0 焦点环、状态胶囊 token、
// 渲染回归稳定化（字体 + Fusion 钉死 + 同帧两次渲染逐字节一致）。
class TestUxTheme : public QObject
{
  Q_OBJECT

  private slots:
    void initTestCase()
    {
      QVERIFY2(PaleoTheme::ensureApplicationFonts(), "vendored fonts must register");
    }

    void contextMenuTextRemainsVisibleUnderRibbonTheme()
    {
      PaleoRibbon::prepareLibrary();
      SARibbonMainWindow host;
      LayerTreePanel panel(nullptr, nullptr, nullptr, &host);
      auto *popup = panel.treeView()->findChild<QMenu *>();
      QVERIFY(popup);
      QMenu &menu = *popup;
      auto *normal = new QAction(QStringLiteral("图层属性 / Layer properties"), &menu);
      auto *disabled = new QAction(QStringLiteral("不可用 / Unavailable"), &menu);
      disabled->setEnabled(false);
      // Keep the samples visible when a high-DPI screen makes the real menu scroll.
      menu.insertAction(menu.actions().first(), disabled);
      menu.insertAction(disabled, normal);
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark,
                               PaleoTheme::Theme::Light})
      {
        PaleoTheme::applyTheme(theme);
        PaleoRibbon::applyTheme(&host, PaleoTheme::shellStyleSheet());
        menu.show();
        QTest::qWait(10);
        const auto image = menu.grab().toImage().scaled(menu.size())
                               .convertToFormat(QImage::Format_RGB32);
        if (!qEnvironmentVariableIsEmpty("PALEO_MENU_CAPTURE"))
        {
          image.save(qEnvironmentVariable("PALEO_MENU_CAPTURE") +
                     (theme == PaleoTheme::Theme::Light ? "-light.png" : "-dark.png"));
        }
        const auto &t = PaleoTheme::tokens();
        for (auto *action : {normal, disabled})
        {
          const auto rect = menu.actionGeometry(action).adjusted(30, 3, -12, -3);
          QVERIFY(image.rect().contains(rect));
          const QColor expected = action->isEnabled() ? t.text : t.textDisabled;
          int ink = 0;
          for (int y = rect.top(); y <= rect.bottom(); ++y)
            for (int x = rect.left(); x <= rect.right(); ++x)
            {
              const auto color = image.pixelColor(x, y);
              if (std::abs(color.red() - expected.red()) < 30 &&
                  std::abs(color.green() - expected.green()) < 30 &&
                  std::abs(color.blue() - expected.blue()) < 30)
                ++ink;
            }
          QVERIFY2(ink > 30, qPrintable(QStringLiteral("Menu text missing: %1 (%2 pixels)")
                                           .arg(action->text()).arg(ink)));
        }
        menu.hide();
      }
    }

    void startupScreenShowsStageWithoutOtherWindowsOrClickDismissal()
    {
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark})
      {
        PaleoTheme::applyTheme(theme);
        PaleoStartupScreen screen;
        screen.setStage(QStringLiteral("正在加载地图引擎与工作区…"));
        screen.show();
        QTest::qWait(10);
        for (QWidget *window : QApplication::topLevelWidgets())
          if (window->isVisible())
            QCOMPARE(window, &screen);
        auto *stage = screen.findChild<QLabel *>(QStringLiteral("startupStage"));
        auto *progress = screen.findChild<QProgressBar *>(QStringLiteral("startupProgress"));
        auto *title = screen.findChild<QLabel *>(QStringLiteral("startupTitle"));
        QVERIFY(stage && progress && title);
        QCOMPARE(screen.windowType(), Qt::SplashScreen);
        QCOMPARE(progress->minimum(), 0);
        QCOMPARE(progress->maximum(), 0);
        QVERIFY(!progress->isTextVisible());
        QVERIFY(screen.rect().contains(stage->geometry()));
        QVERIFY(title->width() >= title->fontMetrics().horizontalAdvance(title->text()));
        QTest::mouseClick(&screen, Qt::LeftButton);
        QVERIFY(screen.isVisible());
        screen.setStage(QStringLiteral("正在准备工作界面…"));
        QCOMPARE(stage->text(), QStringLiteral("正在准备工作界面…"));
        QCOMPARE(stage->textFormat(), Qt::PlainText);
        const auto image = screen.grab().toImage();
        QCOMPARE(image.pixelColor(6, 6), PaleoTheme::tokens().surface);
        if (!qEnvironmentVariableIsEmpty("PALEO_STARTUP_SCREEN_CAPTURE"))
          image.save(qEnvironmentVariable("PALEO_STARTUP_SCREEN_CAPTURE") +
                     (theme == PaleoTheme::Theme::Light ? "-light.png" : "-dark.png"));
        screen.close();
        QVERIFY(!screen.isVisible());
      }
      PaleoTheme::applyLightTheme();
    }

    void previewChartsAndFallbackFollowLiveTheme()
    {
      PreviewHistogramWidget histogram(false);
      histogram.resize(640, 340);
      PreviewProfilePanel profile;
      profile.resize(640, 340);
      auto *chart = profile.findChild<QWidget *>("profileChart");
      QVERIFY(chart);
      seismic::Seismic3DFallbackWidget fallback;
      fallback.resize(1000, 400);
      histogram.show();
      profile.show();
      fallback.show();
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark,
                               PaleoTheme::Theme::Light})
      {
        PaleoTheme::applyTheme(theme);
        const auto &t = PaleoTheme::tokens();
        QTRY_COMPARE(histogram.grab().toImage().pixelColor(1, 200), t.surface);
        QTRY_COMPARE(chart->grab().toImage().pixelColor(1, 100), t.surface);
        QTRY_COMPARE(fallback.grab().toImage().pixelColor(1, 100), t.surfaceAlt);
      }
    }

    void hiddenTrackCapsulesRenderRoundedAcrossThemes()
    {
      WellComposite::HiddenTrackBar bar;
      WellComposite::TrackSpec track;
      track.title = QStringLiteral("GR");
      track.visible = false;
      bar.setTracks({track});
      bar.resize(240, 60);
      bar.show();
      auto *chip = bar.findChild<QToolButton *>();
      QVERIFY(chip);
      QSignalSpy restoreSpy(&bar, &WellComposite::HiddenTrackBar::trackRestoreRequested);
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark,
                               PaleoTheme::Theme::Light})
      {
        PaleoTheme::applyTheme(theme);
        const auto &t = PaleoTheme::tokens();
        QTRY_COMPARE(bar.grab().toImage().pixelColor(1, bar.height() / 2), t.surfaceAlt);
        const auto image = bar.grab().toImage();
        const auto origin = chip->mapTo(&bar, QPoint(0, 0));
        // A 9999px QSS radius renders a rectangular border in Qt. The true
        // capsule leaves its corner showing the surrounding bar instead.
        QCOMPARE(image.pixelColor(origin), t.surfaceAlt);
        QCOMPARE(image.pixelColor(origin + QPoint(chip->width() / 2, 2)), t.surface);
      }
      QCOMPARE(restoreSpy.count(), 0);
    }

    void designGeometryTemplatesAndStableDataColor()
    {
      QCOMPARE(PaleoTheme::tokens().spacingXs, 4);
      QCOMPARE(PaleoTheme::tokens().spacingSm, 8);
      QCOMPARE(PaleoTheme::tokens().spacingMd, 16);
      QCOMPARE(PaleoTheme::tokens().radiusSm, 4);
      QCOMPARE(PaleoTheme::tokens().radiusMd, 8);
      QCOMPARE(PaleoTheme::metricStyleSheet(QStringLiteral(
          "padding: {spacing.xs}px {spacing.sm}px; border-radius: {rounded.md}px;"
          " font-size: {typography.label}pt;")), QStringLiteral(
          "padding: 4px 8px; border-radius: 8px; font-size: 8pt;"));
      PreviewProfilePanel profile;
      const QColor dataColor(QStringLiteral("#7B1FA2"));
      profile.setProfiles({{QStringLiteral("domain series"), dataColor,
                           {{0, 1, true}, {10, 2, true}}, {}, {}}});
      PaleoTheme::applyDarkTheme();
      QCOMPARE(PaleoTheme::dataHaloColor(dataColor), PaleoTheme::tokens().text);
      QCOMPARE(profile.series().first().color, dataColor);
      PaleoTheme::applyLightTheme();
      QVERIFY(!PaleoTheme::dataHaloColor(dataColor).isValid());
      QCOMPARE(profile.series().first().color, dataColor);
    }

    void nativeRowCapsulesFitBothDensitiesAcrossThemes()
    {
      QWidget root;
      auto *layout = new QVBoxLayout(&root);
      auto *table = new QTableWidget(4, 1, &root);
      layout->addWidget(table);
      const QList<PaleoTheme::CapsuleKind> kinds{PaleoTheme::CapsuleKind::Success,
          PaleoTheme::CapsuleKind::Warning, PaleoTheme::CapsuleKind::Error,
          PaleoTheme::CapsuleKind::Neutral};
      for (int row = 0; row < kinds.size(); ++row)
      {
        auto *cell = new QWidget(table);
        auto *rowLayout = new QHBoxLayout(cell);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->addWidget(PaleoTheme::capsuleLabel(QStringLiteral("状态文字"), kinds[row], cell, true));
        table->setCellWidget(row, 0, cell);
      }
      root.resize(400, 200);
      root.show();
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark})
      {
        PaleoTheme::applyTheme(theme);
        for (const auto density : {PaleoTheme::Density::Comfort, PaleoTheme::Density::Compact})
        {
          PaleoTheme::applyDensityToViewTree(&root, density);
          table->doItemsLayout();
          QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
          QTest::qWait(10);
          for (int row = 0; row < kinds.size(); ++row)
          {
            QWidget *cell = table->cellWidget(row, 0);
            auto *label = cell ? cell->findChild<QLabel *>("statusCapsule") : nullptr;
            QVERIFY(label);
            QCOMPARE(table->rowHeight(row), PaleoTheme::tableRowHeight(density));
            QVERIFY2(label->minimumSizeHint().height() <= label->height(),
                     qPrintable(QStringLiteral("capsule needs %1px but native row provides %2px (cell=%3px, row=%4)")
                         .arg(label->minimumSizeHint().height()).arg(label->height())
                         .arg(cell->height()).arg(row)));
          }
        }
      }
      PaleoTheme::applyLightTheme();
    }

    // ---- goal/ui-experience-polish：密度切换与条目视图统一 QSS ----

    // 密度：设置往返守恒 + 活体 builder 随 applyDensity 重算档位。
    void densityRoundTripAndLiveRelayout()
    {
      QCOMPARE(PaleoTheme::densityFromSettings(), PaleoTheme::Density::Comfort);
      QCOMPARE(PaleoTheme::itemViewPaddingY(PaleoTheme::Density::Comfort), 3);
      QCOMPARE(PaleoTheme::itemViewPaddingY(PaleoTheme::Density::Compact), 1);
      QCOMPARE(PaleoTheme::tableRowHeight(PaleoTheme::Density::Comfort), 26);
      QCOMPARE(PaleoTheme::tableRowHeight(PaleoTheme::Density::Compact), 20);

      QWidget host;
      PaleoTheme::applyThemedStyleSheet(
          &host, [] { return PaleoTheme::itemViewStyleSheet(); });
      QVERIFY(host.styleSheet().contains(QStringLiteral("padding: 3px")));
      PaleoTheme::applyDensity(PaleoTheme::Density::Compact);
      QCOMPARE(PaleoTheme::currentDensity(), PaleoTheme::Density::Compact);
      QVERIFY(host.styleSheet().contains(QStringLiteral("padding: 1px")));
      PaleoTheme::applyDensity(PaleoTheme::Density::Comfort);
      QVERIFY(host.styleSheet().contains(QStringLiteral("padding: 3px")));
    }

    // 条目视图三件套：选中（primary 一致化）/hover/斑马纹双主题 token。
    void itemViewSheetUnifiesSelectionHoverZebra()
    {
      const QString light =
          PaleoTheme::itemViewStyleSheet(PaleoTheme::Theme::Light);
      QVERIFY(light.contains(QStringLiteral("alternate-background-color: #EDF1F5")));
      QVERIFY(light.contains(QStringLiteral("::item:hover { background: #EDF1F5; }")));
      QVERIFY(light.contains(
          QStringLiteral("::item:selected { background: #1B73D0; color: #FFFFFF; }")));
      const QString dark = PaleoTheme::itemViewStyleSheet(PaleoTheme::Theme::Dark);
      QVERIFY(dark.contains(QStringLiteral("::item:hover { background: #2A313B; }")));
      QVERIFY(dark.contains(
          QStringLiteral("::item:selected { background: #1B73D0; color: #FFFFFF; }")));
      QVERIFY(dark.contains(QStringLiteral("alternate-background-color: #2A313B")));
    }

    // 表行高密度落档：applyDensityToViewTree 扫 QTableView 族。
    void densityAppliesRowHeightsToTables()
    {
      QWidget host;
      auto *lay = new QVBoxLayout(&host);
      auto *table = new QTableWidget(&host);
      lay->addWidget(table);
      PaleoTheme::applyDensityToViewTree(&host, PaleoTheme::Density::Compact);
      QCOMPARE(table->verticalHeader()->defaultSectionSize(), 20);
      PaleoTheme::applyDensityToViewTree(&host, PaleoTheme::Density::Comfort);
      QCOMPARE(table->verticalHeader()->defaultSectionSize(), 26);
    }

    void narrowEmptyStatesAndLiveCaptions()
    {
      PaleoTheme::applyLightTheme();
      QWidget host;
      host.resize(220, 180);
      PaleoEmptyStateLabel empty(QStringLiteral("图层树为空，请先导入数据后再选择编图层位。"), &host);
      host.show();
      QTest::qWait(10);
      QVERIFY(host.rect().contains(empty.geometry()));
      empty.setDetailText(QStringLiteral("找不到源文件，请在数据管理中重新定位文件，再重试当前操作。"));
      QVERIFY(host.rect().contains(empty.geometry()));
      host.resize(160, 180);
      QTest::qWait(10);
      QVERIFY(host.rect().contains(empty.geometry()));
      auto *caption = paleo::pagesinternal::caption(QStringLiteral("时间残差"), &host);
      QVERIFY(caption->styleSheet().isEmpty());
      QCOMPARE(caption->font().pointSize(), PaleoTheme::tokens().labelPt);
      const QColor lightColor = caption->palette().color(QPalette::Active, QPalette::WindowText);
      PaleoTheme::applyDarkTheme();
      const QColor darkColor = caption->palette().color(QPalette::Active, QPalette::WindowText);
      QVERIFY(darkColor != lightColor);
      QCOMPARE(darkColor, PaleoTheme::tokens().textMuted);
      PaleoTheme::applyLightTheme();
    }

    void existingIndependentDialogFollowsThemeWithoutLosingInput()
    {
      PaleoTheme::applyLightTheme();
      QDialog dialog;
      auto *layout = new QVBoxLayout(&dialog);
      auto *input = new QLineEdit(QStringLiteral("保留参数"), &dialog);
      auto *combo = new QComboBox(&dialog);
      combo->addItems({QStringLiteral("选项一"), QStringLiteral("选项二")});
      combo->setCurrentIndex(1);
      auto *button = new QPushButton(QStringLiteral("应用"), &dialog);
      button->setAutoDefault(false);
      button->setDefault(false);
      auto *tool = new QToolButton(&dialog);
      tool->setText(QStringLiteral("撤销"));
      PaleoTheme::styleToolButton(tool);
      layout->addWidget(input);
      layout->addWidget(combo);
      layout->addWidget(button);
      layout->addWidget(tool);
      dialog.show();
      const auto buttonBg = [button] { return button->grab().toImage().pixelColor(5, 5); };
      const auto dialogBg = [&dialog] { return dialog.grab().toImage().pixelColor(2, 2); };
      QTRY_COMPARE(buttonBg(), PaleoTheme::tokens().surfaceAlt);
      QTRY_COMPARE(dialogBg(), PaleoTheme::tokens().surface);
      PaleoTheme::applyDarkTheme();
      QTRY_COMPARE(buttonBg(), PaleoTheme::tokens().surfaceAlt);
      QTRY_COMPARE(dialogBg(), PaleoTheme::tokens().surface);
      QCOMPARE(input->text(), QStringLiteral("保留参数"));
      QCOMPARE(combo->currentIndex(), 1);
      QCOMPARE(tool->font().pointSize(), PaleoTheme::kBodyPt);
      tool->setEnabled(false);
      tool->ensurePolished();
      QCOMPARE(tool->palette().color(QPalette::Disabled, QPalette::ButtonText),
               PaleoTheme::tokens().textDisabled);
      PaleoTheme::applyLightTheme();
      QTRY_COMPARE(buttonBg(), PaleoTheme::tokens().surfaceAlt);
      QTRY_COMPARE(dialogBg(), PaleoTheme::tokens().surface);
    }

    void panelViewportOnlyMeasuresCurrentPage()
    {
      QScrollArea viewport;
      viewport.setWidgetResizable(true);
      viewport.resize(320, 400);
      auto *host = new PaleoPanelHost;
      auto *stack = static_cast<QStackedLayout *>(host->layout());
      auto *longForm = new QWidget(host);
      longForm->setMinimumHeight(1200);
      auto *longContent = new QVBoxLayout(longForm);
      auto *wrapped = new QLabel(QStringLiteral("长参数说明 ").repeated(200), longForm);
      wrapped->setWordWrap(true);
      longContent->addWidget(wrapped);
      stack->addWidget(longForm);
      auto *compact = new QWidget(host);
      auto *content = new QVBoxLayout(compact);
      auto *guidance = new QLabel(QStringLiteral("问题清单"), compact);
      guidance->setWordWrap(true);
      content->addWidget(guidance);
      stack->addWidget(compact);
      viewport.setWidget(host);
      viewport.show();
      QTRY_VERIFY(viewport.verticalScrollBar()->maximum() > 0);
      stack->setCurrentWidget(compact);
      QTRY_COMPARE(viewport.verticalScrollBar()->maximum(), 0);
      QVERIFY(viewport.viewport()->height() >= compact->height());
      stack->setCurrentWidget(longForm);
      QTRY_VERIFY(viewport.verticalScrollBar()->maximum() > 0);
    }

    // vendor 字体真的进了 QFontDatabase（不是系统字体顶包）。
    void vendoredFontsRegistered()
    {
      const QStringList families = QFontDatabase::families();
      QVERIFY2(families.contains(QStringLiteral("IBM Plex Sans SC")),
               "IBM Plex Sans SC (vendored) missing from QFontDatabase");
      QVERIFY2(families.contains(QStringLiteral("Noto Sans SC")),
               "Noto Sans SC (vendored) missing from QFontDatabase");
      QVERIFY2(families.contains(QStringLiteral("JetBrains Mono")),
               "JetBrains Mono (vendored) missing from QFontDatabase");
    }

    // mono 数字面：JetBrains Mono 9pt（DESIGN.md mono token），解析命中
    // vendor 家族而非系统替换。
    void monoChineseUnitsHaveGlyphs()
    {
      PaleoTheme::applyLightTheme();
      QTextLayout layout(QStringLiteral("未登记边界 口 项"), PaleoTheme::monoFont());
      layout.beginLayout();
      layout.createLine().setLineWidth(1000);
      layout.endLayout();
      const auto runs = layout.glyphRuns();
      QVERIFY(!runs.isEmpty());
      for (const auto &run : runs)
        for (const auto glyph : run.glyphIndexes()) QVERIFY(glyph != 0);
    }

    void monoFontIsJetBrainsNinePt()
    {
      const QFont f = PaleoTheme::monoFont();
      QCOMPARE(f.pointSize(), PaleoTheme::kMonoPt);
      const QFontInfo info(f);
      QVERIFY2(info.family() == QStringLiteral("JetBrains Mono"),
               qPrintable(QStringLiteral("resolved family: ") + info.family()));
      // tnum 等宽：数字位宽一致（同一字符串里 1 和 8 宽度相同）。
      QFontMetricsF fm(f);
      const qreal w1 = fm.horizontalAdvance(QStringLiteral("1111"));
      const qreal w8 = fm.horizontalAdvance(QStringLiteral("8888"));
      QCOMPARE(w1, w8);
    }

    // 正文字体：IBM Plex Sans SC 9pt（DESIGN.md body token）。
    void bodyFontIsPlexSansScNinePt()
    {
      const QFont f = PaleoTheme::bodyFont();
      QCOMPARE(f.pointSize(), PaleoTheme::kBodyPt);
      const QFontInfo info(f);
      QVERIFY2(info.family() == QStringLiteral("IBM Plex Sans SC"),
               qPrintable(QStringLiteral("resolved family: ") + info.family()));
    }

    void bundledBodyWeightsAreRealFaces()
    {
      for (const auto weight : {QFont::Normal, QFont::Medium, QFont::DemiBold, QFont::Bold}) {
        auto font = PaleoTheme::bodyFont(); font.setWeight(weight);
        const auto raw = QRawFont::fromFont(font);
        QVERIFY(raw.isValid());
        QCOMPARE(raw.familyName(), QStringLiteral("IBM Plex Sans SC"));
        QCOMPARE(raw.weight(), int(weight));
        const auto os2 = raw.fontTable("OS/2");
        QVERIFY(os2.size() >= 6);
        QCOMPARE(int(quint8(os2[4])) * 256 + int(quint8(os2[5])), int(weight));
        for (const auto ch : QStringLiteral("古地理编图砂泥岩孔隙度渗透率测井层位0123456789ABC"))
          QVERIFY2(raw.supportsCharacter(ch), qPrintable(QString(ch)));
      }
    }

    void bundledFontBytesMatchUpstreamLock()
    {
      QFile lock(QStringLiteral(":/paleo/fonts/ibm-plex.lock.json"));
      QVERIFY(lock.open(QIODevice::ReadOnly));
      const auto files = QJsonDocument::fromJson(lock.readAll()).object().value("files").toArray();
      QCOMPARE(files.size(), 5); // 四个真实字重与原始许可。
      for (const auto &value : files) {
        const auto spec = value.toObject();
        QFile font(QStringLiteral(":/paleo/fonts/") + spec.value("path").toString());
        QVERIFY2(font.open(QIODevice::ReadOnly), qPrintable(font.fileName()));
        QCOMPARE(font.size(), qint64(spec.value("bytes").toDouble()));
        const auto bytes = font.readAll();
        QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()),
                 spec.value("sha256").toString());
      }
    }

    void themeSwitchDoesNotReloadFonts()
    {
      QCoreApplication::processEvents();
      QSignalSpy changes(qApp, &QGuiApplication::fontDatabaseChanged);
      PaleoTheme::applyDarkTheme();
      PaleoTheme::applyLightTheme();
      QVERIFY(PaleoTheme::ensureApplicationFonts());
      QCOMPARE(changes.size(), 0);
    }

    void bundledFontVisualSamples()
    {
      const auto dir = qEnvironmentVariable("PALEO_FONT_QA_DIR");
      if (dir.isEmpty()) QSKIP("[optional] Set PALEO_FONT_QA_DIR to capture font comparisons");
      QVERIFY(QDir().mkpath(dir));
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark}) {
        PaleoTheme::applyTheme(theme);
        QWidget sheet;
        auto *grid = new QGridLayout(&sheet);
        grid->setContentsMargins(24, 24, 24, 24); grid->setSpacing(16);
        int column = 0;
        for (const auto &family : {QStringLiteral("Noto Sans SC"), QStringLiteral("IBM Plex Sans SC")}) {
          grid->addWidget(new QLabel(family), 0, column);
          int row = 1;
          for (const auto weight : {QFont::Normal, QFont::Medium, QFont::DemiBold, QFont::Bold}) {
            auto *label = new QLabel(QStringLiteral("古地理编图 · 测井预测与单因素分析\nPaleo Workbench  0123456789  GR / SP / CALI"));
            QFont font(family, 12); font.setWeight(weight); label->setFont(font);
            grid->addWidget(label, row++, column);
          }
          auto *body = new QLabel(QStringLiteral("正文 9pt：砂地比 0.65  砂厚度 12.50 m\n井号 A13 · 层位 D61 · 水下分流河道"));
          body->setFont(QFont(family, PaleoTheme::kBodyPt)); grid->addWidget(body, row, column++);
        }
        sheet.resize(1100, 520); sheet.show(); QCoreApplication::processEvents();
        QVERIFY(sheet.grab().save(dir + (theme == PaleoTheme::Theme::Light ? "/font-light.png" : "/font-dark.png")));
      }
      PaleoTheme::applyLightTheme();
    }

    // 焦点环：2px #1B73D0，覆盖可聚焦控件（DESIGN.md focus-ring token）。
    void focusRingCoversFocusableWidgets()
    {
      const QString css = PaleoTheme::focusRingStyleSheet();
      QVERIFY(css.contains(QStringLiteral("2px solid #1B73D0")));
      for (const char *sel : {"QLineEdit:focus", "QComboBox:focus", "QTableView:focus",
                              "QPushButton:focus", "QSpinBox:focus", "QTreeView:focus"})
        QVERIFY2(css.contains(QLatin1String(sel)),
                 qPrintable(QStringLiteral("focus ring misses %1").arg(QString::fromLatin1(sel))));
    }

    // 状态胶囊：DESIGN.md status-tag token 逐色断言（浅底 + 深色文字变体，
    // 语义原色在浅底上不足 AA，文字走 successText/warningText/errorText）。
    void capsuleTokensMatchDesignMd()
    {
      using K = PaleoTheme::CapsuleKind;
      const struct { K kind; const char *bg; const char *fg; } cases[] = {
          {K::Success, "#E8F5E9", "#2E7D32"},
          {K::Warning, "#FFF4E0", "#9A5B00"},
          {K::Error, "#FDEBEB", "#C62828"},
          {K::Neutral, "#EDF1F5", "#5D6E80"},
      };
      for (const auto &c : cases)
      {
        const QString css = PaleoTheme::capsuleStyleSheet(c.kind);
        QVERIFY2(css.contains(c.bg),
                 qPrintable(QStringLiteral("capsule bg %1 missing").arg(c.bg)));
        QVERIFY2(css.contains(c.fg),
                 qPrintable(QStringLiteral("capsule fg %1 missing").arg(c.fg)));
        QVERIFY(css.contains(QStringLiteral("border-radius"))); // 胶囊圆角
      }
    }

    void capsuleLabelCarriesKindAndCentering()
    {
      using K = PaleoTheme::CapsuleKind;
      auto *l = PaleoTheme::capsuleLabel(QStringLiteral("通过"), K::Success, nullptr);
      QVERIFY(l);
      QCOMPARE(l->objectName(), QStringLiteral("statusCapsule"));
      QCOMPARE(l->text(), QStringLiteral("通过"));
      QCOMPARE(l->property("capsuleKind").toInt(), static_cast<int>(K::Success));
      QVERIFY(l->styleSheet().contains(QStringLiteral("#E8F5E9")));
      QVERIFY(l->alignment() & Qt::AlignHCenter);
      delete l;
    }

    // 渲染稳定化：Fusion + vendor 字体钉住后，同帧两次渲染逐字节一致
    // （跨平台字体噪点消除的基线条件）。
    void renderEnvironmentIsPinnedAndDeterministic()
    {
      PaleoTheme::pinRenderEnvironment();
      QVERIFY(PaleoTheme::isQlementineActive());
      QVERIFY(qApp->styleSheet().isEmpty());
      QCOMPARE(qApp->font().pointSize(), PaleoTheme::kBodyPt);

      const auto render = [] {
        QLabel l(QStringLiteral("残差 12.5 ms · 井 A1"));
        l.setFont(PaleoTheme::monoFont());
        l.resize(220, 40);
        QImage img(l.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        l.render(&p);
        return img;
      };
      const QImage a = render();
      const QImage b = render();
      QCOMPARE(a, b); // QImage operator== 逐像素
    }

    // 默认浅色主题：applyLightTheme 钉死 DESIGN.md 浅色 palette——系统
    // 深色模式下 Window/Base 仍为浅色、WindowText/Text 仍为深色，三组
    // （Active/Inactive/Disabled）显式写齐，不允许系统 palette 泄漏。
    void lightThemePaletteIsExplicit()
    {
      PaleoTheme::applyLightTheme();
      QVERIFY(PaleoTheme::isQlementineActive());
      QVERIFY(qApp->styleSheet().isEmpty());
      QCOMPARE(qApp->font().pointSize(), PaleoTheme::kBodyPt);

      for (const auto group : {QPalette::Active, QPalette::Inactive,
                               QPalette::Disabled})
      {
        const QPalette p = qApp->palette();
        QVERIFY2(p.color(group, QPalette::Window).lightness() > 200,
                 "Window must stay light under a dark system palette");
        QVERIFY2(p.color(group, QPalette::Base).lightness() > 200,
                 "Base must stay light under a dark system palette");
        QVERIFY2(p.color(group, QPalette::WindowText).lightness() < 120,
                 "WindowText must stay dark");
        QVERIFY2(p.color(group, QPalette::Text).lightness() < 120,
                 "Text must stay dark");
        QVERIFY2(p.color(group, QPalette::ButtonText).lightness() < 120,
                 "ButtonText must stay dark");
      }
    }

    void colorTokensAndTypographyMatchDesignMd()
    {
      QCOMPARE(PaleoTheme::kDisplayPt, 15);
      QCOMPARE(PaleoTheme::kTitlePt, 12);
      QCOMPARE(PaleoTheme::kBodyPt, 9);
      QCOMPARE(PaleoTheme::kLabelPt, 8);
      QCOMPARE(PaleoTheme::kMonoPt, 9);

      QCOMPARE(PaleoTheme::kColorPrimary.name().toUpper(), QStringLiteral("#1B73D0"));
      QCOMPARE(PaleoTheme::kColorOnPrimary.name().toUpper(), QStringLiteral("#FFFFFF"));
      QCOMPARE(PaleoTheme::kColorPrimaryHover.name().toUpper(), QStringLiteral("#1565B8"));
      QCOMPARE(PaleoTheme::kColorSurface.name().toUpper(), QStringLiteral("#FFFFFF"));
      QCOMPARE(PaleoTheme::kColorSurfaceAlt.name().toUpper(), QStringLiteral("#EDF1F5"));
      QCOMPARE(PaleoTheme::kColorBorder.name().toUpper(), QStringLiteral("#DFE5EC"));
      QCOMPARE(PaleoTheme::kColorText.name().toUpper(), QStringLiteral("#24303E"));
      QCOMPARE(PaleoTheme::kColorTextMuted.name().toUpper(), QStringLiteral("#5D6E80"));
      QCOMPARE(PaleoTheme::kColorTextDisabled.name().toUpper(), QStringLiteral("#9AA7B4"));
      QCOMPARE(PaleoTheme::kColorSuccess.name().toUpper(), QStringLiteral("#43A047"));
      QCOMPARE(PaleoTheme::kColorWarning.name().toUpper(), QStringLiteral("#F29900"));
      QCOMPARE(PaleoTheme::kColorError.name().toUpper(), QStringLiteral("#E53935"));
    }

    void cleanupTestCase()
    {
      // 暗色用例把全局主题拨到 Dark——收尾还原浅色，进程级状态不外漏。
      PaleoTheme::applyLightTheme();
    }

  private slots:
    // ---- 暗色翻案（DESIGN.md 决策日志 2026-09-28）----

    // 暗色 palette 三组显式写齐：深底浅字，不允许系统/浅色泄漏。
    void darkThemePaletteIsExplicit()
    {
      PaleoTheme::applyDarkTheme();
      QCOMPARE(PaleoTheme::currentTheme(), PaleoTheme::Theme::Dark);
      QVERIFY(PaleoTheme::isQlementineActive());
      QVERIFY(qApp->styleSheet().isEmpty());
      for (const auto group : {QPalette::Active, QPalette::Inactive,
                               QPalette::Disabled})
      {
        const QPalette p = qApp->palette();
        QVERIFY2(p.color(group, QPalette::Window).lightness() < 80,
                 "Window must stay dark");
        QVERIFY2(p.color(group, QPalette::Base).lightness() < 80,
                 "Base must stay dark");
        QVERIFY2(p.color(group, QPalette::Text).lightness() > 150,
                 "Text must stay light on dark surfaces");
        QVERIFY2(p.color(group, QPalette::WindowText).lightness() > 150,
                 "WindowText must stay light");
        QVERIFY2(p.color(group, QPalette::ButtonText).lightness() > 120,
                 "Disabled ButtonText uses text-muted (>=A3B1BF lightness)");
      }
      // 回浅色，不打扰后续用例的隐含浅色基线。
      PaleoTheme::applyLightTheme();
    }

    // 暗色 token / QSS 全集：焦点环提亮、壳 QSS 深底、胶囊深底提亮字、
    // ribbon 调色板 isDark。
    void darkTokensAndStyleSheetsCarryDarkValues()
    {
      const auto &d = PaleoTheme::tokens(PaleoTheme::Theme::Dark);
      QCOMPARE(d.surface.name().toUpper(), QStringLiteral("#252C36"));
      QCOMPARE(d.surfaceAlt.name().toUpper(), QStringLiteral("#1B212A"));
      QCOMPARE(d.border.name().toUpper(), QStringLiteral("#3B4552"));
      QCOMPARE(d.text.name().toUpper(), QStringLiteral("#E4EAF2"));
      QCOMPARE(d.textMuted.name().toUpper(), QStringLiteral("#A3B1BF"));
      QCOMPARE(d.primaryText.name().toUpper(), QStringLiteral("#5FA5F0"));
      QCOMPARE(d.focusRing.name().toUpper(), QStringLiteral("#5FA5F0"));
      // primary 填充色两主题同值（交互蓝不随主题漂移）。
      QCOMPARE(d.primary, PaleoTheme::kColorPrimary);

      QVERIFY(PaleoTheme::focusRingStyleSheet(PaleoTheme::Theme::Dark)
                  .contains(QStringLiteral("2px solid #5FA5F0")));

      const QString shell = PaleoTheme::shellStyleSheet(PaleoTheme::Theme::Dark);
      QVERIFY(shell.contains(QStringLiteral("QMainWindow { background: #1B212A; }")));
      QVERIFY(shell.contains(QStringLiteral("QStatusBar { background: #1B212A; color: #A3B1BF; }")));
      QVERIFY(!shell.contains(QStringLiteral("background: #FFFFFF")));

      const QString capsule =
          PaleoTheme::capsuleStyleSheet(PaleoTheme::CapsuleKind::Error,
                                        PaleoTheme::Theme::Dark);
      QVERIFY(capsule.contains(QStringLiteral("#3A1D1D")));
      QVERIFY(capsule.contains(QStringLiteral("#F76A61")));

      const QByteArray ribbon =
          PaleoTheme::ribbonPaletteJson(PaleoTheme::Theme::Dark);
      QVERIFY(ribbon.contains("\"isDark\": true"));
      QVERIFY(ribbon.contains("\"content-bg\": \"#252C36\""));

      // 浅色输出不受暗色影响（显式 Theme 参数的两态独立）。
      QVERIFY(PaleoTheme::shellStyleSheet(PaleoTheme::Theme::Light)
                  .contains(QStringLiteral("background: #EDF1F5;")));
    }

    // 缺省实参跟随当前主题：applyDarkTheme 后无参调用给暗色阶。
    void defaultArgsFollowCurrentTheme()
    {
      PaleoTheme::applyLightTheme();
      QVERIFY(PaleoTheme::focusRingStyleSheet().contains(
          QStringLiteral("2px solid #1B73D0")));
      PaleoTheme::applyDarkTheme();
      QVERIFY(PaleoTheme::focusRingStyleSheet().contains(
          QStringLiteral("2px solid #5FA5F0")));
      QVERIFY(PaleoTheme::tokens().surface.name().toUpper() ==
              QStringLiteral("#252C36"));
      PaleoTheme::applyLightTheme();
    }

    // 活体主题样式：注册后换主题，widget 样式表自动重算（palette 事件风暴）。
    void themedStyleSheetRelayRebuildsOnThemeChange()
    {
      QWidget host;
      QLabel l(QStringLiteral("次级说明"), &host);
      PaleoTheme::applyThemedStyleSheet(
          &l, [] { return PaleoTheme::mutedCaptionStyleSheet(); });
      QVERIFY(l.styleSheet().contains(QStringLiteral("#5D6E80")));
      PaleoTheme::applyDarkTheme();
      QVERIFY2(l.styleSheet().contains(QStringLiteral("#A3B1BF")),
               qPrintable(QStringLiteral("style after dark switch: ") + l.styleSheet()));
      PaleoTheme::applyLightTheme();
      QVERIFY(l.styleSheet().contains(QStringLiteral("#5D6E80")));
    }

    // 图标暗色再着色：自绘图标墨色翻转；QGIS 深 glyph 经 Plus 提亮。
    void iconsRetintForDarkTheme()
    {
      PaleoTheme::applyLightTheme();
      QImage lightGlyph = PaleoIcons::maximize()
                              .pixmap(32, 32)
                              .toImage()
                              .convertToFormat(QImage::Format_ARGB32);
      PaleoTheme::applyDarkTheme();
      QImage darkGlyph = PaleoIcons::maximize()
                             .pixmap(32, 32)
                             .toImage()
                             .convertToFormat(QImage::Format_ARGB32);
      // 描边像素扫描（浅色深墨 / 暗色浅墨）：取整幅最亮的不透明像素比较。
      const auto brightest = [](const QImage &img) {
        int best = -1;
        for (int y = 0; y < img.height(); ++y)
          for (int x = 0; x < img.width(); ++x)
          {
            const QRgb c = img.pixel(x, y);
            if (qAlpha(c) > 200)
              best = qMax(best, (qRed(c) + qGreen(c) + qBlue(c)) / 3);
          }
        return best;
      };
      QVERIFY2(brightest(lightGlyph) < 120,
               "light glyph must be dark ink on transparent");
      QVERIFY2(brightest(darkGlyph) > 150,
               qPrintable(QStringLiteral("dark glyph must be lifted ink, brightest=%1")
                              .arg(brightest(darkGlyph))));

      // tintForDarkTheme：手工深色 icon 提亮、透明区保持透明。
      QPixmap pm(8, 8);
      pm.fill(Qt::transparent);
      QPainter p(&pm);
      p.setPen(QColor(36, 48, 62)); // #24303E
      p.drawLine(0, 4, 7, 4);
      p.end();
      QIcon tinted = PaleoIcons::tintForDarkTheme(QIcon(pm));
      const QImage img =
          tinted.pixmap(8, 8).toImage().convertToFormat(QImage::Format_ARGB32);
      QVERIFY(qRed(img.pixel(4, 4)) > 150);
      QCOMPARE(qAlpha(img.pixel(0, 0)), 0);
      QPixmap colored(8, 8);
      colored.fill(QColor(20, 100, 220));
      const auto preserved = PaleoIcons::tintForDarkTheme(QIcon(colored)).pixmap(8, 8).toImage();
      QCOMPARE(preserved.pixelColor(4, 4), QColor(20, 100, 220));
      PaleoTheme::applyLightTheme();
    }

    void mountedRibbonIconRetintsAfterThemeSwitch()
    {
      const auto restoreTheme = qScopeGuard([] { PaleoTheme::applyLightTheme(); });
      PaleoTheme::applyLightTheme();
      PaleoRibbon::prepareLibrary();
      SARibbonMainWindow window;
      auto *panel = window.ribbonBar()->addCategoryPage(QStringLiteral("Data"))->addPanel(QStringLiteral("Preview"));
      // 纯图标按钮让颜色断言只采样图标墨色，不把按钮文字算进去。
      auto *action = new QAction(PaleoIcons::maximize(), QString(), panel);
      panel->addLargeAction(action);
      auto *button = PaleoRibbon::buttonFor(panel, action);
      QVERIFY(button);
      window.resize(480, 240);
      window.show();
      QVERIFY(QTest::qWaitForWindowExposed(&window));
      QVERIFY(button->isVisible() && button->isEnabled());

      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark,
                               PaleoTheme::Theme::Light})
      {
        PaleoTheme::applyTheme(theme);
        PaleoRibbon::applyTheme(&window, PaleoTheme::shellStyleSheet());
        QApplication::processEvents();
        const QImage image = button->grab().toImage();
        const QColor ink = PaleoTheme::tokens(theme).text;
        int inkPixels = 0;
        for (int y = 0; y < image.height(); ++y)
          for (int x = 0; x < image.width(); ++x)
            if (image.pixelColor(x, y) == ink)
              ++inkPixels;
        QVERIFY2(inkPixels > 0, qPrintable(QStringLiteral("Ribbon icon missing ink %1").arg(ink.name())));
      }
    }

    void itemTextRolesFollowThemeWithoutBusinessSignals()
    {
      QTreeWidget tree;
      tree.setColumnCount(2);
      auto *row = new QTreeWidgetItem(&tree, {"A1", "待复核"});
      row->setCheckState(0, Qt::Checked);
      PaleoTheme::setItemTextColor(row, 0, PaleoTheme::ItemTextColor::Muted);
      PaleoTheme::setItemTextColor(row, 1, PaleoTheme::ItemTextColor::Warning);
      QTableWidget table(1, 1);
      auto *cell = new QTableWidgetItem("0.25");
      table.setItem(0, 0, cell);
      PaleoTheme::setItemTextColor(cell, PaleoTheme::ItemTextColor::Error);
      QListWidget list;
      auto *well = new QListWidgetItem("A2", &list);
      well->setCheckState(Qt::Checked);
      well->setData(Qt::UserRole, "ref");
      PaleoTheme::setItemTextColor(well, PaleoTheme::ItemTextColor::Warning);
      QSignalSpy listSignals(&list, &QListWidget::itemChanged);
      QSignalSpy treeSignals(&tree, &QTreeWidget::itemChanged);
      QSignalSpy tableSignals(&table, &QTableWidget::cellChanged);
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark, PaleoTheme::Theme::Light})
      {
        PaleoTheme::applyTheme(theme);
        QCOMPARE(row->foreground(0).color(), PaleoTheme::tokens().textMuted);
        QCOMPARE(row->foreground(1).color(), PaleoTheme::tokens().warningText);
        QCOMPARE(cell->foreground().color(), PaleoTheme::tokens().errorText);
        QCOMPARE(row->checkState(0), Qt::Checked);
        QCOMPARE(cell->text(), QStringLiteral("0.25"));
        QCOMPARE(well->foreground().color(), PaleoTheme::tokens().warningText);
        QCOMPARE(well->checkState(), Qt::Checked);
        QCOMPARE(well->data(Qt::UserRole).toString(), QStringLiteral("ref"));
      }
      QCOMPARE(listSignals.count(), 0);
      QCOMPARE(treeSignals.count(), 0);
      QCOMPARE(tableSignals.count(), 0);
      const QColor dataColor(QStringLiteral("#7B1FA2"));
      const QIcon sample = PaleoIcons::dataLine(dataColor);
      for (const auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark})
      {
        PaleoTheme::applyTheme(theme);
        QCOMPARE(sample.pixmap(24, 24).toImage().pixelColor(12, 12), dataColor);
        QVERIFY(!PaleoIcons::inactive().pixmap(24, 24).isNull());
      }
      PaleoTheme::applyLightTheme();
    }

    void existingIconsFollowThemeAndDpr()
    {
      PaleoTheme::applyLightTheme();
      const QIcon icon = PaleoIcons::qgisTheme(QStringLiteral("mActionPan.svg"));
      QVERIFY(!icon.isNull());
      const QImage light = icon.pixmap(QSize(24, 24), 2.0).toImage();
      QCOMPARE(light.devicePixelRatio(), 2.0);
      PaleoTheme::applyDarkTheme();
      const QImage dark = icon.pixmap(QSize(24, 24), 2.0).toImage();
      QCOMPARE(dark.size(), light.size());
      QVERIFY(dark != light); // 同一个 QIcon，运行中切换即更新。
      QCOMPARE(PaleoIcons::themed(icon).cacheKey(), icon.cacheKey());
      const QImage disabled = icon.pixmap(QSize(24, 24), QIcon::Disabled).toImage()
                                     .convertToFormat(QImage::Format_ARGB32);
      for (int y = 0; y < disabled.height(); ++y)
        for (int x = 0; x < disabled.width(); ++x)
          if (qAlpha(disabled.pixel(x, y)) > 200)
          {
            // QPixmap premultiplied alpha 往返允许一个量化等级。
            const QColor actual = disabled.pixelColor(x, y);
            const QColor expected = PaleoTheme::tokens().textDisabled;
            QVERIFY(qAbs(actual.red() - expected.red()) <= 1);
            QVERIFY(qAbs(actual.green() - expected.green()) <= 1);
            QVERIFY(qAbs(actual.blue() - expected.blue()) <= 1);
          }
      PaleoTheme::applyLightTheme();
      QCOMPARE(icon.pixmap(QSize(24, 24), 2.0).toImage(), light);
    }

    void commandIconsFillOnlyEmptyButtons()
    {
      const QStringList commands{
          QStringLiteral("baseMapShow"), QStringLiteral("baseMapStart"),
          QStringLiteral("cancelRunButton"), QStringLiteral("dataRedoButton"),
          QStringLiteral("dataUndoButton"), QStringLiteral("extractWellFactorsButton"),
          QStringLiteral("factorCancelButton"), QStringLiteral("factorNextStepButton"),
          QStringLiteral("factorOneClickButton"), QStringLiteral("factorTaskCenterButton"),
          QStringLiteral("generateFactorButton"), QStringLiteral("healthCheckButton"),
          QStringLiteral("importAddData"), QStringLiteral("importBoundary"),
          QStringLiteral("importFiles"), QStringLiteral("importFolder"),
          QStringLiteral("importLedgerButton"), QStringLiteral("importOfflineBasemap"),
          QStringLiteral("importPaleomap"), QStringLiteral("importPaleomapFolder"),
          QStringLiteral("importSeismic"), QStringLiteral("importWellLogs"),
          QStringLiteral("importWells"), QStringLiteral("listViewButton"),
          QStringLiteral("maintainWellFactorsButton"), QStringLiteral("mamclButton"),
          QStringLiteral("openSeismicSectionButton"), QStringLiteral("openWellFaciesButton"),
          QStringLiteral("recomputeWellFactorsButton"), QStringLiteral("runButton"),
          QStringLiteral("storageGovernanceButton"), QStringLiteral("treeViewButton"),
          QStringLiteral("workbench.cancel"), QStringLiteral("workbench.checkTopology"),
          QStringLiteral("workbench.compose"), QStringLiteral("workbench.consistency"),
          QStringLiteral("workbench.contours"), QStringLiteral("workbench.copy"),
          QStringLiteral("workbench.delete"), QStringLiteral("workbench.draw"),
          QStringLiteral("workbench.exportMap"), QStringLiteral("workbench.exportVector"),
          QStringLiteral("workbench.factor"), QStringLiteral("workbench.import"),
          QStringLiteral("workbench.polygonize"), QStringLiteral("workbench.predict"),
          QStringLiteral("workbench.referencePanel"), QStringLiteral("workbench.show"),
          QStringLiteral("workbench.welltracks")};
      QCOMPARE(commands.size(), 49);
      for (const QString &command : commands)
        QVERIFY2(!PaleoIcons::commandIcon(command).isNull(), qPrintable(command));
      QVERIFY(PaleoIcons::commandIcon(QStringLiteral("unmappedCommand")).isNull());

      QWidget host;
      auto *run = new QPushButton(&host);
      run->setObjectName(QStringLiteral("workbench.predict"));
      auto *cancel = new QToolButton(&host);
      cancel->setObjectName(QStringLiteral("workbench.cancel"));
      auto *unknown = new QPushButton(&host);
      unknown->setObjectName(QStringLiteral("unmappedCommand"));
      auto *existing = new QPushButton(&host);
      existing->setObjectName(QStringLiteral("runButton"));
      const QIcon marker = PaleoIcons::maximize();
      existing->setIcon(marker);
      const auto originalKey = existing->icon().cacheKey();

      QCOMPARE(PaleoIcons::applyCommandIcons(&host), 2);
      QVERIFY(!run->icon().isNull());
      QVERIFY(!cancel->icon().isNull());
      QCOMPARE(run->iconSize(), PaleoIcons::toolbarSize());
      QCOMPARE(cancel->iconSize(), PaleoIcons::toolbarSize());
      QVERIFY(unknown->icon().isNull());
      QCOMPARE(existing->icon().cacheKey(), originalKey);
      QCOMPARE(PaleoIcons::applyCommandIcons(&host), 0);
      QCOMPARE(PaleoIcons::applyCommandIcons(nullptr), 0);
    }

    // 空态卡片共享组件：objectName 三态 + 样式随主题活体重算。
    void emptyStateCardIsThemed()
    {
      PaleoTheme::applyLightTheme(); // 用例自钉基线，不依赖前序用例收尾
      QWidget host;
      host.resize(400, 300);
      auto *card = new PaleoEmptyStateLabel(
          QStringLiteral("还没有数据 — 先导入工区"), &host);
      QCOMPARE(card->objectName(), QStringLiteral("emptyStateCard"));
      QVERIFY(card->styleSheet().contains(QStringLiteral("#5D6E80")));
      auto *err = new PaleoEmptyStateLabel(QStringLiteral("加载失败"), &host,
                                           PaleoEmptyStateLabel::Kind::Error);
      QCOMPARE(err->objectName(), QStringLiteral("emptyStateCardError"));
      QVERIFY(err->styleSheet().contains(QStringLiteral("#C62828")));
      PaleoTheme::applyDarkTheme();
      QVERIFY2(card->styleSheet().contains(QStringLiteral("#A3B1BF")),
               qPrintable(card->styleSheet()));
      QVERIFY2(err->styleSheet().contains(QStringLiteral("#F76A61")),
               qPrintable(err->styleSheet()));
      PaleoTheme::applyLightTheme();
    }

    // QSettings 持久化：缺省浅色；显式写后读回。测试进程经 setPath 隔离
    // （main 里重定向 IniFormat UserScope 到临时目录，tst_ui 同惯例）。
    void themeSettingsRoundTripDefaultsLight()
    {
      QCOMPARE(PaleoTheme::themeFromSettings(), PaleoTheme::Theme::Light);
      PaleoTheme::writeThemeToSettings(PaleoTheme::Theme::Dark);
      QCOMPARE(PaleoTheme::themeFromSettings(), PaleoTheme::Theme::Dark);
      PaleoTheme::writeThemeToSettings(PaleoTheme::Theme::Light);
      QCOMPARE(PaleoTheme::themeFromSettings(), PaleoTheme::Theme::Light);
      QSettings(QStringLiteral("paleo"), QStringLiteral("paleo"))
          .remove(QStringLiteral("ui/theme"));
    }

    void qlementineShellIconsFollowThemeAndDpr()
    {
      PaleoTheme::applyLightTheme();
      const QIcon icn = PaleoIcons::shellIcon(QStringLiteral("misc/library"), 16);
      QVERIFY(!icn.isNull());
      const QImage lightImg = icn.pixmap(QSize(16, 16), 1.0).toImage();
      const QImage hiDpiImg = icn.pixmap(QSize(16, 16), 2.0).toImage();
      QCOMPARE(lightImg.size(), QSize(16, 16));
      QCOMPARE(hiDpiImg.size(), QSize(32, 32));
      PaleoTheme::applyDarkTheme();
      const QImage darkImg = icn.pixmap(QSize(16, 16), 1.0).toImage();
      QVERIFY(darkImg != lightImg);
      PaleoTheme::applyLightTheme();
    }

    // 双主题对照截图（视觉审计取证）：PALEO_UI_CAPTURE 设了才落盘，
    // 输出基础卡片、原生控件矩阵以及 SARibbon+Qlementine 复合壳双主题截图。
    void dualThemeScreenshotsForVisualAudit()
    {
      const QString dir = qEnvironmentVariable("PALEO_UI_CAPTURE");
      if (dir.isEmpty())
        QSKIP("[optional] Set PALEO_UI_CAPTURE to write dual-theme audit screenshots.");
      QDir().mkpath(dir);

      const auto renderCard = [dir](PaleoTheme::Theme theme, const QString &name) {
        PaleoTheme::applyTheme(theme);
        QWidget surface;
        surface.setObjectName(QStringLiteral("auditSurface"));
        PaleoTheme::styleSurfaceContainer(&surface, PaleoTheme::SurfaceRole::Surface);
        auto *lay = new QVBoxLayout(&surface);
        lay->setContentsMargins(24, 24, 24, 24);
        auto *title = new QLabel(QStringLiteral("Paleo Workbench · 双主题对照"), &surface);
        PaleoTheme::styleSectionTitle(title);
        lay->addWidget(title);
        lay->addWidget(PaleoTheme::capsuleLabel(
            QStringLiteral("通过"), PaleoTheme::CapsuleKind::Success, &surface));
        lay->addWidget(PaleoTheme::capsuleLabel(
            QStringLiteral("未执行"), PaleoTheme::CapsuleKind::Neutral, &surface));
        auto *muted = new QLabel(QStringLiteral("次级说明文字（text-muted）"), &surface);
        PaleoTheme::styleMutedCaption(muted);
        lay->addWidget(muted);
        auto *emptyHost = new QWidget(&surface);
        emptyHost->setMinimumHeight(110);
        new PaleoEmptyStateLabel(
            QStringLiteral("空态卡片 — 下一步动作指引写在这里"), emptyHost,
            PaleoEmptyStateLabel::Kind::Empty);
        lay->addWidget(emptyHost, 1);
        surface.resize(420, 300);
        surface.show();
        QTest::qWait(20);
        surface.grab().save(dir + QLatin1Char('/') + name);
      };

      const auto renderControls = [dir](PaleoTheme::Theme theme, const QString &name) {
        PaleoTheme::applyTheme(theme);
        QWidget root;
        PaleoTheme::styleSurfaceContainer(&root, PaleoTheme::SurfaceRole::SurfaceAlt);
        auto *outer = new QVBoxLayout(&root);
        outer->setContentsMargins(16, 16, 16, 16);
        outer->setSpacing(10);

        auto *heading = new QLabel(QStringLiteral("Qlementine 原生控件矩阵"), &root);
        PaleoTheme::styleSectionTitle(heading);
        outer->addWidget(heading);

        auto *btnRow = new QHBoxLayout;
        auto *primary = new QPushButton(QStringLiteral("主操作"), &root);
        paleo::pagesinternal::markPrimaryButton(primary);
        auto *normal = new QPushButton(QStringLiteral("次操作"), &root);
        auto *disabled = new QPushButton(QStringLiteral("已禁用"), &root);
        disabled->setEnabled(false);
        auto *tool = new QToolButton(&root);
        tool->setText(QStringLiteral("工具"));
        tool->setIcon(PaleoIcons::shellIcon(QStringLiteral("misc/library"), 16));
        tool->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        tool->setCheckable(true);
        tool->setChecked(true);
        PaleoTheme::styleToolButton(tool);
        btnRow->addWidget(primary);
        btnRow->addWidget(normal);
        btnRow->addWidget(disabled);
        btnRow->addWidget(tool);
        btnRow->addStretch();
        outer->addLayout(btnRow);

        auto *formBox = new QGroupBox(QStringLiteral("输入与选择"), &root);
        auto *grid = new QGridLayout(formBox);
        auto *edit = new QLineEdit(QStringLiteral("长庆油田 · T3y"), formBox);
        auto *combo = new QComboBox(formBox);
        combo->addItems({QStringLiteral("CGCS2000 / 3-degree"), QStringLiteral("WGS84 / UTM")});
        auto *spin = new QSpinBox(formBox);
        spin->setRange(0, 5000);
        spin->setValue(2450);
        auto *slider = new QSlider(Qt::Horizontal, formBox);
        slider->setRange(0, 100);
        slider->setValue(65);
        auto *chk = new QCheckBox(QStringLiteral("启用约束网格"), formBox);
        chk->setChecked(true);
        auto *rad = new QRadioButton(QStringLiteral("深度域 (MD)"), formBox);
        rad->setChecked(true);
        grid->addWidget(edit, 0, 0);
        grid->addWidget(combo, 0, 1);
        grid->addWidget(spin, 1, 0);
        grid->addWidget(slider, 1, 1);
        grid->addWidget(chk, 2, 0);
        grid->addWidget(rad, 2, 1);
        outer->addWidget(formBox);

        auto *tabs = new QTabWidget(&root);
        auto *table = new QTableWidget(4, 3, tabs);
        table->setAlternatingRowColors(true);
        table->setHorizontalHeaderLabels({QStringLiteral("井名"), QStringLiteral("顶深(m)"), QStringLiteral("相")});
        for (int r = 0; r < 4; ++r)
        {
          table->setItem(r, 0, new QTableWidgetItem(QStringLiteral("W-%1").arg(r + 1)));
          table->setItem(r, 1, new QTableWidgetItem(QString::number(2400 + r * 35)));
          table->setItem(r, 2, new QTableWidgetItem(r % 2 ? QStringLiteral("河道砂") : QStringLiteral("泥岩")));
        }
        table->selectRow(1);
        PaleoTheme::applyDensityToViewTree(table);
        tabs->addTab(table, QStringLiteral("数据表"));
        auto *tree = new QTreeWidget(tabs);
        tree->setHeaderLabel(QStringLiteral("工区图层"));
        auto *grp = new QTreeWidgetItem(tree, {QStringLiteral("层位")});
        new QTreeWidgetItem(grp, {QStringLiteral("T3y 等值线")});
        new QTreeWidgetItem(grp, {QStringLiteral("井位点")});
        tree->expandAll();
        tabs->addTab(tree, QStringLiteral("图层树"));
        outer->addWidget(tabs, 1);

        auto *capRow = new QHBoxLayout;
        capRow->addWidget(PaleoTheme::capsuleLabel(QStringLiteral("就绪"), PaleoTheme::CapsuleKind::Success, &root));
        capRow->addWidget(PaleoTheme::capsuleLabel(QStringLiteral("待校核"), PaleoTheme::CapsuleKind::Warning, &root));
        capRow->addWidget(PaleoTheme::capsuleLabel(QStringLiteral("缺源"), PaleoTheme::CapsuleKind::Error, &root));
        auto *note = new QLabel(QStringLiteral("全局 QSS 为空，标准控件由 Qlementine 原生绘制"), &root);
        PaleoTheme::styleMutedCaption(note);
        capRow->addWidget(note, 1);
        outer->addLayout(capRow);

        root.resize(640, 480);
        root.show();
        QTest::qWait(20);
        root.grab().save(dir + QLatin1Char('/') + name);
      };

      const auto renderRibbon = [dir](PaleoTheme::Theme theme, const QString &name) {
        PaleoTheme::applyTheme(theme);
        PaleoRibbon::prepareLibrary();
        SARibbonMainWindow win(nullptr, SARibbonMainWindowStyles(SARibbonMainWindowStyleFlag::UseRibbonMenuBar) |
                                            SARibbonMainWindowStyleFlag::UseNativeFrame);
        win.setWindowTitle(QStringLiteral("Paleo Workbench · P2"));
        auto *bar = win.ribbonBar();
        bar->setRibbonStyle(SARibbonBar::RibbonStyleCompactThreeRow);
        auto *catData = bar->addCategoryPage(QStringLiteral("数据管理"));
        bar->addCategoryPage(QStringLiteral("地层对比"));
        bar->addCategoryPage(QStringLiteral("古地理编图"));
        auto *panel = catData->addPanel(QStringLiteral("工程"));
        auto *actOpen = new QAction(PaleoIcons::shellIcon(QStringLiteral("misc/library"), 24),
                                    QStringLiteral("打开"), &win);
        panel->addLargeAction(actOpen);
        auto *center = new QWidget(&win);
        PaleoTheme::styleSurfaceContainer(center, PaleoTheme::SurfaceRole::Surface);
        auto *clay = new QVBoxLayout(center);
        auto *title = new QLabel(QStringLiteral("工作区画布容器（SARibbon + Qlementine）"), center);
        PaleoTheme::styleSectionTitle(title);
        clay->addWidget(title);
        auto *b = new QPushButton(QStringLiteral("运行"), center);
        paleo::pagesinternal::markPrimaryButton(b);
        clay->addWidget(b);
        clay->addStretch();
        win.setCentralWidget(center);
        auto *dock = new QDockWidget(QStringLiteral("图层树"), &win);
        auto *tree = new QTreeWidget(dock);
        tree->setHeaderHidden(true);
        auto *g = new QTreeWidgetItem(tree, {QStringLiteral("基础地理")});
        new QTreeWidgetItem(g, {QStringLiteral("井位")});
        tree->expandAll();
        dock->setWidget(tree);
        win.addDockWidget(Qt::LeftDockWidgetArea, dock);
        win.resize(900, 520);
        win.show();
        QCoreApplication::processEvents(); // Finish SARibbon's constructor singleShot(0) theme reset.
        PaleoRibbon::applyTheme(&win, PaleoTheme::shellStyleSheet());
        QTest::qWait(30);
        win.grab().save(dir + QLatin1Char('/') + name);
      };

      renderCard(PaleoTheme::Theme::Light, QStringLiteral("uxtheme_light.png"));
      renderCard(PaleoTheme::Theme::Dark, QStringLiteral("uxtheme_dark.png"));
      renderControls(PaleoTheme::Theme::Light, QStringLiteral("uxtheme_controls_light.png"));
      renderControls(PaleoTheme::Theme::Dark, QStringLiteral("uxtheme_controls_dark.png"));
      renderRibbon(PaleoTheme::Theme::Light, QStringLiteral("uxtheme_ribbon_light.png"));
      renderRibbon(PaleoTheme::Theme::Dark, QStringLiteral("uxtheme_ribbon_dark.png"));
      QVERIFY(QFile::exists(dir + QLatin1Char('/') + "uxtheme_controls_dark.png"));
      QVERIFY(QFile::exists(dir + QLatin1Char('/') + "uxtheme_ribbon_dark.png"));
      PaleoTheme::applyLightTheme();
    }
};

int main(int argc, char *argv[])
{
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  // 每运行一次的临时目录（对齐 tst_seismic_sectionui 惯例）：既隔离直跑时
  // 的真实用户配置，也消除固定 /tmp 路径跨运行/跨用户的陈旧状态向量
  // （ctest 路径另有 add_paleo_test 的 XDG/HOME 沙箱兜底）。
  static QTemporaryDir settingsDir;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
  TestUxTheme tc;
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_uxtheme.moc"
