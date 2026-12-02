// 层：功能
#include "seismic3ddisplaytools.h"
#include "domaintools.h"
#include "services/agentseismic3ddisplaycontract.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QObject>

// 描述只承诺 typed adapter 能观察/修改的现有主三维场景。修改效果恒为
// Read|Presentation；工具不加载体、不切换切片、不取源体、不创建视图或持久记录。

namespace paleo::agent::seismic3ddisplay {
namespace {

QJsonObject typeSchema(const char *type)
{
    return {{QStringLiteral("type"), QString::fromLatin1(type)}};
}

QJsonObject nullable(const QJsonObject &schema)
{
    QJsonObject out = schema;
    out.insert(QStringLiteral("type"),
               QJsonArray{schema.value(QStringLiteral("type")).toString(), QStringLiteral("null")});
    return out;
}

QJsonObject objectSchema(const QJsonObject &properties, const QJsonArray &required)
{
    return {{QStringLiteral("type"), QStringLiteral("object")},
            {QStringLiteral("properties"), properties},
            {QStringLiteral("required"), required},
            {QStringLiteral("additionalProperties"), false}};
}

QJsonObject arrayOf(const QJsonObject &items)
{
    return {{QStringLiteral("type"), QStringLiteral("array")}, {QStringLiteral("items"), items}};
}

QString resultSchema(const QJsonObject &extra = {})
{
    QJsonObject properties{{QStringLiteral("ok"), typeSchema("boolean")},
                           {QStringLiteral("contract"), QJsonObject{{QStringLiteral("const"), QLatin1String(kContract)}}},
                           {QStringLiteral("code"), typeSchema("string")},
                           {QStringLiteral("status"), typeSchema("string")},
                           {QStringLiteral("detail"), typeSchema("string")},
                           {QStringLiteral("reason"), typeSchema("string")},
                           {QStringLiteral("field"), typeSchema("string")},
                           {QStringLiteral("accepted"), typeSchema("boolean")},
                           {QStringLiteral("applied"), typeSchema("boolean")},
                           {QStringLiteral("presented"), typeSchema("boolean")},
                           {QStringLiteral("backend"), typeSchema("string")},
                           {QStringLiteral("content_ref"), typeSchema("string")},
                           {QStringLiteral("state_token"), typeSchema("string")},
                           {QStringLiteral("content_revision"), typeSchema("integer")},
                           {QStringLiteral("cache_revision"), typeSchema("integer")},
                           {QStringLiteral("render_revision"), typeSchema("integer")},
                           {QStringLiteral("requested"), typeSchema("object")},
                           {QStringLiteral("actual"), typeSchema("object")},
                           {QStringLiteral("readback"), typeSchema("object")},
                           {QStringLiteral("pending"), typeSchema("object")},
                           {QStringLiteral("unsupported"), typeSchema("object")},
                           {QStringLiteral("warnings"), arrayOf(typeSchema("string"))}};
    for (auto it = extra.constBegin(); it != extra.constEnd(); ++it)
        properties.insert(it.key(), it.value());
    return QString::fromUtf8(QJsonDocument(objectSchema(properties, QJsonArray{QStringLiteral("ok"),
                                                                               QStringLiteral("contract")}))
                                 .toJson(QJsonDocument::Compact));
}

AiToolParamSpec boundedParameter(const QString &name, const QString &type, const QString &description,
                                 bool required, double minimum, double maximum)
{
    AiToolParamSpec parameter{name, type, description, required, {}};
    parameter.minimum = minimum;
    parameter.maximum = maximum;
    return parameter;
}

QVector<AiToolParamSpec> commonParameters()
{
    return {{QStringLiteral("view_ref"), QStringLiteral("string"),
             QObject::tr("主三维视图临时引用（取自本族 list/get；关闭或重建即失效）"), true},
            {QStringLiteral("content_ref"), QStringLiteral("string"),
             QObject::tr("当前已加载内容引用；换体、清空或来源重绑后必须重新读取"), true},
            {QStringLiteral("state_token"), QStringLiteral("string"),
             QObject::tr("当前显示修订的乐观并发条件；原样回传最近 get/修改回执，stale 即零变更拒绝"), true}};
}

QString mutationResultSchema()
{
    return resultSchema({{QStringLiteral("changed"), arrayOf(typeSchema("string"))},
                         {QStringLiteral("previous"), typeSchema("object")}});
}

AiToolSpec makeList()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kViewListTool);
    spec.title = QObject::tr("三维地震视图列表");
    spec.description = QObject::tr(
        "只读分页列出宿主已登记的主三维地震实例及 loaded/unbound/unsupported/backend 状态。"
        "每页至多 16 项；不扫描全应用、不创建/显示视图、不加载地震体。");
    spec.effects = paleo::host::Read;
    spec.requiresLocalOrt = false;
    spec.parameters = {
        {QStringLiteral("cursor"), QStringLiteral("string"), QObject::tr("上一页 next_cursor；实例范围变化后拒绝旧游标"), false},
        boundedParameter(QStringLiteral("limit"), QStringLiteral("integer"),
                         QObject::tr("每页视图数（1–16）"), false, 1, kMaxListLimit)};
    spec.resultSchemaJson = resultSchema(
        {{QStringLiteral("views"), arrayOf(typeSchema("object"))},
         {QStringLiteral("has_more"), typeSchema("boolean")},
         {QStringLiteral("next_cursor"), nullable(typeSchema("string"))},
         {QStringLiteral("total_count"), typeSchema("integer")}});
    return spec;
}

