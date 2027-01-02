// 层：视图
#include "fencewidget.h"

#include "catalog/datacatalog.h"
#include "linkage/selectioncontext.h"
#include "metadata/wellsectionstore.h"
#include "services/paleotask.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"
#include "wellsectiondialogs.h"
#include "workflow/wellsectionworkflow.h"

#include <QFontMetrics>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPen>
#include <QSet>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <QDebug>

#include <algorithm>
#include <cmath>

namespace {
// 预览剖面线色：数据符号色板（不进 UI token；纸面符号语义同 zoneColor）。
QVector<QColor> previewPalette()
{
    return {QColor(QStringLiteral("#1F77B4")), QColor(QStringLiteral("#D62728")),
            QColor(QStringLiteral("#2CA02C")), QColor(QStringLiteral("#9467BD")),
            QColor(QStringLiteral("#FF7F0E")), QColor(QStringLiteral("#8C564B"))};
}

// 连线改接：域类型 ↔ store 行类型（与主剖面保存同口径的转换）。
QVector<metadata::WellSectionLinkOverride>
toStoreOverrides(const QVector<wellsection::LinkOverride> &in) {
  QVector<metadata::WellSectionLinkOverride> out;
  out.reserve(in.size());
  for (const wellsection::LinkOverride &o : in)
    out.push_back({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}

QVector<wellsection::LinkOverride>
fromStoreOverrides(const QVector<metadata::WellSectionLinkOverride> &in) {
  QVector<wellsection::LinkOverride> out;
  out.reserve(in.size());
  for (const metadata::WellSectionLinkOverride &o : in)
    out.push_back({o.leftWellId, o.rightWellId, o.topName, o.connected});
  return out;
}

// 井网预览：井点 + 各剖面折线（按剖面取色）。交点井不用主色，改用色板
// 已有数据色并在井名前标「交点」。坐标系 = choices 井位归一到部件矩形（等比）。
class FencePreview : public QWidget
{
  public:
    explicit FencePreview(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(160);
        // #753：只读预览也要可被读屏报到——可聚焦（Tab 可到，键盘不改内容，
        // 不接键盘事件）+ 可访问名/描述说明它画什么。
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(tr("井网预览"));
        setAccessibleDescription(
            tr("栅状图井网预览：按井位坐标绘制各剖面条带的折线与交点井，"
               "无坐标井不参与绘制"));
    }
    void setModel(QVector<WellSectionPanel::WellChoice> choices,
                  QVector<QStringList> sections)
    {
        m_choices = std::move(choices);
        m_sections = std::move(sections);
        // #561：paintEvent 逐井 choiceById 由 O(段×线×井)/帧的线性扫改为
        // 哈希查——井集只在 setModel 变更，此处重建即失效策略（首井胜出，
        // 与原线性扫同语义）。指针指向 m_choices 元素，setModel 外无人改写。
        m_choicesById.clear();
        m_choicesById.reserve(m_choices.size());
        for (const auto &c : m_choices)
            if (!m_choicesById.contains(c.id))
                m_choicesById.insert(c.id, &c);
        update();
    }
    // 当前模型的剖面条井序（测试钩子：D.21 断言预览跟随权威态重喂）。
    const QVector<QStringList> &model() const { return m_sections; }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const auto &t = PaleoTheme::tokens();
        double minX = qQNaN(), minY = qQNaN(), maxX = qQNaN(), maxY = qQNaN();
        for (const auto &c : m_choices) {
            if (!c.hasCoordinates)
                continue;
            minX = std::isfinite(minX) ? qMin(minX, c.x) : c.x;
            minY = std::isfinite(minY) ? qMin(minY, c.y) : c.y;
            maxX = std::isfinite(maxX) ? qMax(maxX, c.x) : c.x;
            maxY = std::isfinite(maxY) ? qMax(maxY, c.y) : c.y;
        }
        p.setPen(QPen(t.textDisabled, 1));
        if (!std::isfinite(minX) || !std::isfinite(maxX) || maxX <= minX ||
            maxY <= minY) {
            p.drawText(rect(), Qt::AlignCenter, QObject::tr("井位坐标缺失"));
            return;
        }
        const double pad = 18.0;
        const double sx = (width() - 2 * pad) / (maxX - minX);
        const double sy = (height() - 2 * pad) / (maxY - minY);
        const double s = qMin(sx, sy);
        const double ox = (width() - (maxX - minX) * s) * 0.5;
        const double oy = (height() - (maxY - minY) * s) * 0.5;
        const auto mapX = [&](double x) { return ox + (x - minX) * s; };
        const auto mapY = [&](double y) { return height() - oy - (y - minY) * s; };

        // 交点井集合。
        QSet<QString> dups;
        {
            QSet<QString> seen;
            for (const QStringList &ids : m_sections)
                for (const QString &id : ids)
                    (seen.contains(id) ? dups : seen).insert(id);
        }
        const auto palette = previewPalette();
        // 剖面折线：井序连线（同色成网，条带间不交叉由布点保证）。
        for (int i = 0; i < m_sections.size(); ++i) {
            QPen pen(palette.at(uint(i) % palette.size()).darker(120), 2.0);
            p.setPen(pen);
            QPointF prev;
            bool has = false;
            for (const QString &id : m_sections.at(i)) {
                const auto *c = choiceById(id);
                if (!c || !c->hasCoordinates || !std::isfinite(c->x) ||
                    !std::isfinite(c->y))
                    continue;
                const QPointF pt(mapX(c->x), mapY(c->y));
                if (has)
                    p.drawLine(prev, pt);
                prev = pt;
                has = true;
            }
        }
        // 井点与名字。
        QFont f = p.font();
        f.setPointSize(PaleoTheme::kLabelPt);
        p.setFont(f);
        for (const auto &c : m_choices) {
            if (!c.hasCoordinates)
                continue;
            const QPointF pt(mapX(c.x), mapY(c.y));
            const bool shared = dups.contains(c.id);
            // 交点井：色板第二色（数据符号，非 primary）+「交点」文字，不靠主色分类。
            const QColor mark = shared ? palette.at(1) : PaleoTheme::tokens().text;
            p.setPen(QPen(mark, shared ? 2.0 : 1.0));
            p.setBrush(QBrush(mark));
            p.drawEllipse(pt, shared ? 4.5 : 3.0, shared ? 4.5 : 3.0);
            const QString label =
                shared ? QObject::tr("交点 %1").arg(c.name) : c.name;
            p.setPen(PaleoTheme::tokens().textMuted);
            const QFontMetrics fm(p.font());
            const qreal th = fm.height();
            const qreal tw = fm.horizontalAdvance(label) + 2.0;
            qreal tx = pt.x() + 6.0;
            if (tx + tw > width() - 2.0)
                tx = qMax(2.0, pt.x() - 6.0 - tw);
            qreal ty = pt.y() - th * 0.5;
            if (ty < 1.0)
                ty = 1.0;
            else if (ty + th > height() - 1.0)
                ty = qMax(1.0, height() - 1.0 - th);
            p.drawText(QRectF(tx, ty, tw, th), Qt::AlignLeft | Qt::AlignVCenter,
                       label);
        }
    }

  private:
    const WellSectionPanel::WellChoice *choiceById(const QString &id) const
    {
        return m_choicesById.value(id, nullptr);
    }
    QVector<WellSectionPanel::WellChoice> m_choices;
    QHash<QString, const WellSectionPanel::WellChoice *> m_choicesById;
    QVector<QStringList> m_sections;
};
} // namespace

WellSectionFenceWidget::WellSectionFenceWidget(const Params &params,
                                               QWidget *parent)
    : QWidget(parent), m_params(params)
{
    setWindowTitle(tr("栅状图（连井剖面网）"));
    setObjectName(QStringLiteral("wellSectionFenceWidget"));

    // ---- 工具行 ----
    auto *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("wellSectionFenceToolBar"));
    PaleoTheme::applyThemedStyleSheet(bar, [] {
        const auto &t = PaleoTheme::tokens();
        return QStringLiteral(
                   "#wellSectionFenceToolBar { background: %1; border-bottom: "
                   "1px solid %2; }")
                   .arg(t.surfaceAlt.name(), t.border.name()) +
               PaleoTheme::toolButtonStyleSheet();
    });
    auto *barLay = new QHBoxLayout(bar);
    barLay->setContentsMargins(PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs / 2, PaleoTheme::tokens().spacingXs, PaleoTheme::tokens().spacingXs / 2);
    barLay->setSpacing(PaleoTheme::tokens().spacingXs);

