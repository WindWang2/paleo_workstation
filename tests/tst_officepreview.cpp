// 层：测试壳
#include <QtTest>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>

#include "../src/services/officedocumentreader.h"
#include "../src/ui/datapreview/officepreviewwidget.h"
#include "../src/ui/paleotheme.h"

using namespace paleo::office;

namespace {

QString fixturePath(const QString &name) {
  return QFINDTESTDATA(QStringLiteral("fixtures/office/") + name);
}

QString sha256Hex(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return {};
  QCryptographicHash h(QCryptographicHash::Sha256);
  h.addData(&f);
  return QString::fromLatin1(h.result().toHex());
}

} // namespace

class TestOfficePreview : public QObject {
  Q_OBJECT
private slots:
  void supportsExpectedExtensions() {
    for (const char *ext : {"doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "tsv", "pdf"})
      QVERIFY(OfficePreviewWidget::supports(QStringLiteral("a.%1").arg(QLatin1String(ext))));
    QVERIFY(!OfficePreviewWidget::supports(QStringLiteral("a.segy")));
    QVERIFY(!OfficePreviewWidget::supports(QStringLiteral("a.las")));
  }

  void readsXlsxFixture() {
    const QString path = fixturePath(QStringLiteral("sample.xlsx"));
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));
    const ReadResult res = readDocument(path, sha256Hex(path));
    QVERIFY2(res.ok, qPrintable(res.error));
    QCOMPARE(res.kind, DocKind::Spreadsheet);
    QVERIFY(res.shaChecked && res.shaMatched);
    QVERIFY(!res.sheets.isEmpty());
    QVERIFY(!res.sheets.first().headers.isEmpty() || !res.sheets.first().rows.isEmpty());
  }

  void readsDocxFixture() {
    const QString path = fixturePath(QStringLiteral("sample.docx"));
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));
    const ReadResult res = readDocument(path);
    QVERIFY2(res.ok, qPrintable(res.error));
    QCOMPARE(res.kind, DocKind::Docx);
    QVERIFY(!res.html.isEmpty());
    QVERIFY(res.paragraphCount > 0);
  }

  void readsPptxFixture() {
    const QString path = fixturePath(QStringLiteral("sample.pptx"));
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));
    const ReadResult res = readDocument(path);
    QVERIFY2(res.ok, qPrintable(res.error));
    QCOMPARE(res.kind, DocKind::Pptx);
    QVERIFY(!res.slides.isEmpty());
  }

  void handlesLegacyBinaryHonesty() {
    const QString path = fixturePath(QStringLiteral("sample.ppt"));
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));
    const ReadResult res = readDocument(path);
    QVERIFY(res.ok);
    QCOMPARE(res.kind, DocKind::LegacyBinary);
  }

  void readsCsvWithQuotesAndFiltersInWidget() {
    QTemporaryDir dir;
    const QString csv = dir.filePath(QStringLiteral("wells.csv"));
    QFile f(csv);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("\xEF\xBB\xBFWell,Depth,Note\nA1,1200,\"sand, shale\"\nB2,1500,mud\n");
    f.close();

    OfficePreviewWidget w(csv);
    QSignalSpy done(&w, &OfficePreviewWidget::loadFinished);
    QVERIFY(done.wait(5000));
    QCOMPARE(done.first().first().toBool(), true);
    QCOMPARE(w.documentKind(), DocKind::Spreadsheet);

    auto *tabs = w.findChild<QTabWidget *>(QStringLiteral("officeSheetTabs"));
    QVERIFY(tabs && tabs->count() == 1);
    auto *tbl = qobject_cast<QTableWidget *>(tabs->widget(0));
    QVERIFY(tbl);
    QCOMPARE(tbl->rowCount(), 2);
    QCOMPARE(tbl->item(0, 2)->text(), QStringLiteral("sand, shale"));

    auto *search = w.findChild<QLineEdit *>(QStringLiteral("officeSearchEdit"));
    QVERIFY(search);
    search->setText(QStringLiteral("mud"));
    QVERIFY(tbl->isRowHidden(0));
    QVERIFY(!tbl->isRowHidden(1));
  }

  void widgetRendersXlsxAndCapturesShots() {
    const QString path = fixturePath(QStringLiteral("sample.xlsx"));
    PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
    OfficePreviewWidget w(path);
    w.resize(960, 620);
    w.show();
    QSignalSpy done(&w, &OfficePreviewWidget::loadFinished);
    QVERIFY(done.wait(5000));
    QCOMPARE(done.first().first().toBool(), true);
    QCoreApplication::processEvents();
    const QString dir = qEnvironmentVariable("PALEO_UI_SCREENSHOT_DIR");
    if (!dir.isEmpty()) {
      QVERIFY(QDir().mkpath(dir));
      QVERIFY(w.grab().save(QDir(dir).filePath(QStringLiteral("office_xlsx_light.png"))));
      PaleoTheme::applyTheme(PaleoTheme::Theme::Dark);
      QCoreApplication::processEvents();
      QVERIFY(w.grab().save(QDir(dir).filePath(QStringLiteral("office_xlsx_dark.png"))));
      PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
    }
  }

  void rejectsShaMismatchAndCorruptFile() {
    const QString path = fixturePath(QStringLiteral("sample.docx"));
    const ReadResult badSha = readDocument(path, QStringLiteral("0000000000000000"));
    QVERIFY(!badSha.ok);
    QVERIFY(badSha.shaChecked && !badSha.shaMatched);

    QTemporaryDir dir;
    const QString broken = dir.filePath(QStringLiteral("broken.docx"));
    QFile f(broken);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("not a zip archive");
    f.close();
    const ReadResult badZip = readDocument(broken);
    QVERIFY(!badZip.ok);
    QVERIFY(!badZip.error.isEmpty());
  }

  void widgetRendersDocxInTextBrowser() {
    const QString path = fixturePath(QStringLiteral("sample.docx"));
    OfficePreviewWidget w(path);
    QSignalSpy done(&w, &OfficePreviewWidget::loadFinished);
    QVERIFY(done.wait(5000));
    QCOMPARE(done.first().first().toBool(), true);
    auto *browser = w.findChild<QTextBrowser *>(QStringLiteral("officeDocBrowser"));
    QVERIFY(browser && !browser->toPlainText().trimmed().isEmpty());
    auto *stack = w.findChild<QStackedWidget *>(QStringLiteral("officeContentStack"));
    QVERIFY(stack && stack->currentIndex() == 2);
    const QString dir = qEnvironmentVariable("PALEO_UI_SCREENSHOT_DIR");
    if (!dir.isEmpty()) {
      w.resize(960, 620);
      w.show();
      PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
      QCoreApplication::processEvents();
      QVERIFY(QDir().mkpath(dir));
      QVERIFY(w.grab().save(QDir(dir).filePath(QStringLiteral("office_docx_light.png"))));
      PaleoTheme::applyTheme(PaleoTheme::Theme::Dark);
      QCoreApplication::processEvents();
      QVERIFY(w.grab().save(QDir(dir).filePath(QStringLiteral("office_docx_dark.png"))));
      PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
    }
  }
};

QTEST_MAIN(TestOfficePreview)
#include "tst_officepreview.moc"
