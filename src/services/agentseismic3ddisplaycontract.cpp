// 层：数据
#include "agentseismic3ddisplaycontract.h"
#include <QJsonArray>
#include <QSet>
#include <cmath>

// 本文件同时持有严格解码与输入 schema。所有生产入口调用同一校验函数；schema 只描述
// 同一合同，不用原生 setter 的 clamp、排序或默认值修补非法模型输入。

namespace paleo::agent::seismic3ddisplay {
namespace {

QString fail(QString *field, const QString &code, const QString &where)
{
    if (field)
        *field = where;
    return code;
}

QString onlyKeys(const QJsonObject &object, const QStringList &allowed, QString *field,
                 const QString &prefix = {})
{
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (!allowed.contains(it.key()))
            return fail(field, QStringLiteral("unsupported_argument"), prefix + it.key());
    }
    return {};
}

QString reference(const QJsonValue &value, const QString &path, const QString &code,
                  QString *field)
{
    if (!value.isString() || value.toString().isEmpty())
        return fail(field, code, path);
    if (value.toString().size() > kMaxTextLength)
        return fail(field, QStringLiteral("argument_text_too_long"), path);
    return {};
}

QString commonReferences(const QJsonObject &args, QString *field)
{
    for (const auto &item : {std::pair<const char *, const char *>{"view_ref", "invalid_view_ref"},
                             {"content_ref", "invalid_content_ref"},
                             {"state_token", "invalid_state_token"}}) {
        const QString code = reference(args.value(QLatin1String(item.first)), QLatin1String(item.first),
                                       QLatin1String(item.second), field);
        if (!code.isEmpty())
            return code;
    }
    return {};
}

QString cursor(const QJsonValue &value, const QString &path, QString *field)
{
    if (!value.isString() || value.toString().isEmpty())
        return fail(field, QStringLiteral("invalid_cursor"), path);
    if (value.toString().size() > kMaxCursorLength)
        return fail(field, QStringLiteral("argument_text_too_long"), path);
    return {};
}

QString identifier(const QJsonValue &value, const QString &path, QString *field)
{
    if (!value.isString() || value.toString().isEmpty())
        return fail(field, QStringLiteral("invalid_identifier"), path);
    if (value.toString().size() > kMaxIdentifierLength)
        return fail(field, QStringLiteral("argument_text_too_long"), path);
    return {};
}

QString integer(const QJsonValue &value, const QString &path, qint64 minimum, qint64 maximum,
                QString *field)
{
    if (!value.isDouble() || !std::isfinite(value.toDouble()) ||
        value.toDouble() != std::floor(value.toDouble()))
        return fail(field, QStringLiteral("invalid_integer_representation"), path);
    if (value.toDouble() < double(minimum) || value.toDouble() > double(maximum))
        return fail(field, QStringLiteral("argument_out_of_range"), path);
    return {};
}

QString number(const QJsonValue &value, const QString &path, double minimum, double maximum,
               QString *field)
{
    if (!value.isDouble() || !std::isfinite(value.toDouble()))
        return fail(field, QStringLiteral("invalid_number_representation"), path);
    if (value.toDouble() < minimum || value.toDouble() > maximum)
        return fail(field, QStringLiteral("argument_out_of_range"), path);
    return {};
}

QString boolean(const QJsonValue &value, const QString &path, QString *field)
{
    return value.isBool() ? QString()
                          : fail(field, QStringLiteral("invalid_boolean_representation"), path);
}

QString validateList(const QJsonObject &args, QString *field)
{
    QString code = onlyKeys(args, {QStringLiteral("cursor"), QStringLiteral("limit")}, field);
    if (!code.isEmpty())
        return code;
    if (args.contains(QStringLiteral("limit")) &&
        !(code = integer(args.value(QStringLiteral("limit")), QStringLiteral("limit"), 1,
                         kMaxListLimit, field)).isEmpty())
        return code;
    if (args.contains(QStringLiteral("cursor")))
        return cursor(args.value(QStringLiteral("cursor")), QStringLiteral("cursor"), field);
    return {};
}

QString validateGet(const QJsonObject &args, QString *field)
{
    const QStringList allowed{QStringLiteral("view_ref"), QStringLiteral("sections"),
                              QStringLiteral("cursor"), QStringLiteral("limit")};
    QString code = onlyKeys(args, allowed, field);
    if (!code.isEmpty())
        return code;
    code = reference(args.value(QStringLiteral("view_ref")), QStringLiteral("view_ref"),
                     QStringLiteral("invalid_view_ref"), field);
    if (!code.isEmpty())
        return code;
    QSet<QString> seen;
    if (args.contains(QStringLiteral("sections"))) {
        const QJsonValue value = args.value(QStringLiteral("sections"));
        if (!value.isArray())
            return fail(field, QStringLiteral("invalid_sections"), QStringLiteral("sections"));
        const QJsonArray sections = value.toArray();
        if (sections.isEmpty() || sections.size() > kMaxGetSections)
            return fail(field, QStringLiteral("argument_out_of_range"), QStringLiteral("sections"));
        for (int i = 0; i < sections.size(); ++i) {
            const QString path = QStringLiteral("sections.%1").arg(i);
            if (!sections.at(i).isString() ||
                !seismic3DDisplaySectionNames().contains(sections.at(i).toString()))
                return fail(field, QStringLiteral("invalid_parameter_enum"), path);
            if (seen.contains(sections.at(i).toString()))
                return fail(field, QStringLiteral("duplicate_section"), path);
            seen.insert(sections.at(i).toString());
        }
    }
    if (args.contains(QStringLiteral("limit")) &&
        !(code = integer(args.value(QStringLiteral("limit")), QStringLiteral("limit"), 1,
                         kMaxOverlayLimit, field)).isEmpty())
        return code;
    if (args.contains(QStringLiteral("cursor"))) {
        code = cursor(args.value(QStringLiteral("cursor")), QStringLiteral("cursor"), field);
        if (!code.isEmpty())
            return code;
        const QJsonArray sections = args.value(QStringLiteral("sections")).toArray();
        if (sections.size() != 1 ||
            (sections.at(0).toString() != QLatin1String("horizons") &&
             sections.at(0).toString() != QLatin1String("wells")))
            return fail(field, QStringLiteral("invalid_cursor_section"), QStringLiteral("sections"));
    }
    return {};
}

QString validateInspect(const QJsonObject &args, QString *field)
{
    QString code = onlyKeys(args,
                            {QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                             QStringLiteral("plane_ref"), QStringLiteral("points"),
                             QStringLiteral("cursor")}, field);
    if (!code.isEmpty())
        return code;
    for (const auto &item : {std::pair<const char *, const char *>{"view_ref", "invalid_view_ref"},
                             {"content_ref", "invalid_content_ref"},
                             {"plane_ref", "invalid_plane_ref"}}) {
        code = reference(args.value(QLatin1String(item.first)), QLatin1String(item.first),
                         QLatin1String(item.second), field);
        if (!code.isEmpty())
            return code;
    }
    const QJsonValue pointValue = args.value(QStringLiteral("points"));
    if (!pointValue.isArray())
        return fail(field, QStringLiteral("invalid_points"), QStringLiteral("points"));
    const QJsonArray points = pointValue.toArray();
    if (points.isEmpty() || points.size() > kMaxInspectPoints)
        return fail(field, QStringLiteral("argument_out_of_range"), QStringLiteral("points"));
    for (int i = 0; i < points.size(); ++i) {
        const QString base = QStringLiteral("points.%1").arg(i);
        if (!points.at(i).isObject())
            return fail(field, QStringLiteral("invalid_point"), base);
        const QJsonObject point = points.at(i).toObject();
        code = onlyKeys(point, {QStringLiteral("row"), QStringLiteral("column")}, field,
                        base + QLatin1Char('.'));
        if (!code.isEmpty())
            return code;
        for (const char *key : {"row", "column"}) {
            code = integer(point.value(QLatin1String(key)), base + QLatin1Char('.') + QLatin1String(key),
                           0, kMaxBufferIndex, field);
            if (!code.isEmpty())
                return code;
        }
    }
    if (args.contains(QStringLiteral("cursor")))
        return cursor(args.value(QStringLiteral("cursor")), QStringLiteral("cursor"), field);
    return {};
}

QString validateCamera(const QJsonObject &args, QString *field)
{
    QString code = onlyKeys(args,
                            {QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                             QStringLiteral("state_token"), QStringLiteral("preset"),
                             QStringLiteral("fit"), QStringLiteral("camera")}, field);
    if (!code.isEmpty() || !(code = commonReferences(args, field)).isEmpty())
        return code;
    const int actions = int(args.contains(QStringLiteral("preset"))) +
                        int(args.contains(QStringLiteral("fit"))) +
                        int(args.contains(QStringLiteral("camera")));
    if (actions != 1)
        return fail(field, QStringLiteral("invalid_combination"), QStringLiteral("camera"));
    if (args.contains(QStringLiteral("preset"))) {
        const QJsonValue preset = args.value(QStringLiteral("preset"));
        if (!preset.isString() || !seismic3DDisplayCameraPresets().contains(preset.toString()))
            return fail(field, QStringLiteral("invalid_parameter_enum"), QStringLiteral("preset"));
        return {};
    }
    if (args.contains(QStringLiteral("fit"))) {
        code = boolean(args.value(QStringLiteral("fit")), QStringLiteral("fit"), field);
        if (!code.isEmpty())
            return code;
        return args.value(QStringLiteral("fit")).toBool()
                   ? QString()
                   : fail(field, QStringLiteral("invalid_camera_fit"), QStringLiteral("fit"));
    }
    const QJsonValue cameraValue = args.value(QStringLiteral("camera"));
    if (!cameraValue.isObject())
        return fail(field, QStringLiteral("invalid_camera"), QStringLiteral("camera"));
    const QJsonObject camera = cameraValue.toObject();
    code = onlyKeys(camera,
                    {QStringLiteral("yaw"), QStringLiteral("pitch"), QStringLiteral("distance"),
                     QStringLiteral("target")}, field, QStringLiteral("camera."));
    if (!code.isEmpty())
        return code;
    code = number(camera.value(QStringLiteral("yaw")), QStringLiteral("camera.yaw"),
                  kMinCameraYaw, kMaxCameraYaw, field);
    if (code.isEmpty())
        code = number(camera.value(QStringLiteral("pitch")), QStringLiteral("camera.pitch"),
                      kMinCameraPitch, kMaxCameraPitch, field);
    if (code.isEmpty())
        code = number(camera.value(QStringLiteral("distance")), QStringLiteral("camera.distance"),
                      kMinCameraDistance, kMaxCameraDistance, field);
    if (!code.isEmpty())
        return code;
    const QJsonValue targetValue = camera.value(QStringLiteral("target"));
    if (!targetValue.isObject())
        return fail(field, QStringLiteral("invalid_camera_target"), QStringLiteral("camera.target"));
    const QJsonObject target = targetValue.toObject();
    code = onlyKeys(target, {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")}, field,
                    QStringLiteral("camera.target."));
    if (!code.isEmpty())
        return code;
    for (const char *key : {"x", "y", "z"}) {
        code = number(target.value(QLatin1String(key)),
                      QStringLiteral("camera.target.") + QLatin1String(key), -kMaxSceneCoordinate,
                      kMaxSceneCoordinate, field);
        if (!code.isEmpty())
            return code;
    }
    return {};
}

QString validatePlanes(const QJsonValue &value, QString *field)
{
    if (!value.isArray())
        return fail(field, QStringLiteral("invalid_planes"), QStringLiteral("planes"));
    const QJsonArray planes = value.toArray();
    if (planes.isEmpty() || planes.size() > kMaxRenderPlanes)
        return fail(field, QStringLiteral("argument_out_of_range"), QStringLiteral("planes"));
    QSet<QString> seenSlots;
    for (int i = 0; i < planes.size(); ++i) {
        const QString base = QStringLiteral("planes.%1").arg(i);
        if (!planes.at(i).isObject())
            return fail(field, QStringLiteral("invalid_plane_patch"), base);
        const QJsonObject plane = planes.at(i).toObject();
        QString code = onlyKeys(plane, {QStringLiteral("slot"), QStringLiteral("visible")}, field,
                                base + QLatin1Char('.'));
        if (!code.isEmpty())
            return code;
        const QJsonValue slot = plane.value(QStringLiteral("slot"));
        if (!slot.isString() || !seismic3DDisplayPlaneSlots().contains(slot.toString()))
            return fail(field, QStringLiteral("invalid_parameter_enum"), base + QStringLiteral(".slot"));
        if (seenSlots.contains(slot.toString()))
            return fail(field, QStringLiteral("duplicate_plane_slot"), base + QStringLiteral(".slot"));
        seenSlots.insert(slot.toString());
        code = boolean(plane.value(QStringLiteral("visible")), base + QStringLiteral(".visible"), field);
        if (!code.isEmpty())
            return code;
    }
    return {};
}

QString validateRender(const QJsonObject &args, QString *field)
{
    const QStringList patchKeys{QStringLiteral("planes"), QStringLiteral("frame_visible"),
                                QStringLiteral("colormap"), QStringLiteral("slice_alpha"),
                                QStringLiteral("value_range")};
    QString code = onlyKeys(args,
                            QStringList{QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                        QStringLiteral("state_token")} + patchKeys, field);
    if (!code.isEmpty() || !(code = commonReferences(args, field)).isEmpty())
        return code;
    int given = 0;
    for (const QString &key : patchKeys)
        given += int(args.contains(key));
    if (!given)
        return fail(field, QStringLiteral("no_display_field"), QStringLiteral("render"));
    if (args.contains(QStringLiteral("planes")) &&
        !(code = validatePlanes(args.value(QStringLiteral("planes")), field)).isEmpty())
        return code;
    if (args.contains(QStringLiteral("frame_visible")) &&
        !(code = boolean(args.value(QStringLiteral("frame_visible")), QStringLiteral("frame_visible"),
                         field)).isEmpty())
        return code;
    if (args.contains(QStringLiteral("colormap"))) {
        const QJsonValue value = args.value(QStringLiteral("colormap"));
        if (!value.isObject())
            return fail(field, QStringLiteral("invalid_colormap"), QStringLiteral("colormap"));
        const QJsonObject colormap = value.toObject();
        code = onlyKeys(colormap, {QStringLiteral("preset"), QStringLiteral("invert")}, field,
                        QStringLiteral("colormap."));
        if (!code.isEmpty())
            return code;
        code = identifier(colormap.value(QStringLiteral("preset")), QStringLiteral("colormap.preset"), field);
        if (!code.isEmpty())
            return code;
        if (colormap.contains(QStringLiteral("invert")) &&
            !(code = boolean(colormap.value(QStringLiteral("invert")), QStringLiteral("colormap.invert"),
                             field)).isEmpty())
            return code;
    }
    if (args.contains(QStringLiteral("slice_alpha")) &&
        !(code = number(args.value(QStringLiteral("slice_alpha")), QStringLiteral("slice_alpha"),
                        kMinSliceAlpha, kMaxSliceAlpha, field)).isEmpty())
        return code;
    if (args.contains(QStringLiteral("value_range"))) {
        const QJsonValue value = args.value(QStringLiteral("value_range"));
        if (!value.isObject())
            return fail(field, QStringLiteral("invalid_value_range"), QStringLiteral("value_range"));
        const QJsonObject range = value.toObject();
        code = onlyKeys(range, {QStringLiteral("minimum"), QStringLiteral("maximum")}, field,
                        QStringLiteral("value_range."));
        if (!code.isEmpty())
            return code;
        for (const char *key : {"minimum", "maximum"}) {
            code = number(range.value(QLatin1String(key)), QStringLiteral("value_range.") + QLatin1String(key),
                          0.0, 1.0, field);
            if (!code.isEmpty())
                return code;
        }
        if (range.value(QStringLiteral("minimum")).toDouble() >=
            range.value(QStringLiteral("maximum")).toDouble())
            return fail(field, QStringLiteral("invalid_value_range"), QStringLiteral("value_range.maximum"));
    }
    return {};
}

QString validateStops(const QJsonValue &value, QString *field)
{
    if (!value.isArray())
        return fail(field, QStringLiteral("invalid_transfer_stops"), QStringLiteral("stops"));
    const QJsonArray stops = value.toArray();
    if (stops.size() < kMinTransferStops || stops.size() > kMaxTransferStops)
        return fail(field, QStringLiteral("argument_out_of_range"), QStringLiteral("stops"));
    double previous = -1.0;
    for (int i = 0; i < stops.size(); ++i) {
        const QString base = QStringLiteral("stops.%1").arg(i);
        if (!stops.at(i).isObject())
            return fail(field, QStringLiteral("invalid_transfer_stop"), base);
        const QJsonObject stop = stops.at(i).toObject();
        QString code = onlyKeys(stop,
                                {QStringLiteral("position"), QStringLiteral("alpha"), QStringLiteral("rgb")},
                                field, base + QLatin1Char('.'));
        if (!code.isEmpty())
            return code;
        code = number(stop.value(QStringLiteral("position")), base + QStringLiteral(".position"), 0.0, 1.0,
                      field);
        if (code.isEmpty())
            code = number(stop.value(QStringLiteral("alpha")), base + QStringLiteral(".alpha"), 0.0, 1.0, field);
        if (!code.isEmpty())
            return code;
        const double position = stop.value(QStringLiteral("position")).toDouble();
        if ((i == 0 && position != 0.0) || (i == stops.size() - 1 && position != 1.0))
            return fail(field, QStringLiteral("invalid_transfer_stops"), base + QStringLiteral(".position"));
        if (i > 0 && position <= previous)
            return fail(field,
                        position == previous ? QStringLiteral("duplicate_transfer_stop")
                                             : QStringLiteral("invalid_transfer_stops"),
                        base + QStringLiteral(".position"));
        previous = position;
        const QJsonValue rgbValue = stop.value(QStringLiteral("rgb"));
        if (!rgbValue.isArray() || rgbValue.toArray().size() != 3)
            return fail(field, QStringLiteral("invalid_rgb"), base + QStringLiteral(".rgb"));
        const QJsonArray rgb = rgbValue.toArray();
        for (int channel = 0; channel < 3; ++channel) {
            code = integer(rgb.at(channel), base + QStringLiteral(".rgb.%1").arg(channel), 0, 255, field);
            if (!code.isEmpty())
                return code;
        }
    }
    return {};
}

QString validateTransfer(const QJsonObject &args, QString *field)
{
    QString code = onlyKeys(args,
                            {QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                             QStringLiteral("state_token"), QStringLiteral("action"),
                             QStringLiteral("preset_id"), QStringLiteral("stops")}, field);
    if (!code.isEmpty() || !(code = commonReferences(args, field)).isEmpty())
        return code;
    const QJsonValue action = args.value(QStringLiteral("action"));
    if (!action.isString() || !seismic3DDisplayTransferActions().contains(action.toString()))
        return fail(field, QStringLiteral("invalid_parameter_enum"), QStringLiteral("action"));
    const QString mode = action.toString();
    if (mode == QLatin1String("preset")) {
        if (args.contains(QStringLiteral("stops")))
            return fail(field, QStringLiteral("unexpected_field"), QStringLiteral("stops"));
        if (!args.contains(QStringLiteral("preset_id")))
            return fail(field, QStringLiteral("missing_required_field"), QStringLiteral("preset_id"));
        return identifier(args.value(QStringLiteral("preset_id")), QStringLiteral("preset_id"), field);
    }
    if (mode == QLatin1String("custom")) {
        if (args.contains(QStringLiteral("preset_id")))
            return fail(field, QStringLiteral("unexpected_field"), QStringLiteral("preset_id"));
        if (!args.contains(QStringLiteral("stops")))
            return fail(field, QStringLiteral("missing_required_field"), QStringLiteral("stops"));
        return validateStops(args.value(QStringLiteral("stops")), field);
    }
    for (const char *key : {"preset_id", "stops"})
        if (args.contains(QLatin1String(key)))
            return fail(field, QStringLiteral("unexpected_field"), QLatin1String(key));
    return {};
}

QString validateOverlays(const QJsonObject &args, QString *field)
{
    const QStringList patchKeys{QStringLiteral("horizons"), QStringLiteral("horizons_visible"),
                                QStringLiteral("wells_visible"), QStringLiteral("well_labels_visible")};
    QString code = onlyKeys(args,
                            QStringList{QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                        QStringLiteral("state_token")} + patchKeys, field);
    if (!code.isEmpty() || !(code = commonReferences(args, field)).isEmpty())
        return code;
    int given = 0;
    for (const QString &key : patchKeys)
        given += int(args.contains(key));
    if (!given)
        return fail(field, QStringLiteral("no_display_field"), QStringLiteral("overlays"));
    for (const char *key : {"horizons_visible", "wells_visible", "well_labels_visible"})
        if (args.contains(QLatin1String(key)) &&
            !(code = boolean(args.value(QLatin1String(key)), QLatin1String(key), field)).isEmpty())
            return code;
    if (!args.contains(QStringLiteral("horizons")))
        return {};
    const QJsonValue value = args.value(QStringLiteral("horizons"));
    if (!value.isArray())
        return fail(field, QStringLiteral("invalid_horizons"), QStringLiteral("horizons"));
    const QJsonArray horizons = value.toArray();
    if (horizons.isEmpty() || horizons.size() > kMaxHorizons)
        return fail(field, QStringLiteral("argument_out_of_range"), QStringLiteral("horizons"));
    QSet<QString> rows;
    for (int i = 0; i < horizons.size(); ++i) {
        const QString base = QStringLiteral("horizons.%1").arg(i);
        if (!horizons.at(i).isObject())
            return fail(field, QStringLiteral("invalid_horizon_patch"), base);
        const QJsonObject horizon = horizons.at(i).toObject();
        code = onlyKeys(horizon, {QStringLiteral("row_ref"), QStringLiteral("visible")}, field,
                        base + QLatin1Char('.'));
        if (!code.isEmpty())
            return code;
        code = reference(horizon.value(QStringLiteral("row_ref")), base + QStringLiteral(".row_ref"),
                         QStringLiteral("invalid_row_ref"), field);
        if (!code.isEmpty())
            return code;
        const QString row = horizon.value(QStringLiteral("row_ref")).toString();
        if (rows.contains(row))
            return fail(field, QStringLiteral("duplicate_overlay_row"), base + QStringLiteral(".row_ref"));
        rows.insert(row);
        code = boolean(horizon.value(QStringLiteral("visible")), base + QStringLiteral(".visible"), field);
        if (!code.isEmpty())
            return code;
    }
    return {};
}

QJsonObject typeSchema(const char *type)
{
    return QJsonObject{{QStringLiteral("type"), QString::fromLatin1(type)}};
}

QJsonObject textSchema(int maximum)
{
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                       {QStringLiteral("minLength"), 1}, {QStringLiteral("maxLength"), maximum}};
}

QJsonObject numberSchema(double minimum, double maximum, bool whole = false)
{
    return QJsonObject{{QStringLiteral("type"), whole ? QStringLiteral("integer") : QStringLiteral("number")},
                       {QStringLiteral("minimum"), minimum}, {QStringLiteral("maximum"), maximum}};
}

QJsonObject enumSchema(const QStringList &values)
{
    QJsonArray allowed;
    for (const QString &value : values)
        allowed.append(value);
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("enum"), allowed}};
}

