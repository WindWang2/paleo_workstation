// 层：数据
#include "rasterpyramid.h"
#include "metadata/gdalreg_internal.h"

#include "pathcanon.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <cpl_conv.h>
#include <gdal.h>
#include <gdal_priv.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace
{

using paleo::io_detail::ensureGdalRegistered;

  constexpr int kTileSize = 256;
  const char kLevelMagic[4] = {'P', 'Y', 'R', 'L'};
  // PW-104：层文件头 = magic(4) + z/tilesX/tilesY/tileW/tileH(5×4) + 格式版本(4) = 28 字节。
  // 旧版只写 24 字节、读侧却按 28 定位——此前的 z*.bin 全部错位，靠版本字段识别并重建。
  constexpr qint64 kHeaderBytes = 28;
  constexpr quint32 kLevelFormatVersion = 2;
  constexpr qint64 kDefaultTileBudget = 128LL * 1024 * 1024;

  // #215：瓦片 payload 偏移合法 = 落在 payload 追加区（头 + state + offset 表
  // 之后）且整块 samples*4 字节不越过文件尾。offset=0（崩溃残片）必判非法。
  bool payloadOffsetInRange(qint64 payloadOff, int tileCount, int samples, qint64 fileSize)
  {
    const qint64 payloadStart = kHeaderBytes + static_cast<qint64>(tileCount) * 9;
    return payloadOff >= payloadStart &&
           payloadOff <= fileSize - static_cast<qint64>(samples) * 4;
  }

  bool payloadOffsetValid(QFile &f, qint64 offsetPos, int tileCount, int samples)
  {
    char off[8];
    if (!f.seek(offsetPos) || f.read(off, 8) != 8)
      return false;
    const qint64 payloadOff =
        static_cast<qint64>(qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(off)));
    return payloadOffsetInRange(payloadOff, tileCount, samples, f.size());
  }
} // namespace

RasterPyramidService::RasterPyramidService(QString cacheRoot)
    : m_root(std::move(cacheRoot)),
      m_tiles(QStringLiteral("pyramid-tiles"), kDefaultTileBudget,
              [](const std::shared_ptr<QVector<float>> &v) {
                return v ? static_cast<qint64>(v->size()) * 4 + 64 : 0;
              })
{
}

QString RasterPyramidService::keyFor(const QString &rasterPath) const
{
  const QByteArray h = QCryptographicHash::hash(
      PathCanon::canonicalize(rasterPath).toUtf8(), QCryptographicHash::Sha256);
  return QString::fromLatin1(h.toHex().left(24));
}

QString RasterPyramidService::dirFor(const QString &rasterPath) const
{
  return m_root + QLatin1Char('/') + keyFor(rasterPath);
}

void RasterPyramidService::levelGrid(const PyramidMeta &meta, int z, int *lw, int *lh,
                                     int *tilesX, int *tilesY)
{
  const qint64 shift = qint64(1) << qBound(0, z, 62);
  *lw = static_cast<int>(qMax<qint64>(1, (qint64(meta.width) + shift - 1) / shift));
  *lh = static_cast<int>(qMax<qint64>(1, (qint64(meta.height) + shift - 1) / shift));
  *tilesX = (*lw + kTileSize - 1) / kTileSize;
  *tilesY = (*lh + kTileSize - 1) / kTileSize;
}

RasterPyramidService::SourceState *RasterPyramidService::stateFor(const QString &rasterPath)
{
  QMutexLocker lock(&m_stateMutex);
  const QString key = keyFor(rasterPath);
  auto it = m_states.find(key);
  if (it == m_states.end())
    it = m_states.insert(key, std::make_shared<SourceState>());
  return it.value().get();
}

