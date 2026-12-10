// 层：数据
// io 角色：持久化
#include "projectwelllogread.h"
#include "nativemodel.h"
#include "welllogread.h"

WellLogFormat ProjectWellLogRead::detect(const QString &path)
{
  // 文件格式仍由原始字节自声明；native model 是持久化投影，不改写源格式。
  return WellLogRead::detect(path);
}

QString ProjectWellLogRead::formatTag(WellLogFormat f)
{
  return WellLogRead::formatTag(f);
}

bool ProjectWellLogRead::readWellInfo(const QString &path, QString &wellName,
                                      QString *error)
{
  if (error)
    error->clear();
  wellName.clear();
  LasHeaderInfo nativeHeader;
  const auto native = paleo::native_model::logHeader(path, nativeHeader, error);
  if (native != paleo::native_model::Read::Unbound) {
    if (native == paleo::native_model::Read::Ready) wellName = nativeHeader.wellName;
    return native == paleo::native_model::Read::Ready;
  }
  return WellLogRead::readWellInfo(path, wellName, error);
}

bool ProjectWellLogRead::parseHeader(const QString &path, LasHeaderInfo &out,
                                     QString *error, QList<LasIssue> *issues)
{
  if (error)
    error->clear();
  const auto native = paleo::native_model::logHeader(path, out, error);
  if (native != paleo::native_model::Read::Unbound) return native == paleo::native_model::Read::Ready;
  return WellLogRead::parseHeader(path, out, error, issues);
}

bool ProjectWellLogRead::parseHeader(const QString &path, WellLogFormat format, LasHeaderInfo &out,
                                     QString *error, QList<LasIssue> *issues)
{
  if (error) error->clear();
  const auto native = paleo::native_model::logHeader(path, out, error);
  if (native != paleo::native_model::Read::Unbound) return native == paleo::native_model::Read::Ready;
  return WellLogRead::parseHeader(path, format, out, error, issues);
}

bool ProjectWellLogRead::parse(const QString &path, LasHeaderInfo &header,
                               QList<LasCurve> &curves, QString *error,
                               QList<LasIssue> *issues)
{
  return parse(path, WellLogRead::detect(path), header, curves, error, issues);
}

bool ProjectWellLogRead::parse(const QString &path, WellLogFormat format,
                               LasHeaderInfo &header, QList<LasCurve> &curves,
                               QString *error, QList<LasIssue> *issues)
{
  header = {};
  curves.clear();
  if (error) error->clear();
  const auto native = paleo::native_model::log(path, header, curves, error);
  if (native != paleo::native_model::Read::Unbound) return native == paleo::native_model::Read::Ready;
  return WellLogRead::parse(path, format, header, curves, error, issues);
}

bool ProjectWellLogRead::parseCurves(const QString &path, QStringList &curveNames,
                                     QList<LasCurve> &curves, QString *error,
                                     QList<LasIssue> *issues)
{
  if (error)
    error->clear();
  curveNames.clear();
  curves.clear();
  LasHeaderInfo nativeHeader;
  const auto native = paleo::native_model::log(path, nativeHeader, curves, error);
  if (native != paleo::native_model::Read::Unbound) {
    if (native == paleo::native_model::Read::Ready) curveNames = nativeHeader.curveNames;
    return native == paleo::native_model::Read::Ready;
  }
  return WellLogRead::parseCurves(path, curveNames, curves, error, issues);
}

LasDoc ProjectWellLogRead::parseDoc(const QString &path, QList<LasIssue> *issues)
{
  LasDoc nativeDoc;
  LasHeaderInfo nativeHeader;
  const auto native = paleo::native_model::log(path, nativeHeader, nativeDoc.curves, &nativeDoc.error);
  if (native != paleo::native_model::Read::Unbound) {
    nativeDoc.ok = native == paleo::native_model::Read::Ready;
    nativeDoc.curveNames = nativeHeader.curveNames;
    return nativeDoc;
  }
  return WellLogRead::parseDoc(path, issues);
}