QJsonObject objectSchema(const QJsonObject &properties, const QJsonArray &required)
{
    QJsonObject schema{{QStringLiteral("type"), QStringLiteral("object")},
                       {QStringLiteral("properties"), properties},
                       {QStringLiteral("additionalProperties"), false}};
    if (!required.isEmpty())
        schema.insert(QStringLiteral("required"), required);
    return schema;
}

QJsonObject arraySchema(const QJsonObject &items, int minimum, int maximum, bool unique = false)
{
    QJsonObject schema{{QStringLiteral("type"), QStringLiteral("array")},
                       {QStringLiteral("minItems"), minimum}, {QStringLiteral("maxItems"), maximum},
                       {QStringLiteral("items"), items}};
    if (unique)
        schema.insert(QStringLiteral("uniqueItems"), true);
    return schema;
}

QJsonArray requiredKeys(std::initializer_list<const char *> keys)
{
    QJsonArray required;
    for (const char *key : keys)
        required.append(QLatin1String(key));
    return required;
}

QJsonArray presenceRules(const char *kind, const QStringList &keys)
{
    QJsonArray rules;
    for (const QString &key : keys)
        rules.append(QJsonObject{{QString::fromLatin1(kind), QJsonArray{key}}});
    return rules;
}

QJsonObject commonProperties()
{
    return {{QStringLiteral("view_ref"), textSchema(kMaxTextLength)},
            {QStringLiteral("content_ref"), textSchema(kMaxTextLength)},
            {QStringLiteral("state_token"), textSchema(kMaxTextLength)}};
}

