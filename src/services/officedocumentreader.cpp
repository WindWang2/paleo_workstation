// 层：数据
#include "officedocumentreader.h"

#include "../io/outsourceworkbook.h"
#include "../io/ziparchive.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <algorithm>

namespace paleo::office {
namespace {

constexpr int kMaxSheets = 64;
constexpr int kMaxRowsPerSheet = 2000;
constexpr int kMaxCellChars = 4096;
constexpr int kMaxDocParagraphs = 5000;
constexpr int kMaxDocChars = 500000;
constexpr qint64 kMaxCsvBytes = 8LL * 1024 * 1024;
constexpr qint64 kMaxXmlBytes = 32LL * 1024 * 1024;

QString trText(const char *text) {
  return QCoreApplication::translate("OfficeDocumentReader", text);
}

bool isCancelled(const std::function<bool()> &cancelled) {
  return cancelled && cancelled();
}

QString computeFileSha256(const QString &path, QString *error,
                          const std::function<bool()> &cancelled) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    if (error)
      *error = f.errorString();
    return {};
  }
  QCryptographicHash hash(QCryptographicHash::Sha256);
  while (!f.atEnd()) {
    if (isCancelled(cancelled))
      return {};
    const QByteArray chunk = f.read(1024 * 1024);
    if (f.error() != QFile::NoError) {
      if (error)
        *error = f.errorString();
      return {};
    }
    if (!chunk.isEmpty())
      hash.addData(chunk);
  }
  return QString::fromLatin1(hash.result().toHex());
}

bool rejectDtd(const QByteArray &xml, QString *error) {
  QXmlStreamReader r(xml);
  while (!r.atEnd()) {
    const auto tok = r.readNext();
    if (tok == QXmlStreamReader::DTD) {
      if (error)
        *error = trText("文档包含 DTD/实体声明，出于安全考虑已拒收");
      return false;
    }
    if (tok == QXmlStreamReader::Invalid) {
      if (error)
        *error = r.errorString();
      return false;
    }
    if (tok == QXmlStreamReader::StartElement)
      break;
  }
  return true;
}

QStringList parseDelimitedLine(const QString &src, QChar delim, int *pos) {
  QStringList row;
  QString cell;
  bool inQuotes = false;
  const int len = src.size();
  while (*pos < len) {
    const QChar ch = src.at(*pos);
    ++(*pos);
    if (inQuotes) {
      if (ch == QLatin1Char('"')) {
        if (*pos < len && src.at(*pos) == QLatin1Char('"')) {
          cell.append(QLatin1Char('"'));
          ++(*pos);
        } else {
          inQuotes = false;
        }
      } else {
        cell.append(ch);
      }
      continue;
    }
    if (ch == QLatin1Char('"') && cell.isEmpty()) {
      inQuotes = true;
    } else if (ch == delim) {
      row.append(cell.left(kMaxCellChars));
      cell.clear();
    } else if (ch == QLatin1Char('\n')) {
      row.append(cell.left(kMaxCellChars));
      return row;
    } else if (ch == QLatin1Char('\r')) {
      if (*pos < len && src.at(*pos) == QLatin1Char('\n'))
        ++(*pos);
      row.append(cell.left(kMaxCellChars));
      return row;
    } else {
      cell.append(ch);
    }
  }
  row.append(cell.left(kMaxCellChars));
  return row;
}

