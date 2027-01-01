// 层：数据
#include "projectcoordinates.h"
#include "../metadata/atomicfile.h" // paleoReplaceFile：发布用替换语义（不预删目标）
#include "metadata/gdalreg_internal.h" // F1-4：幂等注册（裸 GDALAllRegister 非线程安全）
#include "algorithms/projectgeotiff.h"
#include "segyformat.h"
#include "segytextheader.h"
#include <QFile>
#include <QtEndian>
#include <ogr_spatialref.h>
#include <gdal_utils.h>
#include <cmath>
#include <memory>
namespace {
using Transform = std::unique_ptr<OGRCoordinateTransformation, decltype(&OCTDestroyCoordinateTransformation)>;
Transform transformation(const QString &from, const QString &to) {
  OGRSpatialReference a, b;
  if (a.SetFromUserInput(from.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE ||
      b.SetFromUserInput(to.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE) return {nullptr, OCTDestroyCoordinateTransformation};
  a.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER); b.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  return {OGRCreateCoordinateTransformation(&a, &b), OCTDestroyCoordinateTransformation};
}
bool fail(QString *error, const QString &message) { if (error) *error = message; return false; }
qint16 rd16(const char *p, bool le) { return le ? qFromLittleEndian<qint16>(p) : qFromBigEndian<qint16>(p); }
quint16 rdU16(const char *p, bool le) { return le ? qFromLittleEndian<quint16>(p) : qFromBigEndian<quint16>(p); }
qint32 rd32(const char *p, bool le) { return le ? qFromLittleEndian<qint32>(p) : qFromBigEndian<qint32>(p); }
void wr16(qint16 v, char *p, bool le) { if (le) qToLittleEndian<qint16>(v, p); else qToBigEndian<qint16>(v, p); }
void wr32(qint32 v, char *p, bool le) { if (le) qToLittleEndian<qint32>(v, p); else qToBigEndian<qint32>(v, p); }
// #855/#857：按源文件字节序读写道头；目标为地理坐标系时写 rev1 units=2（弧秒，
// scalar -100 → 0.01″ ≈ 0.3 m），不再把度值当长度 ×100（精度仅 0.01° 且单位错标）。
bool transformHeader(QByteArray &header, OGRCoordinateTransformation *ct, bool geographic,
                     bool targetGeographic, bool le) {
  const qint16 scalar = rd16(header.constData() + 70, le);
  const qint16 units = rd16(header.constData() + 88, le);
  if ((geographic && units != 0 && units != 2 && units != 3) ||
      (!geographic && units != 0 && units != 1)) return false;
  const double scale = (scalar < 0 ? -1. / scalar : scalar > 0 ? scalar : 1.) /
                       (geographic && units == 2 ? 3600. : 1.);
  const double outFactor = targetGeographic ? 3600. * 100. : 100.;
  for (int offset : {72, 80, 180}) {
    double x = rd32(header.constData() + offset, le) * scale;
    double y = rd32(header.constData() + offset + 4, le) * scale;
    // #856：任何坐标对 (0,0) 都是未赋值（含 CDP 181/185），保持未赋值。
    if (x == 0 && y == 0) continue;
    if (!ct->Transform(1, &x, &y) || !std::isfinite(x) || !std::isfinite(y) ||
        std::abs(x * outFactor) > 2147483647. || std::abs(y * outFactor) > 2147483647.) return false;
    wr32(qint32(std::llround(x * outFactor)), header.data() + offset, le);
    wr32(qint32(std::llround(y * outFactor)), header.data() + offset + 4, le);
  }
  wr16(-100, header.data() + 70, le);
  wr16(targetGeographic ? 2 : 1, header.data() + 88, le);
  return true;
}
bool isEndText(const QString &record) { return record.toUpper().contains(QStringLiteral("((SEG: ENDTEXT))")); }
}
namespace paleo::io {
bool isMetricProjectCrs(const QString &crs) {
  OGRSpatialReference srs;
  return srs.SetFromUserInput(crs.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) == OGRERR_NONE && srs.IsProjected()
      && std::abs(srs.GetLinearUnits() - 1.) < 1e-9;
}
QString coordinateWkt(const QString &crs) {
  OGRSpatialReference srs; char *wkt = nullptr;
  if (srs.SetFromUserInput(crs.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE || srs.exportToWkt(&wkt) != OGRERR_NONE) return {};
  const auto result = QString::fromUtf8(wkt); CPLFree(wkt); return result;
}
bool projectRasterFile(const QString &path, const QString &target, QString *error, const QString &source) {
  paleo::io_detail::ensureGdalRegistered();
  if (!source.isEmpty()) {
    // #859：此处以 GA_Update 原地写来源 CRS 声明——path 必须是私有暂存副本
    // （调用方 dataimport_geodata 传 staged），绝不能传用户的外部源文件。
    auto declared = GDALOpen(path.toUtf8().constData(), GA_Update);
    const auto wkt = coordinateWkt(source).toUtf8();
    if (!declared || wkt.isEmpty()) { if (declared) GDALClose(declared); return fail(error, QStringLiteral("栅格来源坐标系无效")); }
    const bool ok = GDALSetProjection(declared, wkt.constData()) == CE_None &&
                    GDALSetMetadataItem(declared, "PALEO_CRS_WKT", wkt.constData(), nullptr) == CE_None;
    GDALClose(declared); if (!ok) return fail(error, QStringLiteral("无法保存来源坐标声明"));
  }
  if (target.isEmpty()) return true;
  auto input = GDALOpen(path.toUtf8().constData(), GA_ReadOnly);
  if (!input) return fail(error, QStringLiteral("无法读取待转换栅格"));
  OGRSpatialReference from, to;
  // P2/#1025：来源投影来自栅格文件头（外部输入可控的元数据）——与目标
  // CRS 同走 SET_FROM_USER_INPUT_LIMITATIONS（仅内联 WKT/EPSG/PROJ 定义，
  // 禁文件/网络访问）；路径/URL 形式按无效拒绝，不打开本地文件。
  if (from.SetFromUserInput(GDALGetProjectionRef(input),
                            OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE ||
      to.SetFromUserInput(target.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE) {
    GDALClose(input); return fail(error, QStringLiteral("栅格来源或工程坐标系无效"));
  }
  from.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER); to.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  if (from.IsSame(&to)) { GDALClose(input); return true; }
  // GDAL 3.13 按扩展名选驱动，裸 .partial 配不到 GTiff 会返回空。
  // .partial.tif 含 .partial，提交扫描会跳过；失败分支删掉它，不进工程。
  const auto destination = path + QStringLiteral(".partial.tif");
  CPLStringList args;
  args.AddString("-t_srs").AddString(target.toUtf8().constData())
      .AddString("-of").AddString(ProjectGeoTiff::kDriver)
      .AddString("-r").AddString("bilinear");
  for (const char *option : ProjectGeoTiff::kCreationOptions)
    args.AddString("-co").AddString(option);
  auto *options = GDALWarpAppOptionsNew(args.List(), nullptr);
  int usage = 0;
  const auto output = GDALWarp(destination.toUtf8().constData(), nullptr, 1,
                               &input, options, &usage);
  GDALWarpAppOptionsFree(options); GDALClose(input);
  if (!output) { QFile::remove(destination); return fail(error, QStringLiteral("栅格转换到工程基准坐标系失败")); }
  const auto targetWkt = coordinateWkt(target);
  if (targetWkt.isEmpty() ||
      GDALSetMetadataItem(output, "PALEO_CRS_WKT", targetWkt.toUtf8().constData(), nullptr) != CE_None) {
    GDALClose(output);
    QFile::remove(destination);
    return fail(error, QStringLiteral("无法保存工程坐标系声明"));
  }
  if (GDALClose(output) != CE_None) {
    QFile::remove(destination);
    return fail(error, QStringLiteral("无法保存转换后的工程栅格"));
  }
  // Both files are private staged outputs; never replace external source files.
  // issue-810：先 rename 到 .old（腾位）再发布——先删后 rename 一旦失败，
  // 原文件已失、新文件也没上线，私有暂存栅格两头空。腾位失败即现场不动；
  // 发布失败把原文件改回原位（constraintstore 还原路径同款口径）。
  const auto backup = path + QStringLiteral(".crs-old");
  QFile::remove(backup);
  if (!QFile::rename(path, backup))
    return fail(error, QStringLiteral("无法保存坐标转换栅格"));
  if (!paleoReplaceFile(destination, path)) {
    QFile::rename(backup, path); // 回滚：原文件还给我
    QFile::remove(destination);
    return fail(error, QStringLiteral("无法保存坐标转换栅格"));
  }
  QFile::remove(backup);
  return true;
}
bool projectSegyFile(const QString &source, const QString &output, const QString &from,
                     const QString &target, QString *error) {
  auto ct = transformation(from, target);
  if (!ct) return fail(error, QStringLiteral("无法建立地震坐标转换"));
  OGRSpatialReference sourceReference;
  sourceReference.SetFromUserInput(from.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get());
  QFile input(source);
  if (!input.open(QIODevice::ReadOnly)) return fail(error, QStringLiteral("无法读取地震源文件"));
  const auto header = input.read(3600);
  if (header.size() != 3600) return fail(error, QStringLiteral("地震头不完整"));
  // #855：与 reader 同口径判字节序与扩展文本头。
  const bool le = segyDetectLittleEndian(reinterpret_cast<const unsigned char *>(header.constData() + 3200));
  const int format = rd16(header.constData() + 3224, le);
  const int samples = rdU16(header.constData() + 3220, le);
  const int bytes = segySampleBytesForFormat(format);
  const int extHeaders = rd16(header.constData() + 3504, le);
  if (!bytes || !samples || extHeaders < -1)
    return fail(error, QStringLiteral("当前地震格式不能安全转换坐标，请提供固定道长 SEG-Y"));
  qint64 firstTrace = 3600;
  if (extHeaders >= 0) firstTrace += qint64(extHeaders) * 3200;
  else {
    bool found = false;
    while (!found) {
      const auto record = input.read(3200);
      if (record.size() != 3200) return fail(error, QStringLiteral("扩展文本头缺少 EndText 记录"));
      firstTrace += 3200; found = isEndText(segyTextHeaderToString(record));
    }
  }
  const qint64 stride = 240 + qint64(samples) * bytes;
  if (input.size() < firstTrace || (input.size() - firstTrace) % stride)
    return fail(error, QStringLiteral("地震道长不一致，已拒绝坐标转换"));
  OGRSpatialReference targetReference;
  targetReference.SetFromUserInput(target.toUtf8().constData(), OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get());
  const bool targetGeographic = targetReference.IsGeographic();
  const QString partial = output + QStringLiteral(".partial");
  QFile::remove(partial);
  if (!QFile::copy(source, partial)) return fail(error, QStringLiteral("无法创建地震坐标转换副本"));
  QFile::setPermissions(partial, QFile::permissions(partial) | QFileDevice::WriteOwner);
  QFile copy(partial);
  const auto abortPartial = [&](const QString &message) {
    copy.close();
    QFile::remove(partial);
    return fail(error, message);
  };
  if (!copy.open(QIODevice::ReadWrite)) return abortPartial(QStringLiteral("无法写入地震副本"));
  for (qint64 offset = firstTrace; offset < copy.size(); offset += stride) {
    if (!copy.seek(offset)) return abortPartial(QStringLiteral("无法定位地震道头"));
    auto trace = copy.read(240);
    const int ns = trace.size() == 240 ? rdU16(trace.constData() + 114, le) : -1;
    if ((ns && ns != samples) || !transformHeader(trace, ct.get(), sourceReference.IsGeographic(), targetGeographic, le) || !copy.seek(offset) || copy.write(trace) != 240)
      return abortPartial(QStringLiteral("地震坐标转换失败；未发布半成品"));
  }
  // #856：按卷头原编码（EBCDIC/ASCII）写回；固定改写 C38（C39/C40 是 rev1 版本与
  // END TEXTUAL HEADER 标识，不动），另把原先声明 EPSG 的行改成新 CRS。
  const bool ebcdic = segyTextHeaderIsEbcdic(header.left(3200));
  const QString decoded = segyTextHeaderToString(header.left(3200));
  for (int line = 0; line < 38; ++line) {
    if (line != 37 && !decoded.mid(line * 80, 80).toUpper().contains(QStringLiteral("EPSG"))) continue;
    auto text = QStringLiteral("C%1 CRS %2; COORDINATES TRANSFORMED; SAMPLES UNCHANGED")
        .arg(line + 1, 2, 10, QLatin1Char('0')).arg(target).toLatin1().left(80).leftJustified(80, ' ');
    if (ebcdic) text = segyTextHeaderEncodeEbcdic(text);
    if (!copy.seek(line * 80) || copy.write(text) != 80)
      return abortPartial(QStringLiteral("无法保存地震坐标声明"));
  }
  copy.close();
  // #859：替换语义发布（不先删目标）。
  if (!paleoReplaceFile(partial, output)) return abortPartial(QStringLiteral("无法发布地震坐标转换结果"));
  return true;
}
}