QJsonObject readSchema(const QString &name)
{
    if (name == QLatin1String(kViewListTool))
        return objectSchema({{QStringLiteral("cursor"), textSchema(kMaxCursorLength)},
                             {QStringLiteral("limit"), numberSchema(1, kMaxListLimit, true)}}, {});
    if (name == QLatin1String(kViewGetTool)) {
        QJsonObject schema = objectSchema(
            {{QStringLiteral("view_ref"), textSchema(kMaxTextLength)},
             {QStringLiteral("sections"),
              arraySchema(enumSchema(seismic3DDisplaySectionNames()), 1, kMaxGetSections, true)},
             {QStringLiteral("cursor"), textSchema(kMaxCursorLength)},
             {QStringLiteral("limit"), numberSchema(1, kMaxOverlayLimit, true)}},
            requiredKeys({"view_ref"}));
        const QJsonObject sectionConstraint{
            {QStringLiteral("minItems"), 1},
            {QStringLiteral("maxItems"), 1},
            {QStringLiteral("items"),
             enumSchema({QStringLiteral("horizons"), QStringLiteral("wells")})}};
        const QJsonObject thenObject{
            {QStringLiteral("required"), QJsonArray{QStringLiteral("sections")}},
            {QStringLiteral("properties"),
             QJsonObject{{QStringLiteral("sections"), sectionConstraint}}}};
        schema.insert(QStringLiteral("allOf"),
                      QJsonArray{QJsonObject{
                          {QStringLiteral("if"),
                           QJsonObject{{QStringLiteral("required"),
                                        QJsonArray{QStringLiteral("cursor")}}}},
                          {QStringLiteral("then"), thenObject}}});
        return schema;
    }
    const QJsonObject point = objectSchema(
        {{QStringLiteral("row"), numberSchema(0, double(kMaxBufferIndex), true)},
         {QStringLiteral("column"), numberSchema(0, double(kMaxBufferIndex), true)}},
        requiredKeys({"row", "column"}));
    return objectSchema({{QStringLiteral("view_ref"), textSchema(kMaxTextLength)},
                         {QStringLiteral("content_ref"), textSchema(kMaxTextLength)},
                         {QStringLiteral("plane_ref"), textSchema(kMaxTextLength)},
                         {QStringLiteral("points"), arraySchema(point, 1, kMaxInspectPoints)},
                         {QStringLiteral("cursor"), textSchema(kMaxCursorLength)}},
                        requiredKeys({"view_ref", "content_ref", "plane_ref", "points"}));
}