void readCsvDocument(const QString &path, QChar delim, ReadResult &out,
                     const std::function<bool()> &cancelled) {
  out.kind = DocKind::Spreadsheet;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    out.error = trText("无法打开文件：%1").arg(f.errorString());
    return;
  }
  const QByteArray raw = f.read(kMaxCsvBytes + 1);
  const bool byteTruncated = raw.size() > kMaxCsvBytes;
  QByteArray slice = byteTruncated ? raw.left(int(kMaxCsvBytes)) : raw;
  if (slice.startsWith("\xEF\xBB\xBF"))
    slice = slice.mid(3);
  const QString text = QString::fromUtf8(slice);

  SheetData sheet;
  sheet.name = QFileInfo(path).completeBaseName();
  int pos = 0;
  bool gotHeader = false;
  while (pos < text.size()) {
    if (isCancelled(cancelled)) {
      out.error = trText("已取消");
      return;
    }
    const QStringList row = parseDelimitedLine(text, delim, &pos);
    const bool allEmpty = std::all_of(row.cbegin(), row.cend(),
                                      [](const QString &c) { return c.trimmed().isEmpty(); });
    if (allEmpty && !gotHeader)
      continue;
    if (!gotHeader) {
      sheet.headers = row;
      gotHeader = true;
      continue;
    }
    ++sheet.totalRows;
    if (sheet.rows.size() < kMaxRowsPerSheet)
      sheet.rows.append(row);
    else
      sheet.truncated = true;
  }
  if (byteTruncated) {
    sheet.truncated = true;
    out.issues.append(trText("文件超过 8 MB 预览上限，仅显示前段内容"));
  }
  if (sheet.truncated)
    out.issues.append(trText("工作表仅预览前 %1 行，完整数据请点击「系统打开」").arg(kMaxRowsPerSheet));
  out.sheets.append(std::move(sheet));
  out.ok = true;
}

void readXlsxDocument(const QString &path, ReadResult &out,
                      const std::function<bool()> &cancelled) {
  out.kind = DocKind::Spreadsheet;
  if (isCancelled(cancelled)) {
    out.error = trText("已取消");
    return;
  }
  const paleo::io::WorkbookReadResult wb = paleo::io::readWorkbook(path);
  if (isCancelled(cancelled)) {
    out.error = trText("已取消");
    return;
  }
  if (!wb.ok) {
    out.error = wb.error.isEmpty() ? trText("无法解析 XLSX 工作簿") : wb.error;
    return;
  }
  out.issues.append(wb.issues);
  const int count = qMin(wb.sheets.size(), kMaxSheets);
  if (wb.sheets.size() > kMaxSheets)
    out.issues.append(trText("工作簿超过 %1 张工作表，仅显示前 %1 张").arg(kMaxSheets));
  for (int i = 0; i < count; ++i) {
    if (isCancelled(cancelled)) {
      out.error = trText("已取消");
      return;
    }
    const auto &src = wb.sheets.at(i);
    SheetData dst;
    dst.name = src.name;
    dst.headers.reserve(src.headers.size());
    for (const QString &h : src.headers)
      dst.headers.append(h.left(kMaxCellChars));
    dst.totalRows = src.rows.size();
    dst.truncated = src.rows.size() > kMaxRowsPerSheet;
    const int nRows = qMin(src.rows.size(), kMaxRowsPerSheet);
    dst.rows.reserve(nRows);
    for (int r = 0; r < nRows; ++r) {
      QStringList row;
      row.reserve(src.rows.at(r).size());
      for (const QString &c : src.rows.at(r))
        row.append(c.left(kMaxCellChars));
      dst.rows.append(std::move(row));
    }
    if (dst.truncated) {
      out.issues.append(trText("工作表「%1」共 %2 行，仅预览前 %3 行")
                            .arg(dst.name)
                            .arg(dst.totalRows)
                            .arg(kMaxRowsPerSheet));
    }
    out.sheets.append(std::move(dst));
  }
  out.ok = true;
}

int parseHeadingLevel(const QString &styleVal) {
  static const QRegularExpression re(QStringLiteral("^(?:heading|标题)\\s*([1-6])$"),
                                     QRegularExpression::CaseInsensitiveOption);
  const auto m = re.match(styleVal.trimmed());
  return m.hasMatch() ? m.captured(1).toInt() : 0;
}

