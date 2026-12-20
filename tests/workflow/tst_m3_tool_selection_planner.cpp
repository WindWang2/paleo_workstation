// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include "ai/chat/capabilityinspectiontool.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/toolselectiontools.h"
#include "workflow/aichatcontextprojection.h"
#include "workflow/chattoolselection.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include <limits>

using namespace paleo::chat;

namespace {

ChatSession makeSampleSession(bool withUnansweredToolCall = false) {
  ChatSession s;
  s.id = QStringLiteral("m3-planner-session");
  ChatMessage u;
  u.role = ChatRole::User;
  u.content = QStringLiteral("请帮我查看井轨迹与计算工具");
  s.messages.append(u);
  if (withUnansweredToolCall) {
    ChatMessage a;
    a.role = ChatRole::Assistant;
    a.toolCalls.append({QStringLiteral("c1"), QLatin1String(kSelectToolsTool),
                        QStringLiteral("{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}")});
    s.messages.append(a);
  }
  return s;
}

LlmConfig makeConfig() {
  return LlmConfig::fromParts(QUrl(QStringLiteral("http://127.0.0.1:8080/v1")),
                              QStringLiteral("m3-model"), QByteArrayLiteral("m3-key"), false);
}

QVector<AiToolSpec> sampleAvailableSpecs(bool includeQueryProject = true) {
  QVector<AiToolSpec> out;
  for (const AiToolSpec &spec : builtinAiToolSpecs()) {
    if (spec.name == QLatin1String(kCapabilityInspectTool) ||
        spec.name == QLatin1String("paleo.read_result") ||
        spec.name == QLatin1String(kSelectToolsTool) ||
        spec.name == QLatin1String("paleo.asset_lineage") ||
        spec.name == QLatin1String("paleo.python_environment") ||
        (includeQueryProject && spec.name == QLatin1String("paleo.query_project"))) {
      out.append(spec);
    }
  }
  return out;
}

QString dummyPrompt(const QVector<AiToolSpec> &tools) {
  QString out = QStringLiteral("system\n");
  for (const auto &t : tools)
    out += t.name + QLatin1Char('\n');
  return out;
}

} // namespace