QJsonObject cameraSchema()
{
    QJsonObject properties = commonProperties();
    properties.insert(QStringLiteral("preset"), enumSchema(seismic3DDisplayCameraPresets()));
    properties.insert(QStringLiteral("fit"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                                  {QStringLiteral("const"), true}});
    const QJsonObject target = objectSchema(
        {{QStringLiteral("x"), numberSchema(-kMaxSceneCoordinate, kMaxSceneCoordinate)},
         {QStringLiteral("y"), numberSchema(-kMaxSceneCoordinate, kMaxSceneCoordinate)},
         {QStringLiteral("z"), numberSchema(-kMaxSceneCoordinate, kMaxSceneCoordinate)}},
        requiredKeys({"x", "y", "z"}));
    properties.insert(QStringLiteral("camera"),
                      objectSchema({{QStringLiteral("yaw"), numberSchema(kMinCameraYaw, kMaxCameraYaw)},
                                    {QStringLiteral("pitch"), numberSchema(kMinCameraPitch, kMaxCameraPitch)},
                                    {QStringLiteral("distance"),
                                     numberSchema(kMinCameraDistance, kMaxCameraDistance)},
                                    {QStringLiteral("target"), target}},
                                   requiredKeys({"yaw", "pitch", "distance", "target"})));
    QJsonObject schema = objectSchema(properties, requiredKeys({"view_ref", "content_ref", "state_token"}));
    schema.insert(QStringLiteral("oneOf"),
                  presenceRules("required", {QStringLiteral("preset"), QStringLiteral("fit"),
                                             QStringLiteral("camera")}));
    return schema;
}

