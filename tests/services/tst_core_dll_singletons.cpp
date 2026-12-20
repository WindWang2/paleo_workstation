#include "domain/arearules.h"
#include "../support/qgsheadlesstestfixture.h"
#include "qgis/qgisruntime.h"
#include "services/commandspec.h"
#include "services/errorhub.h"
#include "ui/notifications/notificationcenter.h"
#include "ui/paleotheme.h"

#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QPluginLoader>
#include <QTemporaryDir>
#include <QtTest>
#include <QWidget>

#include <qgsproject.h>

class TestCoreDllSingletons : public QObject {
  Q_OBJECT

public:
  explicit TestCoreDllSingletons(QgsHeadlessTestFixture *fixture, QObject *parent = nullptr)
      : QObject(parent), m_fixture(fixture) {}

private slots:
  void singletonsAndResourcesAreSharedAcrossExeAndPluginDll() {
    // 1. Verify paleo_core_sdk resources & AreaRules state
    QVERIFY(QFileInfo::exists(QStringLiteral(":/geology/catalog.json")));
    QVERIFY(QFileInfo::exists(QStringLiteral(":/paleo/fonts/IBMPlexSansSC-Regular.otf")));

    QTemporaryDir areaDir;
    QVERIFY(areaDir.isValid());
    AreaRules::setProjectDir(areaDir.path());
    QCOMPARE(AreaRules::activeProjectDir(), areaDir.path());

    // 2. Verify paleo_runtime singletons (ErrorHub::global + CommandRegistry dynamic spec)
    ErrorHub hub;
    ErrorHub *prevHub = ErrorHub::global();
    ErrorHub::installGlobal(&hub);

    const QString dynCmdId = QStringLiteral("test.singleton.dynamic.cmd");
    paleo::command::CommandSpec spec;
    spec.commandId = dynCmdId;
    spec.title = "Singleton Probe";
    spec.stageId = QStringLiteral("view");
    spec.kind = paleo::command::CommandKind::View;
    QVERIFY(paleo::command::CommandRegistry::registerDynamicSpec(spec));

    // 3. Verify paleo_data_gis headless fixture + QgsProject::instance()
    QVERIFY(m_fixture != nullptr && m_fixture->isReady());
    QVERIFY(QgisRuntime::isInitialized());
    QgsProject *exeProj = m_fixture->project();
    QVERIFY(exeProj != nullptr);
    QCOMPARE(exeProj, QgsProject::instance());

    // 4. Verify paleo_ui_kit singletons (PaleoTheme + NotificationCenter)
    QWidget hostWidget;
    NotificationCenter presenter(&hostWidget, &hub);
    QVERIFY(NotificationCenter::hasPresenter(&hub));
    const PaleoTheme::Theme prevTheme = PaleoTheme::currentTheme();
    PaleoTheme::applyDarkTheme();
    QCOMPARE(static_cast<int>(PaleoTheme::currentTheme()), static_cast<int>(PaleoTheme::Theme::Dark));

    // Load probe plugin DLL dynamically from PALEO_TEST_PLUGIN_DIR
    QDir pluginDir(QStringLiteral(PALEO_TEST_PLUGIN_DIR));
    const QStringList candidates = pluginDir.entryList(
        QStringList{QStringLiteral("*tst_singleton_probe_plugin*")}, QDir::Files);
    QString pluginPath;
    for (const QString &entry : candidates) {
      if (entry.endsWith(QLatin1String(".dll"), Qt::CaseInsensitive) ||
          entry.endsWith(QLatin1String(".so")) ||
          entry.endsWith(QLatin1String(".dylib"))) {
        pluginPath = pluginDir.filePath(entry);
        break;
      }
    }
    QVERIFY2(!pluginPath.isEmpty(), qPrintable(QStringLiteral("Probe plugin not found in %1").arg(pluginDir.path())));

    QPluginLoader loader(pluginPath);
    QVERIFY2(loader.load(), qPrintable(loader.errorString()));
    QObject *probe = loader.instance();
    QVERIFY(probe != nullptr);

    quintptr dllErrorHubPtr = 0;
    QVERIFY(QMetaObject::invokeMethod(probe, "errorHubGlobalPtr", Qt::DirectConnection,
                                      Q_RETURN_ARG(quintptr, dllErrorHubPtr)));
    QCOMPARE(dllErrorHubPtr, reinterpret_cast<quintptr>(&hub));

    bool dllHasDynCmd = false;
    QVERIFY(QMetaObject::invokeMethod(probe, "commandRegistryContains", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, dllHasDynCmd), Q_ARG(QString, dynCmdId)));
    QVERIFY(dllHasDynCmd);

    QString dllAreaDir;
    QVERIFY(QMetaObject::invokeMethod(probe, "areaRulesProjectDir", Qt::DirectConnection,
                                      Q_RETURN_ARG(QString, dllAreaDir)));
    QCOMPARE(dllAreaDir, areaDir.path());

    quintptr dllQgsProjPtr = 0;
    QVERIFY(QMetaObject::invokeMethod(probe, "qgsProjectInstancePtr", Qt::DirectConnection,
                                      Q_RETURN_ARG(quintptr, dllQgsProjPtr)));
    QCOMPARE(dllQgsProjPtr, reinterpret_cast<quintptr>(exeProj));

    bool dllQgisInit = false;
    QVERIFY(QMetaObject::invokeMethod(probe, "qgisRuntimeInitialized", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, dllQgisInit)));
    QVERIFY(dllQgisInit);

    int dllTheme = -1;
    QVERIFY(QMetaObject::invokeMethod(probe, "paleoThemeCurrent", Qt::DirectConnection,
                                      Q_RETURN_ARG(int, dllTheme)));
    QCOMPARE(dllTheme, static_cast<int>(PaleoTheme::Theme::Dark));

    bool dllHasPresenter = false;
    QVERIFY(QMetaObject::invokeMethod(probe, "notificationHasPresenter", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, dllHasPresenter),
                                      Q_ARG(quintptr, reinterpret_cast<quintptr>(&hub))));
    QVERIFY(dllHasPresenter);

    bool dllGeoQrc = false;
    QVERIFY(QMetaObject::invokeMethod(probe, "hasGeologyQrc", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, dllGeoQrc)));
    QVERIFY(dllGeoQrc);

    bool dllFontsQrc = false;
    QVERIFY(QMetaObject::invokeMethod(probe, "hasFontsQrc", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, dllFontsQrc)));
    QVERIFY(dllFontsQrc);

    loader.unload();
    PaleoTheme::applyTheme(prevTheme);
    paleo::command::CommandRegistry::unregisterDynamicSpec(dynCmdId);
    ErrorHub::installGlobal(prevHub);
    AreaRules::reset();
  }

private:
  QgsHeadlessTestFixture *m_fixture = nullptr;
};

int main(int argc, char *argv[]) {
  QgsHeadlessTestFixture qgisFixture;
  TestCoreDllSingletons tc(&qgisFixture);
  return QTest::qExec(&tc, argc, argv);
}
#include "tst_core_dll_singletons.moc"
