// 层：数据
// io 角色：导入编排
#pragma once
#include "welltable.h"

struct ImportSession;
struct CatalogVersion;

namespace paleo::io {
bool resolveImportedWellDepths(ImportSession &session, QString *error);
struct ValidatedWellInput {
  bool cancelled = false;
  QString declaredTopDepthUnit;
  QVector<WellHeadRecord> heads;
  QVector<WellTopRecord> tops;
  TimeDepthTable td;
  DeviationTable deviation;
  WellParseReport report;
  QByteArray normalized;
};
bool readImportWellInput(const QString &path, const QString &type, const QString &expectedHash,
                        const QVariantMap &mapping, ValidatedWellInput *out, QString *error,
                        const WellTableCancelCheck &cancel = {});
bool storeNormalizedWellTable(ImportSession &session, const CatalogVersion &raw,
                             const QByteArray &text, QString *error);
}