AiToolSpec makeGet()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kViewGetTool);
    spec.title = QObject::tr("三维地震场景状态");
    spec.description = QObject::tr(
        "读取当前 content_ref/state_token，以及来源、三向平面的 requested/cached/uploaded/presented、"
        "render/camera、已有层位和井、能力成本与临时覆盖。sections 限 source/planes/render/camera/"
        "horizons/wells/capabilities/overrides；horizons/wells 单节分页每页至多 32 项，cursor 由 adapter"
        "绑定实例、内容、节和实际下一项。只读元数据，不返回网格、轨迹或体数组。");
    spec.effects = paleo::host::Read;
    spec.parameters = {
        {QStringLiteral("view_ref"), QStringLiteral("string"), QObject::tr("主三维视图临时引用"), true},
        {QStringLiteral("sections"), QStringLiteral("array"), QObject::tr("要读取的有限节；缺省由 adapter 返回标准摘要"), false},
        {QStringLiteral("cursor"), QStringLiteral("string"), QObject::tr("仅用于 sections 恰为 horizons 或 wells 的单节续页"), false},
        boundedParameter(QStringLiteral("limit"), QStringLiteral("integer"),
                         QObject::tr("叠加对象分页大小（1–32）"), false, 1, kMaxOverlayLimit)};
    spec.resultSchemaJson = resultSchema(
        {{QStringLiteral("view"), typeSchema("object")}, {QStringLiteral("sections"), typeSchema("object")},
         {QStringLiteral("next_cursor"), nullable(typeSchema("string"))},
         {QStringLiteral("has_more"), typeSchema("boolean")}});
    return spec;
}

AiToolSpec makeInspect()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kViewInspectTool);
    spec.title = QObject::tr("检查三维缓存平面像元");
    spec.description = QObject::tr(
        "按 view/content/plane 引用读取当前三向 seismic cache 的 1–64 个明确 buffer row/column 点。"
        "逐点返回原缓存有限浮点值或 null、data-valid、缓存质量及显示管线标识；NaN/Inf 不变成 0。"
        "不读源体，不接受世界坐标/bbox/插值/文件偏移，不承诺屏幕最终颜色或原始体精确坐标。"
        "可选 cursor 只能续传完全相同的点请求，并由 adapter 校验绑定。");
    spec.effects = paleo::host::Read;
    spec.parameters = {
        {QStringLiteral("view_ref"), QStringLiteral("string"), QObject::tr("主三维视图临时引用"), true},
        {QStringLiteral("content_ref"), QStringLiteral("string"), QObject::tr("当前内容引用"), true},
        {QStringLiteral("plane_ref"), QStringLiteral("string"), QObject::tr("本族 get 返回的当前缓存平面引用"), true},
        {QStringLiteral("points"), QStringLiteral("array"), QObject::tr("1–64 个 {row,column}，均为非负 32 位整数"), true},
        {QStringLiteral("cursor"), QStringLiteral("string"), QObject::tr("同一点请求的有界续页游标"), false}};
    spec.resultSchemaJson = resultSchema(
        {{QStringLiteral("points"), arrayOf(typeSchema("object"))},
         {QStringLiteral("plane"), typeSchema("object")}, {QStringLiteral("pipeline"), typeSchema("object")},
         {QStringLiteral("next_cursor"), nullable(typeSchema("string"))},
         {QStringLiteral("has_more"), typeSchema("boolean")}});
    return spec;
}

