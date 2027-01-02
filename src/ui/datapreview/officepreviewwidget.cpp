// 层：视图
#include "officepreviewwidget.h"

#include "../paleoicons.h"
#include "../common/layouthelpers.h"
#include "../paleotheme.h"
#include "../../services/futuretask.h"

#include <QDesktopServices>
#include <QFile>
#include "../paleofiledialog.h"
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPdfDocument>
#include <QPdfView>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {

enum StackPage {
  kPageEmpty = 0,
  kPageSpreadsheet = 1,
  kPageDocument = 2,
  kPagePdf = 3,
};

QString csvEscape(const QString &value) {
  if (!value.contains(QLatin1Char(',')) && !value.contains(QLatin1Char('"')) &&
      !value.contains(QLatin1Char('\n')) && !value.contains(QLatin1Char('\r'))) {
    return value;
  }
  QString out = value;
  out.replace(QLatin1Char('"'), QStringLiteral("\"\""));
  return QLatin1Char('"') + out + QLatin1Char('"');
}

QToolButton *makeBarToolButton(const QString &objName,
                               const QString &iconName,
                               const QString &text,
                               const QString &tip,
                               QWidget *parent) {
  auto *b = new QToolButton(parent);
  b->setObjectName(objName);
  b->setAutoRaise(true);
  b->setText(text);
  b->setToolTip(tip);
  b->setAccessibleName(tip.isEmpty() ? text : tip);
  if (!iconName.isEmpty()) {
    b->setIcon(PaleoIcons::shellIcon(iconName, 16));
    b->setIconSize(QSize(16, 16));
    b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly
                                         : Qt::ToolButtonTextBesideIcon);
  }
  return b;
}

} // namespace

bool OfficePreviewWidget::supports(const QString &path) {
  return paleo::office::supportsPath(path);
}

