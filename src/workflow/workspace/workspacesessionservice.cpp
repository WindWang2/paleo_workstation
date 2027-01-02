// 层：功能
#include "workflow/workspace/workspacesessionservice.h"

#include "services/workspace/viewdescriptor.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QVariantList>

#include <cmath>

namespace paleo::workspace {

namespace {

constexpr int kSessionSchemaVersion = 1;

QString trPreset(const char *text) {
  return QCoreApplication::translate("WorkspaceSessionService", text);
}

bool isBuiltinId(const QString &id) {
  return id == QLatin1String(CompositePresetIds::kWellSeismicJoint) ||
         id == QLatin1String(CompositePresetIds::kSeismic3DTriple) ||
         id == QLatin1String(CompositePresetIds::kMapSeismicSplit) ||
         id == QLatin1String(CompositePresetIds::kPaleoMultiEvidence) ||
         id == QLatin1String(CompositePresetIds::kCrosswellStratigraphy);
}

paleo::VoidResult writeJsonAtomic(const QString &filePath, const QJsonDocument &doc) {
  const QFileInfo info(filePath);
  if (!info.absoluteDir().exists() && !QDir().mkpath(info.absolutePath())) {
    return paleo::VoidResult::error(
        QStringLiteral("workspace.mkdir_failed"),
        QStringLiteral("Failed to create parent directory: %1").arg(info.absolutePath()));
  }
  QSaveFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return paleo::VoidResult::error(
        QStringLiteral("workspace.open_write_failed"),
        QStringLiteral("Failed to open file for writing: %1").arg(file.errorString()));
  }
  const QByteArray bytes = doc.toJson(QJsonDocument::Indented);
  if (file.write(bytes) != bytes.size() || !file.commit()) {
    return paleo::VoidResult::error(
        QStringLiteral("workspace.write_failed"),
        QStringLiteral("Failed to commit JSON file: %1").arg(file.errorString()));
  }
  return paleo::VoidResult::ok({});
}

paleo::Result<QJsonDocument> readJsonDocument(const QString &filePath) {
  QFile file(filePath);
  if (!file.exists()) {
    return paleo::Result<QJsonDocument>::error(
        QStringLiteral("workspace.file_not_found"),
        QStringLiteral("File does not exist: %1").arg(filePath));
  }
  if (!file.open(QIODevice::ReadOnly)) {
    return paleo::Result<QJsonDocument>::error(
        QStringLiteral("workspace.open_read_failed"),
        QStringLiteral("Failed to open file for reading: %1").arg(file.errorString()));
  }
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    return paleo::Result<QJsonDocument>::error(
        QStringLiteral("workspace.invalid_json"),
        QStringLiteral("JSON parse error: %1").arg(parseError.errorString()));
  }
  if (!doc.isObject()) {
    return paleo::Result<QJsonDocument>::error(
        QStringLiteral("workspace.invalid_schema"),
        QStringLiteral("JSON root must be an object: %1").arg(filePath));
  }
  return paleo::Result<QJsonDocument>::ok(doc);
}

QVariantMap presetToMap(const CompositePreset &preset) {
  QVariantMap map;
  map.insert(QStringLiteral("id"), preset.id);
  map.insert(QStringLiteral("name"), preset.name);
  map.insert(QStringLiteral("description"), preset.description);
  map.insert(QStringLiteral("rootLayout"), preset.rootLayout.toVariantMap());
  return map;
}