bool RasterPyramidService::loadMeta(const QString &rasterPath, PyramidMeta *out) const
{
  QFile f(dirFor(rasterPath) + QStringLiteral("/meta.json"));
  if (!f.open(QIODevice::ReadOnly))
    return false;
  constexpr qint64 kMaxMetaJsonBytes = 16 * 1024 * 1024;
  if (f.size() > kMaxMetaJsonBytes)
    return false;
  const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
  if (!doc.isObject())
    return false;
  const QJsonObject o = doc.object();
  PyramidMeta m;
  m.sourcePath = o.value(QStringLiteral("source")).toString();
  m.sourceMtimeMs = static_cast<qint64>(o.value(QStringLiteral("mtime")).toDouble());
  m.sourceSize = static_cast<qint64>(o.value(QStringLiteral("size")).toDouble());
  m.width = o.value(QStringLiteral("width")).toInt();
  m.height = o.value(QStringLiteral("height")).toInt();
  m.bandCount = o.value(QStringLiteral("bands")).toInt(1);
  m.hasNodata = o.value(QStringLiteral("has_nodata")).toBool(false);
  m.nodata = static_cast<float>(o.value(QStringLiteral("nodata")).toDouble(-9999.0));
  m.levels = o.value(QStringLiteral("levels")).toInt();
  m.crsWkt = o.value(QStringLiteral("crs")).toString();
  const QJsonArray gt = o.value(QStringLiteral("gt")).toArray();
  for (int i = 0; i < 6 && i < gt.size(); ++i)
    m.gt[i] = gt.at(i).toDouble();
  if (m.width <= 0 || m.height <= 0 || m.levels <= 0 || m.levels > 31 || m.sourcePath.isEmpty())
    return false;
  const qint64 coarseShift = qint64(1) << (m.levels - 1);
  const qint64 maxDim = qMax(qint64(m.width), qint64(m.height));
  if ((maxDim + coarseShift - 1) / coarseShift > kTileSize)
    return false;
  const qint64 baseTilesX = (qint64(m.width) + kTileSize - 1) / kTileSize;
  const qint64 baseTilesY = (qint64(m.height) + kTileSize - 1) / kTileSize;
  if (baseTilesX * baseTilesY > std::numeric_limits<int>::max())
    return false;
  *out = m;
  return true;
}

bool RasterPyramidService::writeMeta(const QString &rasterPath, const PyramidMeta &meta) const
{
  const QString dir = dirFor(rasterPath);
  if (!QDir().mkpath(dir))
    return false;
  QJsonObject o;
  o.insert(QStringLiteral("source"), meta.sourcePath);
  o.insert(QStringLiteral("mtime"), double(meta.sourceMtimeMs));
  o.insert(QStringLiteral("size"), double(meta.sourceSize));
  o.insert(QStringLiteral("width"), meta.width);
  o.insert(QStringLiteral("height"), meta.height);
  o.insert(QStringLiteral("bands"), meta.bandCount);
  o.insert(QStringLiteral("has_nodata"), meta.hasNodata);
  o.insert(QStringLiteral("nodata"), double(meta.nodata));
  o.insert(QStringLiteral("levels"), meta.levels);
  o.insert(QStringLiteral("crs"), meta.crsWkt);
  QJsonArray gt;
  for (int i = 0; i < 6; ++i)
    gt.append(meta.gt[i]);
  o.insert(QStringLiteral("gt"), gt);
  QSaveFile f(dir + QStringLiteral("/meta.json"));
  f.setDirectWriteFallback(false);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  const QByteArray bytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
  return f.write(bytes) == bytes.size() && f.commit();
}

