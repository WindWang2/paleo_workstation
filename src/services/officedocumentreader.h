// 层：数据
#pragma once

#include "domain/paleoexport.h"

#include <functional>
#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::office {

enum class DocKind {
  Unsupported,
  Pdf,
  Spreadsheet,
  Docx,
  Pptx,
  LegacyBinary,
};

struct SheetData {
  QString name;
  QStringList headers;
  QVector<QStringList> rows;
  int totalRows = 0;
  bool truncated = false;
};

struct SlideData {
  int number = 0;
  QString title;
  QStringList paragraphs;
};

struct ReadResult {
  bool ok = false;
  DocKind kind = DocKind::Unsupported;
  QString error;
  QString path;
  QString fileName;
  QString suffix;
  qint64 fileSize = 0;
  QString modifiedText;
  QString sha256;
  bool shaChecked = false;
  bool shaMatched = true;
  QVector<SheetData> sheets;
  QString html;
  int paragraphCount = 0;
  int charCount = 0;
  QVector<SlideData> slides;
  QStringList issues;
};

// 支持的文档扩展名：.pdf/.xlsx/.csv/.tsv/.docx/.pptx/.doc/.xls/.ppt
PALEO_DOMAIN_SERVICES_EXPORT bool supportsPath(const QString &path);
PALEO_DOMAIN_SERVICES_EXPORT QString kindDisplayName(DocKind kind, const QString &suffix = {});
PALEO_DOMAIN_SERVICES_EXPORT ReadResult readDocument(const QString &path,
                                                     const QString &expectedSha = {},
                                                     const std::function<bool()> &cancelled = {});

} // namespace paleo::office