QJsonObject renderSchema()
{
    QJsonObject properties = commonProperties();
    const QJsonObject plane = objectSchema({{QStringLiteral("slot"), enumSchema(seismic3DDisplayPlaneSlots())},
                                            {QStringLiteral("visible"), typeSchema("boolean")}},
                                           requiredKeys({"slot", "visible"}));
    properties.insert(QStringLiteral("planes"), arraySchema(plane, 1, kMaxRenderPlanes));
    properties.insert(QStringLiteral("frame_visible"), typeSchema("boolean"));
    properties.insert(QStringLiteral("colormap"),
                      objectSchema({{QStringLiteral("preset"), textSchema(kMaxIdentifierLength)},
                                    {QStringLiteral("invert"), typeSchema("boolean")}},
                                   requiredKeys({"preset"})));
    properties.insert(QStringLiteral("slice_alpha"), numberSchema(kMinSliceAlpha, kMaxSliceAlpha));
    properties.insert(QStringLiteral("value_range"),
                      objectSchema({{QStringLiteral("minimum"), numberSchema(0.0, 1.0)},
                                    {QStringLiteral("maximum"), numberSchema(0.0, 1.0)}},
                                   requiredKeys({"minimum", "maximum"})));
    QJsonObject schema = objectSchema(properties, requiredKeys({"view_ref", "content_ref", "state_token"}));
    schema.insert(QStringLiteral("anyOf"),
                  presenceRules("required", {QStringLiteral("planes"), QStringLiteral("frame_visible"),
                                             QStringLiteral("colormap"), QStringLiteral("slice_alpha"),
                                             QStringLiteral("value_range")}));
    return schema;
}