bool RasterPyramidService::ensureLevelFile(const QString &rasterPath,
                                           const PyramidMeta &meta, int z) const
{
  const QString path = dirFor(rasterPath) + QStringLiteral("/z%1.bin").arg(z);
  if (QFile::exists(path))
  {
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly))
    {
      const QByteArray h = existing.read(kHeaderBytes);
      existing.close();
      if (h.size() == kHeaderBytes && h.startsWith(QByteArray(kLevelMagic, 4)))
      {
        const auto *v = reinterpret_cast<const uchar *>(h.constData()) + 24;
        const quint32 ver = quint32(v[0]) | quint32(v[1]) << 8 | quint32(v[2]) << 16 |
                            quint32(v[3]) << 24;
        const quint32 verBE = quint32(v[3]) | quint32(v[2]) << 8 | quint32(v[1]) << 16 |
                              quint32(v[0]) << 24;
        if (ver == kLevelFormatVersion || verBE == kLevelFormatVersion)
          return true;
      }
    }
    QFile::remove(path); // 旧 24 字节头/损坏：重建
  }
  int lw = 0, lh = 0, tilesX = 0, tilesY = 0;
  levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
  QByteArray header;
  header.append(kLevelMagic, 4);
  cacheio::putU32(&header, static_cast<quint32>(z));
  cacheio::putU32(&header, static_cast<quint32>(tilesX));
  cacheio::putU32(&header, static_cast<quint32>(tilesY));
  cacheio::putU32(&header, static_cast<quint32>(qMin(kTileSize, lw)));
  cacheio::putU32(&header, static_cast<quint32>(qMin(kTileSize, lh)));
  cacheio::putU32(&header, kLevelFormatVersion);
  Q_ASSERT(header.size() == kHeaderBytes);
  const int n = tilesX * tilesY;
  header.append(QByteArray(n, '\0'));       // state 全 0（未建）
  header.append(QByteArray(n * 8, '\0'));   // offset table 全 0
  QSaveFile f(path);
  f.setDirectWriteFallback(false);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  if (f.write(header) != header.size() || !f.commit())
    return false;
  return true;
}

