// 层：数据
// io 角色：解析
#include "welllogtext_internal.h"
#include <QCoreApplication>

namespace WellLogText::Detail
{
bool parseXml(const QString &path, LasHeaderInfo &header, QList<LasCurve> &curves,
              QString *error, QList<LasIssue> *issues)
{
  QVector<Samples> sets;
  QSet<QString> names;
  QString detail, location;
  // 逐表试解析：只有确实带样本的表才把曲线名/井名提交进共享状态；空表头工作表
  //（综合柱状图常见）不得让后续表的名称/井名校验误报。
  bool pending = false;
  QString pendingError;
  QSet<QString> trialNames;
  LasHeaderInfo trialHeader;
  QList<LasIssue> trialIssues;
  Samples pendingSamples;
  const auto flush = [&]() {
    if (!pending) return;
    if (pendingError.isEmpty() && !pendingSamples.index.isEmpty()) {
      names = trialNames;
      header = trialHeader;
      sets.append(std::move(pendingSamples));
      if (issues) issues->append(trialIssues);
    }
    pending = false;
    pendingError.clear();
    trialIssues.clear();
    pendingSamples = Samples();
  };
  const auto workbook = paleo::io::streamSpreadsheetMlWorkbook(path,
      [&](const QString &label, const QStringList &headers, const QStringList &row, int line, bool isHeader) {
        if (isHeader) {
          flush();
          location.clear();
          if (!label.startsWith(QStringLiteral("测井曲线")) && !label.startsWith(QStringLiteral("离散曲线"))) return true;
          location = path + QStringLiteral(" [%1]").arg(label);
          pending = true;
          trialNames = names;
          trialHeader = header;
          trialIssues.clear();
          pendingSamples = Samples();
          // 表头校验失败先挂起：空表无样本时忽略，遇到数据行再整表失败。
          beginTable(location, {label, headers, {}, {}}, trialHeader, pendingSamples, trialNames, &pendingError, &trialIssues);
          return true;
        }
        if (!pending) return true;
        if (!pendingError.isEmpty()) {
          detail = pendingError;
          if (issues) issues->append(trialIssues);
          pending = false;
          return false;
        }
        if (!appendSample(location, headers, row, line, trialHeader, pendingSamples, &detail, &trialIssues)) {
          if (issues) issues->append(trialIssues);
          pending = false;
          return false;
        }
        return true;
      });
  flush();
  // F1-3：行/单元格级非致命 issue（含空工作表「没有表头行」）如实透传进
  // issues，不拒收整簿——与 WellComposite::parseComprehensiveWellXml 同口径；
  // 只有文件级失败（!workbook.ok）才整文件失败。
  if (!workbook.ok) {
    if (detail.isEmpty()) detail = workbook.error + workbook.issues.join(QLatin1Char('\n'));
    return fail(path, 0, detail, error, issues);
  }
  if (issues)
    for (const QString &message : workbook.issues)
      issues->append({LasIssue::Severity::Warning, LasIssue::Category::Format, 0, message});
  // Header-only discrete sheets are normal in exported comprehensive documents.
  // They contribute no samples; a workbook without any populated curve still fails.
  sets.removeIf([](const Samples &samples) { return samples.index.isEmpty(); });
  // Numeric storage is bounded separately from the XML byte and row budgets.
  // HXN's largest well has 373301 samples and 43 output columns (~16M doubles).
  return mergeSamples(path, sets, 24'000'000, header, curves, error, issues);
}
}
