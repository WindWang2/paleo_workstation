// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#define main stratigraphyEndpointReferenceMain
#include "../../vendor/Data_service/tests/stratigraphy_endpoint_extrapolation_tests.cpp"
#undef main

class TestStratigraphyEndpointExtrapolation : public QObject {
  Q_OBJECT
private slots:
  void vendorReferenceChecks() { QCOMPARE(stratigraphyEndpointReferenceMain(), 0); }
};

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyEndpointExtrapolation)
#include "tst_stratigraphy_endpoint_extrapolation.moc"
