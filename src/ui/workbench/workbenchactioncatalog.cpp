// 层：视图
// workbenchactioncatalog.cpp — 见 workbenchactioncatalog.h（C-W1 单份动作描述）。
#include "workbenchactioncatalog.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>
#include <QStringList>

namespace paleo::workbenchcmd
{
namespace
{
// 翻译上下文固定 PaleoMainWindow，与迁出前主窗 tr 一致。
class CatalogText { Q_DECLARE_TR_FUNCTIONS(PaleoMainWindow) };

const char *const kTaskQueued = QT_TRANSLATE_NOOP(
    "PaleoMainWindow", "任务已提交，进度和取消操作见任务中心；完成后显示结果。");
const char *const kEvidenceUpdated = QT_TRANSLATE_NOOP(
    "PaleoMainWindow", "解释证据已更新，可撤销；保存图件版本后持久化。");
const char *const kCompareOpened = QT_TRANSLATE_NOOP(
    "PaleoMainWindow", "已打开证据联动面板；可选择参考图件、添加并排视图，并开关范围与光标联动。");
// 空串 = 共享默认文案。nullptr 留给运行时或流程自有。
const char *const kSharedDefault = "";

const char *const kRuntimeIds[] = {
    "save", "newMap", "copy", "polygonize", "pinFaciesLevel", "consistency", "delete",
};

bool isRuntimeAction(const char *id)
{
    for (const char *item : kRuntimeIds)
        if (QLatin1String(item) == QLatin1String(id))
            return true;
    return false;
}

QString runtimeSuccess(const ActionSpec &spec, const SuccessFacts &facts)
{
    const auto id = QLatin1String(spec.id);
    if (id == QLatin1String("save"))
        return CatalogText::tr("画布编辑已保存，当前成果版本为 v%1。").arg(facts.versionNumber);
    if (id == QLatin1String("newMap") || id == QLatin1String("copy"))
        return facts.paintFacies
                   ? CatalogText::tr("左键逐点绘制相面，右键闭合。未选目标微相时，闭合后选择。")
                   : QString();
    if (id == QLatin1String("polygonize"))
        return facts.polygonizeBusy
                   ? CatalogText::tr("相栅格转相面已在后台执行，进度见底栏任务中心；完成后自动登记并显示在对应地层组。")
                   : CatalogText::tr("相栅格已转为相面。");
    if (id == QLatin1String("pinFaciesLevel"))
        return facts.pinMode == QLatin1String("auto")
                   ? CatalogText::tr("已解除相显示层级固定，恢复跟随图层。")
                   : CatalogText::tr("已固定相显示层级：%1。").arg(facts.pinTitle);
    if (id == QLatin1String("consistency"))
        return facts.consistencyQueued
                   ? CatalogText::tr("任务已提交，进度和取消操作见任务中心；完成后显示结果。")
                   : CatalogText::tr("已生成地震相与测井相一致性报告并留档；双击逐井行可在画布定位。");
    if (id == QLatin1String("delete"))
        return facts.declarationOnly
                   ? CatalogText::tr("已从工程移除未登记图件，原始文件已保留。")
                   : CatalogText::tr("已删除图件及版本记录，受管文件正在后台清理。");
    return {};
}

// 唯一事实表。副作用与能力位依据 mappingworkbenchcommandcontroller.cpp 各分支
// 的实际使用逐条核对（族名不推断只读性——predict/recompute 等查询族动作按
// 实际产出记 Mutating）。成功文案与登记同表。
const ActionSpec kActions[] = {
    // ---- EditFlow（runMappingEditFlow：分支自行 notify 收尾）----
    {"captureEditEvidence", Family::EditFlow, Effect::Read, Outcome::FlowOwned, kNone, nullptr},
    {"setEditEvidence", Family::EditFlow, Effect::Mutating, Outcome::FlowOwned, kNone, nullptr},
    {"clearEditEvidence", Family::EditFlow, Effect::Mutating, Outcome::FlowOwned, kNone, nullptr},
    {"setAutoExplain", Family::EditFlow, Effect::Read, Outcome::FlowOwned, kNone, nullptr},
    {"adoptEditExplanation", Family::EditFlow, Effect::Mutating, Outcome::FlowOwned, kNone, nullptr},
    {"generateEditExplanation", Family::EditFlow, Effect::Read, Outcome::FlowOwned, kNone, nullptr},
    {"cancelEditExplanation", Family::EditFlow, Effect::Read, Outcome::FlowOwned, kNone, nullptr},
    {"checkTopology", Family::EditFlow, Effect::Read, Outcome::FlowOwned, kNone, nullptr},
    // 导出把成果写出工程之外，不改工程数据：只读工程放行（浏览/查询契约）。
    {"exportVector", Family::EditFlow, Effect::Read, Outcome::FlowOwned, kNone, nullptr},
    {"exportMap", Family::EditFlow, Effect::Read, Outcome::FlowOwned,
     kLayerService | kCanvas | kNavExportMap, nullptr},

    // ---- Query（runWorkbenchQueryFamily）----
    {"predict", Family::Query, Effect::Mutating, Outcome::Queued, kNone,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "预测已在后台执行，进度见底栏任务中心；完成后自动登记并显示图件。")},
    {"clusterWellAssignment", Family::Query, Effect::Mutating, Outcome::Standard, kNone, kSharedDefault},
    {"clusterManualAssignment", Family::Query, Effect::Mutating, Outcome::Standard, kLayerService | kShow, kSharedDefault},
    // 打开属性表面需要导航回调：缺了只开图层不显表，成功文案会失真——按必需依赖拒绝。
    {"wellattributes", Family::Query, Effect::Mutating, Outcome::Standard, kNavTable,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已打开测井矢量属性表；保存后更新井道与单因素输入。")},
    {"wellformations", Family::Query, Effect::Mutating, Outcome::Standard, kNavTable,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已打开分层沉积相属性表；每口井每个地层单元（组/段）一行。解释微相用于维护当前解释，预测微相保留模型结果；厚度、占比和覆盖率来自相段汇总，直接改名不重算。")},
    // 请求取消已在运行的预测：只读契约明确放行。
    {"cancel", Family::Query, Effect::Read, Outcome::Standard, kNone,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已请求取消预测。")},
    {"show", Family::Query, Effect::Read, Outcome::Standard, kShow,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已在画布显示并定位选中图件。")},
    {"overlaySourceSinkRef", Family::Query, Effect::Read, Outcome::Standard, kLayerService,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已将源汇系统以只读参考图层叠加至当前地图。")},
    {"graph", Family::Query, Effect::Read, Outcome::Standard, kNavGraph, kSharedDefault},
    {"catalog", Family::Query, Effect::Read, Outcome::Standard, kNavCatalog,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已在数据管理中定位图件的保存版本和来源谱系。")},
    {"reverseQuery", Family::Query, Effect::Read, Outcome::Standard, kNone, kSharedDefault},
    {"impactAnalysis", Family::Query, Effect::Mutating, Outcome::Queued, kNone,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "影响分析已在后台执行，进度见任务中心；完成后状态栏提示结果。")},
    {"compareRecompute", Family::Query, Effect::Mutating, Outcome::Queued, kNone,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "重算对比已在后台执行，进度见任务中心；完成后状态栏提示结果。")},
    {"recompute", Family::Query, Effect::Mutating, Outcome::Detailed, kImpact, nullptr},

    // ---- Edit（runWorkbenchEditFamily）----
    {"labels", Family::Edit, Effect::Mutating, Outcome::Standard, kNone,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "选中图件的标注已更新。")},
    // 井道面板打开是导航（不写数据）。
    {"welltracks", Family::Edit, Effect::Read, Outcome::Standard, kOpenWells,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "已打开井道与预测相修订面板。")},
    {"selectHierarchy", Family::Edit, Effect::Mutating, Outcome::Standard, kNone, kSharedDefault},
    {"displayLevel", Family::Edit, Effect::Mutating, Outcome::Standard, kNone,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "相图显示层级、标注与图例已更新。")},
    {"pinFaciesLevel", Family::Edit, Effect::Mutating, Outcome::Standard, kNone, nullptr},
    {"featureDisplayLevel", Family::Edit, Effect::Mutating, Outcome::Standard, kBeginEdit, kSharedDefault},
    {"addEvidence", Family::Edit, Effect::Mutating, Outcome::Standard, kBeginEdit, kEvidenceUpdated},
    {"removeEvidence", Family::Edit, Effect::Mutating, Outcome::Standard, kBeginEdit, kEvidenceUpdated},
    {"updateEvidence", Family::Edit, Effect::Mutating, Outcome::Standard, kBeginEdit, kSharedDefault},
    {"verifyEvidence", Family::Edit, Effect::Mutating, Outcome::Standard, kBeginEdit, kSharedDefault},
    {"reviewInterpretation", Family::Edit, Effect::Mutating, Outcome::Standard, kBeginEdit, kSharedDefault},
    {"assignFacies", Family::Edit, Effect::Mutating, Outcome::Standard, kLayerService | kBeginEdit,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "选中要素的相类别已更新，请保存编辑以登记新版本。")},
    {"referencePanel", Family::Edit, Effect::Read, Outcome::Standard, kCompare, kCompareOpened},
    {"references", Family::Edit, Effect::Read, Outcome::Standard, kCompare, kCompareOpened},
    {"compare", Family::Edit, Effect::Read, Outcome::Standard, kCompare, kCompareOpened},
    {"consistency", Family::Edit, Effect::Mutating, Outcome::Queued, kNone, nullptr},
    {"polygonize", Family::Edit, Effect::Mutating, Outcome::Queued, kNone, nullptr},
    {"resumeEdit", Family::Edit, Effect::Mutating, Outcome::Standard, kShow | kBeginEdit, kSharedDefault},
    {"copy", Family::Edit, Effect::Mutating, Outcome::Standard, kNone, nullptr},
    {"save", Family::Edit, Effect::Mutating, Outcome::Standard, kLayerService, nullptr},