OfficePreviewWidget::OfficePreviewWidget(const QString &path,
                                         const QString &expectedSha,
                                         QWidget *parent,
                                         PaleoTaskService *tasks,
                                         const QString &projectDir)
    : QWidget(parent), m_path(path), m_sha(expectedSha), m_projectDir(projectDir),
      m_tasks(tasks) {
  setObjectName(QStringLiteral("officePreview"));
  setAccessibleName(tr("文档原生预览"));
  PaleoTheme::applyThemedStyleSheet(this, [this] {
    refreshDocumentTheme();
    const auto &tk = PaleoTheme::tokens();
    return PaleoTheme::metricStyleSheet(QStringLiteral(
               "QWidget#officeToolbar { background: %1; border-bottom: 1px solid %2; }"
               "QLabel#officeKindBadge { background: %3; color: %4; border: 1px solid %2;"
               " border-radius: {rounded.sm}px; padding: 0 {spacing.xs}px;"
               " font-size: {typography.label}pt; font-weight: 600; }"
               "QTextBrowser#officeDocBrowser { background: %3; color: %5; border: none; }"
               "QTableWidget#officeSheetTable { background: %3; gridline-color: %2; border: none; }"
               "QTableWidget#officeSheetTable QHeaderView::section { background: %1; color: %4;"
               " border: none; border-right: 1px solid %2; border-bottom: 1px solid %2;"
               " padding: {spacing.xs}px {spacing.sm}px; font-weight: 500; }"))
        .arg(tk.surfaceAlt.name(), tk.border.name(), tk.surface.name(),
             tk.textMuted.name(), tk.text.name());
  });

  const auto &t = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto *toolbar = new QWidget(this);
  toolbar->setObjectName(QStringLiteral("officeToolbar"));
  toolbar->setAttribute(Qt::WA_StyledBackground, true);
  toolbar->setFixedHeight(qMax(32, fontMetrics().height() + 12));
  auto *bl = new QHBoxLayout(toolbar);
  bl->setContentsMargins(t.spacingSm, 2, t.spacingSm, 2);
  bl->setSpacing(t.spacingXs);

  m_kindBadge = new QLabel(QFileInfo(path).suffix().toUpper(), toolbar);
  m_kindBadge->setObjectName(QStringLiteral("officeKindBadge"));
  bl->addWidget(m_kindBadge);

  m_metaLabel = new QLabel(QFileInfo(path).fileName(), toolbar);
  m_metaLabel->setObjectName(QStringLiteral("officeMetaLabel"));
  PaleoTheme::styleMutedCaption(m_metaLabel);
  bl->addWidget(m_metaLabel, 1);

  m_searchEdit = new QLineEdit(toolbar);
  m_searchEdit->setObjectName(QStringLiteral("officeSearchEdit"));
  m_searchEdit->setPlaceholderText(tr("查找…"));
  m_searchEdit->setClearButtonEnabled(true);
  m_searchEdit->setMaximumWidth(180);
  m_searchEdit->setMaximumHeight(qMax(24, fontMetrics().height() + 8));
  m_searchEdit->addAction(PaleoIcons::shellIcon(QStringLiteral("navigation/search"), 14),
                          QLineEdit::LeadingPosition);
  connect(m_searchEdit, &QLineEdit::textChanged, this, &OfficePreviewWidget::applySearchFilter);
  bl->addWidget(m_searchEdit);

  m_zoomOutBtn = makeBarToolButton(QStringLiteral("officeZoomOut"), QStringLiteral("action/zoom-out"),
                                   {}, tr("缩小"), toolbar);
  m_zoomInBtn = makeBarToolButton(QStringLiteral("officeZoomIn"), QStringLiteral("action/zoom-in"),
                                  {}, tr("放大"), toolbar);
  m_fitWidthBtn = makeBarToolButton(QStringLiteral("officeFitWidth"), QStringLiteral("action/zoom-fit"),
                                    {}, tr("适合宽度"), toolbar);
  m_zoomOutBtn->hide();
  m_zoomInBtn->hide();
  m_fitWidthBtn->hide();
  connect(m_zoomOutBtn, &QToolButton::clicked, this, [this] {
    if (!m_pdfView) return;
    m_pdfView->setZoomMode(QPdfView::ZoomMode::Custom);
    m_pdfView->setZoomFactor(qMax(0.25, m_pdfView->zoomFactor() / 1.2));
  });
  connect(m_zoomInBtn, &QToolButton::clicked, this, [this] {
    if (!m_pdfView) return;
    m_pdfView->setZoomMode(QPdfView::ZoomMode::Custom);
    m_pdfView->setZoomFactor(qMin(4.0, m_pdfView->zoomFactor() * 1.2));
  });
  connect(m_fitWidthBtn, &QToolButton::clicked, this, [this] {
    if (m_pdfView) m_pdfView->setZoomMode(QPdfView::ZoomMode::FitToWidth);
  });
  bl->addWidget(m_zoomOutBtn);
  bl->addWidget(m_zoomInBtn);
  bl->addWidget(m_fitWidthBtn);

  m_exportCsvBtn = makeBarToolButton(QStringLiteral("officeExportCsv"), QStringLiteral("action/save"),
                                     tr("导出 CSV"), tr("将当前工作表导出为 CSV 文件"), toolbar);
  m_exportCsvBtn->hide();
  connect(m_exportCsvBtn, &QToolButton::clicked, this, &OfficePreviewWidget::exportCurrentSheetCsv);
  bl->addWidget(m_exportCsvBtn);

  auto *refreshBtn = makeBarToolButton(QStringLiteral("officeRetry"), QStringLiteral("action/refresh"),
                                       {}, tr("重新加载"), toolbar);
  connect(refreshBtn, &QToolButton::clicked, this, &OfficePreviewWidget::open);
  bl->addWidget(refreshBtn);

  auto *openExtBtn = makeBarToolButton(QStringLiteral("officeOpenExternal"), QStringLiteral("action/export"),
                                       tr("系统打开"), tr("使用本地默认办公软件打开并编辑原件"), toolbar);
  connect(openExtBtn, &QToolButton::clicked, this, [this] {
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_path));
  });
  bl->addWidget(openExtBtn);
  root->addWidget(toolbar);

  m_status = new QLabel(this);
  m_status->setObjectName(QStringLiteral("officeStatus"));
  m_status->setWordWrap(true);
  m_status->setContentsMargins(t.spacingSm, t.spacingXs, t.spacingSm, t.spacingXs);
  m_status->hide();
  root->addWidget(m_status);

  m_stack = new QStackedWidget(this);
  m_stack->setObjectName(QStringLiteral("officeContentStack"));

  auto *emptyPage = new QWidget(m_stack);
  auto *el = new QVBoxLayout(emptyPage);
  el->setAlignment(Qt::AlignCenter);
  el->setSpacing(t.spacingSm);
  m_emptyInfo = new QLabel(tr("正在读取文档…"), emptyPage);
  m_emptyInfo->setObjectName(QStringLiteral("officeEmptyInfo"));
  m_emptyInfo->setAlignment(Qt::AlignCenter);
  m_emptyInfo->setWordWrap(true);
  PaleoTheme::styleMutedCaption(m_emptyInfo);
  el->addWidget(m_emptyInfo);
  auto *emptyOpenBtn = new QPushButton(tr("用系统办公软件打开"), emptyPage);
  emptyOpenBtn->setObjectName(QStringLiteral("officeEmptyOpenBtn"));
  connect(emptyOpenBtn, &QPushButton::clicked, this, [this] {
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_path));
  });
  paleo::ui::compactButton(emptyOpenBtn);
  el->addWidget(emptyOpenBtn, 0, Qt::AlignCenter);
  m_stack->addWidget(emptyPage);

  m_sheetTabs = new QTabWidget(m_stack);
  m_sheetTabs->setObjectName(QStringLiteral("officeSheetTabs"));
  m_sheetTabs->setDocumentMode(true);
  m_sheetTabs->setTabPosition(QTabWidget::North);
  m_stack->addWidget(m_sheetTabs);

  m_docBrowser = new QTextBrowser(m_stack);
  m_docBrowser->setObjectName(QStringLiteral("officeDocBrowser"));
  m_docBrowser->setFrameShape(QFrame::NoFrame);
  m_docBrowser->setOpenExternalLinks(false);
  m_docBrowser->document()->setDocumentMargin(t.spacingMd);
  m_stack->addWidget(m_docBrowser);

  m_pdfDoc = new QPdfDocument(this);
  m_pdfView = new QPdfView(m_stack);
  m_pdfView->setObjectName(QStringLiteral("pdfView"));
  m_pdfView->setDocument(m_pdfDoc);
  m_pdfView->setPageMode(QPdfView::PageMode::MultiPage);
  m_pdfView->setZoomMode(QPdfView::ZoomMode::FitToWidth);
  m_stack->addWidget(m_pdfView);
  root->addWidget(m_stack, 1);

  m_footerNote = new QLabel(this);
  m_footerNote->setObjectName(QStringLiteral("officeFooterNote"));
  m_footerNote->setWordWrap(true);
  m_footerNote->setContentsMargins(t.spacingSm, t.spacingXs, t.spacingSm, t.spacingXs);
  PaleoTheme::styleMutedCaption(m_footerNote);
  m_footerNote->hide();
  root->addWidget(m_footerNote);

  open();
}