void readDocxDocument(const QString &path, ReadResult &out,
                      const std::function<bool()> &cancelled) {
  out.kind = DocKind::Docx;
  if (isCancelled(cancelled)) {
    out.error = trText("已取消");
    return;
  }
  QString zipErr;
  const QByteArray archive = paleo::io::zipReadArchive(path, &zipErr);
  if (archive.isEmpty()) {
    out.error = zipErr.isEmpty() ? trText("无法读取 DOCX 压缩包") : zipErr;
    return;
  }
  const auto list = paleo::io::zipListBytes(archive);
  if (!list.ok) {
    out.error = list.error.isEmpty() ? trText("DOCX 目录损坏") : list.error;
    return;
  }
  const auto *entry = list.entry(QStringLiteral("word/document.xml"));
  if (!entry) {
    out.error = trText("DOCX 缺少 word/document.xml");
    return;
  }
  if (entry->uncompressedSize > std::uint64_t(kMaxXmlBytes)) {
    out.error = trText("DOCX 正文 XML 过大，已跳过内嵌解析，请点击「系统打开」");
    return;
  }
  QByteArray xml;
  if (!paleo::io::zipExtractEntry(archive, *entry, &xml, &zipErr)) {
    out.error = zipErr.isEmpty() ? trText("DOCX 解压失败") : zipErr;
    return;
  }
  if (!rejectDtd(xml, &out.error))
    return;

  QXmlStreamReader r(xml);
  QString html;
  QString curPara;
  int heading = 0;
  bool inParagraph = false;
  bool inTable = false;
  bool inCell = false;
  bool truncated = false;
  int rowIndex = 0;

  const auto flushPara = [&] {
    const QString text = curPara.trimmed();
    curPara.clear();
    if (text.isEmpty() && !inCell)
      return;
    if (out.paragraphCount >= kMaxDocParagraphs || out.charCount >= kMaxDocChars) {
      truncated = true;
      return;
    }
    ++out.paragraphCount;
    out.charCount += text.size();
    const QString escaped = text.toHtmlEscaped();
    if (inCell) {
      html.append(escaped);
    } else if (heading >= 1 && heading <= 6) {
      html.append(QStringLiteral("<h%1>%2</h%1>\n").arg(heading).arg(escaped));
    } else {
      html.append(QStringLiteral("<p>%1</p>\n").arg(escaped));
    }
  };

  while (!r.atEnd() && !truncated) {
    if (isCancelled(cancelled)) {
      out.error = trText("已取消");
      return;
    }
    const auto tok = r.readNext();
    if (tok == QXmlStreamReader::Invalid) {
      out.error = trText("DOCX XML 解析失败：%1").arg(r.errorString());
      return;
    }
    const QStringView local = r.name();
    if (tok == QXmlStreamReader::StartElement) {
      if (local == u"tbl") {
        inTable = true;
        rowIndex = 0;
        html.append(QStringLiteral("<table>\n"));
      } else if (local == u"tr" && inTable) {
        html.append(QStringLiteral("<tr>"));
      } else if (local == u"tc" && inTable) {
        inCell = true;
        html.append(rowIndex == 0 ? QStringLiteral("<th>") : QStringLiteral("<td>"));
      } else if (local == u"p") {
        inParagraph = true;
        heading = 0;
        curPara.clear();
      } else if (local == u"pStyle" && inParagraph) {
        heading = parseHeadingLevel(r.attributes().value(QStringLiteral("w:val")).toString());
        if (heading == 0)
          heading = parseHeadingLevel(r.attributes().value(QStringLiteral("val")).toString());
      } else if (local == u"t" && inParagraph) {
        curPara.append(r.readElementText(QXmlStreamReader::IncludeChildElements));
      } else if (local == u"tab" && inParagraph) {
        curPara.append(QLatin1Char('\t'));
      } else if (local == u"br" && inParagraph) {
        curPara.append(QLatin1Char('\n'));
      }
    } else if (tok == QXmlStreamReader::EndElement) {
      if (local == u"p" && inParagraph) {
        flushPara();
        inParagraph = false;
      } else if (local == u"tc" && inCell) {
        html.append(rowIndex == 0 ? QStringLiteral("</th>") : QStringLiteral("</td>"));
        inCell = false;
      } else if (local == u"tr" && inTable) {
        html.append(QStringLiteral("</tr>\n"));
        ++rowIndex;
      } else if (local == u"tbl" && inTable) {
        html.append(QStringLiteral("</table>\n"));
        inTable = false;
      }
    }
  }
  if (truncated)
    out.issues.append(trText("正文内容较长，已截断显示；完整排版请点击「系统打开」"));
  if (html.isEmpty())
    html = QStringLiteral("<p>%1</p>").arg(trText("未检测到可显示的文本段落").toHtmlEscaped());
  out.html = std::move(html);
  out.ok = true;
}