    auto *autoLabel = new QLabel(tr("条带数"), bar);
    auto *autoSpin = new QSpinBox(bar);
    autoSpin->setObjectName(QStringLiteral("wellSectionFenceBands"));
    autoSpin->setRange(1, 8);
    autoSpin->setValue(2);
    auto *autoBtn = new QToolButton(bar);
    autoBtn->setObjectName(QStringLiteral("wellSectionFenceAutoButton"));
    autoBtn->setIcon(PaleoIcons::qgisTheme(
        QLatin1String("mActionElevationProfile.svg")));
    autoBtn->setIconSize(QSize(18, 18));
    autoBtn->setAutoRaise(true);
    autoBtn->setToolTip(tr("按井位自动布点（主轴条带 + 最小交叉走线）"));
    barLay->addWidget(autoLabel);
    barLay->addWidget(autoSpin);
    barLay->addWidget(autoBtn);
    barLay->addSpacing(PaleoTheme::tokens().spacingSm);
    m_addBtn = new QToolButton(bar);
    m_addBtn->setObjectName(QStringLiteral("wellSectionFenceAddButton"));
    m_addBtn->setIcon(PaleoIcons::qgisTheme(QLatin1String("mActionAdd.svg")));
    m_addBtn->setIconSize(QSize(18, 18));
    m_addBtn->setAutoRaise(true);
    m_addBtn->setToolTip(tr("手工添加一条剖面"));
    m_editBtn = new QToolButton(bar);
    m_editBtn->setObjectName(QStringLiteral("wellSectionFenceEditButton"));
    m_editBtn->setIcon(PaleoIcons::qgisTheme(QLatin1String("mActionOpenTable.svg")));
    m_editBtn->setIconSize(QSize(18, 18));
    m_editBtn->setAutoRaise(true);
    m_editBtn->setToolTip(tr("编辑当前剖面的井与顺序"));
    m_removeBtn = new QToolButton(bar);
    m_removeBtn->setObjectName(QStringLiteral("wellSectionFenceRemoveButton"));
    m_removeBtn->setIcon(
        PaleoIcons::qgisTheme(QLatin1String("mActionRemoveLayer.svg")));
    m_removeBtn->setIconSize(QSize(18, 18));
    m_removeBtn->setAutoRaise(true);
    m_removeBtn->setToolTip(tr("移除当前剖面"));
    barLay->addWidget(m_addBtn);
    barLay->addWidget(m_editBtn);
    barLay->addWidget(m_removeBtn);
    barLay->addStretch(1);
    m_hint = new QLabel(bar);
    m_hint->setObjectName(QStringLiteral("wellSectionFenceHint"));
    PaleoTheme::styleMutedCaption(m_hint);
    // 顶栏右侧长提示可收缩省略，不推宽顶栏；全文经 tooltip 可读。
    m_hint->setMinimumWidth(0);
    m_hint->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    barLay->addWidget(m_hint);