AiToolSpec makeCamera()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kSetCameraTool);
    spec.title = QObject::tr("调整三维地震相机");
    spec.description = QObject::tr(
        "临时修改当前支持场景的相机，preset=isometric/top/front/side、fit=true、完整 camera "
        "{yaw,pitch,distance,target:{x,y,z}} 三者严格互斥。显式值仅是有界归一 scene frame，"
        "不是世界坐标、深度或鼠标事件。回执区分 accepted/applied/presented/hidden/pending 与实际读回；"
        "CPU fallback、未就绪 GL、用户拖动或惯性期间如实拒绝。");
    spec.effects = paleo::host::Read | paleo::host::Presentation;
    spec.parameters = commonParameters();
    spec.parameters += {
        {QStringLiteral("preset"), QStringLiteral("string"), QObject::tr("原生相机预设"), false,
         seismic3DDisplayCameraPresets()},
        {QStringLiteral("fit"), QStringLiteral("boolean"), QObject::tr("仅 true：按当前已载几何与视口纵横比适应"), false},
        {QStringLiteral("camera"), QStringLiteral("object"), QObject::tr("完整 scene-space 相机组；不提供惯性或世界坐标"), false}};
    spec.resultSchemaJson = mutationResultSchema();
    return spec;
}

AiToolSpec makeRender()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kSetRenderTool);
    spec.title = QObject::tr("调整三维地震渲染");
    spec.description = QObject::tr(
        "有限 patch 至少一项：现有 inline/crossline/time 平面显隐（slot 不重复）、frame_visible、"
        "宿主发现的 colormap preset/可选 invert、slice_alpha 0.05–1、或 0–1 归一化 value_range。"
        "先整体校验再合并重着色/上传；不为 show 取新切片，不把缓存值改成 NaN，不把 GPU alpha 与缓存 "
        "rgba alpha 混同。TF 耦合、fallback 支持域和呈现事实由 adapter 如实裁决。");
    spec.effects = paleo::host::Read | paleo::host::Presentation;
    spec.parameters = commonParameters();
    spec.parameters += {
        {QStringLiteral("planes"), QStringLiteral("array"), QObject::tr("至多三项 {slot:inline|crossline|time,visible:bool}"), false},
        {QStringLiteral("frame_visible"), QStringLiteral("boolean"), QObject::tr("三维平面框架显隐"), false},
        {QStringLiteral("colormap"), QStringLiteral("object"), QObject::tr("{preset:有界标识,invert?:bool}"), false},
        boundedParameter(QStringLiteral("slice_alpha"), QStringLiteral("number"),
                         QObject::tr("GPU 全局切片不透明度（0.05–1）"), false, kMinSliceAlpha, kMaxSliceAlpha),
        {QStringLiteral("value_range"), QStringLiteral("object"), QObject::tr("{minimum,maximum} 归一化幅值范围 0–1，minimum<maximum"), false}};
    spec.resultSchemaJson = mutationResultSchema();
    return spec;
}

AiToolSpec makeTransfer()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kSetTransferTool);
    spec.title = QObject::tr("调整三维地震传递函数");
    spec.description = QObject::tr(
        "action 四选一：enable/disable 不带 preset_id/stops；preset 必须有宿主发现的 preset_id 且不带 stops；"
        "custom 必须有 2–16 个 stops 且不带 preset_id。每点 {position,alpha,rgb}，position/alpha 为 0–1 "
        "有限数，rgb 恰三个 0–255 整数，位置从 0 到 1 严格递增。复用原生 TF 管线；CPU fallback 不支持，"
        "不伪称 256 色量化等于振幅精度或仅消耗一个 LUT。");
    spec.effects = paleo::host::Read | paleo::host::Presentation;
    spec.parameters = commonParameters();
    spec.parameters += {
        {QStringLiteral("action"), QStringLiteral("string"), QObject::tr("enable|disable|preset|custom"), true,
         seismic3DDisplayTransferActions()},
        {QStringLiteral("preset_id"), QStringLiteral("string"), QObject::tr("action=preset 时必填的宿主预设标识"), false},
        {QStringLiteral("stops"), QStringLiteral("array"), QObject::tr("action=custom 时必填的 2–16 个严格控制点"), false}};
    spec.resultSchemaJson = mutationResultSchema();
    return spec;
}