    // ---- Lifecycle（runWorkbenchLifecycleFamily）----
    {"newMap", Family::Lifecycle, Effect::Mutating, Outcome::Standard, kShow | kBeginEdit, nullptr},
    {"delete", Family::Lifecycle, Effect::Mutating, Outcome::Removal,
     kCanvas | kWellPanel | kWellDock | kLegend | kShownHistory, nullptr},
    {"import", Family::Lifecycle, Effect::Mutating, Outcome::Standard, kNone, kSharedDefault},
    {"draw", Family::Lifecycle, Effect::Mutating, Outcome::Standard, kConstraintPage,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "请在画布逐点绘制约束线，右键结束，Esc 取消。")},
    {"factor", Family::Lifecycle, Effect::Mutating, Outcome::Queued, kNone, kTaskQueued},
    {"contours", Family::Lifecycle, Effect::Mutating, Outcome::Queued, kNone, kTaskQueued},
    {"compose", Family::Lifecycle, Effect::Mutating, Outcome::Queued, kNone, kTaskQueued},
    {"schema", Family::Lifecycle, Effect::Mutating, Outcome::Standard, kCanvas | kLegend,
     QT_TRANSLATE_NOOP("PaleoMainWindow", "当前层位相分类已保存，已有图件保留原分类。")},
};

