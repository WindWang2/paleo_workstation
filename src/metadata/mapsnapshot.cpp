// 层：数据
#include "mapsnapshot.h"
#include "managedpath.h"
#include "domain/shaequals.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <unistd.h>
#endif

// #1109：对已落在工程不可变快照树（artifacts/map-versions/、result/）内的
// 只读文件做同卷硬链，避免整文件再拷贝与多次 SHA-256。
static bool hardLinkFile(const QString &from, const QString &to)
{
#if defined(Q_OS_WIN)
  const QString dst = QDir::toNativeSeparators(to);
  const QString src = QDir::toNativeSeparators(from);
  return CreateHardLinkW(reinterpret_cast<const wchar_t *>(dst.utf16()),
                         reinterpret_cast<const wchar_t *>(src.utf16()), nullptr) != 0;
#else
  return ::link(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
#endif
}

static bool isImmutableSnapshotSource(const QString &projectDirectory, const QString &source)
{
  if (projectDirectory.isEmpty() || source.isEmpty())
    return false;
  const QString artifacts = QDir(projectDirectory).filePath(QStringLiteral("artifacts/map-versions"));
  const QString result = QDir(projectDirectory).filePath(QStringLiteral("result"));
  return paleo::managedpath::isWithinRoot(artifacts, source) ||
         paleo::managedpath::isWithinRoot(result, source);
}

bool isSafeSidecarTail(const QString &tail)
{
  if (tail.size() < 2 || !tail.startsWith(QLatin1Char('.')))
    return false;
  if (tail.contains(QLatin1Char('/')) || tail.contains(QLatin1Char('\\')) ||
      tail.contains(QLatin1String("..")))
    return false;
  for (const QChar ch : tail.mid(1)) {
    const ushort u = ch.unicode();
    const bool ok = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') ||
                    (u >= '0' && u <= '9') || u == '.' || u == '_' || u == '-';
    if (!ok)
      return false;
  }
  return true;
}

QString mapSnapshotHash(const QVariantMap &provenance) {
  auto data = provenance; data.remove("snapshot_hash");
  return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument::fromVariant(data).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
}
void discardPreparedMapSnapshot(const PreparedMapSnapshot &snapshot) {
  if (!snapshot.committed && !snapshot.directory.isEmpty()) QDir(snapshot.directory).removeRecursively();
}
PreparedMapSnapshot prepareMapSnapshot(const MapSnapshotInput &input,
    const std::function<bool()> &cancelled, const std::function<void(double)> &progress) {
  PreparedMapSnapshot out; out.input = input;
  const auto stop = [&] {
    if (cancelled && cancelled()) { out.cancelled = true; out.error = QStringLiteral("已取消"); return true; }
    return false;
  };
  if (!input.valid || stop()) { if (out.error.isEmpty()) out.error = QStringLiteral("地图快照输入无效"); return out; }
  // 数据集伴生文件的目标名 = 主文件目标名的「基名 + 尾缀」
  // （mapversionstore.cpp frozenStem 同款口径）：GDAL/OGR 靠同基名发现
  // .dbf/.shx/.prj，缺一件 shapefile 就打不开（PW-023）。
  const auto snapshotStem = [](const QString &name) {
    const int dot = name.lastIndexOf('.');
    return dot > 0 ? name.left(dot) : name;
  };
  // input.files[baseIndex] 这个主文件记录在本次快照里的目标名（与下面主文件
  // 分支的命名规则逐字一致——sidecar_of 记的就是主文件的下标）。
  const auto baseFileName = [&](int baseIndex) {
    const auto base = input.files[baseIndex].toMap();
    return QString::number(baseIndex) + "_" + QString::fromLatin1(QCryptographicHash::hash(
               base.value("layer_id").toString().toUtf8(), QCryptographicHash::Sha256)
               .toHex().left(16)) + "." + QFileInfo(base.value("source").toString()).suffix();
  };
  const auto token = QUuid::createUuid().toString(QUuid::WithoutBraces);
  if (input.operation == "publish") {
    out.finalDirectory = QDir(input.projectDirectory).filePath(QStringLiteral("result/") + input.horizon +
        QStringLiteral("/v") + QString::number(input.versionNumber));
    out.directory = out.finalDirectory + ".staging-" + token;
  } else out.directory = QDir(input.projectDirectory).filePath("artifacts/map-versions/" + token);
  if (!QDir().mkpath(out.directory)) { out.error = QStringLiteral("无法创建地图快照目录"); return out; }
  bool completed = false;
  const QString cleanupPath = out.directory;
  const auto cleanup = qScopeGuard([&] { if (!completed) QDir(cleanupPath).removeRecursively(); });
  out.provenance = QJsonDocument::fromJson(input.provenanceJson.toUtf8()).toVariant().toMap();
  QVariantList savedLayers; QVariantMap savedPdf;
  QHash<QString, QVariantMap> copied;
  QHash<int, int> layerIndexByInput;
  for (int n = 0; n < input.files.size(); ++n) {
    if (stop()) return out;
    auto record = input.files[n].toMap(); const auto source = record.value("source").toString();
    const bool sidecar = record.contains("sidecar_of");
    // 尾缀直接拼进目标文件名：必须是干净的尾部片段（无路径分隔、无 ..）。
    const QString sidecarTail = record.value("sidecar").toString();
    int sidecarBase = -1;
    if (sidecar) {
      sidecarBase = record.value("sidecar_of").toInt();
      const auto baseRecord = input.files.value(sidecarBase).toMap();
      const bool badBase = sidecarBase < 0 || sidecarBase >= input.files.size() ||
          sidecarBase == n || baseRecord.contains("sidecar_of") ||
          baseRecord.value("pdf").toBool() || baseRecord.value("source").toString().isEmpty();
      const bool badTail = !isSafeSidecarTail(sidecarTail);
      if (badBase || badTail) {
        out.error = QStringLiteral("地图快照的伴生文件记录无效：%1").arg(source); return out;
      }
    }
    if (!QFileInfo(source).isFile()) {
      if (input.operation == "save") {
        if (!record.value("pdf").toBool()) {
          if (sidecar)
            continue;
          record.insert("missing", true); record.insert("original_source", source);
          record.remove("source");
          layerIndexByInput.insert(n, savedLayers.size());
          savedLayers << record;
        }
        continue;
      }
      out.error = QStringLiteral("地图来源文件缺失：%1").arg(source); return out;
    }
    QString expected = record.value("sha256").toString();
    if (input.operation == "publish" && !record.value("legacy").toBool() && expected.size() != 64) {
      out.error = QStringLiteral("保存快照的来源指纹缺失：%1").arg(source); return out;
    }
    // #1109：已有 64 位指纹则不再预读整文件哈希；缺失时由下面的单遍流式拷贝
    // 得到摘要。拷贝后不再对目标做第二次 SHA-256（流式摘要即写入内容）。
    const QString canonSource = QFileInfo(source).canonicalFilePath();
    const QString key = canonSource.isEmpty() ? source : canonSource;
    QVariantMap frozen = copied.value(key);
    if (frozen.isEmpty()) {
      const QString name = record.value("pdf").toBool() ? QStringLiteral("layout.pdf") :
          sidecar ? snapshotStem(baseFileName(sidecarBase)) + sidecarTail :
          QString::number(n) + "_" + QString::fromLatin1(QCryptographicHash::hash(record.value("layer_id").toString().toUtf8(), QCryptographicHash::Sha256).toHex().left(16)) + "." + QFileInfo(source).suffix();
      const auto destination = QDir(out.directory).filePath(name);
      bool placed = false;
      const QString linkFrom = canonSource.isEmpty() ? source : canonSource;
      if (isImmutableSnapshotSource(input.projectDirectory, linkFrom) &&
          hardLinkFile(linkFrom, destination)) {
        const QFileInfo linked(destination);
        if (!linked.isFile() || linked.isSymLink()) {
          QFile::remove(destination);
        } else {
          QFile::setPermissions(destination, QFileDevice::ReadOwner | QFileDevice::ReadUser | QFileDevice::ReadGroup | QFileDevice::ReadOther);
          if (expected.size() != 64) {
            expected = paleo::managedpath::sha256FileHex(destination, &out.error, cancelled);
            ++out.accounting.destinationHashes;
            if (expected.isEmpty() || stop()) {
              if (out.error.isEmpty()) out.error = QStringLiteral("来源指纹读取失败：%1").arg(source);
              return out;
            }
          }
          ++out.accounting.files;
          ++out.accounting.filesLinked;
          const QFileInfo info(destination);
          out.attestations << QVariantMap{{"path", destination}, {"sha256", expected}, {"size", info.size()}, {"modified", info.lastModified().toMSecsSinceEpoch()}};
          frozen = {{"path", QDir(input.projectDirectory).relativeFilePath(destination)}, {"sha256", expected}};
          copied.insert(key, frozen);
          placed = true;
        }
      }
      if (!placed) {
        QFile reader(source); QSaveFile writer(destination);
        if (!reader.open(QIODevice::ReadOnly) || !writer.open(QIODevice::WriteOnly)) { out.error = QStringLiteral("无法打开地图快照文件：%1").arg(source); return out; }
        QCryptographicHash digest(QCryptographicHash::Sha256);
        while (!reader.atEnd()) {
          if (stop()) { writer.cancelWriting(); return out; }
          const auto bytes = reader.read(4 * 1024 * 1024);
          if (bytes.isEmpty() && reader.error() != QFileDevice::NoError) { out.error = reader.errorString(); return out; }
          if (writer.write(bytes) != bytes.size()) { out.error = writer.errorString(); return out; }
          digest.addData(bytes);
          out.accounting.bytesCopied += bytes.size();
        }
        ++out.accounting.sourceHashes;
        ++out.accounting.files;
        const QString streamed = QString::fromLatin1(digest.result().toHex());
        if (expected.size() == 64) {
          if (!paleo::domain::shaEquals(streamed, expected)) { out.error = QStringLiteral("快照复制期间来源内容变化：%1").arg(source); return out; }
        } else {
          expected = streamed;
        }
        if (!writer.commit()) { out.error = writer.errorString(); return out; }
        QFile::setPermissions(destination, QFileDevice::ReadOwner | QFileDevice::ReadUser | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        const QFileInfo info(destination);
        out.attestations << QVariantMap{{"path", destination}, {"sha256", expected}, {"size", info.size()}, {"modified", info.lastModified().toMSecsSinceEpoch()}};
        frozen = {{"path", QDir(input.projectDirectory).relativeFilePath(destination)}, {"sha256", expected}};
        copied.insert(key, frozen);
      }
    } else if (expected.size() == 64) {
      if (!paleo::domain::shaEquals(frozen.value("sha256").toString(), expected)) {
        out.error = QStringLiteral("快照复制期间来源内容变化：%1").arg(source); return out;
      }
    } else {
      expected = frozen.value("sha256").toString();
    }
    record.remove("source"); record.remove("pdf");
    record.remove("sidecar_of"); record.remove("sidecar");
    record.insert("path", frozen.value("path")); record.insert("sha256", expected);
    if (input.files[n].toMap().value("pdf").toBool()) {
      savedPdf = record;
    } else if (sidecar) {
      const int parentSaved = layerIndexByInput.value(sidecarBase, -1);
      if (parentSaved < 0 || parentSaved >= savedLayers.size()) {
        out.error = QStringLiteral("地图快照的伴生文件记录无效：%1").arg(source); return out;
      }
      auto parent = savedLayers[parentSaved].toMap();
      auto sidecars = parent.value("sidecars").toList();
      sidecars << QVariantMap{{"suffix", sidecarTail}, {"path", frozen.value("path")}, {"sha256", expected}};
      parent.insert("sidecars", sidecars);
      savedLayers[parentSaved] = parent;
    } else {
      layerIndexByInput.insert(n, savedLayers.size());
      savedLayers << record;
    }
    if (progress) progress(95.0 * (n + 1) / qMax<qsizetype>(1, input.files.size()));
  }
  if (input.operation == "save") {
    // #439：与 saveVersion 对齐——仅当调用方传入图层清单时标记不可变快照。
    if (input.freezeLayers) {
      out.provenance.insert("snapshot_schema", "paleo_map_snapshot_v1");
      out.provenance.insert("saved_layers", savedLayers); out.provenance.insert("saved_pdf", savedPdf);
      out.provenance.insert("snapshot_hash", mapSnapshotHash(out.provenance));
    }
  } else {
    QSaveFile manifest(QDir(out.directory).filePath("evidence-snapshot.json"));
    const auto bytes = QJsonDocument::fromVariant(out.provenance).toJson(QJsonDocument::Indented);
    if (!manifest.open(QIODevice::WriteOnly) || manifest.write(bytes) != bytes.size() || !manifest.commit()) { out.error = manifest.errorString(); return out; }
    QFile::setPermissions(manifest.fileName(), QFileDevice::ReadOwner | QFileDevice::ReadUser | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    const auto manifestHash = paleo::managedpath::sha256FileHex(manifest.fileName(), &out.error, cancelled);
    if (manifestHash.isEmpty() || stop()) return out;
    const QFileInfo info(manifest.fileName());
    out.attestations << QVariantMap{{"path", info.absoluteFilePath()}, {"sha256", manifestHash},
        {"size", info.size()}, {"modified", info.lastModified().toMSecsSinceEpoch()}};
  }
  if (progress) progress(100);
  completed = true;
  return out;
}
bool verifyPreparedMapSnapshot(const PreparedMapSnapshot &snapshot, QString *error) {
  const auto reject = [&](const QString &message) { if (error) *error = message; return false; };
  if (!snapshot.isValid()) return reject(snapshot.error.isEmpty() ? QStringLiteral("地图快照未完成") : snapshot.error);
  for (const auto &entry : snapshot.attestations) {
    const auto record = entry.toMap(); const QFileInfo file(record.value("path").toString());
    if (!file.isFile() || file.isSymLink())
      return reject(QStringLiteral("登记前地图快照已经变化：%1").arg(file.filePath()));
    // sha256 是内容判据且必须最先执行：size/mtime 门的精度随文件系统而异
    // （mtime 秒级/纳秒级差一点就抢先报「已经变化」），而同大小、保留 mtime
    // 的就地篡改（字节翻转、同位宽改写）只有摘要能发现——prepare 已把 sha256
    // 记进 attestation，登记前必须真比（commit 之间才是快照的可信边界）。
    const QString expected = record.value("sha256").toString();
    if (expected.size() != 64)
      return reject(QStringLiteral("地图快照登记项缺少 SHA-256：%1").arg(file.filePath()));
    QString hashErr;
    const QString actual = paleo::managedpath::sha256FileHex(file.filePath(), &hashErr);
    if (actual.isEmpty())
      return reject(hashErr.isEmpty()
                      ? QStringLiteral("地图快照指纹读取失败：%1").arg(file.filePath())
                      : hashErr);
    if (actual.compare(expected, Qt::CaseInsensitive) != 0)
      return reject(QStringLiteral("登记前地图快照内容已变化（SHA-256 不一致）：%1")
                      .arg(file.filePath()));
    // 摘要一致后，size/mtime 作为廉价补充门（挡 attestation 自身被改）。
    if (file.size() != record.value("size").toLongLong() ||
        file.lastModified().toMSecsSinceEpoch() != record.value("modified").toLongLong())
      return reject(QStringLiteral("登记前地图快照已经变化：%1").arg(file.filePath()));
  }
  return true;
}