OfficePreviewWidget::~OfficePreviewWidget() {
  if (m_readCancelled)
    m_readCancelled->store(true);
  ++m_generation;
  emit previewClosed();
}

void OfficePreviewWidget::showMessage(const QString &text, bool error) {
  m_status->setText(text);
  PaleoTheme::styleTextRole(m_status, error ? PaleoTheme::TextRole::Error : PaleoTheme::TextRole::Muted);
  m_status->setVisible(!text.isEmpty());
}

void OfficePreviewWidget::open() {
  const quint64 gen = ++m_generation;
  if (m_readCancelled)
    m_readCancelled->store(true);
  m_readCancelled = std::make_shared<std::atomic_bool>(false);
  const auto cancelled = m_readCancelled;
  m_loaded = false;
  showMessage(QString());
  m_footerNote->hide();
  m_emptyInfo->setText(tr("正在读取文档…"));
  m_stack->setCurrentIndex(kPageEmpty);

  const QString path = m_path;
  const QString sha = m_sha;
  auto *watcher = new QFutureWatcher<paleo::office::ReadResult>(this);
  connect(watcher, &QFutureWatcherBase::finished, this,
          [this, watcher, gen, cancelled] {
            const QFuture<paleo::office::ReadResult> future = watcher->future();
            watcher->deleteLater();
            if (m_generation != gen)
              return; // 已被更新的打开/关闭顶替
            if (!future.resultCount()) {
              if (cancelled->load() || future.isCanceled()) {
                paleo::office::ReadResult res;
                res.error = tr("已取消");
                applyResult(res);
              }
              return;
            }
            applyResult(future.result());
          });
  const QFuture<paleo::office::ReadResult> future = QtConcurrent::run(
      paleo::tasks::pool(m_tasks), [path, sha, cancelled] {
        return paleo::office::readDocument(path, sha,
                                           [cancelled] { return cancelled->load(); });
      });
  auto *task = paleo::tasks::track(m_tasks, watcher, future, tr("文档原生预览"), true);
  if (task)
    connect(task, &PaleoTask::cancelAsked, watcher,
            [cancelled] { cancelled->store(true); });
  watcher->setFuture(future);
}

