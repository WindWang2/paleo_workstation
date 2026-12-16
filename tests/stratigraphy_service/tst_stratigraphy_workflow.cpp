// 层：测试壳
#include <QtTest/QtTest>
#include "../support/paleo_qtest_batch.h"

#define main stratigraphyWorkflowReferenceMain
#include "../../vendor/Data_service/tests/stratigraphy_workflow_tests.cpp"
#undef main

class TestStratigraphyWorkflow : public QObject {
  Q_OBJECT
private slots:
  void vendorReferenceChecks() { QCOMPARE(stratigraphyWorkflowReferenceMain(), 0); }
};

PALEO_QTEST_GUILESS_MAIN(TestStratigraphyWorkflow)
#include "tst_stratigraphy_workflow.moc"
