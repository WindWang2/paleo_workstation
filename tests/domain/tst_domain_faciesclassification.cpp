// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include "../src/domain/faciesclassification.h"

using namespace paleo::crossplot;

class TestDomainFaciesClassification : public QObject
{
  Q_OBJECT

private slots:
  void classificationOptionsDefaults();
  void classColorModuloPalette();
  void classificationDataStructures();
  void wellIntervalGeometry();
  void faciesProductProperties();
  void qMetaTypeDeclaration();
  void mutationDemonstration_paletteCycle();
};

void TestDomainFaciesClassification::classificationOptionsDefaults()
{
  ClassificationOptions opt;
  QCOMPARE(opt.method, Classifier::KMeans);
  QCOMPARE(opt.k, 8);
  QCOMPARE(opt.maxIterations, 100);
  QCOMPARE(opt.manualClass, 0);
  QCOMPARE(opt.seed, 42ULL);
  QCOMPARE(opt.standardize, true);
  QVERIFY(opt.selection.isEmpty());
}

void TestDomainFaciesClassification::classColorModuloPalette()
{
  // 检查首项颜色
  const ClassColor c0 = classColor(0);
  QCOMPARE(c0.red, 166);
  QCOMPARE(c0.green, 206);
  QCOMPARE(c0.blue, 227);

  // 检查第 1 项
  const ClassColor c1 = classColor(1);
  QCOMPARE(c1.red, 31);
  QCOMPARE(c1.green, 120);
  QCOMPARE(c1.blue, 180);
}

void TestDomainFaciesClassification::classificationDataStructures()
{
  Classification res;
  QCOMPARE(res.ok, false);
  QCOMPARE(res.cancelled, false);
  QVERIFY(res.labels.empty());
}

void TestDomainFaciesClassification::wellIntervalGeometry()
{
  WellInterval wi;
  QCOMPARE(wi.classId, -1);
  QCOMPARE(wi.top, 0.0);
  QCOMPARE(wi.base, 0.0);
  QCOMPARE(wi.sampleCount, 0);
}

void TestDomainFaciesClassification::faciesProductProperties()
{
  FaciesProduct prod;
  QCOMPARE(prod.ok, false);
}

void TestDomainFaciesClassification::qMetaTypeDeclaration()
{
  const QMetaType mt = QMetaType::fromType<ClassificationOptions>();
  QVERIFY(mt.isValid());
}

void TestDomainFaciesClassification::mutationDemonstration_paletteCycle()
{
  // 变异测试示范：调色板必须严格在 12 个离散色间循环
  for (int code = 0; code < 36; ++code)
  {
    const ClassColor current = classColor(code);
    const ClassColor expected = classColor(code % 12);
    QCOMPARE(current.red, expected.red);
    QCOMPARE(current.green, expected.green);
    QCOMPARE(current.blue, expected.blue);
  }
  // 相邻两项颜色绝不相同
  const ClassColor c0 = classColor(0);
  const ClassColor c1 = classColor(1);
  QVERIFY(c0.red != c1.red || c0.green != c1.green || c0.blue != c1.blue);
}

PALEO_QTEST_GUILESS_MAIN(TestDomainFaciesClassification)
#include "tst_domain_faciesclassification.moc"
