// 层：数据
#include "welllogfacies.h"
#include "faciestaxonomy.h"
#include "wellnumeric.h"
#include <QCoreApplication>
#include <QHash>
#include <QJsonDocument>
#include <QMap>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
using namespace WellComposite;
namespace {
QString tr(const char *s) {
  return QCoreApplication::translate("WellFacies", s);
}
template <class T> const T *at(const QVector<T> &items, double depth,bool includeBottom=false) {
  const T *best = nullptr;
  for (const auto &i : items)
    if (depth >= i.topDepth && depth < i.bottomDepth &&
        (!best ||
         i.bottomDepth - i.topDepth < best->bottomDepth - best->topDepth))
      best = &i;
  if(!best&&includeBottom)for(const auto &i:items)
    if(depth>=i.topDepth&&depth==i.bottomDepth&&
       (!best||i.bottomDepth-i.topDepth<best->bottomDepth-best->topDepth))best=&i;
  return best;
}
// 空值口径统一由 wellnumeric 出（C.4 / #589）：此前这里自带一套「精确三哨兵
// + 范围带」，与 wellnumeric 的四哨兵精确词表、以及 workflow 消费点的第三套
// 硬编码阈值各说各话——同一数值在一条链判缺失、另一条链判数据。行为不变
// （四个精确哨兵都在范围带覆盖内），只是不再有第二份口径。
bool isNullLogValue(double v,bool declaredValues=false) {
  return declaredValues?!std::isfinite(v):paleo::wellnumeric::isNullCurveValue(v);
}
bool curveValue(const CurveData &c, double d, double *value, double maxGap = -1.0,bool declaredValues=false) {
  const auto it = std::lower_bound(c.depths.cbegin(), c.depths.cend(), d);
  if (it == c.depths.cend())
    return false;
  const auto n = it - c.depths.cbegin();
  if (*it == d) {
    *value = c.values[n];
    return !isNullLogValue(*value,declaredValues);
  }
  if (!n)
    return false;
  const double dPrev = c.depths[n - 1];
  const double dNext = c.depths[n];
  if (maxGap > 0.0 && (dNext - dPrev > maxGap))
    return false;
  const double a = c.values[n - 1], b = c.values[n];
  if (isNullLogValue(a,declaredValues) || isNullLogValue(b,declaredValues))
    return false;
  *value = a + (b - a) * (d - dPrev) / (dNext - dPrev);
  return !isNullLogValue(*value,declaredValues);
}
bool isGroupName(const FormationInterval &f) {
  return f.unitType == QStringLiteral("组") ||
         f.name.trimmed().endsWith(QStringLiteral("组"));
}
bool matchesFormationGroup(const QString &candidateName, const QString &groupName) {
  const QString trimmedCand = candidateName.trimmed();
  const QString trimmedGroup = groupName.trimmed();
  if (trimmedCand.isEmpty() || trimmedGroup.isEmpty())
    return false;
  if (trimmedCand.compare(trimmedGroup, Qt::CaseInsensitive) == 0)
    return true;
  if (trimmedCand.startsWith(trimmedGroup + QStringLiteral("上段")) ||
      trimmedCand.startsWith(trimmedGroup + QStringLiteral("中段")) ||
      trimmedCand.startsWith(trimmedGroup + QStringLiteral("下段")) ||
      trimmedCand.startsWith(trimmedGroup + QStringLiteral("一段")) ||
      trimmedCand.startsWith(trimmedGroup + QStringLiteral("二段")) ||
      trimmedCand.startsWith(trimmedGroup + QStringLiteral("三段")) ||
      trimmedCand.startsWith(trimmedGroup + QStringLiteral("四段")))
    return true;
  if (trimmedGroup.endsWith(QStringLiteral("组")) && trimmedGroup.size() > 2) {
    const QString stem = trimmedGroup.chopped(1);
    if (trimmedCand.startsWith(stem)) {
      const QString rem = trimmedCand.mid(stem.size());
      if (rem.startsWith(QStringLiteral("岩")) || rem.startsWith(QStringLiteral("质")))
        return false;
      if (rem.startsWith(QStringLiteral("组")) ||
          rem.startsWith(QStringLiteral("一段")) || rem.startsWith(QStringLiteral("二段")) ||
          rem.startsWith(QStringLiteral("三段")) || rem.startsWith(QStringLiteral("四段")) ||
          rem.startsWith(QStringLiteral("上段")) || rem.startsWith(QStringLiteral("中段")) ||
          rem.startsWith(QStringLiteral("下段")) ||
          (!rem.isEmpty() && (rem[0].isDigit() || rem[0] == 'I' || rem[0] == 'V' || rem[0] == 'X')))
        return true;
    }
  }
  return false;
}
// 井上标注的地层组（组井道 + 地层系统组合道），按顶深自上而下去重。
QStringList wellGroups(const ComprehensiveWellData &data) {
  QVector<QPair<double, QString>> found;
  for (const auto &f : data.formationIntervals)
    if (isGroupName(f) && !f.name.trimmed().isEmpty())
      found.append({f.topDepth, f.name.trimmed()});
  for (const auto &s : data.stratigraphyIntervals)
    if (!s.formation.trimmed().isEmpty())
      found.append({s.topDepth, s.formation.trimmed()});
  std::stable_sort(found.begin(), found.end(),
                   [](const auto &a, const auto &b) { return a.first < b.first; });
  QStringList out;
  for (const auto &entry : found)
    if (!out.contains(entry.second))
      out.append(entry.second);
  return out;
}
qint64 depthKey(const QJsonValue &row) {
  return qRound64(row.toObject().value(QStringLiteral("深度")).toDouble() * 1000);
}
void appendUnique(QStringList &list, const QString &value) {
  if (!value.isEmpty() && !list.contains(value))
    list.append(value);
}

double resolveCurveUnitScale(const QString &srcRaw, const QString &dstRaw, bool *okOut) {
  *okOut = true;
  const QString s = srcRaw.trimmed().toUpper();
  const QString d = dstRaw.trimmed().toUpper();
  if (d.isEmpty() || s == d) return 1.0;
  if (s == QLatin1String("US/FT") && d == QLatin1String("US/M")) return 1.0 / 0.3048;
  if (s == QLatin1String("US/M") && d == QLatin1String("US/FT")) return 0.3048;
  if (s == QLatin1String("KG/M3") && d == QLatin1String("G/CC")) return 0.001;
  if (s == QLatin1String("G/CC") && d == QLatin1String("KG/M3")) return 1000.0;
  if (s == QLatin1String("G/CM3") && d == QLatin1String("G/CC")) return 1.0;
  if (s == QLatin1String("G/CC") && d == QLatin1String("G/CM3")) return 1.0;
  if (s == QLatin1String("FT") && d == QLatin1String("M")) return 0.3048;
  if (s == QLatin1String("M") && d == QLatin1String("FT")) return 1.0 / 0.3048;
  if (s == QLatin1String("V/V") && d == QLatin1String("%")) return 100.0;
  if (s == QLatin1String("%") && d == QLatin1String("V/V")) return 0.01;
  *okOut = false;
  return 1.0;
}

const CurveData *matchModelCurve(const ComprehensiveWellData &data, const QString &name,
                                 const QString &declared, double *unitScaleOut, QString *errorOut) {
  QVector<const CurveData *> exactHits;
  QVector<const CurveData *> prefixHits;
  for (const auto &c : data.continuousCurves) {
    const QString curve = c.name.trimmed();
    const bool exact = curve.compare(name, Qt::CaseInsensitive) == 0;
    const bool withUnit = curve.startsWith(name, Qt::CaseInsensitive) && curve.size() > name.size() &&
                          !curve.at(name.size()).isLetterOrNumber();
    if (!exact && !withUnit) continue;
    const QString u = c.unit.trimmed().toUpper();
    const bool explicitUnit = !declared.isEmpty() && declared.compare(c.unit.trimmed(), Qt::CaseInsensitive) == 0;
    if (!explicitUnit && (curve.endsWith(QStringLiteral("_CPS"), Qt::CaseInsensitive) ||
        curve.endsWith(QStringLiteral("_NORM"), Qt::CaseInsensitive) ||
        u == QLatin1String("CPS") || u == QLatin1String("COUNTS/S") ||
        u == QLatin1String("NORM") || u == QLatin1String("0-1")))
      continue;
    if (exact) exactHits.append(&c);
    else prefixHits.append(&c);
  }
  const auto &pool = !exactHits.isEmpty() ? exactHits : prefixHits;
  if (pool.isEmpty()) {
    *errorOut = tr("缺少模型所需曲线：%1").arg(name);
    return nullptr;
  }
  if (pool.size() > 1) {
    *errorOut = tr("模型所需曲线 %1 存在多个候选，无法唯一匹配").arg(name);
    return nullptr;
  }
  const CurveData *found = pool.first();
  bool unitOk = true;
  *unitScaleOut = resolveCurveUnitScale(found->unit, declared, &unitOk);
  if (!unitOk) {
    *errorOut = tr("曲线 %1 单位不兼容：期望 %2，实际 %3")
                    .arg(found->name, declared, found->unit.trimmed().isEmpty() ? tr("未知") : found->unit.trimmed());
    return nullptr;
  }
  return found;
}
} // namespace
static WellFaciesInput prepareGroupInput(const ComprehensiveWellData &data,
    const WellFaciesModel &model,const QString &groupName,QVector<WellFaciesInput> *validSegments,QStringList *skipped,
    bool includeFinalBottom=false,WellFaciesSourcePolicy sourcePolicy=WellFaciesSourcePolicy::Legacy) {
  const bool useEachCurveGap=sourcePolicy==WellFaciesSourcePolicy::DeclaredSdkValues;
  if (validSegments) validSegments->clear();
  WellFaciesInput out;
  const auto fail = [&out,validSegments](const QString &s) {
    if (validSegments) validSegments->clear();
    out.rows = {};
    out.reason = s;
    return out;
  };
  if (model.id.isEmpty() || model.curves.isEmpty() || model.window < 1)
    return fail(tr("模型输入要求无效"));
  QVector<const CurveData *> curves;
  QVector<double> curveUnitScales;
  for (const auto &name : model.curves) {
    double unitScale = 1.0;
    QString matchErr;
    const CurveData *found = matchModelCurve(data, name, model.curveUnits.value(name).trimmed(),
                                             &unitScale, &matchErr);
    if (!found) return fail(matchErr);
    if (found->depths.isEmpty() || found->depths.size() != found->values.size())
      return fail(tr("曲线 %1 的深度与数值不完整").arg(name));
    double prev = -std::numeric_limits<double>::infinity();
    for (float d : found->depths) {
      if (!std::isfinite(d) || d <= prev)
        return fail(tr("曲线 %1 的深度必须连续递增").arg(name));
      prev = d;
    }
    curves.append(found);
    curveUnitScales.append(unitScale);
  }
  if (data.formationIntervals.isEmpty() && data.seismicSubIntervals.isEmpty() && data.seismicIntervals.isEmpty())
    return fail(tr("缺少段井道（地层单位）"));
  if (data.lithologyIntervals.isEmpty())
    return fail(tr("缺少岩性井道"));
  const auto isSeismicTrack = [](const FormationInterval &f) {
    return f.unitType == QStringLiteral("二级层位") ||
           f.unitType == QStringLiteral("地震小层") ||
           f.unitType == QStringLiteral("地震层位");
  };
  QVector<FormationInterval> segments;
  for (const auto &f : data.formationIntervals)
    if (!isSeismicTrack(f) &&
        (f.unitType == QStringLiteral("段") ||
         f.name.trimmed().endsWith(QStringLiteral("段")) ||
         (!isGroupName(f) && !f.name.trimmed().isEmpty())))
      segments.append(f);
  if (segments.isEmpty())
    for (const auto &f : data.formationIntervals)
      if (f.unitType == QStringLiteral("二级层位") && !f.name.trimmed().isEmpty())
        segments.append(f);
  if (segments.isEmpty())
    for (const auto &f : data.formationIntervals)
      if (f.unitType == QStringLiteral("地震层位") && !f.name.trimmed().isEmpty())
        segments.append(f);
  if (segments.isEmpty())
    for (const auto &f : data.seismicIntervals)
      if (!f.name.trimmed().isEmpty())
        segments.append(f);
  if (segments.isEmpty())
    for (const auto &f : data.formationIntervals)
      if (f.unitType == QStringLiteral("地震小层") && !f.name.trimmed().isEmpty())
        segments.append(f);
  if (segments.isEmpty())
    for (const auto &f : data.seismicSubIntervals)
      if (!f.name.trimmed().isEmpty())
        segments.append(f);
  if (segments.isEmpty())
    return fail(tr("缺少段井道（只有组分层，不能代替段）"));
  // A well group is a task partition, never a restriction inferred from model metadata.
  const bool restrictToGroup = !groupName.isEmpty();
  const auto &depths = curves.first()->depths;
  const auto medianStep = [](const CurveData &curve) {
    QVector<double> steps;
    steps.reserve(curve.depths.size() - 1);
    for (qsizetype i = 1; i < curve.depths.size(); ++i) {
      const double diff = double(curve.depths[i] - curve.depths[i - 1]);
      if (diff > 0.0001)
        steps.append(diff);
    }
    if (steps.isEmpty())
      return 0.0;
    std::sort(steps.begin(), steps.end());
    return steps[steps.size() / 2];
  };
  // #476：步长/缺口判据此前只取 curves.first()——其他曲线采样更稀时整井被
  // 拒且报错文案误导。每条曲线按自身中位步长取插值容差：均匀稀疏采样照常
  // 插值（稀疏≠缺口），自身邻距超过自身步长 1.5 倍（真缺口）仍拒绝。
  const double step = medianStep(*curves.first());
  if (step <= 0.0)
    return fail(tr("曲线深度采样不足"));
  QVector<double> curveSteps;
  curveSteps.reserve(curves.size());
  for (const auto *curve : curves)
    curveSteps.append(useEachCurveGap?medianStep(*curve):qMax(step, medianStep(*curve)));
  double previous = -std::numeric_limits<double>::infinity();
  int skippedPoints=0, gaps=0;QString firstSkipped;
  const auto flush=[&] {
    if (out.rows.size()>=model.window) validSegments->append(out);
    else skippedPoints+=out.rows.size();
    out.rows={};previous=-std::numeric_limits<double>::infinity();
  };
  const auto note=[&](const QString &reason){if(firstSkipped.isEmpty())firstSkipped=reason;};
  for (double depth : depths) {
    bool inGroup = !restrictToGroup;
    if (restrictToGroup) {
      for (const auto &f : data.formationIntervals)
        if (depth >= f.topDepth && (depth < f.bottomDepth || (includeFinalBottom && depth == data.maxDepth && depth == f.bottomDepth)) &&
            matchesFormationGroup(f.name, groupName))
          inGroup = true;
      for (const auto &f : data.stratigraphyIntervals)
        if (depth >= f.topDepth && (depth < f.bottomDepth || (includeFinalBottom && depth == data.maxDepth && depth == f.bottomDepth)) &&
            matchesFormationGroup(f.formation, groupName))
          inGroup = true;
      for (const auto &f : segments)
        if (depth >= f.topDepth && (depth < f.bottomDepth || (includeFinalBottom && depth == data.maxDepth && depth == f.bottomDepth)) &&
            matchesFormationGroup(f.name, groupName))
          inGroup = true;
    }
    if (!inGroup)
      continue;
    const bool finalBottom=includeFinalBottom&&depth==data.maxDepth;
    const auto *segment = at(segments, depth,finalBottom);
    const auto *lith = at(data.lithologyIntervals, depth,finalBottom);
    // 曲线比岩性道长时，岩性范围外的点跳过，不让井口那一段废掉整井。
    // 跳过的点不计入缺口；一旦进入岩性和段都覆盖的连续段，中间再断就拒绝。
    // 「*岩段」（如白云岩段、砂岩段）属于岩性描述分段，不能作为地层分段。
    if (!segment || segment->name.trimmed().isEmpty() ||
        segment->name.endsWith(QStringLiteral("岩段")) || !lith ||
        lith->lithoName.trimmed().isEmpty()) {
      if(validSegments){flush();++skippedPoints;note(tr("缺少段或岩性井道"));}
      continue;
    }
    if (std::isfinite(previous) && depth - previous > step * 1.5 + 0.001) {
      if(!validSegments)return fail(tr("目标井段存在深度缺口，不能作为连续井段预测"));
      flush();++gaps;note(tr("目标井段存在深度缺口，不能作为连续井段预测"));
    }
    if (segment->name.size() > 128 || lith->lithoName.size() > 128)
      return fail(tr("段或岩性文本超过 128 字符"));
    QJsonObject row{{QStringLiteral("深度"), depth},
                    {QStringLiteral("段"), segment->name.trimmed()},
                    {QStringLiteral("岩性"), lith->lithoName.trimmed()}};
    const double maxGap = step * 1.5 + 0.001;
    QString rowError;
    for (qsizetype n = 0; n < curves.size(); ++n) {
      double value;
      const double curveGap = curveSteps[n] * 1.5 + 0.001;
      if (!curveValue(*curves[n], depth, &value, useEachCurveGap?curveGap:qMax(maxGap, curveGap),useEachCurveGap)) {
        rowError=tr("深度 %1 m 的 %2 缺少有效数值").arg(depth).arg(model.curves[n]);break;
      }
      row.insert(model.curves[n], value * curveUnitScales[n]);
    }
    if(!rowError.isEmpty()){
      if(!validSegments)return fail(rowError);
      flush();++skippedPoints;note(rowError);continue;
    }
    out.rows.append(row);
    previous = depth;
  }
  if(validSegments){
    flush();
    if(skipped&&(skippedPoints||gaps))skipped->append(tr("%1：跳过 %2 个样点、%3 处缺口（%4）")
        .arg(groupName.isEmpty()?tr("整井"):groupName).arg(skippedPoints).arg(gaps).arg(firstSkipped));
    if(!validSegments->isEmpty())return validSegments->first();
    return fail(firstSkipped.isEmpty()?tr("有效深度点 %1 个，模型至少需要 %2 个").arg(skippedPoints).arg(model.window):firstSkipped);
  }
  if (out.rows.isEmpty())
    return fail(tr("当前范围内没有可用于预测的井段"));
  if (out.rows.size() < model.window)
    return fail(tr("有效深度点 %1 个，模型至少需要 %2 个")
                    .arg(out.rows.size())
                    .arg(model.window));
  return out;
}
WellFaciesInput prepareWellFaciesInput(const ComprehensiveWellData &data,const WellFaciesModel &model,
    QVector<WellFaciesInput> *validSegments,QStringList *skipped,bool includeFinalBottom,WellFaciesSourcePolicy sourcePolicy){
  return prepareGroupInput(data,model,{},validSegments,skipped,includeFinalBottom,sourcePolicy);
}
bool parseWellFaciesResult(const QJsonObject &json, const QString &wellName,
                           const WellFaciesInput &input,
                           WellFaciesResult *result, QString *error) {
  const auto fail = [error](const QString &s) {
    if (error)
      *error = s;
    return false;
  };
  const auto predictions = json.value("predictions").toArray();
  if (!input.ready() || json.value("status").toString() != "completed")
    return fail(tr("预测结果未完成或输入井段为空"));
  if (predictions.size() != input.rows.size())
    return fail(tr("预测结果点数与提交的井段不一致"));
  WellFaciesResult out;
  out.jobId = json.value("jobId").toString();
  out.modelName = json.value("model").toObject().value("name").toString();
  out.modelVersion = json.value("model").toObject().value("version").toString();
  out.response = json;
  out.confidence.name = tr("置信度");
  out.confidence.unit = QStringLiteral("%");
  out.confidence.minScale = 0;
  out.confidence.maxScale = 100;
  for (qsizetype n = 0; n < predictions.size(); ++n) {
    const auto p = predictions[n].toObject();
    const double depth =
        p.value("depth").toDouble(std::numeric_limits<double>::quiet_NaN());
    const double expected =
        input.rows[n].toObject().value(QStringLiteral("深度")).toDouble();
    const double confidence = p.value("confidence").toDouble(-1);
    const QString label = p.value("label").toString().trimmed();
    if (p.value("wellName").toString() != wellName || !std::isfinite(depth) ||
        std::abs(depth - expected) > 0.001 || label.isEmpty() ||
        !std::isfinite(confidence) || confidence < 0 || confidence > 1)
      return fail(tr("预测结果包含错误井名、深度、相类别或置信度"));
    const double top = n ? (expected + input.rows[n - 1]
                                           .toObject()
                                           .value(QStringLiteral("深度"))
                                           .toDouble()) /
                               2
                         : expected;
    const double bottom = n + 1 < input.rows.size()
                              ? (expected + input.rows[n + 1]
                                                .toObject()
                                                .value(QStringLiteral("深度"))
                                                .toDouble()) /
                                    2
                              : expected;
    if (!out.intervals.isEmpty() && out.intervals.last().text == label)
      out.intervals.last().bottomDepth = bottom;
    else {
      TextInterval i;
      i.topDepth = top;
      i.bottomDepth = bottom;
      i.text = label;
      out.intervals.append(i);
    }
    out.confidence.depths.append(depth);
    out.confidence.values.append(confidence * 100);
  }
  QStringList labels;
  for (const auto &iv : out.intervals) labels << iv.text;
  if (!resolveWellFaciesClasses(input, labels, &out.facies, error)) return false;
  for (auto &iv : out.intervals) {
    const auto leaf = FaciesTaxonomy::resolve(out.facies, iv.text, error);
    if (leaf.isEmpty()) return false;
    const auto micro = leaf.value("microfacies").toString();
    iv.text = FaciesTaxonomy::resolve(out.facies, micro).isEmpty()
        ? QStringList{leaf.value("facies").toString(), leaf.value("subfacies").toString(), micro}.join(" / ")
        : micro;
    WellComposite::FaciesInterval hierarchy;
    hierarchy.topDepth = iv.topDepth; hierarchy.bottomDepth = iv.bottomDepth;
    hierarchy.majorFacies = leaf.value("facies").toString();
    hierarchy.subFacies = leaf.value("subfacies").toString();
    hierarchy.microFacies = micro;
    hierarchy.patternType = leaf.value("texture").toString();
    hierarchy.microColor = QColor(leaf.value("color").toString());
    out.hierarchyIntervals << hierarchy;
  }
  *result = out;
  return true;
}
WellFaciesPlan planWellFaciesRuns(const ComprehensiveWellData &data,
                                  const QVector<WellFaciesModel> &models,
                                  const QString &preferredModelId,bool allowPartial, bool includeFinalBottom) {
  WellFaciesPlan plan;
  if (models.isEmpty()) {
    plan.reason = tr("没有可调用的测井相模型，请刷新模型");
    return plan;
  }
  const WellFaciesModel *preferred = &models.first();
  for (const auto &m : models)
    if (m.id == preferredModelId)
      preferred = &m;
  // Prefer matching descriptive metadata when several versions are offered; every
  // model remains usable for every group. The selected/default model covers others.
  const auto groups=wellGroups(data);
  const QStringList order=groups.isEmpty()?QStringList{QString()}:groups;
  QSet<qint64> used;
  for(const auto &group:order){
    const WellFaciesModel *model=preferred;
    if(!group.isEmpty()){
      const WellFaciesModel *matching=nullptr;
      for(const auto &candidate:models){
        if(candidate.formationGroup.isEmpty()||!matchesFormationGroup(group,candidate.formationGroup))continue;
        if(!matching||candidate.id==preferredModelId)matching=&candidate;
      }
      if(matching)model=matching;
    }
    const auto label=group.isEmpty()?tr("整井"):group;
    QVector<WellFaciesInput> inputs;
    const auto prepared=prepareGroupInput(data,*model,group,allowPartial?&inputs:nullptr,allowPartial?&plan.skipped:nullptr,includeFinalBottom);
    if(!allowPartial&&prepared.ready())inputs.append(prepared);
    if(inputs.isEmpty()){
      plan.skipped<<tr("%1（%2）").arg(label,prepared.reason);
      if(plan.reason.isEmpty())plan.reason=prepared.reason;
      continue;
    }
    for (const auto &input : inputs) {
      QJsonArray kept;
      int droppedCount = 0;
      double dropMin = std::numeric_limits<double>::infinity();
      double dropMax = -std::numeric_limits<double>::infinity();
      const auto flushKept = [&] {
        if (kept.size() >= model->window) {
          WellFaciesInput seg = input;
          seg.rows = kept;
          for (const auto &r : kept) used.insert(depthKey(r));
          plan.runs.append({group, *model, seg});
        } else if (!kept.isEmpty()) {
          droppedCount += kept.size();
          for (const auto &r : kept) {
            const double d = r.toObject().value(QStringLiteral("深度")).toDouble();
            dropMin = std::min(dropMin, d);
            dropMax = std::max(dropMax, d);
          }
        }
        kept = {};
      };
      for (const auto &row : input.rows) {
        if (used.contains(depthKey(row))) {
          flushKept();
          ++droppedCount;
          const double d = row.toObject().value(QStringLiteral("深度")).toDouble();
          dropMin = std::min(dropMin, d);
          dropMax = std::max(dropMax, d);
          continue;
        }
        kept.append(row);
      }
      flushKept();
      if (droppedCount > 0)
        plan.skipped << tr("%1（已剔除重叠样点 %2 个，%3–%4 m）")
                            .arg(label)
                            .arg(droppedCount)
                            .arg(dropMin, 0, 'f', 2)
                            .arg(dropMax, 0, 'f', 2);
    }
  }
  if(plan.ready())plan.reason.clear();
  std::stable_sort(plan.runs.begin(),plan.runs.end(),[](const auto &a,const auto &b){
    return depthKey(a.input.rows.first())<depthKey(b.input.rows.first());
  });
  return plan;
}
WellFaciesPlan planWellFaciesFormationRun(const ComprehensiveWellData &data,
                                          const QVector<WellFaciesModel> &models,
                                          const QString &horizon) {
  WellFaciesPlan plan;
  QVector<FormationInterval> allFormations = data.formationIntervals;
  for (const auto &s : data.seismicSubIntervals)
    allFormations.append(s);
  for (const auto &s : data.seismicIntervals)
    allFormations.append(s);
  const auto current = std::find_if(allFormations.cbegin(), allFormations.cend(),
      [&horizon](const auto &f) { return f.name.compare(horizon, Qt::CaseInsensitive) == 0; });
  if (current == allFormations.cend() ||
      !std::isfinite(current->topDepth) || !std::isfinite(current->bottomDepth) ||
      current->bottomDepth <= current->topDepth) {
    plan.reason = tr("当前地层 %1 缺少有效顶底深").arg(horizon);
    return plan;
  }
  const double top = current->topDepth, base = current->bottomDepth;
  ComprehensiveWellData scoped = data;
  scoped.formationIntervals = allFormations;
  scoped.minDepth = top; scoped.maxDepth = base;
  // 保留每根曲线在当前地层内的原始采样，不向层外扩窗或补模拟数据。
  for (auto &curve : scoped.continuousCurves) {
    const auto original = curve;
    curve.depths.clear(); curve.values.clear();
    for (qsizetype i = 0; i < original.depths.size(); ++i) {
      const double depth = original.depths[i];
      if (!std::isfinite(depth) || depth < top || depth >= base) continue;
      curve.depths << original.depths[i];
      if (i < original.values.size()) curve.values << original.values[i];
      // 保留不完整状态，后续仅在模型确实需要这根曲线时拒绝。
    }
  }
  const auto clip = [top, base](auto &intervals) {
    intervals.erase(std::remove_if(intervals.begin(), intervals.end(), [top, base](const auto &v) {
      return !std::isfinite(v.topDepth) || !std::isfinite(v.bottomDepth) ||
             v.bottomDepth <= top || v.topDepth >= base || v.bottomDepth <= v.topDepth;
    }), intervals.end());
    for (auto &v : intervals) {
      v.topDepth = float(std::max(top, double(v.topDepth)));
      v.bottomDepth = float(std::min(base, double(v.bottomDepth)));
    }
  };
  clip(scoped.formationIntervals);
  clip(scoped.stratigraphyIntervals);
  clip(scoped.lithologyIntervals);
  if (!isGroupName(*current))
    scoped.formationIntervals.erase(std::remove_if(scoped.formationIntervals.begin(), scoped.formationIntervals.end(),
        [&horizon](const auto &f) { return !isGroupName(f) && f.name.compare(horizon, Qt::CaseInsensitive) != 0; }),
        scoped.formationIntervals.end());
  // Group annotations rank available models; they do not limit geological applicability.
  const QStringList groups = wellGroups(scoped);
  const WellFaciesModel *model = nullptr;
  for (const auto &candidate : models) {
    if (candidate.formationGroup.isEmpty()) continue;
    if (groups.contains(candidate.formationGroup) ||
        matchesFormationGroup(horizon, candidate.formationGroup)) {
      model = &candidate;
      break;
    }
  }
  if (!model)
    for (const auto &candidate : models)
      if (candidate.formationGroup.isEmpty()) { model = &candidate; break; }
  if(!model&&!models.isEmpty())model=&models.first();
  if(!model){plan.reason=tr("没有可调用的测井相模型");return plan;}
  auto input = prepareWellFaciesInput(scoped, *model);
  if (!input.ready()) {
    plan.reason = input.reason;
    return plan;
  }
  plan.runs.append({horizon, *model, input});
  return plan;
}

