// 层：数据
#pragma once
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <vector>

#include "domain/stratigraphicunit.h"
#include "paleo_data/stratigraphic_framework.h"

namespace paleo::data { class DataService; }

// 相邻地震界面定义分析层段。井顶底资料由 Data Service 提供。
namespace paleo::strat
{

// 井分层输入：wellId → (界面名 → 深度)。缺失的界面不出现。
using WellTopTable = QHash<qlonglong, QHash<QString, double>>;

// 按有序界面和各井实际分层深度建立方案。
paleo::data::StratigraphicScheme draftScheme( const QString &schemeId, const QString &name,
                                              const QStringList &orderedBoundaries, const WellTopTable &tops,
                                              const QString &depthType = QStringLiteral( "MD" ) );

struct SelectorParent
{
  QString intervalId;
  QString label; // "T70–T71"
};
QVector<SelectorParent> selectorOptions( const paleo::data::StratigraphicScheme &scheme );

UnitSelection makeSelection( const paleo::data::StratigraphicScheme &scheme, const QString &intervalId );

} // namespace paleo::strat
