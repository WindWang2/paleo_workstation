// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#define main stratigraphyTemplateReferenceMain
#include "../../vendor/Data_service/tests/stratigraphy_template_guidance_tests.cpp"
#undef main

class TestStratigraphyTemplateGuidance : public QObject {
  Q_OBJECT
private slots:
  void vendorReferenceChecks() { QCOMPARE(stratigraphyTemplateReferenceMain(), 0); }
};

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyTemplateGuidance)
#include "tst_stratigraphy_template_guidance.moc"