void OfficePreviewWidget::applyResult(const paleo::office::ReadResult &res) {
  m_lastResult = res;
  m_loaded = res.ok;
  m_kindBadge->setText(paleo::office::kindDisplayName(res.kind, res.suffix));
  const QString sizeStr = QLocale().formattedDataSize(res.fileSize);
  const bool isSheet = res.kind == paleo::office::DocKind::Spreadsheet;
  const bool isPdf = res.kind == paleo::office::DocKind::Pdf;
  m_exportCsvBtn->setVisible(res.ok && isSheet && !res.sheets.isEmpty());
  m_zoomOutBtn->setVisible(res.ok && isPdf);
  m_zoomInBtn->setVisible(res.ok && isPdf);
  m_fitWidthBtn->setVisible(res.ok && isPdf);
  m_searchEdit->setVisible(res.ok && !isPdf && res.kind != paleo::office::DocKind::LegacyBinary);

  if (!res.ok) {
    m_metaLabel->setText(QStringLiteral("%1 · %2").arg(res.fileName, sizeStr));
    showMessage(res.error, true);
    renderLegacyOrEmpty(res);
    emit loadFinished(false);
    return;
  }

  switch (res.kind) {
  case paleo::office::DocKind::Pdf:
    renderPdf();
    m_metaLabel->setText(tr("%1 · %2 · %3 页").arg(res.fileName, sizeStr).arg(m_pdfDoc->pageCount()));
    break;
  case paleo::office::DocKind::Spreadsheet: {
    renderSpreadsheet(res);
    int totalRows = 0;
    for (const auto &s : res.sheets) totalRows += s.totalRows;
    m_metaLabel->setText(tr("%1 · %2 · %3 表 · %4 行")
                             .arg(res.fileName, sizeStr).arg(res.sheets.size()).arg(totalRows));
    break;
  }
  case paleo::office::DocKind::Docx:
    renderDocx(res);
    m_metaLabel->setText(tr("%1 · %2 · %3 段 · %4 字")
                             .arg(res.fileName, sizeStr).arg(res.paragraphCount).arg(res.charCount));
    break;
  case paleo::office::DocKind::Pptx:
    renderPptx(res);
    m_metaLabel->setText(tr("%1 · %2 · %3 页幻灯片")
                             .arg(res.fileName, sizeStr).arg(res.slides.size()));
    break;
  default:
    m_metaLabel->setText(QStringLiteral("%1 · %2").arg(res.fileName, sizeStr));
    renderLegacyOrEmpty(res);
    break;
  }

  if (!res.issues.isEmpty()) {
    m_footerNote->setText(res.issues.join(QStringLiteral("；")));
    m_footerNote->show();
  }
  emit loadFinished(m_loaded);
}