bool RasterPyramidService::ensure(const QString &rasterPath, PyramidMeta *out,
                                  QString *error, BuildStrategy strategy)
{
  const QFileInfo info(rasterPath);
  if (!info.exists())
  {
    if (error) *error = QStringLiteral("no such raster: %1").arg(rasterPath);
    return false;
  }
  const QString canon = PathCanon::canonicalize(rasterPath);
  const qint64 mtime = info.lastModified().toMSecsSinceEpoch();

  PyramidMeta meta;
  if (loadMeta(rasterPath, &meta) && meta.sourcePath == canon &&
      meta.sourceMtimeMs == mtime && meta.sourceSize == info.size())
  {
    // 命中：目录与层级文件在即可（防半建目录缺层）。
    for (int z = 0; z < meta.levels; ++z)
      if (!ensureLevelFile(rasterPath, meta, z))
      {
        if (error) *error = QStringLiteral("cannot init level file z%1").arg(z);
        return false;
      }
    if (strategy == BuildStrategy::Lazy)
    {
      if (out) *out = meta;
      return true;
    }
    // Eager：全部瓦片（已在的跳过——buildTile 落盘前查 state）。
    SourceState *st = stateFor(rasterPath);
    QMutexLocker build(&st->buildMutex);
    for (int z = 0; z < meta.levels; ++z)
    {
      int lw = 0, lh = 0, tilesX = 0, tilesY = 0;
      levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
      for (int y = 0; y < tilesY; ++y)
        for (int x = 0; x < tilesX; ++x)
        {
          Tile t;
          if (!buildTile(rasterPath, meta, z, x, y, &t, error))
            return false;
        }
    }
    if (out) *out = meta;
    return true;
  }

  // 新建（或源变了重建）。
  // PW-106：删目录+重建整段在同源 buildMutex 下进行，避免并发 tile()/ensure()
  // 在重建中途读到半套 meta/层文件；进锁后双检（别的线程可能已重建完）。
  {
  SourceState *rst = stateFor(rasterPath);
  QMutexLocker rebuild(&rst->buildMutex);
  {
    PyramidMeta again;
    if (loadMeta(rasterPath, &again) && again.sourcePath == canon &&
        again.sourceMtimeMs == mtime && again.sourceSize == info.size())
    {
      rebuild.unlock();
      if (strategy == BuildStrategy::Eager)
        return ensure(rasterPath, out, error, BuildStrategy::Eager);
      if (out) *out = again;
      return true;
    }
  }
  invalidate(rasterPath);
  ensureGdalRegistered();
  GDALDatasetH ds = GDALOpen(canon.toUtf8().constData(), GA_ReadOnly);
  if (!ds)
  {
    if (error) *error = QStringLiteral("cannot open raster %1").arg(rasterPath);
    return false;
  }
  meta = PyramidMeta();
  meta.sourcePath = canon;
  meta.sourceMtimeMs = mtime;
  meta.sourceSize = info.size();
  meta.width = GDALGetRasterXSize(ds);
  meta.height = GDALGetRasterYSize(ds);
  meta.bandCount = GDALGetRasterCount(ds);
  if (meta.width <= 0 || meta.height <= 0 || meta.bandCount < 1)
  {
    GDALClose(ds);
    if (error) *error = QStringLiteral("empty raster %1").arg(rasterPath);
    return false;
  }
  GDALRasterBandH band = GDALGetRasterBand(ds, 1);
  int hasNd = 0;
  const double nd = band ? GDALGetRasterNoDataValue(band, &hasNd) : 0.0;
  meta.hasNodata = hasNd != 0;
  if (hasNd)
    meta.nodata = static_cast<float>(nd);
  double gt[6] = {0, 1, 0, 0, 0, 1};
  GDALGetGeoTransform(ds, gt);
  for (int i = 0; i < 6; ++i)
    meta.gt[i] = gt[i];
  const char *proj = GDALGetProjectionRef(ds);
  if (proj)
    meta.crsWkt = QString::fromLatin1(proj);
  GDALClose(ds);
  // 层级数：最高层缩到 ≤256×256 为止（上界 maxZ < 30 防止移位溢出或死循环）。
  int maxZ = 0;
  while (maxZ < 30)
  {
    const quint64 shift = quint64(1) << maxZ;
    const quint64 w = (quint64(meta.width) + shift - 1) / shift;
    const quint64 h = (quint64(meta.height) + shift - 1) / shift;
    if (qMax(w, h) <= quint64(kTileSize))
      break;
    ++maxZ;
  }
  meta.levels = maxZ + 1;
  if (!writeMeta(rasterPath, meta))
  {
    if (error) *error = QStringLiteral("cannot write pyramid meta for %1").arg(rasterPath);
    return false;
  }
  for (int z = 0; z < meta.levels; ++z)
    if (!ensureLevelFile(rasterPath, meta, z))
    {
      if (error) *error = QStringLiteral("cannot init level file z%1").arg(z);
      return false;
    }
  } // rebuild lock
  if (strategy == BuildStrategy::Eager)
    return ensure(rasterPath, out, error, BuildStrategy::Eager); // 走命中分支的 Eager 路径
  if (out) *out = meta;
  return true;
}

bool RasterPyramidService::isBuilt(const QString &rasterPath) const
{
  PyramidMeta meta;
  return loadMeta(rasterPath, &meta);
}