paleo::Result<CompositePreset> presetFromMap(const QVariantMap &map) {
  CompositePreset p;
  p.id = map.value(QStringLiteral("id")).toString().trimmed();
  p.name = map.value(QStringLiteral("name")).toString().trimmed();
  p.description = map.value(QStringLiteral("description")).toString();
  p.builtin = false;
  if (p.id.isEmpty() || p.name.isEmpty()) {
    return paleo::Result<CompositePreset>::error(
        QStringLiteral("preset.invalid"),
        QStringLiteral("Composite preset requires non-empty id and name"));
  }
  auto layoutRes = ViewLayoutNode::fromVariantMap(map.value(QStringLiteral("rootLayout")).toMap());
  if (!layoutRes) {
    return paleo::Result<CompositePreset>::error(layoutRes.code(), layoutRes.message(), layoutRes.context());
  }
  p.rootLayout = layoutRes.value();
  return paleo::Result<CompositePreset>::ok(std::move(p));
}

paleo::VoidResult writePresetList(const QString &jsonFilePath, const QList<CompositePreset> &list) {
  QJsonArray arr;
  for (const CompositePreset &p : list) {
    arr.append(QJsonObject::fromVariantMap(presetToMap(p)));
  }
  QJsonObject root;
  root.insert(QStringLiteral("version"), kSessionSchemaVersion);
  root.insert(QStringLiteral("presets"), arr);
  return writeJsonAtomic(jsonFilePath, QJsonDocument(root));
}

} // namespace