const unsigned kKnownCaps = kCanvas | kLayerService | kConstraintPage | kWellPanel |
                            kWellDock | kImpact | kShownHistory | kShow | kCompare |
                            kLegend | kOpenWells | kBeginEdit | kNavTable | kNavGraph |
                            kNavCatalog | kNavExportMap;

struct CapName
{
    unsigned cap;
    const char *name;
};
const CapName kCapNames[] = {
    {kCanvas, QT_TRANSLATE_NOOP("PaleoMainWindow", "画布控制器")},
    {kLayerService, QT_TRANSLATE_NOOP("PaleoMainWindow", "图层服务")},
    {kConstraintPage, QT_TRANSLATE_NOOP("PaleoMainWindow", "约束编图页")},
    {kWellPanel, QT_TRANSLATE_NOOP("PaleoMainWindow", "测井预测修订面板")},
    {kWellDock, QT_TRANSLATE_NOOP("PaleoMainWindow", "测井预测窗口")},
    {kImpact, QT_TRANSLATE_NOOP("PaleoMainWindow", "影响分析反馈")},
    {kShownHistory, QT_TRANSLATE_NOOP("PaleoMainWindow", "已显示图件登记")},
    {kShow, QT_TRANSLATE_NOOP("PaleoMainWindow", "图件显示入口")},
    {kCompare, QT_TRANSLATE_NOOP("PaleoMainWindow", "证据参考入口")},
    {kLegend, QT_TRANSLATE_NOOP("PaleoMainWindow", "图例刷新入口")},
    {kOpenWells, QT_TRANSLATE_NOOP("PaleoMainWindow", "井道面板入口")},
    {kBeginEdit, QT_TRANSLATE_NOOP("PaleoMainWindow", "编辑会话入口")},
    {kNavTable, QT_TRANSLATE_NOOP("PaleoMainWindow", "属性表导航")},
    {kNavGraph, QT_TRANSLATE_NOOP("PaleoMainWindow", "图谱导航")},
    {kNavCatalog, QT_TRANSLATE_NOOP("PaleoMainWindow", "数据管理导航")},
    {kNavExportMap, QT_TRANSLATE_NOOP("PaleoMainWindow", "图件输出入口")},
};