void readPptxDocument(const QString &path, ReadResult &out,
                      const std::function<bool()> &cancelled) {
  out.kind = DocKind::Pptx;
  if (isCancelled(cancelled)) {
    out.error = trText("已取消");
    return;
  }
  QString zipErr;
  const QByteArray archive = paleo::io::zipReadArchive(path, &zipErr);
  if (archive.isEmpty()) {
    out.error = zipErr.isEmpty() ? trText("无法读取 PPTX 压缩包") : zipErr;
    return;
  }
  const auto list = paleo::io::zipListBytes(archive);
  if (!list.ok) {
    out.error = list.error.isEmpty() ? trText("PPTX 目录损坏") : list.error;
    return;
  }
  static const QRegularExpression slideRe(QStringLiteral("^ppt/slides/slide(\\d+)\\.xml$"));
  QVector<QPair<int, paleo::io::ZipEntry>> slideEntries;
  for (const auto &e : list.entries) {
    const auto m = slideRe.match(e.name);
    if (m.hasMatch())
      slideEntries.append({m.captured(1).toInt(), e});
  }
  std::sort(slideEntries.begin(), slideEntries.end(),
            [](const auto &a, const auto &b) { return a.first < b.first; });

  bool truncated = false;
  for (const auto &pair : std::as_const(slideEntries)) {
    if (isCancelled(cancelled)) {
      out.error = trText("已取消");
      return;
    }
    if (pair.second.uncompressedSize > std::uint64_t(kMaxXmlBytes)) {
      out.issues.append(trText("第 %1 张幻灯片 XML 过大，已跳过").arg(pair.first));
      continue;
    }
    QByteArray xml;
    if (!paleo::io::zipExtractEntry(archive, pair.second, &xml, &zipErr)) {
      out.issues.append(trText("第 %1 张幻灯片读取失败：%2").arg(pair.first).arg(zipErr));
      continue;
    }
    if (!rejectDtd(xml, &out.error))
      return;
    SlideData slide;
    slide.number = pair.first;
    QXmlStreamReader r(xml);
    bool inShape = false;
    bool isTitleShape = false;
    bool inPara = false;
    QString para;
    while (!r.atEnd() && !truncated) {
      if (isCancelled(cancelled)) {
        out.error = trText("已取消");
        return;
      }
      const auto tok = r.readNext();
      if (tok == QXmlStreamReader::Invalid) {
        out.issues.append(trText("第 %1 张幻灯片 XML 损坏").arg(pair.first));
        break;
      }
      const QStringView local = r.name();
      if (tok == QXmlStreamReader::StartElement) {
        if (local == u"sp") {
          inShape = true;
          isTitleShape = false;
        } else if (local == u"ph" && inShape) {
          const QString t = r.attributes().value(QStringLiteral("type")).toString();
          isTitleShape = (t == QLatin1String("title") || t == QLatin1String("ctrTitle"));
        } else if (local == u"p" && inShape) {
          inPara = true;
          para.clear();
        } else if (local == u"t" && inPara) {
          para.append(r.readElementText(QXmlStreamReader::IncludeChildElements));
        }
      } else if (tok == QXmlStreamReader::EndElement) {
        if (local == u"p" && inPara) {
          const QString text = para.trimmed();
          if (!text.isEmpty()) {
            if (out.charCount + text.size() > kMaxDocChars) {
              truncated = true;
            } else {
              out.charCount += text.size();
              ++out.paragraphCount;
              if (isTitleShape && slide.title.isEmpty())
                slide.title = text;
              else
                slide.paragraphs.append(text);
            }
          }
          inPara = false;
        } else if (local == u"sp") {
          inShape = false;
          isTitleShape = false;
        }
      }
    }
    out.slides.append(std::move(slide));
    if (truncated)
      break;
  }
  if (truncated)
    out.issues.append(trText("幻灯片文本较长，已截断显示；完整演示请点击「系统打开」"));
  if (out.slides.isEmpty())
    out.issues.append(trText("未检测到幻灯片文本内容"));
  out.ok = true;
}

} // namespace