QList<CompositePreset> WorkspaceSessionService::builtinPresets() {
  QList<CompositePreset> list;

  // 1. 井震联合解释 (2x2)
  {
    const auto mapLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("joint-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto secLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("joint-section"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::A);
    const auto d3Leaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("joint-3d"), QString::fromLatin1(ViewTypeIds::kSeismic3D), {}, LinkageChannel::A);
    const auto wellLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("joint-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::A);

    const auto leftCol = ViewLayoutNode::makeSplit(Qt::Vertical, 0.5, mapLeaf, secLeaf);
    const auto rightCol = ViewLayoutNode::makeSplit(Qt::Vertical, 0.5, d3Leaf, wellLeaf);
    list.append({
        QString::fromLatin1(CompositePresetIds::kWellSeismicJoint),
        trPreset("井震联合解释"),
        trPreset("左上平面图、左下地震剖面、右上三维地震、右下井柱状图（频道 A 联动）"),
        true,
        ViewLayoutNode::makeSplit(Qt::Horizontal, 0.5, leftCol, rightCol),
    });
  }

  // 1a. Petrel 三维地震三联解释（左 3D + 右上 2D 剖面 + 右下平面底图）
  {
    const auto d3Leaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("triple-3d"), QString::fromLatin1(ViewTypeIds::kSeismic3D), {}, LinkageChannel::A);
    const auto secLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("triple-section"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::A);
    const auto mapLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("triple-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto rightStack = ViewLayoutNode::makeSplit(Qt::Vertical, 0.58, secLeaf, mapLeaf);
    list.append({
        QString::fromLatin1(CompositePresetIds::kSeismic3DTriple),
        trPreset("三维地震三联解释"),
        trPreset("左侧三维地震视口、右上二维地震剖面、右下主平面地图（频道 A 同步联动）"),
        true,
        ViewLayoutNode::makeSplit(Qt::Horizontal, 0.50, d3Leaf, rightStack),
    });
  }

  // 1b. 左地图 + 右剖面分屏 (1+1)
  {
    const auto mapLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("split-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto secLeaf = ViewLayoutNode::makeLeaf(
        QStringLiteral("split-section"), QString::fromLatin1(ViewTypeIds::kSeismicSection), {}, LinkageChannel::A);
    list.append({
        QString::fromLatin1(CompositePresetIds::kMapSeismicSplit),
        trPreset("左地图 + 右剖面分屏"),
        trPreset("左侧二维平面图、右侧地震剖面（频道 A 联动）"),
        true,
        ViewLayoutNode::makeSplit(Qt::Horizontal, 0.45, mapLeaf, secLeaf),
    });
  }

  // 2. 古地理多证据编图 (1+2)
  {
    const auto mainMap = ViewLayoutNode::makeLeaf(
        QStringLiteral("paleo-main"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto refSeis = ViewLayoutNode::makeLeaf(
        QStringLiteral("paleo-ref-seismic"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto refFactor = ViewLayoutNode::makeLeaf(
        QStringLiteral("paleo-ref-factor"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto rightStack = ViewLayoutNode::makeSplit(Qt::Vertical, 0.5, refSeis, refFactor);
    list.append({
        QString::fromLatin1(CompositePresetIds::kPaleoMultiEvidence),
        trPreset("古地理多证据编图"),
        trPreset("左侧主编辑相图，右侧上下对照地震相与单因素图"),
        true,
        ViewLayoutNode::makeSplit(Qt::Horizontal, 0.62, mainMap, rightStack),
    });
  }

  // 3. 连井地层对比 (top map + bottom crosswell & single well)
  {
    const auto topMap = ViewLayoutNode::makeLeaf(
        QStringLiteral("corr-map"), QString::fromLatin1(ViewTypeIds::kMap2D), {}, LinkageChannel::A);
    const auto corrPane = ViewLayoutNode::makeLeaf(
        QStringLiteral("corr-section"), QString::fromLatin1(ViewTypeIds::kWellSection), {}, LinkageChannel::A);
    const auto singleWell = ViewLayoutNode::makeLeaf(
        QStringLiteral("corr-well"), QString::fromLatin1(ViewTypeIds::kWellComposite), {}, LinkageChannel::A);
    const auto bottomRow = ViewLayoutNode::makeSplit(Qt::Horizontal, 0.72, corrPane, singleWell);
    list.append({
        QString::fromLatin1(CompositePresetIds::kCrosswellStratigraphy),
        trPreset("连井地层对比"),
        trPreset("上方井位与连井线平面图，下方连井剖面与单井柱状图"),
        true,
        ViewLayoutNode::makeSplit(Qt::Vertical, 0.38, topMap, bottomRow),
    });
  }

  return list;
}

std::optional<CompositePreset> WorkspaceSessionService::builtinPreset(const QString &presetId) {
  for (CompositePreset &p : builtinPresets()) {
    if (p.id == presetId) {
      return p;
    }
  }
  return std::nullopt;
}

paleo::Result<QList<CompositePreset>> WorkspaceSessionService::loadCustomPresets(const QString &jsonFilePath) {
  if (!QFile::exists(jsonFilePath)) {
    return paleo::Result<QList<CompositePreset>>::ok({});
  }
  auto docRes = readJsonDocument(jsonFilePath);
  if (!docRes) {
    return paleo::Result<QList<CompositePreset>>::error(docRes.code(), docRes.message(), docRes.context());
  }
  const QJsonObject root = docRes.value().object();
  const QJsonValue versionValue = root.value(QStringLiteral("version"));
  if (!versionValue.isUndefined() &&
      (!versionValue.isDouble() || versionValue.toDouble() != double(kSessionSchemaVersion))) {
    return paleo::Result<QList<CompositePreset>>::error(
        QStringLiteral("workspace.unsupported_version"),
        QStringLiteral("Unsupported presets file version in %1").arg(jsonFilePath));
  }
  const QJsonValue presetsValue = root.value(QStringLiteral("presets"));
  if (!presetsValue.isArray()) {
    return paleo::Result<QList<CompositePreset>>::error(
        QStringLiteral("workspace.invalid_schema"),
        QStringLiteral("Presets file requires an array 'presets' field: %1").arg(jsonFilePath));
  }
  const QJsonArray arr = presetsValue.toArray();
  QList<CompositePreset> out;
  for (const QJsonValue &val : arr) {
    auto parsed = presetFromMap(val.toObject().toVariantMap());
    if (!parsed) {
      return paleo::Result<QList<CompositePreset>>::error(parsed.code(), parsed.message(), parsed.context());
    }
    out.append(parsed.value());
  }
  return paleo::Result<QList<CompositePreset>>::ok(std::move(out));
}

paleo::VoidResult WorkspaceSessionService::saveCustomPreset(const QString &jsonFilePath,
                                                            const CompositePreset &preset) {
  CompositePreset norm = preset;
  norm.id = preset.id.trimmed();
  norm.name = preset.name.trimmed();
  if (norm.id.isEmpty() || norm.name.isEmpty() || !norm.rootLayout.isValid()) {
    return paleo::VoidResult::error(
        QStringLiteral("preset.invalid"),
        QStringLiteral("Preset requires non-empty id, name, and valid layout tree"));
  }
  if (isBuiltinId(norm.id)) {
    return paleo::VoidResult::error(
        QStringLiteral("preset.builtin_protected"),
        QStringLiteral("Cannot overwrite built-in composite preset: %1").arg(norm.id));
  }
  auto existingRes = loadCustomPresets(jsonFilePath);
  if (!existingRes) {
    return paleo::VoidResult::error(existingRes.code(), existingRes.message(), existingRes.context());
  }
  QList<CompositePreset> list = existingRes.value();
  bool replaced = false;
  for (CompositePreset &item : list) {
    if (item.id == norm.id) {
      item = norm;
      item.builtin = false;
      replaced = true;
      break;
    }
  }
  if (!replaced) {
    CompositePreset copy = norm;
    copy.builtin = false;
    list.append(std::move(copy));
  }
  return writePresetList(jsonFilePath, list);
}

paleo::VoidResult WorkspaceSessionService::removeCustomPreset(const QString &jsonFilePath,
                                                              const QString &presetId) {
  if (isBuiltinId(presetId)) {
    return paleo::VoidResult::error(
        QStringLiteral("preset.builtin_protected"),
        QStringLiteral("Cannot remove built-in composite preset: %1").arg(presetId));
  }
  auto existingRes = loadCustomPresets(jsonFilePath);
  if (!existingRes) {
    return paleo::VoidResult::error(existingRes.code(), existingRes.message(), existingRes.context());
  }
  QList<CompositePreset> list = existingRes.value();
  const qsizetype before = list.size();
  list.erase(std::remove_if(list.begin(), list.end(),
                            [&](const CompositePreset &p) { return p.id == presetId; }),
             list.end());
  if (list.size() == before) {
    return paleo::VoidResult::error(
        QStringLiteral("preset.not_found"),
        QStringLiteral("Custom preset not found: %1").arg(presetId));
  }
  return writePresetList(jsonFilePath, list);
}

QVariantMap WorkspaceSessionService::toVariantMap(const WorkspaceSessionSnapshot &snapshot) {
  QVariantMap map;
  map.insert(QStringLiteral("version"), snapshot.version);
  map.insert(QStringLiteral("projectPath"), snapshot.projectPath);
  QVariantList tabs;
  tabs.reserve(snapshot.tabs.size());
  for (const WorkspaceTabSnapshot &tab : snapshot.tabs) {
    QVariantMap t;
    t.insert(QStringLiteral("tabId"), tab.tabId);
    t.insert(QStringLiteral("title"), tab.title);
    t.insert(QStringLiteral("isComposite"), tab.isComposite);
    t.insert(QStringLiteral("active"), tab.active);
    if (!tab.focusedPaneId.isEmpty()) {
      t.insert(QStringLiteral("focusedPaneId"), tab.focusedPaneId);
    }
    t.insert(QStringLiteral("layout"), tab.layout.toVariantMap());
    tabs.append(t);
  }
  map.insert(QStringLiteral("tabs"), tabs);
  return map;
}

namespace {

// Upgrades legacy (missing/v0) workspace session snapshots forward to kSessionSchemaVersion.
// Returns false for negative or future unsupported schema versions.
bool migrateSessionMap(int fromVersion, QVariantMap &map) {
  if (fromVersion < 0 || fromVersion > kSessionSchemaVersion) {
    return false;
  }
  if (fromVersion == 0) {
    map.insert(QStringLiteral("version"), kSessionSchemaVersion);
    if (!map.contains(QStringLiteral("tabs"))) {
      map.insert(QStringLiteral("tabs"), QVariantList{});
    }
  }
  return true;
}

} // namespace

paleo::Result<WorkspaceSessionSnapshot> WorkspaceSessionService::fromVariantMap(const QVariantMap &map) {
  QVariantMap working = map;
  const QVariant versionValue = working.value(QStringLiteral("version"));
  int rawVersion = 0;
  if (versionValue.isValid() && !versionValue.isNull()) {
    const int type = versionValue.typeId();
    const bool numeric = type == QMetaType::Double || type == QMetaType::Int ||
                         type == QMetaType::UInt || type == QMetaType::LongLong ||
                         type == QMetaType::ULongLong || type == QMetaType::Float;
    bool ok = false;
    const double numericValue = versionValue.toDouble(&ok);
    if (!numeric || !ok || !std::isfinite(numericValue) ||
        numericValue != std::floor(numericValue)) {
      return paleo::Result<WorkspaceSessionSnapshot>::error(
          QStringLiteral("workspace.invalid_version"),
          QStringLiteral("Workspace session version must be an integer: %1").arg(versionValue.toString()));
    }
    rawVersion = static_cast<int>(numericValue);
  }
  if (!migrateSessionMap(rawVersion, working)) {
    return paleo::Result<WorkspaceSessionSnapshot>::error(
        QStringLiteral("workspace.unsupported_version"),
        QStringLiteral("Unsupported workspace session version: %1").arg(rawVersion));
  }
  const int version = rawVersion == 0 ? kSessionSchemaVersion : rawVersion;
  WorkspaceSessionSnapshot snap;
  snap.version = version;
  snap.projectPath = working.value(QStringLiteral("projectPath")).toString();
  for (const QVariant &entry : working.value(QStringLiteral("tabs")).toList()) {
    const QVariantMap t = entry.toMap();
    WorkspaceTabSnapshot tab;
    tab.tabId = t.value(QStringLiteral("tabId")).toString();
    tab.title = t.value(QStringLiteral("title")).toString();
    tab.isComposite = t.value(QStringLiteral("isComposite")).toBool();
    tab.active = t.value(QStringLiteral("active")).toBool();
    tab.focusedPaneId = t.value(QStringLiteral("focusedPaneId")).toString();
    if (tab.tabId.trimmed().isEmpty()) {
      return paleo::Result<WorkspaceSessionSnapshot>::error(
          QStringLiteral("workspace.invalid_tab"),
          QStringLiteral("Workspace tab snapshot requires non-empty tabId"));
    }
    auto layoutRes = ViewLayoutNode::fromVariantMap(t.value(QStringLiteral("layout")).toMap());
    if (!layoutRes) {
      return paleo::Result<WorkspaceSessionSnapshot>::error(
          layoutRes.code(), layoutRes.message(), layoutRes.context());
    }
    tab.layout = layoutRes.value();
    snap.tabs.append(std::move(tab));
  }
  return paleo::Result<WorkspaceSessionSnapshot>::ok(std::move(snap));
}

paleo::VoidResult WorkspaceSessionService::saveSessionFile(const QString &jsonFilePath,
                                                           const WorkspaceSessionSnapshot &snapshot) {
  const QJsonObject root = QJsonObject::fromVariantMap(toVariantMap(snapshot));
  return writeJsonAtomic(jsonFilePath, QJsonDocument(root));
}

paleo::Result<WorkspaceSessionSnapshot> WorkspaceSessionService::loadSessionFile(const QString &jsonFilePath) {
  auto docRes = readJsonDocument(jsonFilePath);
  if (!docRes) {
    return paleo::Result<WorkspaceSessionSnapshot>::error(
        docRes.code(), docRes.message(), docRes.context());
  }
  return fromVariantMap(docRes.value().object().toVariantMap());
}

} // namespace paleo::workspace
