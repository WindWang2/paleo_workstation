// 层：测试壳
// #978 窄依赖直测：MappingViewState 不经 MappingWorkbench / QGIS 即可独立实例化验证。
#include "../src/workflow/mappingviewstate.h"

#include <QFile>
#include <QScopedValueRollback>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

class TestMappingViewState : public QObject
{
  Q_OBJECT

private slots:
  void componentHeaderKeepsNarrowBoundary()
  {
    QFile f(QString::fromUtf8(PALEO_SOURCE_DIR) + QStringLiteral("/src/workflow/mappingviewstate.h"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString rawSrc = QString::fromUtf8(f.readAll());
    QString src; // 仅剥除 // 行注释后判定真实代码依赖（避免注释提及头文件名造成误报），#include 仍全量保留
    for (const QString &line : rawSrc.split(QLatin1Char('\n')))
    {
      const int commentPos = line.indexOf(QStringLiteral("//"));
      src += (commentPos >= 0 ? line.left(commentPos) : line) + QLatin1Char('\n');
    }
    QVERIFY(!src.contains(QStringLiteral("mappingworkbench.h")));
    QVERIFY(!src.contains(QStringLiteral("<qgs")));
    QVERIFY(!src.contains(QStringLiteral("QtWidgets")));
    QVERIFY(!src.contains(QStringLiteral("QString *")));
  }

  void scaleAndStackOwnedByComponent()
  {
    MappingViewState v;
    QVERIFY(qAbs(v.scale()) < 1e-12);
    v.setDisplayScale(2.5);
    QCOMPARE(v.scale(), 2.5);
    v.scale() = 4.0;
    QCOMPARE(v.scale(), 4.0);
    QVERIFY(&v.edits() != nullptr);
    QVERIFY(!v.edits().canUndo());
  }

  void suppressAndPreserveTruthTableMatchesFacade()
  {
    for (int s = 0; s < 2; ++s) {
      for (int p = 0; p < 2; ++p) {
        MappingViewState v;
        v.supFlag() = (s != 0);
        v.presFlag() = (p != 0);
        const bool expected = (s != 0) || (p != 0);
        QCOMPARE(v.consumeSuppressedProductZoom(), expected);
        QVERIFY(!v.supFlag());
        QCOMPARE(v.presFlag(), p != 0);
        // 第二次消费只保留 preserve（suppress 已清）
        QCOMPARE(v.consumeSuppressedProductZoom(), p != 0);
      }
    }
  }

  void preserveScopeRollbackRestoresFlagOnNestedScopes()
  {
    MappingViewState v;
    {
      QScopedValueRollback<bool> outer(v.presFlag(), true);
      QVERIFY(v.consumeSuppressedProductZoom());
      {
        QScopedValueRollback<bool> inner(v.presFlag(), false);
        QVERIFY(!v.consumeSuppressedProductZoom());
      }
      QVERIFY(v.consumeSuppressedProductZoom());
    }
    QVERIFY(!v.presFlag());
  }

  void resetForProjectClearsUndoAndBumpsGenerationOnly()
  {
    MappingViewState v;
    const quint64 g0 = v.generation();
    v.supFlag() = true;
    v.scale() = 3.0;
    v.resetForProject();
    QVERIFY(v.generation() > g0);
    QVERIFY(!v.edits().canUndo());
    // 原 bindCatalog 不清 suppress 旗标、也不改 displayScale：语义保持
    QVERIFY(v.supFlag());
    QCOMPARE(v.scale(), 3.0);
  }
};

PALEO_QTEST_MAIN(TestMappingViewState)
#include "tst_mappingviewstate.moc"
