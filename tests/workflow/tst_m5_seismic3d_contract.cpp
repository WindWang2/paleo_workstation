// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include "ai/chat/domaintools.h"
#include "ai/chat/seismic3ddisplaytools.h"
#include "services/agentseismic3ddisplaycontract.h"
#include "services/hostcallcontext.h"
#include "workflow/agentseismic3ddisplay.h"

using namespace paleo::agent::seismic3ddisplay;

namespace {

QJsonObject references()
{
    return {{QStringLiteral("view_ref"), QStringLiteral("view-1")},
            {QStringLiteral("content_ref"), QStringLiteral("content-1")},
            {QStringLiteral("state_token"), QStringLiteral("token-1")}};
}

QJsonObject withReferences(QJsonObject patch)
{
    const QJsonObject common = references();
    for (auto it = common.constBegin(); it != common.constEnd(); ++it)
        patch.insert(it.key(), it.value());
    return patch;
}

QJsonObject jsonObject(const char *text)
{
    return QJsonDocument::fromJson(QByteArray(text)).object();
}

class FakeAccess final : public Access
{
public:
    QString unavailabilityReason(const QString &) const override { return {}; }
    QJsonObject list(const QJsonObject &) override
    {
        return {{QStringLiteral("ok"), true},
                {QStringLiteral("views"), QJsonArray{}},
                {QStringLiteral("contract"), QLatin1String(kContract)}};
    }
    QJsonObject get(const QString &, const QJsonObject &) override
    {
        return {{QStringLiteral("ok"), true},
                {QStringLiteral("view"), QJsonObject{{QStringLiteral("view_ref"),
                                                       QStringLiteral("view-1")}}}};
    }
    QJsonObject inspect(const QJsonObject &) override
    {
        return {{QStringLiteral("ok"), true}, {QStringLiteral("points"), QJsonArray{}}};
    }
    QJsonObject setCamera(const QString &, const QString &, const QString &,
                          const QJsonObject &, const Completion &done) override
    {
        ++cameraCalls;
        lastPatch = QJsonObject{{QStringLiteral("op"), QStringLiteral("camera")}};
        pending = done;
        return {};
    }
    QJsonObject setRender(const QString &, const QString &, const QString &,
                          const QJsonObject &, const Completion &done) override
    {
        pending = done;
        return {};
    }
    QJsonObject setTransfer(const QString &, const QString &, const QString &,
                            const QJsonObject &, const Completion &done) override
    {
        pending = done;
        return {};
    }
    QJsonObject setOverlays(const QString &, const QString &, const QString &,
                            const QJsonObject &, const Completion &done) override
    {
        pending = done;
        return {};
    }
    QJsonObject clearOverrides(const QString &, const QString &, const QString &,
                               const Completion &done) override
    {
        pending = done;
        return {};
    }
    void cancelPending() override { ++cancelled; }

    QJsonObject lastPatch;
    Completion pending;
    int cancelled = 0;
    int cameraCalls = 0;
};

} // namespace