    // ---- 主体：左列表 + 中 tabs + 右预览 ----
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("wellSectionFenceList"));
    m_list->setMinimumWidth(120);  // #850：原 180
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("wellSectionFenceTabs"));
    m_tabs->setTabsClosable(false);
    m_preview = new FencePreview(this);
    m_preview->setObjectName(QStringLiteral("wellSectionFencePreview"));
    m_preview->setMinimumWidth(160);  // #850：原 220
    PaleoTheme::applyThemedStyleSheet(m_preview, [] {
        return QStringLiteral("#wellSectionFencePreview { background: %1; }")
            .arg(PaleoTheme::tokens().surface.name());
    });
    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(m_list, 0);
    body->addWidget(m_tabs, 1);
    body->addWidget(m_preview, 0);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(bar);
    lay->addLayout(body, 1);

    connect(autoBtn, &QToolButton::clicked, this,
            [this, autoSpin] { autoPlan(autoSpin->value()); });
    connect(m_addBtn, &QToolButton::clicked, this,
            [this] { addManualSection(); });
    connect(m_editBtn, &QToolButton::clicked, this, [this] {
        const int index = visibleSectionIndex();
        if (index < 0) {
            m_hint->setText(tr("没有当前剖面"));
            m_hint->setToolTip(m_hint->text());
            return;
        }
        editSectionWells(index);
    });
    connect(m_removeBtn, &QToolButton::clicked, this, [this] {
        const int index = visibleSectionIndex();
        if (index < 0) {
            m_hint->setText(tr("没有当前剖面"));
            m_hint->setToolTip(m_hint->text());
            return;
        }
        removeSection(index);
    });
    connect(m_list, &QListWidget::currentRowChanged, m_tabs,
            &QTabWidget::setCurrentIndex);
    connect(m_tabs, &QTabWidget::currentChanged, m_list,
            qOverload<int>(&QListWidget::setCurrentRow));

    loadFromStore();
    rebuild(/*persist=*/false);
    if (m_params.catalog) {
        // 多实例 FenceView 创建时只快照一次井选项；catalog 变更（新井/改名/
        // 坐标/时深）后按主窗同口径去抖重算，选井列表与预览随之刷新。
        auto *debounce = new QTimer(this);
        debounce->setSingleShot(true);
        debounce->setInterval(300);
        connect(m_params.catalog, &DataCatalog::changed, debounce,
                qOverload<>(&QTimer::start));
        connect(debounce, &QTimer::timeout, this,
                &WellSectionFenceWidget::refreshChoicesFromCatalog);
    }
}

