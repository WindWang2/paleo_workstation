// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "services/officedocumentreader.h"

#include <atomic>
#include <memory>
#include <QVector>
#include <QWidget>

class PaleoTaskService;
class QLabel;
class QLineEdit;
class QPdfDocument;
class QPdfView;
class QStackedWidget;
class QTabWidget;
class QTableWidget;
class QTextBrowser;
class QToolButton;

// 原生 C++/Qt6 文档与表格预览组件（零 WebEngine、零外部编辑器依赖）。
//   · PDF        → QtPdf (QPdfDocument / QPdfView)
//   · XLSX/CSV   → 多工作表 QTableWidget（搜索筛选、复制、导出 CSV）
//   · DOCX/PPTX  → 轻量结构化正文/幻灯片大纲（QTextBrowser）
//   · DOC/XLS/PPT→ 元信息卡片 + 「系统打开」
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT OfficePreviewWidget : public QWidget {
  Q_OBJECT
public:
  explicit OfficePreviewWidget(const QString &path,
                               const QString &expectedSha = {},
                               QWidget *parent = nullptr,
                               PaleoTaskService *tasks = nullptr,
                               const QString &projectDir = {});
  ~OfficePreviewWidget() override;

  static bool supports(const QString &path);
  paleo::office::DocKind documentKind() const { return m_lastResult.kind; }
  bool isLoaded() const { return m_loaded; }
  void showMessage(const QString &text, bool error = false);

signals:
  void loadFinished(bool ok);
  void previewClosed();

private:
  void open();
  void applyResult(const paleo::office::ReadResult &res);
  void renderSpreadsheet(const paleo::office::ReadResult &res);
  void renderDocx(const paleo::office::ReadResult &res);
  void renderPptx(const paleo::office::ReadResult &res);
  void renderPdf();
  void renderLegacyOrEmpty(const paleo::office::ReadResult &res);
  void applySearchFilter(const QString &needle);
  void exportCurrentSheetCsv();
  void refreshDocumentTheme();
  QString buildDocStyleSheet() const;

  QString m_path;
  QString m_sha;
  QString m_projectDir;
  PaleoTaskService *m_tasks = nullptr;
  std::shared_ptr<std::atomic_bool> m_readCancelled;
  quint64 m_generation = 0;
  bool m_loaded = false;
  paleo::office::ReadResult m_lastResult;

  QLabel *m_kindBadge = nullptr;
  QLabel *m_metaLabel = nullptr;
  QLineEdit *m_searchEdit = nullptr;
  QToolButton *m_exportCsvBtn = nullptr;
  QToolButton *m_zoomOutBtn = nullptr;
  QToolButton *m_zoomInBtn = nullptr;
  QToolButton *m_fitWidthBtn = nullptr;
  QLabel *m_status = nullptr;
  QStackedWidget *m_stack = nullptr;
  QTabWidget *m_sheetTabs = nullptr;
  QVector<QTableWidget *> m_tables;
  QTextBrowser *m_docBrowser = nullptr;
  QPdfDocument *m_pdfDoc = nullptr;
  QPdfView *m_pdfView = nullptr;
  QLabel *m_emptyInfo = nullptr;
  QLabel *m_footerNote = nullptr;
};
