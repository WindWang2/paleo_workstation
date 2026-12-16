// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#define main stratigraphyCoreReferenceMain
#include "../../vendor/Data_service/tests/stratigraphy_core_tests.cpp"
#undef main

class TestStratigraphyCore : public QObject {
  Q_OBJECT
private slots:
  void vendorReferenceChecks() { QCOMPARE(stratigraphyCoreReferenceMain(), 0); }
};

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyCore)
#include "tst_stratigraphy_core.moc"