const QHash<QString, const ActionSpec *> &index()
{
    static const QHash<QString, const ActionSpec *> lookup = [] {
        QHash<QString, const ActionSpec *> hash;
        for (const auto &spec : catalog())
            hash.insert(QString::fromLatin1(spec.id), &spec);
        return hash;
    }();
    return lookup;
}
} // namespace

const QVector<ActionSpec> &catalog()
{
    static const QVector<ActionSpec> actions = [] {
        QVector<ActionSpec> out;
        const int count = int(sizeof(kActions) / sizeof(kActions[0]));
        out.reserve(count);
        for (int i = 0; i < count; ++i)
            out.append(kActions[i]);
        return out;
    }();
    return actions;
}

const ActionSpec *find(const QString &action) { return index().value(action, nullptr); }

QString missingCapsReason(unsigned caps)
{
    QStringList missing;
    for (const auto &entry : kCapNames)
        if (caps & entry.cap)
            missing << QCoreApplication::translate("PaleoMainWindow", entry.name);
    return missing.join(QStringLiteral("、"));
}

QString successMessage(const ActionSpec &spec, const SuccessFacts &facts)
{
    if (!facts.ok)
        return facts.error.isEmpty() ? CatalogText::tr("操作未完成，请检查输入。") : facts.error;
    if (!facts.statusDetail.isEmpty())
        return facts.statusDetail;
    if (const QString runtime = runtimeSuccess(spec, facts); !runtime.isEmpty())
        return runtime;
    if (spec.success && spec.success[0] != '\0')
        return QCoreApplication::translate("PaleoMainWindow", spec.success);
    return CatalogText::tr("操作完成，图件与版本已更新。");
}

QStringList catalogIntegrity()
{
    QStringList problems;
    QSet<QString> seen;
    for (const auto &spec : catalog())
    {
        const QString id = QString::fromLatin1(spec.id);
        if (id.isEmpty() || seen.contains(id))
            problems << QStringLiteral("动作 id 重复或为空：%1").arg(id);
        seen.insert(id);
        if (spec.family != Family::EditFlow && spec.family != Family::Query &&
            spec.family != Family::Edit && spec.family != Family::Lifecycle)
            problems << QStringLiteral("%1：未知处理族").arg(id);
        if (spec.effect != Effect::Read && spec.effect != Effect::Mutating)
            problems << QStringLiteral("%1：未知副作用分类").arg(id);
        if (spec.outcome != Outcome::Standard && spec.outcome != Outcome::Queued &&
            spec.outcome != Outcome::Detailed && spec.outcome != Outcome::Removal &&
            spec.outcome != Outcome::FlowOwned)
            problems << QStringLiteral("%1：未知结果策略").arg(id);
        if (spec.caps & ~kKnownCaps)
            problems << QStringLiteral("%1：未知能力位").arg(id);
        const bool owned = spec.outcome == Outcome::FlowOwned || spec.outcome == Outcome::Detailed;
        if (owned || isRuntimeAction(spec.id))
        {
            if (spec.success)
                problems << QStringLiteral("%1：成功文案由流程或运行时产生，目录必须留空").arg(id);
        }
        else if (!spec.success)
            problems << QStringLiteral("%1：缺少成功文案").arg(id);
    }
    return problems;
}

} // namespace paleo::workbenchcmd