AiToolSpec makeOverlays()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kSetOverlaysTool);
    spec.title = QObject::tr("调整三维层位与井显隐");
    spec.description = QObject::tr(
        "有限 patch 至少一项：horizons（至多 64 个不重复 {row_ref,visible}）、horizons_visible、"
        "wells_visible、well_labels_visible。只控制当前 native 场景已有对象；row_ref 区分重名行，"
        "不接名称/查询，不添加、重算或重新查井/层位。单项开而全局关时读回实际未呈现；fallback 不伪造三维效果。");
    spec.effects = paleo::host::Read | paleo::host::Presentation;
    spec.parameters = commonParameters();
    spec.parameters += {
        {QStringLiteral("horizons"), QStringLiteral("array"), QObject::tr("已有层位行引用的显隐 patch"), false},
        {QStringLiteral("horizons_visible"), QStringLiteral("boolean"), QObject::tr("已有层位全局显隐"), false},
        {QStringLiteral("wells_visible"), QStringLiteral("boolean"), QObject::tr("已驻留井轨迹显隐"), false},
        {QStringLiteral("well_labels_visible"), QStringLiteral("boolean"), QObject::tr("现有井名标签显隐"), false}};
    spec.resultSchemaJson = mutationResultSchema();
    return spec;
}

AiToolSpec makeClear()
{
    AiToolSpec spec;
    spec.name = QLatin1String(kClearOverridesTool);
    spec.title = QObject::tr("清除三维显示临时覆盖");
    spec.description = QObject::tr(
        "仅归还当前内容中仍归本族所有的字段组，返回 restored/taken_over/no_change 与真实呈现状态。"
        "用户已接管项保持用户值；不用整份旧快照覆盖后续修改，不清解释对象、书签或全部 UI 状态。"
        "同一内容的最新 token 下无覆盖可幂等 no_change；旧 token 仍 stale。");
    spec.effects = paleo::host::Read | paleo::host::Presentation;
    spec.parameters = commonParameters();
    spec.resultSchemaJson = resultSchema({{QStringLiteral("restored"), arrayOf(typeSchema("string"))},
                                          {QStringLiteral("taken_over"), arrayOf(typeSchema("string"))},
                                          {QStringLiteral("no_change"), typeSchema("boolean")}});
    return spec;
}

} // namespace

bool isSeismic3DDisplayTool(const QString &name)
{
    return isSeismic3DDisplayToolName(name);
}

bool isSeismic3DDisplayMutationTool(const QString &name)
{
    return isSeismic3DDisplayMutationToolName(name);
}

QString validateSeismic3DDisplayArguments(const QString &name, const QJsonObject &args, QString *field)
{
    return validateSeismic3DDisplayContract(name, args, field);
}

QJsonObject seismic3DDisplayToolSchema(const AiToolSpec &spec)
{
    QJsonObject schema = seismic3DDisplayArgumentSchema(spec.name);
    QJsonObject properties = schema.value(QStringLiteral("properties")).toObject();
    for (const AiToolParamSpec &parameter : spec.parameters) {
        if (!properties.contains(parameter.name))
            continue;
        QJsonObject property = properties.value(parameter.name).toObject();
        property.insert(QStringLiteral("description"), parameter.description);
        properties.insert(parameter.name, property);
    }
    schema.insert(QStringLiteral("properties"), properties);
    return schema;
}

} // namespace paleo::agent::seismic3ddisplay

void appendAgentSeismic3DDisplayTools(QVector<AiToolSpec> &specs)
{
    using namespace paleo::agent::seismic3ddisplay;
    specs.append(makeList());
    specs.append(makeGet());
    specs.append(makeInspect());
    specs.append(makeCamera());
    specs.append(makeRender());
    specs.append(makeTransfer());
    specs.append(makeOverlays());
    specs.append(makeClear());
}