QStringList WellSectionFenceWidget::sectionWellIds(int index) const
{
    return (index >= 0 && index < m_wellIds.size()) ? m_wellIds.at(index)
                                                    : QStringList();
}

// D.21：井网预览当前模型的剖面条井序——面板内改井序/移除后预览须随权威
// 态重喂（旧实现只更新列表/tab/store，折线停在旧井序上）。
QStringList WellSectionFenceWidget::previewSectionWells(int index) const
{
    const auto *preview = static_cast<const FencePreview *>(m_preview);
    return (preview && index >= 0 && index < preview->model().size())
               ? preview->model().at(index)
               : QStringList();
}

WellSectionPanel *WellSectionFenceWidget::sectionPanel(int index) const
{
    return (index >= 0 && index < m_sections.size())
               ? m_sections.at(index).panel
               : nullptr;
}

void WellSectionFenceWidget::autoPlan(int targetSections)
{
    QVector<wellsection::Well> wells;
    for (const auto &c : m_params.choices)
        if (c.hasCoordinates) {
            wellsection::Well w;
            w.id = c.id;
            w.x = c.x;
            w.y = c.y;
            wells << w;
        }
    const wellsection::FencePlan plan =
        wellsection::planFence(wells, targetSections);
    if (!plan.ok()) {
        m_hint->setText(
            plan.status == wellsection::FencePlan::Status::MissingCoords
                ? tr("井位坐标不全，无法自动布点")
                : tr("两口以上的井才能组成栅状图"));
        m_hint->setToolTip(m_hint->text());
        return;
    }
    QVector<QStringList> sections;
    for (const wellsection::FenceSection &sec : plan.sections)
        sections << sec.wellIds;
    setSections(sections);
}

void WellSectionFenceWidget::setSections(const QVector<QStringList> &sections)
{
    m_wellIds.clear();
    // 显式整体替换：连线改接不跨集沿用（键按井对无序，旧条目不再对应当
    // 前井序）——与 m_wellIds 同序重建空改接集。
    m_linkOverrides.clear();
    for (const QStringList &ids : sections)
        if (!ids.isEmpty()) {
            m_wellIds << ids;
            m_linkOverrides << QVector<wellsection::LinkOverride>();
        }
    rebuild();
    emit sectionsChanged();
}