QJsonObject transferRule(const QString &action, const QString &required, const QString &forbidden)
{
    QJsonObject then;
    if (!required.isEmpty())
        then.insert(QStringLiteral("required"), QJsonArray{required});
    if (!forbidden.isEmpty())
        then.insert(QStringLiteral("not"), QJsonObject{{QStringLiteral("required"), QJsonArray{forbidden}}});
    const QJsonObject condition{
        {QStringLiteral("properties"),
         QJsonObject{{QStringLiteral("action"), QJsonObject{{QStringLiteral("const"), action}}}}},
        {QStringLiteral("required"), QJsonArray{QStringLiteral("action")}}};
    return {{QStringLiteral("if"), condition}, {QStringLiteral("then"), then}};
}

QJsonObject transferSchema()
{
    QJsonObject properties = commonProperties();
    properties.insert(QStringLiteral("action"), enumSchema(seismic3DDisplayTransferActions()));
    properties.insert(QStringLiteral("preset_id"), textSchema(kMaxIdentifierLength));
    const QJsonObject stop = objectSchema(
        {{QStringLiteral("position"), numberSchema(0.0, 1.0)},
         {QStringLiteral("alpha"), numberSchema(0.0, 1.0)},
         {QStringLiteral("rgb"), arraySchema(numberSchema(0, 255, true), 3, 3)}},
        requiredKeys({"position", "alpha", "rgb"}));
    properties.insert(QStringLiteral("stops"), arraySchema(stop, kMinTransferStops, kMaxTransferStops));
    QJsonObject schema = objectSchema(
        properties, requiredKeys({"view_ref", "content_ref", "state_token", "action"}));
    QJsonArray rules{transferRule(QStringLiteral("preset"), QStringLiteral("preset_id"), QStringLiteral("stops")),
                     transferRule(QStringLiteral("custom"), QStringLiteral("stops"), QStringLiteral("preset_id"))};
    for (const char *action : {"enable", "disable"}) {
        rules.append(transferRule(QLatin1String(action), {}, QStringLiteral("preset_id")));
        rules.append(transferRule(QLatin1String(action), {}, QStringLiteral("stops")));
    }
    schema.insert(QStringLiteral("allOf"), rules);
    return schema;
}

