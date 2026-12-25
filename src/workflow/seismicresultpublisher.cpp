// 层：功能
#include "seismicresultpublisher.h"
#include "services/subintervalfactors.h"
#include "paleo_data/service.h"
#include <QObject>

SeismicPublicationFeedback publishSeismicAggregate(const QString &directory,
    const paleo::strat::UnitSelection &unit, const QVariantMap &params)
{
  if (!unit.isValid())
    return {false, QObject::tr("请先在画布层段分析条选择相邻地震层位之间的层段，再发布层段综合")};
  paleo::data::DataService ds;
  QString error;
  if (!paleo::strat::openProjectDataService(directory, ds, &error)) return {false, error};
  QVector<paleo::strat::SeismicSliceVote> votes;
  for (const auto &value : params.value("seismicSliceVotes").toList()) {
    const auto row = value.toMap();
    paleo::strat::SeismicSliceVote vote;
    vote.classCode = row.value("classCode").toInt(); vote.weight = row.value("weight").toDouble();
    votes.append(vote);
  }
  if (votes.isEmpty()) return {false, QObject::tr("请填写至少一行切片投票（相码,权重）")};
  const bool also = params.value("seismicAlsoBindSlices").toBool();
  const auto report = paleo::strat::publishSeismicSliceAggregate(ds, unit, votes,
      QStringLiteral("seismic_facies.%1.interval").arg(unit.intervalId),
      params.value("seismicMinCoverage", 0.5).toDouble(), also,
      QStringLiteral("seismic_facies.%1.slice").arg(unit.intervalId));
  if (!report.ok) return {false, QObject::tr("层段综合发布失败：%1").arg(report.error)};
  // 切片绑定逐条核对：部分/全部失败不得宣称「已登记切片绑定」。
  int sliceBound = 0, sliceFailed = 0;
  QString firstSliceError;
  for (const auto &bind : report.sliceBinds) {
    if (bind.ok) ++sliceBound;
    else {
      ++sliceFailed;
      if (firstSliceError.isEmpty()) firstSliceError = bind.error;
    }
  }
  if (sliceFailed > 0) {
    return {false, QObject::tr("层段综合已发布，但切片绑定 %1/%2 失败：%3")
                       .arg(sliceFailed).arg(report.sliceBinds.size())
                       .arg(firstSliceError.isEmpty() ? QObject::tr("未知错误") : firstSliceError)};
  }
  const QString sliceNote = (also && sliceBound > 0)
      ? QObject::tr("；并已登记 %1 条切片绑定").arg(sliceBound) : QString();
  return {true, QObject::tr("已发布层段综合：相码 %1，覆盖率 %2（%3）%4")
      .arg(report.aggregate.classCode).arg(report.aggregate.coverage, 0, 'f', 2)
      .arg(report.aggregate.strategyId).arg(sliceNote)};
}