void WellSectionFenceWidget::rebuild(bool persist)
{
    // 断开旧面板（QObject 父子链统一回收）。
    for (auto &sec : m_sections) {
        delete sec.panel;
        delete sec.wf;
    }
    m_sections.clear();
    m_tabs->clear();
    m_list->clear();

    if (!m_wellIds.isEmpty() && !m_params.workflowFactory) {
        // #973 fence 批：缺失编排工厂必须如实显示，不回退到视图内自建。
        m_tabs->setVisible(false);
        m_hint->setText(tr("连井剖面编排工厂未注入"));
        m_hint->setToolTip(m_hint->text());
        static_cast<FencePreview *>(m_preview)->setModel(m_params.choices, m_wellIds);
        return;
    }

    for (int i = 0; i < m_wellIds.size(); ++i) {
        SectionCtl ctl;
        ctl.wf = m_params.workflowFactory(m_params.catalog, this);
        ctl.wf->setTaskService(m_params.tasks);
        ctl.wf->setFaultSetStore(m_params.faultStore);
        ctl.panel = new WellSectionPanel(m_params.selection, this);
        ctl.panel->setWellChoices(m_params.choices);
        // 解释来源选择语义面在主剖面（workflow 选择 + 工程库同表）；栅内
        // 隐藏入口，不放不接线的死按钮（方向 98）。
        ctl.panel->setLithoSourceButtonVisible(false);
        if (m_params.faultStore)
            ctl.panel->setFaultsAvailable(true, QString());
        // 读回应用（方向 98）：域/间距程序化 setter 不发信号（无回声）；
        // nullopt = 无存档或缺列——面板保持构造默认（缺距回落主面板口径，
        // 提示行尾有标注）。
        if (m_loadedDomain)
            ctl.panel->setDepthDomain(*m_loadedDomain);
        if (m_loadedSpacing)
            ctl.panel->setSpacingMode(*m_loadedSpacing);

        const int index = i;
        connect(ctl.panel, &WellSectionPanel::dataRequested, this,
                [this, index](const QStringList &ids,
                              const QStringList &mnemonics) {
                    if (index >= m_sections.size())
                        return;
                    auto &sec = m_sections[index];
                    sec.panel->setBusy(true);
                    // #128：无任务服务时 request() 返回前就同步 emit sectionReady，
                    // 接收方按 currentGeneration() 过滤，不依赖返回值。
                    sec.wf->request(ids, mnemonics);
                });
        connect(ctl.wf, &WellSectionWorkflow::sectionReady, this,
                [this, index](int gen, const QVector<wellsection::Well> &wells,
                               const QStringList &warnings) {
                    if (index >= m_sections.size())
                        return;
                    auto &sec = m_sections[index];
                    if (gen != sec.wf->currentGeneration())
                        return; // 陈旧世代丢弃
                    sec.panel->setBusy(false);
                    sec.panel->setSection(wells);
                    sec.panel->setWarnings(warnings);
                });
        // 断层投绘（fence 剖面同样可用；同步取）。
        connect(ctl.panel, &WellSectionPanel::faultsRequested, this,
                [this, index] {
                    if (index >= m_sections.size())
                        return;
                    const auto fp =
                        m_sections[index].wf->faultProjection(
                            m_sections[index].panel->wells());
                    m_sections[index].panel->setFaultTraces(fp.traces,
                                                            fp.status);
                });
        // 用户在剖面内改井序/移除 → 权威态同步 + 落库 + 列表刷新。
        connect(ctl.panel, &WellSectionPanel::wellIdsChanged, this,
                [this, index](const QStringList &ids) {
                    if (index < m_wellIds.size() && m_wellIds[index] != ids) {
                        m_wellIds[index] = ids;
                        m_list->item(index)->setText(
                            tr("剖面 %1（%2 口井）").arg(index + 1).arg(ids.size()));
                        m_tabs->setTabText(
                            index, tr("剖面 %1（%2 口井）")
                                       .arg(index + 1)
                                       .arg(ids.size()));
                        // 井网预览按剖面取色画折线/交点井放大点（D.21）——
                        // 权威态变了就重喂，否则折线停在旧井序上。
                        static_cast<FencePreview *>(m_preview)
                            ->setModel(m_params.choices, m_wellIds);
                        saveToStore();
                        emit sectionsChanged();
                    }
                });
        // 层位连线断开/重连（D.22）：权威态同步 + 落库。栅内编辑与主剖面
        // 同口径进工程库（fence-<n> 节 linkOverrides 列）；面板随 rebuild
        // 销毁，编辑先收进 m_linkOverrides，重建后再灌回新面板。
        connect(ctl.panel, &WellSectionPanel::linkOverridesChanged, this,
                [this, index](const QVector<wellsection::LinkOverride> &ov) {
                    if (index >= m_linkOverrides.size())
                        m_linkOverrides.resize(m_wellIds.size());
                    if (index < m_linkOverrides.size())
                        m_linkOverrides[index] = ov;
                    saveToStore();
                });
        // 用户域/井距动作 → 同步其余剖面面板（三处一致性）+ fence 节落库
        //（方向 98：域/间距随节井集同存，读回即所见）并向上传播（壳层接
        // 主面板；各面板的程序化 setter 不发信号，无回声环路）。
        connect(ctl.panel, &WellSectionPanel::depthDomainChanged, this,
                [this](wellsection::DepthDomain domain) {
                    applyDepthDomain(domain);
                });
        connect(ctl.panel, &WellSectionPanel::spacingModeChanged, this,
                [this](wellsection::SpacingMode mode) {
                    applySpacingMode(mode);
                });

        // 先入表再喂井集：setWellIds 同步发 dataRequested，回调按 index
        // 取 m_sections——push 前访问会越界。
        m_sections.push_back(ctl);
        m_tabs->addTab(ctl.panel, tr("剖面 %1").arg(i + 1));
        ctl.panel->setWellIds(m_wellIds.at(i));
        // D.22：连线改接灌回新面板（setLinkOverrides 不发信号，无回声
        // 环路）——否则 rebuild 后面板内存里的编辑凭空消失。
        if (index < m_linkOverrides.size())
            ctl.panel->setLinkOverrides(m_linkOverrides.at(index));
        m_list->addItem(tr("剖面 %1（%2 口井）")
                            .arg(i + 1)
                            .arg(m_wellIds.at(i).size()));
    }
    updateSync();
    if (persist)
        saveToStore();

    m_tabs->setVisible(!m_wellIds.isEmpty());
    if (m_wellIds.isEmpty()) {
        m_hint->setText(tr("用「自动布点」或「+」手工添加剖面"));
        m_hint->setToolTip(m_hint->text());
    }
    else {
        int shared = 0;
        QSet<QString> seen;
        QSet<QString> dups;
        for (const QStringList &ids : m_wellIds)
            for (const QString &id : ids)
                (seen.contains(id) ? dups : seen).insert(id);
        shared = dups.size();
        m_hint->setText(shared > 0
                            ? tr("%1 条剖面 · 交点井 %2 口（改动同步）")
                                  .arg(m_wellIds.size())
                                  .arg(shared)
                            : tr("%1 条剖面").arg(m_wellIds.size()));
        m_hint->setToolTip(m_hint->text());
    }
    // 读回回落标注（方向 98）：旧档缺 spacing 时的如实说明，随提示行呈现；
    // 间距一旦随真实编辑落库（saveToStore 内）即撤下。
    if (!m_storeNote.isEmpty())
        m_hint->setText(m_hint->text() + QStringLiteral(" · ") + m_storeNote);
    m_hint->setToolTip(m_hint->text());
    static_cast<FencePreview *>(m_preview)->setModel(m_params.choices,
                                                     m_wellIds);
    // addTab 时列表还是空的，currentChanged(0) 对空列表无效，之后加行
    // 也不会自动成为当前行。对齐到可见页签，编辑/移除才打得到。
    if (m_list->count() > 0 && m_tabs->currentIndex() >= 0)
        m_list->setCurrentRow(m_tabs->currentIndex());
}