void OfficePreviewWidget::renderSpreadsheet(const paleo::office::ReadResult &res) {
  // QTabWidget::clear() 只摘页不删页——旧表（含全部单元格项）须先显式销毁。
  for (int i = 0; i < m_sheetTabs->count(); ++i)
    if (QWidget *page = m_sheetTabs->widget(i))
      page->deleteLater();
  m_sheetTabs->clear();
  m_tables.clear();
  for (const auto &sheet : res.sheets) {
    auto *table = new QTableWidget(m_sheetTabs);
    table->setObjectName(QStringLiteral("officeSheetTable"));
    table->setFrameShape(QFrame::NoFrame);
    table->setAlternatingRowColors(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::ContiguousSelection);
    table->verticalHeader()->setDefaultSectionSize(24);
    int cols = sheet.headers.size();
    for (const auto &r : sheet.rows) cols = qMax(cols, r.size());
    QStringList headers = sheet.headers;
    while (headers.size() < cols) headers.append(tr("列%1").arg(headers.size() + 1));
    table->setColumnCount(cols);
    table->setHorizontalHeaderLabels(headers);
    table->setRowCount(sheet.rows.size());
    for (int r = 0; r < sheet.rows.size(); ++r) {
      const auto &row = sheet.rows.at(r);
      for (int c = 0; c < cols; ++c) {
        auto *item = new QTableWidgetItem(row.value(c));
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        table->setItem(r, c, item);
      }
    }
    table->horizontalHeader()->setStretchLastSection(true);
    table->resizeColumnsToContents();
    m_tables.append(table);
    m_sheetTabs->addTab(table, sheet.name);
  }
  m_sheetTabs->tabBar()->setVisible(res.sheets.size() > 1);
  m_stack->setCurrentIndex(kPageSpreadsheet);
}

QString OfficePreviewWidget::buildDocStyleSheet() const {
  const auto &tk = PaleoTheme::tokens();
  return PaleoTheme::metricStyleSheet(QStringLiteral(
             "body { font-family: 'IBM Plex Sans SC', sans-serif; color: %1; margin: {spacing.md}px; }"
             "h1, h2, h3, h4 { color: %1; margin-top: {spacing.md}px; margin-bottom: {spacing.xs}px; }"
             "p { line-height: 1.5; margin: {spacing.xs}px 0; }"
             "table { border-collapse: collapse; margin: {spacing.sm}px 0; }"
             "th, td { border: 1px solid %2; padding: {spacing.xs}px {spacing.sm}px; }"
             "th { background-color: %3; }"
             ".slide { border-bottom: 1px solid %2; padding-bottom: {spacing.sm}px; margin-bottom: {spacing.md}px; }"))
      .arg(tk.text.name(), tk.border.name(), tk.surfaceAlt.name());
}

void OfficePreviewWidget::refreshDocumentTheme() {
  if (m_docBrowser && m_docBrowser->document())
    m_docBrowser->document()->setDefaultStyleSheet(buildDocStyleSheet());
}

void OfficePreviewWidget::renderDocx(const paleo::office::ReadResult &res) {
  refreshDocumentTheme();
  m_docBrowser->setHtml(res.html);
  m_stack->setCurrentIndex(kPageDocument);
}