bool RasterPyramidService::buildTile(const QString &rasterPath, const PyramidMeta &meta,
                                     int z, int x, int y, Tile *out, QString *error) const
{
  int lw = 0, lh = 0, tilesX = 0, tilesY = 0;
  levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
  if (x < 0 || y < 0 || x >= tilesX || y >= tilesY)
  {
    if (error) *error = QStringLiteral("tile %1/%2/%3 out of grid").arg(z).arg(x).arg(y);
    return false;
  }
  const int tileW = qMin(kTileSize, lw - x * kTileSize);
  const int tileH = qMin(kTileSize, lh - y * kTileSize);
  const int shift = 1 << z;
  const int srcX = x * kTileSize * shift;
  const int srcY = y * kTileSize * shift;
  const int srcW = qMin(tileW * shift, meta.width - srcX);
  const int srcH = qMin(tileH * shift, meta.height - srcY);
  if (srcW <= 0 || srcH <= 0)
  {
    // 完全在栅格外：按全 nodata 处理。
    out->z = z; out->x = x; out->y = y;
    out->width = tileW; out->height = tileH;
    out->allNodata = true;
    out->samples.clear();
    // 记 state=2（若尚为 0）。
    const QString path = dirFor(rasterPath) + QStringLiteral("/z%1.bin").arg(z);
    QFile f(path);
    if (f.open(QIODevice::ReadWrite))
    {
      const qint64 statePos = kHeaderBytes + static_cast<qint64>(y) * tilesX + x;
        // #414：peek 空结果（截断文件）不判空即 at(0) 越界——读不到就当未建。
        if (f.seek(statePos))
        {
          const QByteArray st = f.peek(1);
          if (!st.isEmpty() && st.at(0) == '\0')
          {
            f.seek(statePos);
            f.putChar('\2');
          }
        }
    }
    return true;
  }

  ensureGdalRegistered();
  GDALDatasetH ds = GDALOpen(meta.sourcePath.toUtf8().constData(), GA_ReadOnly);
  if (!ds)
  {
    if (error) *error = QStringLiteral("cannot reopen %1").arg(meta.sourcePath);
    return false;
  }
  QVector<float> buf(tileW * tileH, 0.0f);
  GDALRasterIOExtraArg extra;
  INIT_RASTERIO_EXTRA_ARG(extra);
  extra.eResampleAlg = GRIORA_Average;
  const CPLErr rc = GDALRasterIOEx(GDALGetRasterBand(ds, 1), GF_Read, srcX, srcY, srcW,
                                   srcH, buf.data(), tileW, tileH, GDT_Float32, 0, 0,
                                   &extra);
  GDALClose(ds);
  if (rc != CE_None)
  {
    if (error) *error = QStringLiteral("raster io failed for tile %1/%2/%3").arg(z).arg(x).arg(y);
    return false;
  }
  bool allNodata = true;
  const bool nodataIsNaN = meta.hasNodata && std::isnan(meta.nodata);
  for (float v : buf)
  {
    const bool isNoData = meta.hasNodata && (nodataIsNaN ? std::isnan(v) : v == meta.nodata);
    if (!isNoData)
    {
      allNodata = false;
      break;
    }
  }
  out->z = z; out->x = x; out->y = y;
  out->width = tileW; out->height = tileH;
  out->allNodata = allNodata;
  out->samples = allNodata ? QVector<float>() : buf;

  // 持久化：state + 追加 payload + offset（全 nodata 只写 state=2）。
  const QString path = dirFor(rasterPath) + QStringLiteral("/z%1.bin").arg(z);
  // #477：瓦片自愈协议只防单进程崩溃；双进程共用缓存目录时并发
  // 「seek(end)+append+回填 offset」会交错（两进程各按自己观察的 end 写，
  // payload 互相覆盖）。QLockFile 串行化跨进程写（单进程多线程亦受益）。
  QLockFile tileLock(path + QStringLiteral(".lock"));
  if (!tileLock.tryLock(10000)) // 另一进程在建同一瓦片：等它完成（QLockFile
                                // 自带死进程 stale 锁回收）；10s 超时才报错
  {
    if (error) *error = QStringLiteral("cannot lock level pack %1").arg(path);
    return false;
  }
  QFile f(path);
  if (!f.open(QIODevice::ReadWrite))
  {
    if (error) *error = QStringLiteral("cannot open level pack %1").arg(path);
    return false;
  }
  const int n = tilesX * tilesY;
  const qint64 statePos = kHeaderBytes + static_cast<qint64>(y) * tilesX + x;
  const qint64 offsetPos = kHeaderBytes + n + (static_cast<qint64>(y) * tilesX + x) * 8;
  if (f.seek(statePos))
  {
    // #414：peek 空结果当 state=0（未建）——截断 level 文件照重建，不越界读。
    const QByteArray stb = f.peek(1);
    const char st = stb.isEmpty() ? '\0' : stb.at(0);
    // 已建过——不重复落盘（并发/重复 ensure 兜底）。#215：state=1 但 offset
    // 不指向合法 payload 的是崩溃/写失败残片，必须重建覆盖而非早退。
    if (st == '\2' || (st == '\1' && payloadOffsetValid(f, offsetPos, n, tileW * tileH)))
      return true;
  }
  // #215：按头文件协议「payload append → 回填 offset → 最后写 state」，
  // 任一步失败 state 保持 0（未建），下次 tile() 自然重建。
  if (!allNodata)
  {
    QByteArray payload;
    payload.reserve(tileW * tileH * 4);
    for (float v : buf)
      cacheio::putF32(&payload, v);
    const qint64 end = f.size();
    if (!f.seek(end) || f.write(payload) != payload.size())
    {
      if (error) *error = QStringLiteral("short write to %1").arg(path);
      return false;
    }
    char off[8];
    qToLittleEndian<quint64>(static_cast<quint64>(end), off);
    if (!f.seek(offsetPos) || f.write(off, 8) != 8 || !f.flush())
    {
      if (error) *error = QStringLiteral("offset write failed in %1").arg(path);
      return false;
    }
  }
  if (!f.seek(statePos) || !f.putChar(allNodata ? '\2' : '\1') || !f.flush())
  {
    if (error) *error = QStringLiteral("state write failed in %1").arg(path);
    return false;
  }
  return true;
}