class TestM5Seismic3DContract : public QObject
{
    Q_OBJECT
private slots:
    void exactNamesAndSchemas()
    {
        QVector<AiToolSpec> specs;
        appendAgentSeismic3DDisplayTools(specs);
        QCOMPARE(specs.size(), 8);
        const QStringList expected{
            QString::fromLatin1(kViewListTool), QString::fromLatin1(kViewGetTool),
            QString::fromLatin1(kViewInspectTool), QString::fromLatin1(kSetCameraTool),
            QString::fromLatin1(kSetRenderTool), QString::fromLatin1(kSetTransferTool),
            QString::fromLatin1(kSetOverlaysTool), QString::fromLatin1(kClearOverridesTool)};
        for (const AiToolSpec &spec : specs) {
            QVERIFY(expected.contains(spec.name));
            QVERIFY(isSeismic3DDisplayTool(spec.name));
            QCOMPARE(isSeismic3DDisplayMutationTool(spec.name),
                     spec.effects != paleo::host::Read);
            QVERIFY(!spec.description.isEmpty());
            const QJsonObject schema = spec.toJsonSchema();
            QCOMPARE(schema.value(QStringLiteral("type")).toString(), QStringLiteral("object"));
            QCOMPARE(schema.value(QStringLiteral("additionalProperties")).toBool(), false);
            QJsonParseError parseError;
            QJsonDocument::fromJson(spec.resultSchemaJson.toUtf8(), &parseError);
            QCOMPARE(parseError.error, QJsonParseError::NoError);
        }
        QVERIFY(!isSeismic3DDisplayTool(QStringLiteral("paleo.seismic_view_list")));
        QVERIFY(!isSeismic3DDisplayTool(QStringLiteral("paleo.seismic3d_view_list_extra")));
        QVERIFY(!isSeismic3DDisplayTool(QStringLiteral("paleo.seismic3d_view_list ")));
        QStringList actualNames;
        for (const AiToolSpec &spec : specs)
            actualNames << spec.name;
        QStringList expectedNames = expected;
        actualNames.sort();
        expectedNames.sort();
        QCOMPARE(actualNames, expectedNames);
        QCOMPARE(QSet<QString>(actualNames.begin(), actualNames.end()).size(), 8);
    }

    void strictValidation()
    {
        QString field;
        QVERIFY(validateSeismic3DDisplayContract(
                    QString::fromLatin1(kViewListTool), {}, &field).isEmpty());
        QCOMPARE(validateSeismic3DDisplayContract(
                     QString::fromLatin1(kViewListTool),
                     {{QStringLiteral("approved"), true}}, &field),
                 QStringLiteral("unsupported_argument"));
        QCOMPARE(field, QStringLiteral("approved"));

        QJsonObject camera = withReferences(
            jsonObject(R"({"preset":"top","fit":true})"));
        QCOMPARE(validateSeismic3DDisplayContract(QString::fromLatin1(kSetCameraTool), camera,
                                                  &field),
                 QStringLiteral("invalid_combination"));

        QJsonObject badRender = withReferences(
            jsonObject(R"({"planes":[{"slot":"inline","visible":1}]})"));
        QCOMPARE(validateSeismic3DDisplayContract(QString::fromLatin1(kSetRenderTool), badRender,
                                                  &field),
                 QStringLiteral("invalid_boolean_representation"));
        QCOMPARE(field, QStringLiteral("planes.0.visible"));

        QJsonObject duplicate = withReferences(
            jsonObject(R"({"planes":[{"slot":"inline","visible":true},{"slot":"inline","visible":false}]})"));
        QCOMPARE(validateSeismic3DDisplayContract(QString::fromLatin1(kSetRenderTool), duplicate,
                                                  &field),
                 QStringLiteral("duplicate_plane_slot"));

        QJsonObject stops = withReferences(
            jsonObject(R"({"action":"custom","stops":[{"position":0,"alpha":1,"rgb":[255,0,0]},{"position":0.5,"alpha":1,"rgb":[0,0,0]}]})"));
        QCOMPARE(validateSeismic3DDisplayContract(QString::fromLatin1(kSetTransferTool), stops,
                                                  &field),
                 QStringLiteral("invalid_transfer_stops"));

        QJsonObject nan = withReferences(jsonObject(R"({"slice_alpha":0.5})"));
        QVERIFY(validateSeismic3DDisplayContract(QString::fromLatin1(kSetRenderTool), nan,
                                                &field).isEmpty());

        QJsonObject inspect = withReferences(
            jsonObject(R"({"plane_ref":"plane-1","points":[{"row":-1,"column":0}]})"));
        inspect.remove(QStringLiteral("state_token"));
        QCOMPARE(validateSeismic3DDisplayContract(QString::fromLatin1(kViewInspectTool), inspect,
                                                  &field),
                 QStringLiteral("argument_out_of_range"));
    }