int WellSectionFenceWidget::visibleSectionIndex() const
{
    if (!m_tabs)
        return -1;
    const int index = m_tabs->currentIndex();
    return (index >= 0 && index < m_wellIds.size() && index < m_tabs->count())
               ? index
               : -1;
}

// 交点井同帧联动：任一剖面点名 → 其余剖面立即选中同一井（Oracle #3）。
void WellSectionFenceWidget::updateSync()
{
    // 直连：sender panel 的 wellClicked → 其余 panel selectWell。
    for (int i = 0; i < m_sections.size(); ++i) {
        auto *src = m_sections[i].panel;
        for (int j = 0; j < m_sections.size(); ++j) {
            if (i == j)
                continue;
            auto *dst = m_sections[j].panel;
            connect(src, &WellSectionPanel::wellClicked, dst,
                    [dst](const QString &id) { dst->selectWell(id); });
        }
    }
}

void WellSectionFenceWidget::saveToStore()
{
    if (!m_params.store)
        return;
    // 域/间距随 fence 当前首剖面状态落库（各面板经三处一致性同步，值同
    // 一；空剖面 → 两态皆 nullopt，与空井集一同短路）。等值短路覆盖三态：
    // 井序、域、间距任一变化才落盘（版本只随真实编辑推进）。
    const std::optional<wellsection::DepthDomain> domain =
        m_sections.isEmpty()
            ? std::nullopt
            : std::optional<wellsection::DepthDomain>(
                  m_sections.first().panel->depthDomain());
    const std::optional<wellsection::SpacingMode> spacing =
        m_sections.isEmpty()
            ? std::nullopt
            : std::optional<wellsection::SpacingMode>(
                  m_sections.first().panel->spacingMode());
    // 连线改接随节同存（D.22）；m_linkOverrides 与 m_wellIds 同序对齐，
    // 尺寸漂移（防御）按空条兜底，不越界。
    QVector<QVector<wellsection::LinkOverride>> links = m_linkOverrides;
    links.resize(m_wellIds.size());
    if (m_persistedIds == m_wellIds && m_persistedDomain == domain &&
        m_persistedSpacing == spacing && m_persistedLinks == links)
        return; // 无变化不落盘
    // fence-<n> 节逐条写（版本随每次落盘推进）；条数收缩 → 尾节删除。
    //（空态短路于上，此处必有节；域缺省仅是编译器要求的落库值。）
    // opt-02：落库失败如实上报（提示行点名 + 消息日志），且不前进持久化
    // 快照——旧实现无论成败都记「已持久化」，失败编辑被静默吞掉且永不
    // 重试（重开栅状图即丢）。快照不前进 → 下次 rebuild 重试。
    QString err;
    QString firstErr;
    bool allOk = true;
    for (int i = 0; i < m_wellIds.size(); ++i) {
        m_params.store->save(QStringLiteral("fence-%1").arg(i + 1),
                             m_wellIds.at(i), toStoreOverrides(links.at(i)),
                             domain.value_or(wellsection::DepthDomain::MD),
                             spacing, &err);
        if (!err.isEmpty()) {
            allOk = false;
            if (firstErr.isEmpty())
                firstErr = err;
            err.clear();
        }
    }
    if (allOk) {
        const QStringList ids = m_params.store->sectionIds(&err);
        for (const QString &id : ids)
            if (id.startsWith(QLatin1String("fence-"))) {
                const int n = id.mid(QLatin1String("fence-").size()).toInt();
                if (n > m_wellIds.size() &&
                    !m_params.store->remove(id, &err)) {
                    allOk = false;
                    if (firstErr.isEmpty())
                        firstErr = err;
                    err.clear();
                }
            }
    }
    if (!allOk) {
        m_storeNote = tr("上次落库失败：%1（未保存，将自动重试）").arg(firstErr);
        // 基础文本 + note 整体重组（S5 A-1）：事件路径（域/间距/井序直连）
        // 不重置提示行——基于当前文本追加会随连续失败线性变长。
        const QString cur = m_hint->text();
        const int sep = cur.lastIndexOf(QStringLiteral(" · 上次落库失败"));
        m_hint->setText((sep > 0 ? cur.left(sep) : cur) + QStringLiteral(" · ") +
                        m_storeNote);
        m_hint->setToolTip(m_hint->text());
        qWarning().noquote() << tr("栅状图剖面保存失败：%1").arg(firstErr);
        return;
    }
    m_persistedIds = m_wellIds;
    m_persistedDomain = domain;
    m_persistedSpacing = spacing;
    m_persistedLinks = links;
    // 间距一旦真正落库，「旧档缺间距」的回落标注即失效，撤下。
    if (m_persistedSpacing.has_value())
        m_storeNote.clear();
}