WellFaciesResult mergeWellFaciesResults(const QVector<WellFaciesResult> &parts) {
  if (parts.size() < 2)
    return parts.isEmpty() ? WellFaciesResult() : parts.first();
  WellFaciesResult out;
  // 不同地层可复用相码；整井合并按完整路径去重，冲突码确定性重排。
  QMap<QString, QVariantMap> byPath;
  int nextCode = 1;
  QSet<int> reservedCodes;
  for (const auto &part : parts)
    for (const auto &value : part.facies) {
      const auto leaf = value.toMap();
      const QString path = QString::fromUtf8(QJsonDocument::fromVariant(QStringList{
          leaf.value("facies").toString(), leaf.value("subfacies").toString(),
          leaf.value("microfacies").toString()}).toJson(QJsonDocument::Compact));
      reservedCodes.insert(leaf.value("code").toInt());
      if (!byPath.contains(path) || leaf.value("code").toInt() < byPath[path].value("code").toInt())
        byPath[path] = leaf;
    }
  QSet<int> usedCodes;
  for (auto leaf : byPath) {
    if (usedCodes.contains(leaf.value("code").toInt())) {
      while (reservedCodes.contains(nextCode) || usedCodes.contains(nextCode)) ++nextCode;
      leaf.insert("code", nextCode++);
    }
    usedCodes.insert(leaf.value("code").toInt());
    out.facies << leaf;
  }
  QStringList groups, jobs, names, versions;
  QJsonArray responses;
  QVector<QPair<float, float>> samples;
  for (const auto &part : parts) {
    for (int i = 0; i < part.intervals.size(); ++i) {
      auto interval = part.intervals[i];
      if (i < part.hierarchyIntervals.size()) {
        const auto &h = part.hierarchyIntervals[i];
        interval.text = FaciesTaxonomy::resolve(out.facies, h.microFacies).isEmpty()
            ? QStringList{h.majorFacies, h.subFacies, h.microFacies}.join(" / ") : h.microFacies;
      }
      out.intervals << interval;
    }
    out.hierarchyIntervals += part.hierarchyIntervals;
    appendUnique(groups, part.group);
    appendUnique(jobs, part.jobId);
    appendUnique(names, part.modelName);
    appendUnique(versions, part.modelVersion);
    responses.append(QJsonObject{{QStringLiteral("group"), part.group},
                                 {QStringLiteral("response"), part.response}});
    for (qsizetype i = 0; i < part.confidence.depths.size() &&
                          i < part.confidence.values.size();
         ++i)
      samples.append({part.confidence.depths[i], part.confidence.values[i]});
  }
  std::stable_sort(out.intervals.begin(), out.intervals.end(),
                   [](const TextInterval &a, const TextInterval &b) {
                     return a.topDepth < b.topDepth;
                   });
  std::stable_sort(out.hierarchyIntervals.begin(), out.hierarchyIntervals.end(),
                   [](const auto &a, const auto &b) { return a.topDepth < b.topDepth; });
  std::stable_sort(samples.begin(), samples.end(),
                   [](const auto &a, const auto &b) { return a.first < b.first; });
  out.confidence = parts.first().confidence;
  out.confidence.depths.clear();
  out.confidence.values.clear();
  for (const auto &sample : samples) {
    out.confidence.depths.append(sample.first);
    out.confidence.values.append(sample.second);
  }
  const QString separator = QStringLiteral("、");
  out.group = groups.join(separator);
  out.jobId = jobs.join(separator);
  out.modelName = names.join(separator);
  out.modelVersion = versions.join(separator);
  out.response = QJsonObject{{QStringLiteral("status"), QStringLiteral("completed")},
                             {QStringLiteral("groups"), responses}};
  return out;
}