    void orchestratorDispatchAndBusy()
    {
        AgentSeismic3DDisplay orchestrator;
        FakeAccess access;
        QObject owner;
        orchestrator.setAccess(&access, &owner);
        QCOMPARE(orchestrator.unavailabilityReason(QString::fromLatin1(kViewListTool)), QString());

        int completions = 0;
        bool firstOk = false;
        QJsonObject firstPayload;
        QJsonObject args = withReferences({{QStringLiteral("preset"), QStringLiteral("top")}});
        orchestrator.run(QString::fromLatin1(kSetCameraTool), args,
                         [&](bool ok, const QJsonObject &payload) {
                             ++completions;
                             firstOk = ok;
                             firstPayload = payload;
                         });
        QVERIFY(access.pending);
        int busyCompletions = 0;
        QString busyCode;
        orchestrator.run(QString::fromLatin1(kSetCameraTool), args,
                         [&](bool ok, const QJsonObject &payload) {
                             ++busyCompletions;
                             QVERIFY(!ok);
                             busyCode = payload.value(QStringLiteral("code")).toString();
                         });
        QCOMPARE(completions, 0);
        QCOMPARE(busyCompletions, 1);
        QCOMPARE(busyCode, QStringLiteral("busy"));
        QCOMPARE(access.cameraCalls, 1);
        access.pending({{QStringLiteral("ok"), true},
                        {QStringLiteral("status"), QStringLiteral("presented")}});
        QCOMPARE(completions, 1);
        QVERIFY(firstOk);
        QCOMPARE(firstPayload.value(QStringLiteral("status")).toString(),
                 QStringLiteral("presented"));

        const QJsonObject list = access.list({});
        QVERIFY(list.value(QStringLiteral("ok")).toBool());
    }

    void cancelAndDeadline()
    {
        AgentSeismic3DDisplay orchestrator;
        FakeAccess access;
        QObject owner;
        orchestrator.setAccess(&access, &owner);
        int completions = 0;
        orchestrator.run(QString::fromLatin1(kSetCameraTool),
                         withReferences({{QStringLiteral("preset"), QStringLiteral("top")}}),
                         [&](bool, const QJsonObject &) { ++completions; });
        QVERIFY(access.pending);
        orchestrator.cancel();
        QCOMPARE(access.cancelled, 1);
        access.pending({{QStringLiteral("ok"), true}});
        QCOMPARE(completions, 0);

        orchestrator.setMutationDeadlineMs(10);
        orchestrator.run(QString::fromLatin1(kSetCameraTool),
                         withReferences({{QStringLiteral("preset"), QStringLiteral("top")}}),
                         [&](bool ok, const QJsonObject &payload) {
                             QVERIFY(!ok);
                             QCOMPARE(payload.value(QStringLiteral("code")).toString(),
                                      QStringLiteral("mutation_timeout"));
                             ++completions;
                         });
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 500);
        access.pending({{QStringLiteral("ok"), true}});
        QCOMPARE(completions, 1);
    }

    void providerAbsenceAndOwnerDeath()
    {
        AgentSeismic3DDisplay orchestrator;
        int completions = 0;
        orchestrator.run(QString::fromLatin1(kViewListTool), {},
                         [&](bool ok, const QJsonObject &payload) {
                             QVERIFY(!ok);
                             QCOMPARE(payload.value(QStringLiteral("code")).toString(),
                                      QStringLiteral("seismic3d_display_provider_unavailable"));
                             ++completions;
                         });
        QCOMPARE(completions, 1);

        FakeAccess access;
        auto *owner = new QObject;
        orchestrator.setAccess(&access, owner);
        const int beforeOwnerDeath = completions;
        orchestrator.run(QString::fromLatin1(kSetCameraTool),
                         withReferences({{QStringLiteral("preset"), QStringLiteral("top")}}),
                         [&](bool, const QJsonObject &) { ++completions; });
        QVERIFY(access.pending);
        delete owner;
        QCOMPARE(completions, beforeOwnerDeath);
        access.pending({{QStringLiteral("ok"), true}});
        QCOMPARE(completions, beforeOwnerDeath);
    }
};

PALEO_QTEST_MAIN( TestM5Seismic3DContract )
#include "tst_m5_seismic3d_contract.moc"