bool RasterPyramidService::tile(const QString &rasterPath, int z, int x, int y, Tile *out,
                                QString *error)
{
  PyramidMeta meta;
  // PW-105：tile() 也校验源身份（canon 路径 + mtime + size）——源被覆盖后
  // 不再从旧 meta/层文件/LRU 返回过期瓦片；不一致即走 ensure 重建。
  bool fresh = loadMeta(rasterPath, &meta);
  if (fresh)
  {
    const QFileInfo info(rasterPath);
    fresh = info.exists() && meta.sourcePath == PathCanon::canonicalize(rasterPath) &&
            meta.sourceMtimeMs == info.lastModified().toMSecsSinceEpoch() &&
            meta.sourceSize == info.size();
  }
  if (!fresh)
  {
    // 隐式懒建目录（D3.3）/ 源已变：ensure 内部 invalidate 旧目录与 LRU。
    if (!ensure(rasterPath, &meta, error, BuildStrategy::Lazy))
      return false;
  }
  if (z < 0 || z >= meta.levels)
  {
    if (error) *error = QStringLiteral("level %1 out of range (0..%2)").arg(z).arg(meta.levels - 1);
    return false;
  }
  int lw = 0, lh = 0, tilesX = 0, tilesY = 0;
  levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
  if (x < 0 || y < 0 || x >= tilesX || y >= tilesY)
  {
    if (error) *error = QStringLiteral("tile %1/%2/%3 out of grid %4x%5").arg(z).arg(x).arg(y).arg(tilesX).arg(tilesY);
    return false;
  }
  const QString key = QStringLiteral("%1|%2/%3/%4").arg(keyFor(rasterPath)).arg(z).arg(x).arg(y);

  // LRU 命中（D3.4）。
  if (const auto hit = m_tiles.get(key))
  {
    out->z = z; out->x = x; out->y = y;
    out->width = qMin(kTileSize, lw - x * kTileSize);
    out->height = qMin(kTileSize, lh - y * kTileSize);
    out->samples = **hit;
    out->allNodata = false;
    return true;
  }

  // 磁盘层：state + offset 直读。
  const QString path = dirFor(rasterPath) + QStringLiteral("/z%1.bin").arg(z);
  QFile f(path);
  if (f.open(QIODevice::ReadOnly))
  {
    const int n = tilesX * tilesY;
    const qint64 statePos = kHeaderBytes + static_cast<qint64>(y) * tilesX + x;
    const qint64 offsetPos = kHeaderBytes + n + (static_cast<qint64>(y) * tilesX + x) * 8;
    if (f.seek(statePos))
    {
      const QByteArray stb = f.peek(1); // #414：截断文件 peek 空——按无瓦片处理
      const char st = stb.isEmpty() ? '\0' : stb.at(0);
      if (st == '\2')
      {
        out->z = z; out->x = x; out->y = y;
        out->width = qMin(kTileSize, lw - x * kTileSize);
        out->height = qMin(kTileSize, lh - y * kTileSize);
        out->allNodata = true;
        out->samples.clear();
        return true;
      }
      if (st == '\1' && f.seek(offsetPos))
      {
        char off[8];
        if (f.read(off, 8) == 8)
        {
          const qint64 payloadOff =
              static_cast<qint64>(qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(off)));
          const int w = qMin(kTileSize, lw - x * kTileSize);
          const int h = qMin(kTileSize, lh - y * kTileSize);
          QByteArray raw(w * h * 4, Qt::Uninitialized);
          // #215：offset 必须落在 payload 追加区内（>= 头+state+offset 表），
          // 否则（如崩溃残片 offset=0）落到下方懒建分支重建，不把文件头当像素。
          if (payloadOffsetInRange(payloadOff, n, w * h, f.size()) && f.seek(payloadOff) &&
              f.read(raw.data(), raw.size()) == raw.size())
          {
            auto samples = std::make_shared<QVector<float>>();
            samples->resize(w * h);
            qint64 pos = 0;
            bool ok = true;
            for (int i = 0; i < w * h && ok; ++i)
              (*samples)[i] = cacheio::f32(raw, &pos, &ok);
            if (ok)
            {
              // L-25 同族：磁盘直读不持 buildMutex——开文件到插入之间并发
              // ensure 可能已 invalidate+清 LRU，旧代瓦片后插会把陈旧数据
              // 钉进新一代的缓存键下（后续新鲜度检查对新 meta 全通过）。
              // 插入前复验源身份，不一致就不入缓存（本次仍返回已读数据）。
              const QFileInfo reInfo(rasterPath);
              if (reInfo.exists() &&
                  meta.sourceMtimeMs == reInfo.lastModified().toMSecsSinceEpoch() &&
                  meta.sourceSize == reInfo.size() &&
                  meta.sourcePath == PathCanon::canonicalize(rasterPath))
                m_tiles.insert(key, samples);
              out->z = z; out->x = x; out->y = y;
              out->width = w; out->height = h;
              out->allNodata = false;
              out->samples = *samples;
              return true;
            }
          }
        }
      }
    }
  }

  // 未建：懒生成（同源互斥，D3.8）。
  SourceState *st = stateFor(rasterPath);
  QMutexLocker build(&st->buildMutex);
  // L-25：锁内新鲜度复验（ensure 同款双检，PW-106 口径）——锁外检查通过
  // 后等锁期间，并发 ensure 可能已按新源 invalidate+重建：旧 meta 对新源
  // 读瓦在尺寸变化时窗口错位，错代瓦片还会插进 LRU 长期供旧数据。不一致
  // 即让位 ensure 重取新一代 meta。
  {
    PyramidMeta again;
    const QFileInfo info(rasterPath);
    const bool stillFresh = loadMeta(rasterPath, &again) && info.exists() &&
                            again.sourcePath == PathCanon::canonicalize(rasterPath) &&
                            again.sourceMtimeMs == info.lastModified().toMSecsSinceEpoch() &&
                            again.sourceSize == info.size();
    if (!stillFresh)
    {
      build.unlock();
      if (!ensure(rasterPath, &meta, error, BuildStrategy::Lazy))
        return false;
      build.relock();
    }
    else
      meta = again;
    // L-25 收尾：meta 已换代（或复验重读）后必须重算层网格——锁外按旧代
    // 算的 lw/lh 继续用会让 LRU 双检分支的 width/height 与新代瓦片的
    // samples 尺寸错位；x/y 也按新网格复核（尺寸变化可致原坐标越界）。
    levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
    if (x < 0 || y < 0 || x >= tilesX || y >= tilesY)
    {
      if (error) *error = QStringLiteral("tile %1/%2/%3 out of grid %4x%5").arg(z).arg(x).arg(y).arg(tilesX).arg(tilesY);
      return false;
    }
  }
  // 等锁期间可能发生过 ensure 换代重建（源被覆盖/层级变化）——层几何按最终
  // meta 重算：锁外算出的 lw/lh/tilesX/tilesY 是旧源几何，双检命中的瓦片会
  // 按旧宽高切片，samples 与 width×height 不符，下游按尺寸索引越界/静默错值。
  levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
  if (z < 0 || z >= meta.levels || x < 0 || y < 0 || x >= tilesX || y >= tilesY)
  {
    if (error)
      *error = z < 0 || z >= meta.levels
                   ? QStringLiteral("level %1 out of range (0..%2)")
                         .arg(z)
                         .arg(meta.levels - 1)
                   : QStringLiteral("tile %1/%2/%3 out of grid %4x%5")
                         .arg(z)
                         .arg(x)
                         .arg(y)
                         .arg(tilesX)
                         .arg(tilesY);
    return false;
  }
  // 双检（并发首建可能已落盘）。
  if (const auto hit = m_tiles.get(key))
  {
    out->z = z; out->x = x; out->y = y;
    out->width = qMin(kTileSize, lw - x * kTileSize);
    out->height = qMin(kTileSize, lh - y * kTileSize);
    out->samples = **hit;
    out->allNodata = false;
    return true;
  }
  if (!buildTile(rasterPath, meta, z, x, y, out, error))
    return false;
  if (!out->allNodata)
    m_tiles.insert(key, std::make_shared<QVector<float>>(out->samples));
  return true;
}