QJsonObject overlaysSchema()
{
    QJsonObject properties = commonProperties();
    const QJsonObject horizon = objectSchema({{QStringLiteral("row_ref"), textSchema(kMaxTextLength)},
                                              {QStringLiteral("visible"), typeSchema("boolean")}},
                                             requiredKeys({"row_ref", "visible"}));
    properties.insert(QStringLiteral("horizons"), arraySchema(horizon, 1, kMaxHorizons));
    for (const char *key : {"horizons_visible", "wells_visible", "well_labels_visible"})
        properties.insert(QLatin1String(key), typeSchema("boolean"));
    QJsonObject schema = objectSchema(properties, requiredKeys({"view_ref", "content_ref", "state_token"}));
    schema.insert(QStringLiteral("anyOf"),
                  presenceRules("required", {QStringLiteral("horizons"), QStringLiteral("horizons_visible"),
                                             QStringLiteral("wells_visible"),
                                             QStringLiteral("well_labels_visible")}));
    return schema;
}

} // namespace

bool isSeismic3DDisplayToolName(const QString &name)
{
    return name == QLatin1String(kViewListTool) || name == QLatin1String(kViewGetTool) ||
           name == QLatin1String(kViewInspectTool) || name == QLatin1String(kSetCameraTool) ||
           name == QLatin1String(kSetRenderTool) || name == QLatin1String(kSetTransferTool) ||
           name == QLatin1String(kSetOverlaysTool) || name == QLatin1String(kClearOverridesTool);
}

