// 层：视图
#include "intervaleditor.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLineEdit>
#include "ui/common/layouthelpers.h"
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace WellComposite
{

namespace IntervalEditor
{

QVector<LithologyInterval> sortedByDepth(const QVector<LithologyInterval> &intervals)
{
  auto sorted = intervals;
  std::sort(sorted.begin(), sorted.end(),
            [](const LithologyInterval &a, const LithologyInterval &b) {
              return a.topDepth < b.topDepth;
            });
  return sorted;
}

QVector<FaciesInterval> sortedFaciesByDepth(const QVector<FaciesInterval> &intervals)
{
  auto sorted = intervals;
  std::sort(sorted.begin(), sorted.end(),
            [](const FaciesInterval &a, const FaciesInterval &b) {
              return a.topDepth < b.topDepth;
            });
  return sorted;
}

QVector<LithologyInterval> mergeAdjacent(const QVector<LithologyInterval> &intervals, int *mergedPairs)
{
  if (mergedPairs)
    *mergedPairs = 0;
  const auto sorted = sortedByDepth(intervals);
  QVector<LithologyInterval> merged;
  for (const auto &li : sorted)
  {
    if (!merged.isEmpty() && merged.last().lithoName == li.lithoName &&
        std::abs(merged.last().bottomDepth - li.topDepth) < 1e-3)
    {
      merged.last().bottomDepth = std::max(merged.last().bottomDepth, li.bottomDepth);
      if (mergedPairs)
        ++(*mergedPairs);
    }
    else
    {
      merged << li;
    }
  }
  return merged;
}

QVector<LithologyInterval> splitAt(const QVector<LithologyInterval> &intervals, int index,
                                   double atDepth, bool *ok)
{
  if (ok)
    *ok = false;
  if (index < 0 || index >= intervals.size())
    return intervals;
  const auto &src = intervals.at(index);
  if (atDepth <= src.topDepth + 1e-3 || atDepth >= src.bottomDepth - 1e-3)
    return intervals;

  auto out = intervals;
  LithologyInterval upper = src;
  upper.bottomDepth = static_cast<float>(atDepth);
  LithologyInterval lower = src;
  lower.topDepth = static_cast<float>(atDepth);
  out[index] = upper;
  out.insert(index + 1, lower);
  if (ok)
    *ok = true;
  return out;
}

QStringList validateLithoIntervals(const QVector<LithologyInterval> &intervals)
{
  QStringList issues;
  for (int i = 0; i < intervals.size(); ++i)
  {
    const auto &li = intervals.at(i);
    if (li.bottomDepth <= li.topDepth)
      issues << QStringLiteral("第 %1 段「%2」：底深 %3 ≤ 顶深 %4")
                    .arg(QString::number(i + 1), li.lithoName,
                         QString::number(li.bottomDepth, 'f', 1),
                         QString::number(li.topDepth, 'f', 1));
    if (li.lithoName.trimmed().isEmpty())
      issues << QStringLiteral("第 %1 段：岩性名为空").arg(QString::number(i + 1));
  }
  // 重叠检查（排序后相邻比较）
  const auto sorted = sortedByDepth(intervals);
  for (int i = 1; i < sorted.size(); ++i)
  {
    if (sorted.at(i).topDepth < sorted.at(i - 1).bottomDepth - 1e-3)
      issues << QStringLiteral("「%1」与「%2」深度重叠 [%3 ~ %4]")
                    .arg(sorted.at(i - 1).lithoName, sorted.at(i).lithoName,
                         QString::number(sorted.at(i).topDepth, 'f', 1),
                         QString::number(sorted.at(i - 1).bottomDepth, 'f', 1));
  }
  return issues;
}

QVector<FaciesIssue> validateFaciesIntervals(const QVector<FaciesInterval> &intervals)
{
  QVector<FaciesIssue> issues;
  for (int i = 0; i < intervals.size(); ++i)
  {
    const auto &fi = intervals.at(i);
    if (fi.bottomDepth <= fi.topDepth)
      issues << FaciesIssue{i, QStringLiteral("底深 ≤ 顶深")};
    // 三级联动：微相存在则亚相、相都必须存在（微相⊂亚相⊂相）
    if (!fi.microFacies.isEmpty())
    {
      if (fi.subFacies.isEmpty())
        issues << FaciesIssue{i, QStringLiteral("微相「%1」缺少亚相归属").arg(fi.microFacies)};
      if (fi.majorFacies.isEmpty())
        issues << FaciesIssue{i, QStringLiteral("微相「%1」缺少相归属").arg(fi.microFacies)};
    }
    if (!fi.subFacies.isEmpty() && fi.majorFacies.isEmpty())
      issues << FaciesIssue{i, QStringLiteral("亚相「%1」缺少相归属").arg(fi.subFacies)};
  }

  // 嵌套校验：以亚相区间为骨架，微相区间必须完整落在同名亚相区间内。
  // 纯亚相段（microFacies 为空）存在时按其判定包含；否则同名区间本身即骨架
  //（可能嵌套/切片），只禁止与其它同名区间部分交叠（越界）。自身不参与包含
  // 判定——旧实现连 micro 自身一起遍历，条件恒成立导致越界永不报。
  const auto sorted = sortedFaciesByDepth(intervals);
  const auto contains = [](const FaciesInterval &outer, const FaciesInterval &inner) {
    return outer.topDepth <= inner.topDepth + 1e-3 &&
           outer.bottomDepth >= inner.bottomDepth - 1e-3;
  };
  for (int m = 0; m < sorted.size(); ++m)
  {
    const auto &micro = sorted.at(m);
    if (micro.subFacies.isEmpty() || micro.microFacies.isEmpty())
      continue;
    bool hasPureSub = false;
    bool nested = false;
    for (int s = 0; s < sorted.size(); ++s)
    {
      if (s == m)
        continue;
      const auto &sub = sorted.at(s);
      if (sub.subFacies != micro.subFacies || !sub.microFacies.isEmpty())
        continue;
      hasPureSub = true;
      if (contains(sub, micro))
      {
        nested = true;
        break;
      }
    }
    if (!hasPureSub)
    {
      nested = true;
      for (int s = 0; s < sorted.size(); ++s)
      {
        if (s == m)
          continue;
        const auto &sub = sorted.at(s);
        if (sub.subFacies != micro.subFacies)
          continue;
        const bool overlap = sub.topDepth < micro.bottomDepth - 1e-3 &&
                             micro.topDepth < sub.bottomDepth - 1e-3;
        if (overlap && !contains(sub, micro) && !contains(micro, sub))
        {
          nested = false;
          break;
        }
      }
    }
    if (!nested)
    {
      issues << FaciesIssue{m, QStringLiteral("微相「%1」[%2~%3] 越出亚相「%4」区间")
                                 .arg(micro.microFacies, QString::number(micro.topDepth, 'f', 1),
                                      QString::number(micro.bottomDepth, 'f', 1), micro.subFacies)};
    }
  }
  return issues;
}

} // namespace IntervalEditor

// ----------------------------------------------------------------------------
// D3.4 LithoIntervalDialog
// ----------------------------------------------------------------------------
LithoIntervalDialog::LithoIntervalDialog(const LithologyInterval &initial, double minDepth,
                                         double maxDepth, QWidget *parent)
  : PaleoDialog(parent), m_initial(initial), m_result(initial), m_minDepth(minDepth), m_maxDepth(maxDepth)
{
  setObjectName(QStringLiteral("wellCompositeLithoDialog"));
  setHeaderTitle(tr("编辑岩性区间"));
  setModeBadge(tr("编辑模式"), NoticeKind::Info);

  auto *root = contentLayout();
  auto *form = new QFormLayout();
  paleo::ui::configureFormLayout(form);

  m_nameEdit = new QLineEdit(initial.lithoName, this);
  form->addRow(tr("岩性名:"), m_nameEdit);

  m_topSpin = new QDoubleSpinBox(this);
  m_topSpin->setRange(minDepth, maxDepth);
  m_topSpin->setDecimals(1);
  m_topSpin->setValue(initial.topDepth);
  form->addRow(tr("顶深 (m):"), m_topSpin);

  m_bottomSpin = new QDoubleSpinBox(this);
  m_bottomSpin->setRange(minDepth, maxDepth);
  m_bottomSpin->setDecimals(1);
  m_bottomSpin->setValue(initial.bottomDepth);
  form->addRow(tr("底深 (m):"), m_bottomSpin);

  m_noteEdit = new QLineEdit(initial.lithoCode, this);
  form->addRow(tr("备注:"), m_noteEdit);

  root->addLayout(form);

  setAcceptButton(tr("保存"));
  setRejectButton(tr("取消"));
}

void LithoIntervalDialog::accept()
{
  if (m_bottomSpin->value() <= m_topSpin->value())
    return; // 底 ≤ 顶：不接受（保持对话框打开）
  m_result = m_initial;
  m_result.lithoName = m_nameEdit->text().trimmed();
  m_result.topDepth = static_cast<float>(m_topSpin->value());
  m_result.bottomDepth = static_cast<float>(m_bottomSpin->value());
  m_result.lithoCode = m_noteEdit->text();
  QDialog::accept();
}

// ----------------------------------------------------------------------------
// D3.5 FaciesIntervalDialog
// ----------------------------------------------------------------------------
FaciesIntervalDialog::FaciesIntervalDialog(const FaciesInterval &initial, double minDepth,
                                           double maxDepth, QWidget *parent)
  : PaleoDialog(parent), m_initial(initial), m_result(initial), m_minDepth(minDepth), m_maxDepth(maxDepth)
{
  setObjectName(QStringLiteral("wellCompositeFaciesDialog"));
  setHeaderTitle(tr("编辑相区间"));
  setModeBadge(tr("编辑模式"), NoticeKind::Info);

  auto *root = contentLayout();
  auto *form = new QFormLayout();
  paleo::ui::configureFormLayout(form);

  m_majorEdit = new QLineEdit(initial.majorFacies, this);
  form->addRow(tr("相:"), m_majorEdit);
  m_subEdit = new QLineEdit(initial.subFacies, this);
  form->addRow(tr("亚相:"), m_subEdit);
  m_microEdit = new QLineEdit(initial.microFacies, this);
  form->addRow(tr("微相:"), m_microEdit);

  m_topSpin = new QDoubleSpinBox(this);
  m_topSpin->setRange(minDepth, maxDepth);
  m_topSpin->setDecimals(1);
  m_topSpin->setValue(initial.topDepth);
  form->addRow(tr("顶深 (m):"), m_topSpin);

  m_bottomSpin = new QDoubleSpinBox(this);
  m_bottomSpin->setRange(minDepth, maxDepth);
  m_bottomSpin->setDecimals(1);
  m_bottomSpin->setValue(initial.bottomDepth);
  form->addRow(tr("底深 (m):"), m_bottomSpin);

  root->addLayout(form);

  setAcceptButton(tr("保存"));
  setRejectButton(tr("取消"));
}

void FaciesIntervalDialog::accept()
{
  if (m_bottomSpin->value() <= m_topSpin->value())
    return;
  m_result = m_initial;
  m_result.majorFacies = m_majorEdit->text().trimmed();
  m_result.subFacies = m_subEdit->text().trimmed();
  m_result.microFacies = m_microEdit->text().trimmed();
  m_result.topDepth = static_cast<float>(m_topSpin->value());
  m_result.bottomDepth = static_cast<float>(m_bottomSpin->value());
  QDialog::accept();
}

} // namespace WellComposite