RasterPyramidService::Stats RasterPyramidService::stats(const QString &rasterPath) const
{
  Stats st;
  PyramidMeta meta;
  if (!loadMeta(rasterPath, &meta))
    return st;
  st.levels = meta.levels;
  for (int z = 0; z < meta.levels; ++z)
  {
    const QString path = dirFor(rasterPath) + QStringLiteral("/z%1.bin").arg(z);
    QFileInfo info(path);
    st.bytesOnDisk += info.size();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
      continue;
    int lw = 0, lh = 0, tilesX = 0, tilesY = 0;
    levelGrid(meta, z, &lw, &lh, &tilesX, &tilesY);
    const int n = tilesX * tilesY;
    if (f.size() < kHeaderBytes + n + n * 8)
      continue;
    f.seek(kHeaderBytes);
    const QByteArray states = f.read(n);
    for (char s : states)
    {
      if (s == '\1') ++st.tilesStored;
      else if (s == '\2') ++st.tilesNodata;
      else ++st.tilesUnbuilt;
    }
  }
  return st;
}

void RasterPyramidService::invalidate(const QString &rasterPath)
{
  const QString dir = dirFor(rasterPath);
  QDir(dir).removeRecursively();
  const QString prefix = keyFor(rasterPath) + QLatin1Char('|');
  const QVector<QString> keys = m_tiles.keys();
  for (const QString &k : keys)
    if (k.startsWith(prefix))
      m_tiles.erase(k);
}

void RasterPyramidService::setTileCacheBudget(qint64 bytes)
{
  m_tiles.setCapacity(bytes);
}

CacheStats RasterPyramidService::cacheStats() const
{
  return m_tiles.stats();
}

void RasterPyramidService::pinTile(const QString &rasterPath, int z, int x, int y)
{
  m_tiles.setPin(QStringLiteral("%1|%2/%3/%4").arg(keyFor(rasterPath)).arg(z).arg(x).arg(y), true);
}

void RasterPyramidService::unpinTile(const QString &rasterPath, int z, int x, int y)
{
  m_tiles.setPin(QStringLiteral("%1|%2/%3/%4").arg(keyFor(rasterPath)).arg(z).arg(x).arg(y), false);
}