void OfficePreviewWidget::renderPptx(const paleo::office::ReadResult &res) {
  refreshDocumentTheme();
  QString html;
  for (const auto &slide : res.slides) {
    const QString title = slide.title.isEmpty()
                              ? tr("幻灯片 %1").arg(slide.number)
                              : tr("幻灯片 %1 · %2").arg(slide.number).arg(slide.title);
    html.append(QStringLiteral("<div class='slide'><h2>%1</h2>\n").arg(title.toHtmlEscaped()));
    for (const QString &p : slide.paragraphs)
      html.append(QStringLiteral("<p>%1</p>\n").arg(p.toHtmlEscaped()));
    html.append(QStringLiteral("</div>\n"));
  }
  if (html.isEmpty())
    html = QStringLiteral("<p>%1</p>").arg(tr("未检测到可显示的幻灯片文本").toHtmlEscaped());
  m_docBrowser->setHtml(html);
  m_stack->setCurrentIndex(kPageDocument);
}

void OfficePreviewWidget::renderPdf() {
  if (m_pdfDoc->load(m_path) != QPdfDocument::Error::None) {
    m_loaded = false;
    showMessage(tr("PDF 原件无法加载：%1").arg(m_path), true);
    renderLegacyOrEmpty(m_lastResult);
    return;
  }
  m_stack->setCurrentIndex(kPagePdf);
}

void OfficePreviewWidget::renderLegacyOrEmpty(const paleo::office::ReadResult &res) {
  const QString sizeStr = QLocale().formattedDataSize(res.fileSize);
  if (!res.ok) {
    m_emptyInfo->setText(tr("无法内嵌预览：%1\n%2").arg(res.fileName, res.error));
  } else {
    m_emptyInfo->setText(
        tr("%1（%2 · 更新于 %3）\n旧版二进制 Office 格式（.%4）不支持内嵌解析，\n请点击下方按钮使用系统办公软件查看或编辑。")
            .arg(res.fileName, sizeStr, res.modifiedText, res.suffix));
  }
  m_stack->setCurrentIndex(kPageEmpty);
}

void OfficePreviewWidget::applySearchFilter(const QString &needle) {
  const QString q = needle.trimmed();
  if (m_stack->currentIndex() == kPageSpreadsheet) {
    for (QTableWidget *tbl : std::as_const(m_tables)) {
      const int rows = tbl->rowCount();
      const int cols = tbl->columnCount();
      for (int r = 0; r < rows; ++r) {
        bool hit = q.isEmpty();
        for (int c = 0; !hit && c < cols; ++c) {
          if (const QTableWidgetItem *it = tbl->item(r, c))
            hit = it->text().contains(q, Qt::CaseInsensitive);
        }
        tbl->setRowHidden(r, !hit);
      }
    }
  } else if (m_stack->currentIndex() == kPageDocument && !q.isEmpty()) {
    if (!m_docBrowser->find(q)) {
      m_docBrowser->moveCursor(QTextCursor::Start);
      m_docBrowser->find(q);
    }
  }
}

void OfficePreviewWidget::exportCurrentSheetCsv() {
  const int idx = m_sheetTabs->currentIndex();
  if (idx < 0 || idx >= m_lastResult.sheets.size())
    return;
  const auto &sheet = m_lastResult.sheets.at(idx);
  const QString suggested = QFileInfo(m_path).completeBaseName() + QLatin1Char('_') + sheet.name +
                            QStringLiteral(".csv");
  const QString dest = PaleoFileDialog::getSaveFileName(
      this, tr("导出当前工作表为 CSV"), suggested, tr("CSV 文件 (*.csv)"));
  if (dest.isEmpty())
    return;
  QSaveFile out(dest);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
    showMessage(tr("导出失败：%1").arg(out.errorString()), true);
    return;
  }
  out.write("\xEF\xBB\xBF");
  const auto writeRow = [&out](const QStringList &cells) {
    QStringList esc;
    esc.reserve(cells.size());
    for (const QString &c : cells) esc.append(csvEscape(c));
    out.write((esc.join(QLatin1Char(',')) + QLatin1Char('\n')).toUtf8());
  };
  writeRow(sheet.headers);
  for (const QStringList &r : sheet.rows) writeRow(r);
  if (!out.commit()) {
    showMessage(tr("导出失败：%1").arg(out.errorString()), true);
    return;
  }
  showMessage(tr("已导出 CSV：%1").arg(dest));
}
