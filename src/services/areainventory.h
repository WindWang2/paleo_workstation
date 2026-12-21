// 层：数据
#pragma once
#include "catalog/wellavailability.h"
#include "domain/horizonhierarchy.h"
#include <QMap>
#include <QVector>
#include <optional>

class DataCatalog;
namespace paleo::inventory {
struct Well {
  qlonglong id;
  QString name;
  double x, y;
  WellDataAvailability availability;
};
struct Volume {
  QString asset, name, fileName, timeUnit;
  int inlineMin = 0, inlineMax = 0, crosslineMin = 0, crosslineMax = 0;
  double interval = 0;
  bool hasLines = false;
};
struct Horizon {
  qlonglong id = 0;
  QString asset, name;
  qlonglong pointCount = 0;
  horizon::HorizonLevel level = horizon::HorizonLevel::Primary;
  QString parentInterval; // 例如 "T70–T72"（二级层位命中唯一父层段时填入）
  QString sourcePath;     // 可选：来源路径提示
  int sourceIndex = 0;    // Charisma 文件尾号（仅来源展示/兜底排序）
  int twtOrder = -1;      // 父层段内按共同格点 TWT 排出的浅→深序号（<0 表示尚未计算）
  QString displayName() const {
    return level == horizon::HorizonLevel::Secondary
               ? horizon::shortHorizonDisplayName(name)
               : name;
  }
};
struct SecondaryHorizonGroup {
  QString parentInterval;
  QVector<Horizon> horizons;
};
struct GroupedHorizons {
  QVector<Horizon> primary;
  QVector<SecondaryHorizonGroup> secondaryGroups; // 按 parentInterval 稳定分组
  QVector<Horizon> unresolvedSecondary;           // 未命中已知一级父层段的二级层位
};
struct Area { QVector<Well> wells; QVector<Volume> volumes; QVector<Horizon> horizons; };
// Navigation needs object metadata only. No original file or sample arrays are opened.
std::optional<Area> readAreaInventory(const DataCatalog &catalog);
// 从工区模型只读读取二级地震层位清单，按规范化父层段键（如 "T70–T72"）映射为有序二级层位名列表。
QMap<QString, QStringList> secondaryHorizonsByParent(const QString &projectDir,
                                                     const QStringList &primaryBoundaries);
// 纯内存分组：把扁平层位清单拆成一级层位 + 按父层段归类的二级层位。
// 二级组内优先按已计算的 twtOrder 排序（>=0），否则保留传入序并用 sourceIndex 作兜底。
GroupedHorizons groupHorizonsByLevel(const QVector<Horizon> &horizons);
}