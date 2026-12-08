// 层：视图
#include "stratigraphypage.h"
#include "stratigraphysectionview.h"
#include "../../workflow/stratigraphysectionlinks.h"
#include "../../workflow/stratigraphyworkflow.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QJsonDocument>
#include <QMenu>
#include <QSet>
#include <QSignalBlocker>
#include <QTimer>
#include <algorithm>
#include <cmath>

void StratigraphyPage::wireSectionLinks() {
 if (!m_section) return;
 const auto snap = [this](qlonglong well, double md, QString *objectId) -> double {
  double best = md;
  QString bestId;
  double bestDist = qQNaN();
  for (const auto &row : m_workflow->rows()) {
   if (row.wellId == well && !row.cycle) {
    const double dist = std::abs(row.top - md);
    if (!std::isfinite(bestDist) || dist < bestDist) {
     bestDist = dist;
     best = row.top;
     bestId = row.id;
    }
   }
  }
  const double pxPerM = std::max(0.02, m_section->pxPerMeter());
  const double tolerance = 4.0 / pxPerM;
  if (!bestId.isEmpty() && bestDist <= tolerance) {
   *objectId = bestId;
   return best;
  }
  objectId->clear();
  return md;
 };
 connect(m_section, &StratigraphySectionView::manualLinkDragged, this,
         [this, snap](qlonglong lw, double ld, qlonglong rw, double rd) {
  QString leftObject, rightObject;
  const double leftDepth = snap(lw, ld, &leftObject);
  const double rightDepth = snap(rw, rd, &rightObject);
  m_workflow->addManualLink(lw, leftObject, leftDepth, rw, rightObject, rightDepth);
 });
 connect(m_section, &StratigraphySectionView::linkBendDragged, this,
         [this](const QString &linkId, double offset) {
  m_workflow->setLinkControlOffset(linkId, offset);
 });
 connect(m_section, &StratigraphySectionView::linkMenuRequested, this,
         [this](const QString &linkId, double controlOffset, const QPoint &globalPos) {
  QMenu menu(this);
  QAction *confirm = m_workflow->canConfirmLink(linkId)
      ? menu.addAction(tr("确认并采用为人工连线"))
      : nullptr;
  auto *remove = menu.addAction(tr("删除连接"));
  QAction *reset = nullptr;
  if (std::abs(controlOffset) > 1e-9)
   reset = menu.addAction(tr("重置弯折"));
  auto *chosen = menu.exec(globalPos);
  if (confirm && chosen == confirm) m_workflow->confirmLink(linkId);
  else if (chosen == remove) m_workflow->removeLink(linkId);
  else if (reset && chosen == reset) m_workflow->setLinkControlOffset(linkId, 0.0);
 });
}