bool isSeismic3DDisplayMutationToolName(const QString &name)
{
    return name == QLatin1String(kSetCameraTool) || name == QLatin1String(kSetRenderTool) ||
           name == QLatin1String(kSetTransferTool) || name == QLatin1String(kSetOverlaysTool) ||
           name == QLatin1String(kClearOverridesTool);
}

const QStringList &seismic3DDisplaySectionNames()
{
    static const QStringList values{QStringLiteral("source"), QStringLiteral("planes"),
                                    QStringLiteral("render"), QStringLiteral("camera"),
                                    QStringLiteral("horizons"), QStringLiteral("wells"),
                                    QStringLiteral("capabilities"), QStringLiteral("overrides")};
    return values;
}

const QStringList &seismic3DDisplayCameraPresets()
{
    static const QStringList values{QStringLiteral("isometric"), QStringLiteral("top"),
                                    QStringLiteral("front"), QStringLiteral("side")};
    return values;
}

const QStringList &seismic3DDisplayPlaneSlots()
{
    static const QStringList values{QStringLiteral("inline"), QStringLiteral("crossline"),
                                    QStringLiteral("time")};
    return values;
}

const QStringList &seismic3DDisplayTransferActions()
{
    static const QStringList values{QStringLiteral("enable"), QStringLiteral("disable"),
                                    QStringLiteral("preset"), QStringLiteral("custom")};
    return values;
}

QString validateSeismic3DDisplayContract(const QString &name, const QJsonObject &args, QString *field)
{
    if (field)
        field->clear();
    if (name == QLatin1String(kViewListTool))
        return validateList(args, field);
    if (name == QLatin1String(kViewGetTool))
        return validateGet(args, field);
    if (name == QLatin1String(kViewInspectTool))
        return validateInspect(args, field);
    if (name == QLatin1String(kSetCameraTool))
        return validateCamera(args, field);
    if (name == QLatin1String(kSetRenderTool))
        return validateRender(args, field);
    if (name == QLatin1String(kSetTransferTool))
        return validateTransfer(args, field);
    if (name == QLatin1String(kSetOverlaysTool))
        return validateOverlays(args, field);
    if (name == QLatin1String(kClearOverridesTool)) {
        const QString code = onlyKeys(args,
                                      {QStringLiteral("view_ref"), QStringLiteral("content_ref"),
                                       QStringLiteral("state_token")}, field);
        return code.isEmpty() ? commonReferences(args, field) : code;
    }
    return fail(field, QStringLiteral("tool_not_found"), {});
}

QJsonObject seismic3DDisplayArgumentSchema(const QString &name)
{
    if (name == QLatin1String(kViewListTool) || name == QLatin1String(kViewGetTool) ||
        name == QLatin1String(kViewInspectTool))
        return readSchema(name);
    if (name == QLatin1String(kSetCameraTool))
        return cameraSchema();
    if (name == QLatin1String(kSetRenderTool))
        return renderSchema();
    if (name == QLatin1String(kSetTransferTool))
        return transferSchema();
    if (name == QLatin1String(kSetOverlaysTool))
        return overlaysSchema();
    if (name == QLatin1String(kClearOverridesTool))
        return objectSchema(commonProperties(), requiredKeys({"view_ref", "content_ref", "state_token"}));
    return {};
}

} // namespace paleo::agent::seismic3ddisplay