class TestM3ToolSelectionPlanner : public QObject {
  Q_OBJECT
private slots:
  void schemaAndStrictValidation() {
    const AiToolSpec spec = aiToolSpec(QLatin1String(kSelectToolsTool));
    QCOMPARE(spec.name, QLatin1String(kSelectToolsTool));
    QCOMPARE(spec.effects, paleo::host::Read);
    const QJsonObject schema = spec.toJsonSchema();
    QCOMPARE(schema.value("additionalProperties").toBool(), false);
    QCOMPARE(schema.value("properties").toObject().value("tools").toObject().value("maxItems").toInt(), 32);

    QString field;
    QCOMPARE(spec.validateExternalArguments(QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage"}}, {"extra", 1}}, &field),
             QStringLiteral("unsupported_argument"));
    QCOMPARE(field, QStringLiteral("extra"));
    QCOMPARE(spec.validateExternalArguments(QJsonObject{{"mode", "append"}, {"tools", QJsonArray{"paleo.asset_lineage"}}}, &field),
             QStringLiteral("invalid_mode"));
    QCOMPARE(spec.validateExternalArguments(QJsonObject{{"mode", "add"}, {"tools", QJsonArray{}}}, &field),
             QStringLiteral("empty_tool_list"));
    QCOMPARE(spec.validateExternalArguments(QJsonObject{{"mode", "remove"}, {"tools", QJsonArray{}}}, &field),
             QStringLiteral("empty_tool_list"));
    QVERIFY(spec.validateExternalArguments(QJsonObject{{"mode", "replace"}, {"tools", QJsonArray{}}}, &field).isEmpty());
    QJsonArray thirtyThree;
    for (int i = 0; i < 33; ++i)
      thirtyThree.append(QStringLiteral("paleo.t_%1").arg(i));
    QCOMPARE(spec.validateExternalArguments(QJsonObject{{"mode", "add"}, {"tools", thirtyThree}}, &field),
             QStringLiteral("too_many_tools"));
    QCOMPARE(spec.validateExternalArguments(QJsonObject{{"mode", "add"}, {"tools", QJsonArray{" paleo.x"}}}, &field),
             QStringLiteral("invalid_tool_name"));
  }

  void initialSnapshotDeterministicCoreAndByteOracle() {
    const auto withQuery = sampleAvailableSpecs(true);
    const auto init = buildInitialSnapshot(withQuery, makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY2(init.ok, qPrintable(init.code));
    QCOMPARE(init.snapshot.revision, quint64(1));
    QCOMPARE(init.snapshot.digest.size(), 64);
    QCOMPARE(init.snapshot.toolNames(),
             QStringList({QLatin1String(kCapabilityInspectTool), QStringLiteral("paleo.read_result"),
                          QLatin1String(kSelectToolsTool), QStringLiteral("paleo.query_project")}));
    QCOMPARE(init.snapshot.declarationBytes, toolDeclarationBytes(init.snapshot.specs()));
    QVERIFY(init.snapshot.declarationBytes < ContextProjectionLimits{}.maxToolDeclarationsBytes);

    const auto withoutQuery = sampleAvailableSpecs(false);
    const auto initNoQuery = buildInitialSnapshot(withoutQuery, makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(initNoQuery.ok);
    QCOMPARE(initNoQuery.snapshot.toolNames(), pinnedCoreToolNames());
  }

  void replaceAddRemovePinnedCoreProtectionAndNoOp() {
    const auto available = sampleAvailableSpecs(true);
    const auto init = buildInitialSnapshot(available, makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(init.ok);
    ToolSelectionLedger ledger;
    ledger.turnConfigBytesUsed = init.snapshot.wireBytes;

    // 1. Add paleo.asset_lineage (mid-group session with unanswered select_tools call)
    const auto added = planToolSelection(
        init.snapshot, ledger, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage"}}},
        makeSampleSession(true), makeConfig(), dummyPrompt);
    QVERIFY2(added.ok, qPrintable(added.code));
    QVERIFY(added.changed);
    QCOMPARE(added.snapshot.revision, quint64(2));
    QCOMPARE(added.addedTools, QStringList{QStringLiteral("paleo.asset_lineage")});
    QVERIFY(added.snapshot.contains(QStringLiteral("paleo.asset_lineage")));
    // Unchanged existing entry preserves identical wire bytes
    QCOMPARE(added.snapshot.entries.first().parametersJson, init.snapshot.entries.first().parametersJson);

    // 2. Same state add -> no_op (no revision bump, no config/history charge)
    ledger.turnConfigBytesUsed += added.snapshot.wireBytes;
    ledger.piRetainedHistoryBytes += added.deltaHistoryBytes;
    const auto noop = planToolSelection(
        added.snapshot, ledger, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(noop.ok);
    QVERIFY(!noop.changed);
    QCOMPARE(noop.code, QStringLiteral("no_op"));
    QCOMPARE(noop.snapshot.revision, quint64(2));
    QCOMPARE(noop.deltaHistoryBytes, qsizetype(0));

    // 3. Remove pinned core rejected atomically
    const auto rmCore = planToolSelection(
        added.snapshot, ledger, available,
        QJsonObject{{"mode", "remove"}, {"tools", QJsonArray{"paleo.read_result"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!rmCore.ok);
    QCOMPARE(rmCore.code, QStringLiteral("core_tool_protected"));

    // 4. Replace empty shrinks cleanly to pinned core (preserving core tools)
    const auto shrunk = planToolSelection(
        added.snapshot, ledger, available,
        QJsonObject{{"mode", "replace"}, {"tools", QJsonArray{}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(shrunk.ok);
    QVERIFY(shrunk.changed);
    QCOMPARE(shrunk.snapshot.revision, quint64(3));
    QCOMPARE(shrunk.snapshot.toolNames(), pinnedCoreToolNames());
    QVERIFY(shrunk.removedTools.contains(QStringLiteral("paleo.asset_lineage")));
    QVERIFY(shrunk.removedTools.contains(QStringLiteral("paleo.query_project")));
  }

  void classifiesUnknownUnavailableAndNonToolIdentifiersAtomically() {
    const auto available = sampleAvailableSpecs(true);
    const auto init = buildInitialSnapshot(available, makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(init.ok);
    ToolSelectionLedger ledger;
    ledger.turnConfigBytesUsed = init.snapshot.wireBytes;

    // Non-existent tool + valid tool -> atomic failure, no change
    const auto badUnknown = planToolSelection(
        init.snapshot, ledger, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage", "paleo.does_not_exist"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!badUnknown.ok);
    QCOMPARE(badUnknown.code, QStringLiteral("unknown_tool"));

    // Builtin tool missing from availableTools -> tool_unavailable with readiness lookup code
    const auto badUnavail = planToolSelection(
        init.snapshot, ledger, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.tile_classification_v2"}}},
        makeSampleSession(), makeConfig(), dummyPrompt,
        [](const QString &) { return QStringLiteral("host_unavailable"); });
    QVERIFY(!badUnavail.ok);
    QCOMPARE(badUnavail.code, QStringLiteral("tool_unavailable"));
    QCOMPARE(badUnavail.rejected.size(), 1);
    QCOMPARE(badUnavail.rejected.first().detail, QStringLiteral("host_unavailable"));

    // Algorithm / capability / command IDs rejected as non_tool_identifier
    const auto badAlgo = planToolSelection(
        init.snapshot, ledger, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo:paleo_constraint_idw"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!badAlgo.ok);
    QCOMPARE(badAlgo.code, QStringLiteral("non_tool_identifier"));
    QCOMPARE(badAlgo.rejected.first().identifierKind, QStringLiteral("algorithm"));
  }

  void enforcesAllBudgetCeilingsAndOverflowSafety() {
    qsizetype sum = 0;
    QVERIFY(!checkedAdd(std::numeric_limits<qsizetype>::max() - 5, 10, &sum));
    QVERIFY(!checkedAdd(-1, 5, &sum));
    QVERIFY(checkedAdd(10, 20, &sum) && sum == 30);

    const auto available = sampleAvailableSpecs(true);
    const auto init = buildInitialSnapshot(available, makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(init.ok);
    ToolSelectionLedger ledger;
    ledger.turnConfigBytesUsed = init.snapshot.wireBytes;

    // 1. H1 declaration byte budget exceeded
    ContextProjectionLimits tightDecl;
    tightDecl.maxToolDeclarationsBytes = init.snapshot.declarationBytes + 10;
    const auto overDecl = planToolSelection(
        init.snapshot, ledger, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage"}}},
        makeSampleSession(), makeConfig(), dummyPrompt, {}, tightDecl);
    QVERIFY(!overDecl.ok);
    QCOMPARE(overDecl.code, QStringLiteral("declaration_budget_exceeded"));

    // 2. Cumulative Pi config budget (512 KiB) exceeded
    ToolSelectionLedger nearConfigCap = ledger;
    nearConfigCap.turnConfigBytesUsed = kPiMaxConfigBytes - 64;
    const auto overPiCfg = planToolSelection(
        init.snapshot, nearConfigCap, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!overPiCfg.ok);
    QCOMPARE(overPiCfg.code, QStringLiteral("pi_config_budget_exceeded"));

    // 3. Cumulative Pi retained history budget (512 KiB) exceeded
    ToolSelectionLedger nearHistCap = ledger;
    nearHistCap.piRetainedHistoryBytes = kPiMaxRetainedHistoryBytes - 64;
    const auto overHist = planToolSelection(
        init.snapshot, nearHistCap, available,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.asset_lineage"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!overHist.ok);
    QCOMPARE(overHist.code, QStringLiteral("pi_history_budget_exceeded"));

    // 4. Oversized single schema (> 16 KiB)
    QVector<AiToolSpec> bloated = available;
    AiToolSpec big;
    big.name = QStringLiteral("paleo.big_schema_tool");
    big.description = QStringLiteral("oversized");
    big.parameters.append({QStringLiteral("p"), QStringLiteral("string"), QString(17 * 1024, 'x'), true});
    bloated.append(big);
    const auto overSingle = planToolSelection(
        init.snapshot, ledger, bloated,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.big_schema_tool"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!overSingle.ok);
    QCOMPARE(overSingle.code, QStringLiteral("pi_tool_schema_too_large"));
  }

  void disjointQueryProjectTopicIntersectionIsRejectedNotUnconstrained() {
    auto makeQuery = [](const QStringList &topics) {
      AiToolSpec spec = aiToolSpec(QStringLiteral("paleo.query_project"));
      for (AiToolParamSpec &p : spec.parameters) {
        if (p.name == QLatin1String("topic")) {
          p.enumValues = topics;
          break;
        }
      }
      return spec;
    };

    QVector<AiToolSpec> oldAvail;
    for (const QString &name : {QStringLiteral("paleo.capability_inspect"), QStringLiteral("paleo.read_result"),
                                QStringLiteral("paleo.select_tools")})
      oldAvail.append(aiToolSpec(name));
    oldAvail.append(makeQuery({QStringLiteral("wells"), QStringLiteral("horizons")}));

    const auto init = buildInitialSnapshot(oldAvail, makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(init.ok);
    QVERIFY(init.snapshot.contains(QStringLiteral("paleo.query_project")));

    // Now fresh available has disjoint topics {"seismic"} -> intersection is empty -> must reject as tool_unavailable
    QVector<AiToolSpec> freshAvail = oldAvail;
    freshAvail.last() = makeQuery({QStringLiteral("seismic")});

    ToolSelectionLedger ledger;
    const auto plan = planToolSelection(
        init.snapshot, ledger, freshAvail,
        QJsonObject{{"mode", "add"}, {"tools", QJsonArray{"paleo.query_project"}}},
        makeSampleSession(), makeConfig(), dummyPrompt);
    QVERIFY(!plan.ok);
    QCOMPARE(plan.code, QStringLiteral("tool_unavailable"));
    QCOMPARE(plan.rejected.size(), 1);
    QCOMPARE(plan.rejected.first().detail, QStringLiteral("query_topic_intersection_empty"));
  }
};

PALEO_QTEST_GUILESS_MAIN( TestM3ToolSelectionPlanner )
#include "tst_m3_tool_selection_planner.moc"