void StratigraphyPage::refreshPreview() {
 if (!m_section) return;
 const bool replaced = m_reloadPreview;
 const auto previousRange = m_section->displayDepthRange();
 if (replaced) {
  m_reloadPreview = false;
  QVector<StratigraphySectionView::WellInput> inputs;
  QStringList allMnemonics;
  QSet<QString> seenMnemonics;
  QStringList previewWarnings;
  const QStringList requested = m_section->templateMnemonics();
  for (const qlonglong wellId : m_workflow->documentWellIds()) {
   StratigraphySectionView::WellInput input;
   input.wellId = wellId;
   QStringList wellMnemonics;
   QString error;
   bool baseLoaded = true;
   if (!m_workflow->previewSectionWell(wellId, requested, &input.baseWell,
           &input.referenceTops, &wellMnemonics, &error, &baseLoaded)) {
    setStatus(tr("井道预览装载失败：%1").arg(error));
    continue;
   }
   // #827：基础模型失败但解释版本还有派生曲线时，装载返回 true；必须显式提示，
   // 否则用户只看到「少了几条道」的正常界面。
   if (!baseLoaded) {
    const QString name = input.baseWell.name.isEmpty()
        ? QString::number(wellId)
        : input.baseWell.name;
    previewWarnings << tr("井道 %1：基础模型读取失败（%2），当前仅显示解释派生曲线。")
                           .arg(name, error);
   }
   for (const QString &m : wellMnemonics) {
    const QString upper = m.toUpper();
    if (!seenMnemonics.contains(upper)) {
     seenMnemonics.insert(upper);
     allMnemonics.append(m);
    }
   }
   inputs.append(std::move(input));
  }
  allMnemonics.sort(Qt::CaseInsensitive);
  m_section->setBaseWells(inputs, allMnemonics);
  if (!previewWarnings.isEmpty())
   setStatus(previewWarnings.join(QStringLiteral("\n")));
 }

 const auto rows = m_workflow->rows();
 QHash<qlonglong, QHash<QString, int>> names;
 QHash<qlonglong, QVector<double>> l3MdsByWell;
 QHash<qlonglong, QVector<double>> l4MdsByWell;
 for (const auto &row : rows) {
  if (!row.cycle) {
   ++names[row.wellId][row.name];
  } else if (row.level == QLatin1String("3")) {
   l3MdsByWell[row.wellId] << row.top << row.bottom;
  } else if (row.level == QLatin1String("4")) {
   l4MdsByWell[row.wellId] << row.top << row.bottom;
  }
 }
 const auto matchesAnyMd = [](const QVector<double> &mds, double md) {
  for (double v : mds)
   if (std::isfinite(v) && std::abs(v - md) <= 0.15)
    return true;
  return false;
 };

 QHash<qlonglong, QVector<StratigraphySectionView::BoundaryMarker>> byWell;
 QHash<qlonglong, QVector<wellsection::CycleSegment>> cyclesByWell;
 for (const auto &row : rows) {
  if (row.cycle) {
   cyclesByWell[row.wellId].append(
       {row.id, row.name, row.level.toInt(), row.direction, row.top, row.bottom,
        row.source, row.status, row.segment});
   continue;
  }
  const bool regional = row.role == QLatin1String("T70") ||
                        row.role == QLatin1String("T72") ||
                        row.role == QLatin1String("T73") ||
                        row.role == QLatin1String("T80");
  const QString label = regional
      ? row.role
      : (names.value(row.wellId).value(row.name) > 1
             ? row.name + QStringLiteral(" [%1]").arg(row.id)
             : row.name);
  const bool isCandidate = row.role.startsWith(QLatin1String("candidate:"));
  const bool isL4Only = !regional && !isCandidate &&
                        matchesAnyMd(l4MdsByWell.value(row.wellId), row.top) &&
                        !matchesAnyMd(l3MdsByWell.value(row.wellId), row.top);
  byWell[row.wellId].append({row.id, label, row.top, isCandidate, isL4Only});
 }

 QHash<qlonglong, QVector<wellsection::Curve>> derivedByWell;
 for (const auto &track : m_workflow->tracks()) {
  derivedByWell[track.wellId].append(
      {track.mnemonic, track.mnemonic, QString(), track.depths, track.values});
 }

 QVector<StratigraphySectionView::CorrelationLinkSet> sets;
 for (int i = 0; i + 1 < m_section->wellCount(); ++i) {
  const qlonglong lw = m_section->wellIdAt(i);
  const qlonglong rw = m_section->wellIdAt(i + 1);
  if (!lw || !rw) continue;
  const auto resolved = m_workflow->sectionLinksForPair(lw, rw);
  if (resolved.empty()) continue;
  StratigraphySectionView::CorrelationLinkSet set;
  set.leftWellId = lw;
  set.rightWellId = rw;
  for (const auto &link : resolved) {
   StratigraphySectionView::CorrelationLink item;
   item.leftMd = link.leftMd;
   item.rightMd = link.rightMd;
   item.name = link.name;
   item.status = link.status;
   item.source = link.source;
   item.level = link.level;
   item.controlOffset = link.controlOffset;
   item.dangling = link.dangling;
   item.linkId = link.linkId;
   item.leftBottomMd = link.leftBottomMd;
   item.rightBottomMd = link.rightBottomMd;
   item.direction = link.direction;
   item.score = link.score;
   item.conflict = link.conflict;
   item.reviewReason = link.reviewReason;
   set.links.append(std::move(item));
  }
  sets.append(std::move(set));
 }

 m_section->updateDerivedCurves(derivedByWell);
 m_section->setBoundaries(byWell);
 m_section->setCycles(cyclesByWell);
 m_section->setCorrelationLinkSets(sets);
 m_section->setEditable(m_workflow->canEdit());
 m_section->setDatumMarker(m_flatten->currentData().toString());

 if (replaced) {
  QTimer::singleShot(0, this, [this] {
   const auto view = QJsonDocument::fromJson(m_workflow->viewStateJson().toUtf8()).object();
   if (view["top"].isDouble() && view["bottom"].toDouble() > view["top"].toDouble())
    m_section->setDisplayDepthRange(view["top"].toDouble(), view["bottom"].toDouble());
   else
    fitFormation();
  });
 } else {
  m_section->setDisplayDepthRange(previousRange.first, previousRange.second);
 }
 const auto range = m_section->displayDepthRange();
 const QSignalBlocker bTop(m_rangeTop);
 const QSignalBlocker bBot(m_rangeBottom);
 m_rangeTop->setValue(range.first);
 m_rangeBottom->setValue(range.second);
}