void WellSectionFenceWidget::setChoices(
    const QVector<WellSectionPanel::WellChoice> &choices)
{
    const auto sameChoice = [](const WellSectionPanel::WellChoice &a,
                               const WellSectionPanel::WellChoice &b) {
        const auto sameValue = [](double x, double y) {
            return (std::isnan(x) && std::isnan(y)) || x == y;
        };
        return a.id == b.id && a.name == b.name &&
               a.hasCoordinates == b.hasCoordinates &&
               a.alignmentStatus == b.alignmentStatus && a.crs == b.crs &&
               sameValue(a.x, b.x) && sameValue(a.y, b.y);
    };
    bool same = m_params.choices.size() == choices.size();
    for (int i = 0; same && i < choices.size(); ++i)
        same = sameChoice(m_params.choices.at(i), choices.at(i));
    if (same)
        return; // 井集/名称/坐标/对齐状态均无变化
    m_params.choices = choices;
    for (auto &sec : m_sections)
        sec.panel->setWellChoices(choices);
    static_cast<FencePreview *>(m_preview)->setModel(choices, m_wellIds);
    // 坐标/对齐状态变化同样改变剖面折线与伴随足迹，通知监听方重发。
    emit sectionsChanged();
}

void WellSectionFenceWidget::refreshChoicesFromCatalog()
{
    if (!m_params.catalog || !m_params.workflowFactory)
        return;
    WellSectionWorkflow *wf = nullptr;
    bool owned = false;
    for (const auto &sec : m_sections)
        if (sec.wf) {
            wf = sec.wf;
            break;
        }
    if (!wf) {
        wf = m_params.workflowFactory(m_params.catalog, this);
        owned = true;
    }
    if (!wf)
        return;
    const auto fresh = wf->wellChoices();
    if (owned)
        delete wf;
    QVector<WellSectionPanel::WellChoice> choices;
    choices.reserve(fresh.size());
    for (const auto &c : fresh)
        choices.push_back({c.id, c.name, c.hasCoordinates, c.x, c.y,
                           c.alignmentStatus, c.crs});
    setChoices(choices);
}

void WellSectionFenceWidget::setDepthDomain(wellsection::DepthDomain domain)
{
    m_loadedDomain = domain;
    for (auto &sec : m_sections)
        sec.panel->setDepthDomain(domain);
    if (!m_sections.isEmpty())
        saveToStore();
}

void WellSectionFenceWidget::setSpacingMode(wellsection::SpacingMode mode)
{
    m_loadedSpacing = mode;
    for (auto &sec : m_sections)
        sec.panel->setSpacingMode(mode);
    if (!m_sections.isEmpty())
        saveToStore();
}

void WellSectionFenceWidget::applyDepthDomain(wellsection::DepthDomain domain)
{
    setDepthDomain(domain);
    emit depthDomainChanged(domain);
}

void WellSectionFenceWidget::applySpacingMode(wellsection::SpacingMode mode)
{
    setSpacingMode(mode);
    emit spacingModeChanged(mode);
}

void WellSectionFenceWidget::setStore(metadata::WellSectionStore *store,
                                      FaultSetStore *faultStore)
{
    if (m_params.store == store && m_params.faultStore == faultStore)
        return;
    // 换库方向：从新工程读（不是把旧工程井集写进新库——轮 2 修正）。
    // 两库指针原子换绑（rebuild 经 m_params 下发给各节工作流）。
    m_params.store = store;
    m_params.faultStore = faultStore;
    m_persistedIds.clear();
    loadFromStore();
    rebuild(/*persist=*/false);
}

