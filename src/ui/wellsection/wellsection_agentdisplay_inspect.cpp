// 层：视图
#include "wellsection_agentdisplay.h"
#include "wellsectionpanel.h"
#include "services/agentwellsectiondisplayaccess.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QtNumeric>
#include <cmath>

namespace ws = paleo::agent::wellsectiondisplay;

namespace wellsectionui {
namespace {

QString tvdStatusKey(wellsection::TvdStatus status) {
  switch (status) {
  case wellsection::TvdStatus::Surveyed:
    return QStringLiteral("surveyed");
  case wellsection::TvdStatus::NoSurvey:
    return QStringLiteral("no_survey");
  case wellsection::TvdStatus::BrokenSurvey:
    return QStringLiteral("broken_survey");
  }
  return QStringLiteral("no_survey");
}

QJsonValue nullableDouble(double v) {
  return std::isfinite(v) ? QJsonValue(v) : QJsonValue(QJsonValue::Null);
}

QString topFilterKey(wellsection::TopFilter f) {
  switch (f) {
  case wellsection::TopFilter::Mapping:
    return QStringLiteral("mapping");
  case wellsection::TopFilter::All:
    return QStringLiteral("all");
  case wellsection::TopFilter::Custom:
    return QStringLiteral("custom");
  }
  return QStringLiteral("mapping");
}

} // namespace

QString WellSectionAgentDisplay::topsSourceKindForWell(int wellIdx) const {
  if (!m_panel || wellIdx < 0 || wellIdx >= m_panel->m_st.wells.size())
    return QStringLiteral("unknown");
  const wellsection::Well &eff = m_panel->m_st.wells.at(wellIdx);
  if (eff.correlationTops.has_value()) {
    bool haveSection = false;
    for (int gapIdx : {wellIdx - 1, wellIdx}) {
      if (gapIdx < 0 || gapIdx >= m_panel->m_st.strip.gaps.size())
        continue;
      const auto &gap = m_panel->m_st.strip.gaps.at(gapIdx);
      if (gap.valid() && !gap.horizons.curves.empty()) {
        haveSection = true;
        break;
      }
    }
    if (haveSection && eff.timeDepth.has_value())
      return QStringLiteral("seismic_sampled_tops");
    return QStringLiteral("seismic_correlation_tops");
  }
  if (wellIdx < m_panel->m_wells.size() &&
      (m_panel->m_wells.at(wellIdx).tops.size() != eff.tops.size() ||
       m_panel->m_tpl.topFilter != wellsection::TopFilter::All)) {
    return QStringLiteral("filtered_well_tops");
  }
  return QStringLiteral("well_tops");
}

QString WellSectionAgentDisplay::gapLinkSourceForGap(int gapIdx) const {
  if (!m_panel || gapIdx < 0 || gapIdx + 1 >= m_panel->m_st.wells.size())
    return QStringLiteral("unknown");
  const wellsection::SeismicGap *gap =
      gapIdx < m_panel->m_st.strip.gaps.size() ? &m_panel->m_st.strip.gaps.at(gapIdx) : nullptr;
  if (gap && (!gap->horizons.curves.empty() || !gap->horizons.schemeId.isEmpty()))
    return QStringLiteral("seismic_horizons");
  const auto &a = m_panel->m_st.wells.at(gapIdx);
  const auto &b = m_panel->m_st.wells.at(gapIdx + 1);
  if (a.correlationTops || b.correlationTops)
    return QStringLiteral("seismic_correlation_tops");
  return QStringLiteral("effective_well_tops");
}

QVector<WellSectionAgentDisplay::DatumCandidate>
WellSectionAgentDisplay::datumCandidates() const {
  QVector<DatumCandidate> out;
  if (!m_panel || m_panel->m_st.wells.isEmpty())
    return out;
  const QStringList names = wellsection::orderedTopNames(m_panel->m_st.wells);
  const bool tvdDomain = m_panel->m_domain == wellsection::DepthDomain::TVD;
  for (const QString &name : names) {
    DatumCandidate c;
    c.topName = name;
    for (const wellsection::Well &w : m_panel->m_st.wells) {
      int finiteCount = 0;
      double singleMd = qQNaN();
      for (const wellsection::Top &t : w.tops) {
        if (t.name == name && std::isfinite(t.md)) {
          ++finiteCount;
          singleMd = t.md;
        }
      }
      if (finiteCount == 0) {
        ++c.missingCount;
      } else if (finiteCount > 1) {
        ++c.duplicateCount;
      } else if (tvdDomain) {
        if (w.tvdStatus() != wellsection::TvdStatus::Surveyed ||
            !std::isfinite(w.tvdOf(singleMd)))
          ++c.unverifiedTvdCount;
      }
    }
    c.eligible = (c.missingCount == 0 && c.duplicateCount == 0 && c.unverifiedTvdCount == 0);
    if (!c.eligible) {
      if (c.duplicateCount > 0)
        c.reason = QStringLiteral("duplicate_in_well");
      else if (c.missingCount > 0)
        c.reason = QStringLiteral("missing_in_wells");
      else
        c.reason = QStringLiteral("tvd_unverified");
    }
    out.append(c);
  }
  return out;
}

WellSectionAgentDisplay::InspectPage WellSectionAgentDisplay::inspectEffectiveTops(
    int wellIdxFilter, bool includeLoadedTops, int offset, int limit) const {
  InspectPage page;
  if (!m_panel) {
    page.ok = false;
    page.code = QStringLiteral("no_content");
    return page;
  }
  const int wCount = m_panel->m_st.wells.size();
  const int wStart = wellIdxFilter >= 0 ? wellIdxFilter : 0;
  const int wEnd = wellIdxFilter >= 0 ? qMin(wellIdxFilter + 1, wCount) : wCount;
  int seen = 0;
  int scanned = 0;
  for (int wi = wStart; wi < wEnd; ++wi) {
    const wellsection::Well &eff = m_panel->m_st.wells.at(wi);
    if (seen + eff.tops.size() <= offset) {
      seen += eff.tops.size();
      continue;
    }
    const QString srcKind = topsSourceKindForWell(wi);
    const double offM = m_panel->m_st.offsets.value(wi, qQNaN());
    const wellsection::TvdStatus tvdSt = eff.tvdStatus();
    QHash<QString, int> nameTotal;
    QHash<QString, double> shallowestMd;
    QHash<QString, int> shallowestTi;
    for (int k = 0; k < eff.tops.size(); ++k) {
      const wellsection::Top &t = eff.tops.at(k);
      nameTotal[t.name] += 1;
      if (std::isfinite(t.md) && (!shallowestMd.contains(t.name) || t.md < shallowestMd.value(t.name))) {
        shallowestMd[t.name] = t.md;
        shallowestTi[t.name] = k;
      }
    }
    const int tiStart = qMax(0, offset - seen);
    QHash<QString, int> nameOcc;
    for (int k = 0; k < tiStart && k < eff.tops.size(); ++k)
      nameOcc[eff.tops.at(k).name] += 1;
    seen += tiStart;
    for (int ti = tiStart; ti < eff.tops.size(); ++ti) {
      if (page.items.size() >= limit) {
        page.hasMore = true;
        page.nextOffset = seen;
        break;
      }
      if (scanned >= ws::kMaxInspectScanBudget) {
        page.scanBudgetHit = true;
        page.hasMore = true;
        page.nextOffset = seen;
        break;
      }
      ++scanned;
      const wellsection::Top &top = eff.tops.at(ti);
      const int occIdx = nameOcc[top.name];
      nameOcc[top.name] = occIdx + 1;
      const double tvdVal = (tvdSt == wellsection::TvdStatus::Surveyed) ? eff.tvdOf(top.md) : qQNaN();
      const double disp = m_panel->m_st.displayOfMd(wi, top.md);
      const double sy = m_panel->m_st.yForMd(wi, top.md);
      const bool drawable = std::isfinite(disp) && std::isfinite(sy);
      QString undrawable;
      if (!drawable) {
        if (tvdSt == wellsection::TvdStatus::BrokenSurvey)
          undrawable = QStringLiteral("broken_survey");
        else if (!std::isfinite(offM))
          undrawable = QStringLiteral("missing_datum_offset");
        else
          undrawable = QStringLiteral("non_finite_coordinate");
      }
      QJsonObject row;
      row.insert(QStringLiteral("well_index"), wi);
      row.insert(QStringLiteral("top_index"), ti);
      row.insert(QStringLiteral("well_id"), eff.id);
      row.insert(QStringLiteral("well_name"), eff.name.left(ws::kMaxTextLength));
      row.insert(QStringLiteral("name"), top.name.left(ws::kMaxTextLength));
      row.insert(QStringLiteral("occurrence_index"), occIdx);
      row.insert(QStringLiteral("duplicate_name_in_well"), nameTotal.value(top.name) > 1);
      row.insert(QStringLiteral("is_shallowest_for_name"),
                 std::isfinite(top.md) && shallowestTi.value(top.name, -1) == ti);
      row.insert(QStringLiteral("raw_md_m"), nullableDouble(top.md));
      row.insert(QStringLiteral("tvd_m"), nullableDouble(tvdVal));
      row.insert(QStringLiteral("tvd_status"), tvdStatusKey(tvdSt));
      row.insert(QStringLiteral("datum_offset_m"), nullableDouble(offM));
      row.insert(QStringLiteral("display_depth_m"), nullableDouble(disp));
      row.insert(QStringLiteral("scene_y"), nullableDouble(sy));
      row.insert(QStringLiteral("drawable"), drawable);
      if (!undrawable.isEmpty())
        row.insert(QStringLiteral("undrawable_reason"), undrawable);
      row.insert(QStringLiteral("source_kind"), srcKind);
      row.insert(QStringLiteral("provenance_status"),
                 QStringLiteral("display_snapshot_unverified"));
      page.items.append(row);
      ++seen;
    }
    if (page.hasMore || page.scanBudgetHit)
      break;
  }
  page.scanned = scanned;
  page.meta.insert(QStringLiteral("top_filter"), topFilterKey(m_panel->m_tpl.topFilter));
  page.meta.insert(QStringLiteral("scanned_count"), scanned);
  page.meta.insert(QStringLiteral("scan_budget_hit"), page.scanBudgetHit);
  if (includeLoadedTops) {
    QJsonArray loadedSummary;
    for (int wi = wStart; wi < wEnd && loadedSummary.size() < ws::kMaxInspectPageSize; ++wi) {
      const wellsection::Well &rawW = m_panel->m_wells.value(wi);
      const wellsection::Well &effW = m_panel->m_st.wells.at(wi);
      QJsonObject entry{
          {QStringLiteral("well_id"), rawW.id},
          {QStringLiteral("well_name"), rawW.name.left(ws::kMaxTextLength)},
          {QStringLiteral("loaded_top_count"), rawW.tops.size()},
          {QStringLiteral("effective_top_count"), effW.tops.size()},
          {QStringLiteral("has_correlation_tops"), effW.correlationTops.has_value()},
          {QStringLiteral("differs_from_loaded"),
           rawW.tops.size() != effW.tops.size() || effW.correlationTops.has_value()}};
      if (wellIdxFilter >= 0) {
        QJsonArray rawArr;
        for (int k = 0; k < rawW.tops.size() && k < ws::kMaxGetCandidatesPageSize; ++k) {
          rawArr.append(QJsonObject{{QStringLiteral("name"), rawW.tops.at(k).name.left(ws::kMaxTextLength)},
                                    {QStringLiteral("md_m"), nullableDouble(rawW.tops.at(k).md)}});
        }
        entry.insert(QStringLiteral("loaded_tops"), rawArr);
      }
      loadedSummary.append(entry);
    }
    page.meta.insert(QStringLiteral("loaded_tops_summary"), loadedSummary);
  }
  return page;
}

WellSectionAgentDisplay::InspectPage WellSectionAgentDisplay::inspectGapLinks(
    int gapIdxFilter, int offset, int limit) const {
  InspectPage page;
  if (!m_panel) {
    page.ok = false;
    page.code = QStringLiteral("no_content");
    return page;
  }
  const int gCount = qMax(0, m_panel->m_st.wells.size() - 1);
  const int gStart = gapIdxFilter >= 0 ? gapIdxFilter : 0;
  const int gEnd = gapIdxFilter >= 0 ? qMin(gapIdxFilter + 1, gCount) : gCount;
  int seen = 0;
  int scanned = 0;
  for (int gi = gStart; gi < gEnd; ++gi) {
    const wellsection::Well &left = m_panel->m_st.wells.at(gi);
    const wellsection::Well &right = m_panel->m_st.wells.at(gi + 1);
    const QVector<wellsection::Link> links = m_panel->m_st.linksForGap(gi);
    if (seen + links.size() <= offset) {
      seen += links.size();
      continue;
    }
    const QString src = gapLinkSourceForGap(gi);
    const int liStart = qMax(0, offset - seen);
    seen += liStart;
    for (int li = liStart; li < links.size(); ++li) {
      if (page.items.size() >= limit) {
        page.hasMore = true;
        page.nextOffset = seen;
        break;
      }
      if (scanned >= ws::kMaxInspectScanBudget) {
        page.scanBudgetHit = true;
        page.hasMore = true;
        page.nextOffset = seen;
        break;
      }
      ++scanned;
      const wellsection::Link &lk = links.at(li);
      const double yl = m_panel->m_st.yForMd(gi, lk.leftMd);
      const double yr = m_panel->m_st.yForMd(gi + 1, lk.rightMd);
      const bool connected =
          wellsection::linkConnected(m_panel->m_linkOverrides, left.id, right.id, lk.name);
      const wellsection::LinkOverride canon =
          wellsection::makeLinkOverride(left.id, right.id, lk.name, false);
      bool hasOverride = false;
      bool overrideVal = false;
      for (const auto &ov : m_panel->m_linkOverrides) {
        if (ov.leftWellId == canon.leftWellId && ov.rightWellId == canon.rightWellId &&
            ov.topName == canon.topName) {
          hasOverride = true;
          overrideVal = ov.connected;
          break;
        }
      }
      QJsonObject row;
      row.insert(QStringLiteral("gap_index"), gi);
      row.insert(QStringLiteral("left_well_id"), left.id);
      row.insert(QStringLiteral("left_well_name"), left.name.left(ws::kMaxTextLength));
      row.insert(QStringLiteral("right_well_id"), right.id);
      row.insert(QStringLiteral("right_well_name"), right.name.left(ws::kMaxTextLength));
      row.insert(QStringLiteral("name"), lk.name.left(ws::kMaxTextLength));
      row.insert(QStringLiteral("left_md_m"), nullableDouble(lk.leftMd));
      row.insert(QStringLiteral("right_md_m"), nullableDouble(lk.rightMd));
      row.insert(QStringLiteral("left_display_depth_m"),
                 nullableDouble(m_panel->m_st.displayOfMd(gi, lk.leftMd)));
      row.insert(QStringLiteral("right_display_depth_m"),
                 nullableDouble(m_panel->m_st.displayOfMd(gi + 1, lk.rightMd)));
      row.insert(QStringLiteral("left_scene_y"), nullableDouble(yl));
      row.insert(QStringLiteral("right_scene_y"), nullableDouble(yr));
      row.insert(QStringLiteral("drawable"), std::isfinite(yl) && std::isfinite(yr));
      row.insert(QStringLiteral("connected"), connected);
      row.insert(QStringLiteral("override_applied"), hasOverride);
      row.insert(QStringLiteral("override_connected"),
                 hasOverride ? QJsonValue(overrideVal) : QJsonValue(QJsonValue::Null));
      row.insert(QStringLiteral("link_source"), src);
      row.insert(QStringLiteral("provenance_status"),
                 QStringLiteral("display_snapshot_unverified"));
      page.items.append(row);
      ++seen;
    }
    if (page.hasMore || page.scanBudgetHit)
      break;
  }
  page.scanned = scanned;
  page.meta.insert(QStringLiteral("scanned_count"), scanned);
  page.meta.insert(QStringLiteral("scan_budget_hit"), page.scanBudgetHit);
  return page;
}

WellSectionAgentDisplay::InspectPage WellSectionAgentDisplay::inspectCurveAvailability(
    int wellIdxFilter, int trackIdxFilter, int offset, int limit) const {
  InspectPage page;
  if (!m_panel) {
    page.ok = false;
    page.code = QStringLiteral("no_content");
    return page;
  }
  const int wCount = m_panel->m_st.wells.size();
  const int wStart = wellIdxFilter >= 0 ? wellIdxFilter : 0;
  const int wEnd = wellIdxFilter >= 0 ? qMin(wellIdxFilter + 1, wCount) : wCount;
  const auto &tracks = m_panel->m_st.tpl.tracks;
  int seen = 0;
  int scanned = 0;
  for (int ti = 0; ti < tracks.size(); ++ti) {
    const int baseIdx = lastProjectedBaseIndex(ti);
    if (trackIdxFilter >= 0 && baseIdx != trackIdxFilter)
      continue;
    const wellsection::TrackSpec &tr = tracks.at(ti);
    QStringList reqMnemonics;
    if (tr.kind == wellsection::TrackKind::Curve) {
      for (const auto &cs : tr.curves)
        reqMnemonics << cs.mnemonic;
    } else if (tr.kind == wellsection::TrackKind::Lithology && !tr.sourceMnemonic.isEmpty()) {
      reqMnemonics << tr.sourceMnemonic;
    } else {
      continue;
    }
    for (const QString &mn : reqMnemonics) {
      const int rowSpan = wEnd - wStart;
      if (seen + rowSpan <= offset) {
        seen += rowSpan;
        continue;
      }
      const int wiStart = wStart + qMax(0, offset - seen);
      seen += (wiStart - wStart);
      for (int wi = wiStart; wi < wEnd; ++wi) {
        if (page.items.size() >= limit) {
          page.hasMore = true;
          page.nextOffset = seen;
          break;
        }
        if (scanned >= ws::kMaxInspectScanBudget) {
          page.scanBudgetHit = true;
          page.hasMore = true;
          page.nextOffset = seen;
          break;
        }
        ++scanned;
        const wellsection::Well &w = m_panel->m_st.wells.at(wi);
        int matches = 0;
        const wellsection::Curve *firstMatch = nullptr;
        for (const wellsection::Curve &c : w.curves) {
          if (c.mnemonic.compare(mn, Qt::CaseInsensitive) == 0) {
            if (!firstMatch)
              firstMatch = &c;
            ++matches;
          }
        }
        QString status = QStringLiteral("missing");
        if (matches == 1)
          status = QStringLiteral("loaded");
        else if (matches > 1)
          status = QStringLiteral("ambiguous");

        QJsonObject row;
        row.insert(QStringLiteral("well_index"), wi);
        row.insert(QStringLiteral("well_id"), w.id);
        row.insert(QStringLiteral("well_name"), w.name.left(ws::kMaxTextLength));
        row.insert(QStringLiteral("base_track_index"), baseIdx);
        row.insert(QStringLiteral("requested_mnemonic"), mn.left(ws::kMaxTextLength));
        row.insert(QStringLiteral("status"), status);
        row.insert(QStringLiteral("matching_curve_count"), matches);
        if (firstMatch) {
          row.insert(QStringLiteral("source_mnemonic"),
                     firstMatch->sourceMnemonic.left(ws::kMaxTextLength));
          row.insert(QStringLiteral("unit"), firstMatch->unit.left(ws::kMaxTextLength));
          row.insert(QStringLiteral("sample_count"), firstMatch->depths.size());
        } else {
          row.insert(QStringLiteral("source_mnemonic"), QJsonValue::Null);
          row.insert(QStringLiteral("unit"), QJsonValue::Null);
          row.insert(QStringLiteral("sample_count"), 0);
        }
        row.insert(QStringLiteral("provenance_status"),
                   QStringLiteral("display_snapshot_unverified"));
        page.items.append(row);
        ++seen;
      }
      if (page.hasMore || page.scanBudgetHit)
        break;
    }
    if (page.hasMore || page.scanBudgetHit)
      break;
  }
  page.scanned = scanned;
  page.meta.insert(QStringLiteral("scanned_count"), scanned);
  page.meta.insert(QStringLiteral("scan_budget_hit"), page.scanBudgetHit);
  return page;
}

} // namespace wellsectionui
