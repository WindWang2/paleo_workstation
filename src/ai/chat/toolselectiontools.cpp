// 层：功能
// ai/chat/toolselectiontools.cpp — M3 paleo.select_tools 声明与纯校验。
#include "toolselectiontools.h"
#include "domaintools.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace paleo::chat {
namespace {

bool isValidIdentifierToken(const QString &name) {
  if (name.isEmpty() || name != name.trimmed())
    return false;
  for (const QChar ch : name) {
    if (ch.isSpace() || ch.unicode() < 0x20)
      return false;
  }
  return true;
}

QString toolSelectionResultSchemaJson() {
  QJsonObject schema{{"type", "object"}, {"required", QJsonArray{"contract", "ok", "code", "no_execution_ticket"}}};
  QJsonObject properties{
      {"contract", QJsonObject{{"const", "paleo.tool-selection.v1"}}},
      {"ok", QJsonObject{{"type", "boolean"}}},
      {"code", QJsonObject{{"type", "string"}}},
      {"field", QJsonObject{{"type", "string"}}},
      {"mode", QJsonObject{{"enum", QJsonArray{"replace", "add", "remove"}}}},
      {"changed", QJsonObject{{"type", "boolean"}}},
      {"revision", QJsonObject{{"type", "integer"}}},
      {"digest", QJsonObject{{"type", "string"}}},
      {"activeTools", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}},
      {"addedTools", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}},
      {"removedTools", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}},
      {"pinnedCore", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}},
      {"rejected", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}},
      {"budget", QJsonObject{{"type", "object"}}},
      {"no_execution_ticket", QJsonObject{{"const", true}}},
  };
  schema.insert(QStringLiteral("properties"), properties);
  return QString::fromUtf8(QJsonDocument(schema).toJson(QJsonDocument::Compact));
}

} // namespace

QJsonObject toolSelectionParametersSchema() {
  QJsonObject properties;
  properties.insert(QStringLiteral("mode"),
                    QJsonObject{
                        {QStringLiteral("type"), QStringLiteral("string")},
                        {QStringLiteral("enum"),
                         QJsonArray{QStringLiteral("replace"), QStringLiteral("add"), QStringLiteral("remove")}},
                        {QStringLiteral("description"),
                         QObject::tr("切换方式：replace=用给定精确工具集合替换当前额外声明（保留受保护核心，允许空集收拢）；"
                                     "add=增量追加；remove=从当前声明移除（禁止移除受保护核心）")},
                    });
  properties.insert(QStringLiteral("tools"),
                    QJsonObject{
                        {QStringLiteral("type"), QStringLiteral("array")},
                        {QStringLiteral("maxItems"), kMaxSelectToolsRequestCount},
                        {QStringLiteral("items"),
                         QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                     {QStringLiteral("minLength"), 1}}},
                        {QStringLiteral("description"),
                         QObject::tr("精确工具名列表（如 paleo.asset_lineage，≤32 项）；不得传入 "
                                     "capability/algorithm/command 标识。请先用 paleo.capability_inspect 发现可用工具")},
                    });
  return QJsonObject{
      {QStringLiteral("type"), QStringLiteral("object")},
      {QStringLiteral("additionalProperties"), false},
      {QStringLiteral("required"), QJsonArray{QStringLiteral("mode"), QStringLiteral("tools")}},
      {QStringLiteral("properties"), properties},
  };
}

void appendToolSelectionTool(QVector<AiToolSpec> &specs) {
  AiToolSpec spec;
  spec.name = QLatin1String(kSelectToolsTool);
  spec.title = QObject::tr("按需切换可用工具声明");
  spec.description = QObject::tr(
      "按预算声明下一回合可供调用的精确工具集合（mode=replace/add/remove，单次≤32个精确工具名）。"
      "声明变更在本轮工具组执行并落盘结束后，于下一回合边界与 Pi 校验接通，不发送伪造用户消息；"
      "只读核心工具（capability_inspect/read_result/select_tools）受保护不可移除。"
      "本工具只调整声明预算，不授予执行权限、不豁免宿主门禁。");
  spec.requiresLocalOrt = false;
  spec.effects = paleo::host::Read;
  spec.parameters = {
      {QStringLiteral("mode"), QStringLiteral("string"),
       QObject::tr("切换方式：replace/add/remove"), true,
       {QStringLiteral("replace"), QStringLiteral("add"), QStringLiteral("remove")}},
      {QStringLiteral("tools"), QStringLiteral("array"),
       QObject::tr("精确 paleo.* 工具名列表（≤32 项；add/remove 非空，replace 可为空集以收拢回核心）"),
       true},
  };
  spec.resultSchemaJson = toolSelectionResultSchemaJson();
  specs.append(spec);
}

QString validateToolSelectionArguments(const QJsonObject &args, QString *field) {
  auto fail = [&](const char *code, const char *f) {
    if (field)
      *field = QLatin1String(f);
    return QLatin1String(code);
  };
  for (auto it = args.constBegin(); it != args.constEnd(); ++it) {
    if (it.key() != QLatin1String("mode") && it.key() != QLatin1String("tools")) {
      if (field)
        *field = it.key();
      return QStringLiteral("unsupported_argument");
    }
  }
  const QJsonValue modeVal = args.value(QStringLiteral("mode"));
  if (!modeVal.isString())
    return fail("invalid_mode", "mode");
  const QString mode = modeVal.toString();
  if (mode != QLatin1String("replace") && mode != QLatin1String("add") && mode != QLatin1String("remove"))
    return fail("invalid_mode", "mode");

  const QJsonValue toolsVal = args.value(QStringLiteral("tools"));
  if (!toolsVal.isArray())
    return fail("invalid_tools", "tools");
  const QJsonArray array = toolsVal.toArray();
  if (array.size() > kMaxSelectToolsRequestCount)
    return fail("too_many_tools", "tools");
  for (const QJsonValue &entry : array) {
    if (!entry.isString())
      return fail("invalid_tool_name", "tools");
    if (!isValidIdentifierToken(entry.toString()))
      return fail("invalid_tool_name", "tools");
  }
  if ((mode == QLatin1String("add") || mode == QLatin1String("remove")) && array.isEmpty())
    return fail("empty_tool_list", "tools");
  if (field)
    field->clear();
  return {};
}

} // namespace paleo::chat