bool supportsPath(const QString &path) {
  static const QStringList kExts = {
      QStringLiteral("pdf"),  QStringLiteral("xlsx"), QStringLiteral("xls"),
      QStringLiteral("csv"),  QStringLiteral("tsv"),  QStringLiteral("docx"),
      QStringLiteral("doc"),  QStringLiteral("pptx"), QStringLiteral("ppt"),
  };
  return kExts.contains(QFileInfo(path).suffix().toLower());
}

QString kindDisplayName(DocKind kind, const QString &suffix) {
  switch (kind) {
  case DocKind::Pdf:
    return QStringLiteral("PDF");
  case DocKind::Spreadsheet:
    return suffix.isEmpty() ? trText("表格") : suffix.toUpper();
  case DocKind::Docx:
    return QStringLiteral("DOCX");
  case DocKind::Pptx:
    return QStringLiteral("PPTX");
  case DocKind::LegacyBinary:
    return suffix.isEmpty() ? trText("旧版 Office") : suffix.toUpper();
  default:
    return suffix.toUpper();
  }
}

ReadResult readDocument(const QString &path, const QString &expectedSha,
                        const std::function<bool()> &cancelled) {
  ReadResult out;
  out.path = path;
  if (isCancelled(cancelled)) {
    out.error = trText("已取消");
    return out;
  }
  const QFileInfo fi(path);
  out.fileName = fi.fileName();
  out.suffix = fi.suffix().toLower();
  if (!fi.exists() || !fi.isFile()) {
    out.error = trText("找不到文档文件：%1").arg(path);
    return out;
  }
  out.fileSize = fi.size();
  out.modifiedText = fi.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"));

  const QString expected = expectedSha.trimmed().toLower();
  if (!expected.isEmpty()) {
    out.shaChecked = true;
    QString hashErr;
    out.sha256 = computeFileSha256(path, &hashErr, cancelled);
    if (isCancelled(cancelled)) {
      out.error = trText("已取消");
      return out;
    }
    if (out.sha256.isEmpty()) {
      out.shaMatched = false;
      out.error = trText("无法校验文件 SHA-256：%1").arg(hashErr);
      return out;
    }
    if (out.sha256 != expected) {
      out.shaMatched = false;
      out.error = trText("文件校验失败（SHA-256 不一致），文件可能已被修改或损坏");
      return out;
    }
  }

  if (out.suffix == QLatin1String("pdf")) {
    out.kind = DocKind::Pdf;
    out.ok = true;
  } else if (out.suffix == QLatin1String("xlsx")) {
    readXlsxDocument(path, out, cancelled);
  } else if (out.suffix == QLatin1String("csv")) {
    readCsvDocument(path, QLatin1Char(','), out, cancelled);
  } else if (out.suffix == QLatin1String("tsv")) {
    readCsvDocument(path, QLatin1Char('\t'), out, cancelled);
  } else if (out.suffix == QLatin1String("docx")) {
    readDocxDocument(path, out, cancelled);
  } else if (out.suffix == QLatin1String("pptx")) {
    readPptxDocument(path, out, cancelled);
  } else if (out.suffix == QLatin1String("doc") || out.suffix == QLatin1String("xls") ||
             out.suffix == QLatin1String("ppt")) {
    out.kind = DocKind::LegacyBinary;
    out.ok = true;
  } else {
    out.kind = DocKind::Unsupported;
    out.error = trText("暂不支持内嵌预览的文档格式：%1").arg(out.suffix);
  }
  return out;
}

} // namespace paleo::office