void WellSectionFenceWidget::loadFromStore()
{
    if (!m_params.store)
        return;
    QString err;
    // 按 n 升序收全部 fence-n 节（节号有洞也继续——save 侧失败可能留洞）。
    // 方向 98 读回收口：首节的深度域/井间距一并读回（域列方向 69 起必在，
    // 旧行按 'MD' 列默认；spacing 可空——NULL = 旧库未存过，回落当前面板
    // 状态并记标注，不拿 Equal 默认冒充存档）。D.22：层位连线改接随节同读。
    struct FenceRow {
        int n = 0;
        QStringList wellIds;
        QVector<wellsection::LinkOverride> links;
    };
    QVector<FenceRow> rows;
    bool haveRec = false;
    for (const QString &id : m_params.store->sectionIds(&err))
        if (id.startsWith(QLatin1String("fence-"))) {
            const int n = id.mid(QLatin1String("fence-").size()).toInt();
            if (n < 1)
                continue;
            const auto rec = m_params.store->load(id, &err);
            if (!rec.wellIds.isEmpty()) {
                rows.push_back({n, rec.wellIds,
                                fromStoreOverrides(rec.linkOverrides)});
                if (!haveRec && rec.valid()) {
                    m_loadedDomain = rec.depthDomain;
                    m_loadedSpacing = rec.spacing;
                    haveRec = true;
                }
            }
        }
    std::sort(rows.begin(), rows.end(),
              [](const FenceRow &a, const FenceRow &b) { return a.n < b.n; });
    QVector<QStringList> sections;
    QVector<QVector<wellsection::LinkOverride>> links;
    for (const FenceRow &row : rows) {
        sections << row.wellIds;
        links << row.links;
    }
    m_wellIds = sections;
    m_linkOverrides = links;
    m_persistedIds = sections;
    m_persistedLinks = links;
    // 回落标注：有存档但 spacing 缺（旧库行）才说「沿用主面板」——无存档
    // 是新工程首用，不是回落，不标。
    m_storeNote = (haveRec && !m_loadedSpacing.has_value())
                      ? tr("井间距未随剖面存档（旧工程文件），沿用当前主面板设置")
                      : QString();
    if (!haveRec) {
        m_loadedDomain.reset();
        m_loadedSpacing.reset();
    }
    // 纯读回不推进版本：落库快照与读回态对齐（rebuild 末 saveToStore 短路）。
    m_persistedDomain = m_loadedDomain;
    m_persistedSpacing = m_loadedSpacing;
}

void WellSectionFenceWidget::editSectionWells(int index)
{
    if (index < 0 || index >= m_wellIds.size())
        return;
    WellSectionWellsDialog dlg(m_params.choices, m_wellIds.at(index),
                               m_params.selection
                                   ? m_params.selection->selectedIds()
                                   : QStringList(),
                               this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_wellIds[index] = dlg.selectedIds();
    rebuild();
    emit sectionsChanged();
}

void WellSectionFenceWidget::addManualSection()
{
    WellSectionWellsDialog dlg(m_params.choices, QStringList(),
                               m_params.selection
                                   ? m_params.selection->selectedIds()
                                   : QStringList(),
                               this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    if (dlg.selectedIds().isEmpty())
        return;
    m_wellIds << dlg.selectedIds();
    m_linkOverrides << QVector<wellsection::LinkOverride>();
    rebuild();
    emit sectionsChanged();
}

void WellSectionFenceWidget::removeSection(int index)
{
    if (index < 0 || index >= m_wellIds.size())
        return;
    m_wellIds.removeAt(index);
    if (index < m_linkOverrides.size())
        m_linkOverrides.removeAt(index);
    rebuild();
    emit sectionsChanged();
}

QVector<WellSectionFenceWidget::SectionPath> WellSectionFenceWidget::sectionPaths() const
{
    QHash<QString, const WellSectionPanel::WellChoice *> byId;
    byId.reserve(m_params.choices.size());
    for (const auto &c : m_params.choices)
        if (!byId.contains(c.id))
            byId.insert(c.id, &c);
    QVector<SectionPath> out;
    out.reserve(m_wellIds.size());
    for (int i = 0; i < m_wellIds.size(); ++i) {
        SectionPath path;
        path.sectionId = QStringLiteral("fence-%1").arg(i);
        path.title = tr("剖面 %1").arg(i + 1);
        path.wellIds = m_wellIds.at(i);
        for (const QString &wid : path.wellIds) {
            const auto *c = byId.value(wid, nullptr);
            if (c && c->hasCoordinates && std::isfinite(c->x) && std::isfinite(c->y)) {
                path.points.append(QPointF(c->x, c->y));
                const QString wCrs = c->crs.trimmed();
                if (!wCrs.isEmpty()) {
                    if (path.crs.isEmpty())
                        path.crs = wCrs;
                    else if (path.crs.compare(wCrs, Qt::CaseInsensitive) != 0)
                        path.hasMixedCrs = true;
                }
            }
        }
        out.append(std::move(path));
    }
    return out;
}