int faciesCodeForLabel(const QVariantList &schema, const QString &label) {
  return FaciesTaxonomy::resolve(schema, label).value("code").toInt();
}

double depthUnitToMeters(const QString &unit) {
  // 委托统一词表（PW-029）。本函数的唯一策略差异：空单位视为米（遗留 LAS
  // 无单位元数据），未知非空单位 NaN（调用方拒绝）。
  if (unit.trimmed().isEmpty())
    return 1.0;
  return paleo::wellnumeric::depthScaleToMetres(unit).value_or(
      std::numeric_limits<double>::quiet_NaN());
}

bool normalizeDepthCurve(const QVector<double> &depths, const QVector<double> &values,
                         const QString &depthUnit, WellComposite::CurveData *curve,
                         QString *reason, bool declaredValues) {
  const double scale = depthUnitToMeters(depthUnit);
  if (!std::isfinite(scale)) {
    if (reason)
      *reason = QObject::tr("无法识别的深度单位「%1」").arg(depthUnit);
    return false;
  }
  if (depths.size() != values.size()) {
    if (reason)
      *reason = QObject::tr("深度与曲线样点数不一致（%1/%2）").arg(depths.size()).arg(values.size());
    return false;
  }
  QVector<std::pair<double, double>> pairs;
  pairs.reserve(depths.size());
  for (qsizetype i = 0; i < depths.size(); ++i) {
    const double d = depths[i] * scale;
    if (std::isfinite(d)) {
      // 源侧按声明 NULL 列表标缺时，-999.25 等哨兵仍会以有限值到达；这里按域
      // 权威口径归缺失（映射 NaN），与下游 isNullCurveValue/缺测跳过一致。
      // 调用方声明按质量位标缺（declaredValues）时不重分类有限值。
      const double v = isNullLogValue(values[i], declaredValues)
                           ? std::numeric_limits<double>::quiet_NaN()
                           : values[i];
      pairs.append({d, v});
    }
  }
  std::stable_sort(pairs.begin(), pairs.end(),
                   [](const auto &a, const auto &b) { return a.first < b.first; });
  curve->depths.clear();
  curve->values.clear();
  curve->depths.reserve(pairs.size());
  curve->values.reserve(pairs.size());
  for (const auto &p : pairs) {
    const float d = float(p.first);
    if (!curve->depths.isEmpty() && d <= curve->depths.last())
      continue; // 同深度（含 float 量化后重合）保留首个，保证严格递增
    curve->depths.append(d);
    curve->values.append(float(p.second));
  }
  return true;
}
