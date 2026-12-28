// 层：视图
#pragma once

#include "../../domain/vdbtypes.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class QTreeWidget;
class QTreeWidgetItem;

namespace paleo::vdb {

inline constexpr int kDatasetIdRole = Qt::UserRole;
inline constexpr int kDatasetCodeRole = Qt::UserRole + 1;
inline constexpr int kDatasetBotsRole = Qt::UserRole + 2;
inline constexpr int kDatasetSupportedRole = Qt::UserRole + 3;

QString vdbDatasetDisplayName(const VdbDataset &dataset);
QString vdbDatasetCategoryName(const QString &typeCode);
QString vdbBotDisplayName(const QString &bot);
QString vdbFormatCrsChoice(const VdbCrs &crs);
QString vdbNormalizeCrsCode(const QString &raw);

void populateVdbDatasetTree(QTreeWidget *tree, const QVector<VdbDataset> &datasets, bool defaultChecked,
                            const QSet<QString> &supportedCodes = {},
                            const QSet<QString> &defaultCheckedCodes = {});
QStringList checkedVdbDatasetIds(const QTreeWidget *tree);
QStringList checkedVdbDatasetCodes(const QTreeWidget *tree);
QVector<VdbDataset> checkedVdbDatasets(const QTreeWidget *tree, const QVector<VdbDataset> &allDatasets);
QStringList extractVdbBots(const QVector<VdbDataset> &datasets);

} // namespace paleo::vdb
