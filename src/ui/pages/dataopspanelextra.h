// 层：视图
// ui/pages/dataopspanelextra — D4 实体/属性面板增强件。
//   · VersionTimeline：资产版本时间线（版本卡：RAW/DERIVED、时间、大小、
//     SHA 短码、来源摘要）（D4.3）+ 版本间 diff 入口（D4.4 清单级）
//   · VersionDiffDialog：两版本清单级 diff（大小/行数/字段差异）
//   · TopologyGraph：实体↔资产节点边图（QGraphicsView），点击定位（D4.5）
//   · EntityCrudBar：新建/重命名/删除（含资产处置选择）（D4.6）
//   · RoleEditDialog：挂接角色编辑（D4.7）
//   · OperationsHistoryDialog：最近操作历史小窗（D4.10，会话内）
#pragma once
#include "domain/paleoexport.h"

#include <QComboBox>
#include <QDateTime>
#include "../common/layouthelpers.h"
#include "../paleodialog.h"
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHash>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QGraphicsEllipseItem>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "../paleotheme.h"
#include "dataops/dataopsmodel.h"
#include "qgis/coordinateeditor.h"
#include "qgis/crsselector.h"
#include <limits>
#include "ui/common/screenfit.h" // R7 #887：默认尺寸按所在屏收紧

class QgisProjectService;

namespace paleo::dataops
{

inline QString versionStageLabel(const QString &stage)
{
  if (stage == QLatin1String("DERIVED"))
    return QObject::tr("派生");
  if (stage == QLatin1String("INTERMEDIATE"))
    return QObject::tr("中间");
  if (stage == QLatin1String("OUTPUT"))
    return QObject::tr("输出");
  if (stage == QLatin1String("NONE"))
    return QObject::tr("没有版本");
  if (stage.isEmpty() || stage.compare(QLatin1String("RAW"), Qt::CaseInsensitive) == 0)
    return QObject::tr("原始");
  return stage;
}

inline void syncVersionDiffButton(QPushButton *button, bool ready)
{
  if (!button)
    return;
  button->setEnabled(ready);
  button->setToolTip(ready ? QObject::tr("比较当前勾选的两个版本")
                           : QObject::tr("请先勾选两个版本"));
}

// ---- D4.3 版本卡 + 时间线 -------------------------------------------------------
struct VersionCard
{
  QString versionId;
  int versionNumber = 0;
  QString stage;      // RAW | DERIVED | INTERMEDIATE | OUTPUT
  bool managed = true;
  QString fileName;
  QString path;
  QString shaShort;   // SHA-256 前 8 位
  qint64 sizeBytes = 0;
  QDateTime created;  // 文件 mtime
  QString sourceSummary; // sourceUri 摘要（目录名 + 文件名）

  // absolutePath：受管版本的工程相对 path 经调用方解析后的绝对路径
  //（datalist_undo/批量路径同款 DataCatalog::resolvedVersionPath 口径）；
  // 空 = 外链版本，直接 stat v.path。
  static VersionCard fromVersion(const CatalogVersion &v, const QString &absolutePath)
  {
    VersionCard c;
    c.versionId = v.id;
    c.versionNumber = v.versionNumber;
    c.stage = v.stage;
    c.managed = v.managed;
    c.fileName = v.fileName;
    c.path = v.path;
    c.shaShort = v.sha256.left(8);
    const QFileInfo fi(absolutePath.isEmpty() ? v.path : absolutePath);
    if (!fi.filePath().isEmpty() && fi.exists())
    {
      c.sizeBytes = fi.size();
      c.created = fi.lastModified();
    }
    if (!v.sourceUri.isEmpty())
    {
      const QFileInfo si(v.sourceUri);
      c.sourceSummary = si.fileName();
    }
    return c;
  }
  QString stageText() const
  {
    return versionStageLabel(stage);
  }
};

// 时间线：纵向卡片列表（新→旧），每卡 [v# 阶段] 文件名 · 大小 · SHA 短码 ·
// 来源；可勾选两张做 diff（D4.4 入口）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT VersionTimeline : public QWidget
{
  Q_OBJECT
public:
  explicit VersionTimeline(QWidget *parent = nullptr)
    : QWidget(parent)
  {
    setObjectName(QStringLiteral("versionTimeline"));
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(PaleoTheme::tokens().spacingXs);
    auto *head = new QWidget(this);
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(0, 0, 0, 0);
    auto *cap = new QLabel(tr("版本时间线"), head);
    PaleoTheme::styleMutedCaption(cap);
    hl->addWidget(cap);
    hl->addStretch(1);
    m_diffBtn = new QPushButton(tr("比较所选两版"), head);
    m_diffBtn->setObjectName(QStringLiteral("versionDiffButton"));
    syncVersionDiffButton(m_diffBtn, false);
    hl->addWidget(m_diffBtn);
    lay->addWidget(head);
    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    auto *host = new QWidget(m_scroll);
    m_cardsLay = new QVBoxLayout(host);
    m_cardsLay->setContentsMargins(0, 0, 0, 0);
    m_cardsLay->setSpacing(PaleoTheme::tokens().spacingXs);
    m_cardsLay->addStretch(1);
    m_scroll->setWidget(host);
    lay->addWidget(m_scroll, 1);
    connect(m_diffBtn, &QPushButton::clicked, this, [this] {
      if (m_checked.size() == 2)
        emit diffRequested(m_checked.at(0), m_checked.at(1));
    });
    m_empty = new QLabel(tr("该资产暂无多版本记录"), this);
    m_empty->setObjectName(QStringLiteral("versionTimelineEmpty"));
    PaleoTheme::styleMutedCaption(m_empty);
    lay->addWidget(m_empty);
  }

  // 受管版本 path 为工程相对——注入解析器（EntityPanel 用
  // m_doc->absolutePathForVersion），否则版本卡大小/日期恒缺失。
  void setAbsolutePathOf(std::function<QString(const CatalogVersion &)> f)
  {
    m_absPathOf = std::move(f);
  }

  void loadVersions(const QVector<CatalogVersion> &versions)
  {
    // 清旧卡。
    while (m_cardsLay->count() > 1)
    {
      QLayoutItem *it = m_cardsLay->takeAt(0);
      if (it->widget())
        it->widget()->deleteLater();
      delete it;
    }
    m_cards.clear();
    m_checked.clear();
    syncVersionDiffButton(m_diffBtn, false);
    // 新→旧（versionNumber 降序）。
    QVector<CatalogVersion> sorted = versions;
    std::sort(sorted.begin(), sorted.end(),
              [](const CatalogVersion &a, const CatalogVersion &b) {
                return a.versionNumber > b.versionNumber;
              });
    m_empty->setVisible(sorted.size() <= 1);
    m_scroll->setVisible(sorted.size() > 1);
    for (const CatalogVersion &v : sorted)
    {
      const QString abs = m_absPathOf ? m_absPathOf(v) : QString();
      const VersionCard card = VersionCard::fromVersion(v, abs);
      auto *w = new QWidget(this);
      w->setObjectName(QStringLiteral("versionCard"));
      // 卡片：border + surface 底（DESIGN.md 面板直角/卡片 8px 圆角）。
      PaleoTheme::applyThemedStyleSheet(w, [] {
        const auto &t = PaleoTheme::tokens();
        return PaleoTheme::metricStyleSheet(QStringLiteral("QLabel { color: %2; } QWidget#versionCard { background: %1;"
                              " border: 1px solid %3; border-radius: {rounded.md}px; }"))
            .arg(t.surface.name().toUpper(), t.text.name().toUpper(),
                 t.border.name().toUpper());
      });
      auto *l = new QVBoxLayout(w);
      l->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm);
      l->setSpacing(PaleoTheme::tokens().spacingXs);
      auto *row1 = new QWidget(w);
      auto *r1 = new QHBoxLayout(row1);
      r1->setContentsMargins(0, 0, 0, 0);
      auto *tag = new QLabel(QStringLiteral("v%1 · %2").arg(card.versionNumber).arg(card.stageText()), row1);
      QFont tf = tag->font();
      tf.setBold(true);
      tag->setFont(tf);
      // 阶段语义胶囊色：DERIVED=warning 系（派生待复核语义），RAW=success。
      const bool derived = card.stage == QLatin1String("DERIVED");
      PaleoTheme::applyThemedStyleSheet(tag, [derived] {
        const auto &t = PaleoTheme::tokens();
        return QStringLiteral("color: %1; font-weight: 600;")
            .arg((derived ? t.warningText : t.successText).name().toUpper());
      });
      r1->addWidget(tag);
      r1->addStretch(1);
      auto *pick = new QToolButton(row1);
      pick->setText(tr("选为比较"));
      pick->setCheckable(true);
      pick->setObjectName(QStringLiteral("versionPickButton"));
      const QString vid = v.id;
      connect(pick, &QToolButton::toggled, this, [this, vid, pick](bool on) {
        if (on)
        {
          m_checked.append(vid);
          // 最多两张：超额自动取消最早一张。
          if (m_checked.size() > 2)
          {
            const QString drop = m_checked.takeFirst();
            for (QWidget *c : m_cards)
              if (auto *b = c->findChild<QToolButton *>(QStringLiteral("versionPickButton")))
                if (b->isChecked() && b != pick && c->property("versionId").toString() == drop)
                  b->setChecked(false);
          }
        }
        else
          m_checked.removeAll(vid);
        syncVersionDiffButton(m_diffBtn, m_checked.size() == 2);
      });
      w->setProperty("versionId", vid);
      r1->addWidget(pick);
      auto *preview = new QToolButton(row1);
      preview->setText(tr("预览"));
      preview->setToolTip(tr("预览此版本并定位衍生血缘"));
      connect(preview, &QToolButton::clicked, this, [this, vid] { emit versionActivated(vid); });
      r1->addWidget(preview);
      l->addWidget(row1);
      auto *name = new QLabel(card.fileName.isEmpty() ? card.path : card.fileName, w);
      l->addWidget(name);
      auto *meta = new QLabel(w);
      meta->setFont(PaleoTheme::monoFont()); // SHA/大小 = mono 数字面
      QStringList bits;
      if (card.sizeBytes > 0)
        bits << tr("%1 KB").arg(card.sizeBytes / 1024);
      if (!card.shaShort.isEmpty())
        bits << QStringLiteral("SHA ") + card.shaShort;
      if (card.created.isValid())
        bits << card.created.toString(QStringLiteral("yyyy-MM-dd"));
      meta->setText(bits.join(QStringLiteral(" · ")));
      PaleoTheme::applyThemedStyleSheet(meta, [] {
        return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt;"))
            .arg(PaleoTheme::tokens().textMuted.name().toUpper());
      });
      l->addWidget(meta);
      if (!card.sourceSummary.isEmpty())
      {
        auto *src = new QLabel(tr("来源：%1").arg(card.sourceSummary), w);
        src->setToolTip(card.path);
        PaleoTheme::applyThemedStyleSheet(src, [] {
          return PaleoTheme::metricStyleSheet(QStringLiteral("color: %1; font-size: {typography.label}pt;"))
              .arg(PaleoTheme::tokens().textMuted.name().toUpper());
        });
        l->addWidget(src);
      }
      m_cardsLay->insertWidget(m_cardsLay->count() - 1, w);
      m_cards.append(w);
    }
  }
  QStringList checkedVersionIds() const { return m_checked; }

signals:
  // moc uses _t1/_t2 in the generated definition; public names describe the payload.
  void versionActivated(const QString &versionId); // NOLINT(readability-inconsistent-declaration-parameter-name)
  void diffRequested(const QString &versionIdA, const QString &versionIdB); // NOLINT(readability-inconsistent-declaration-parameter-name)

private:
  QScrollArea *m_scroll = nullptr;
  QVBoxLayout *m_cardsLay = nullptr;
  QLabel *m_empty = nullptr;
  QPushButton *m_diffBtn = nullptr;
  std::function<QString(const CatalogVersion &)> m_absPathOf;
  QStringList m_checked;
  QList<QWidget *> m_cards;
};

// ---- D4.4 版本间 diff（清单级）---------------------------------------------------
struct VersionDiff
{
  // 字段差异（两侧非空时给 delta；仅一侧有时给有无标记）。
  qint64 sizeDelta = 0;
  int versionA = 0, versionB = 0;
  QString stageA, stageB;
  QString shaA, shaB;
  bool sameSha = false;
  QStringList fieldNotes; // 逐字段差异行
};
inline VersionDiff diffVersions(const CatalogVersion &a, const CatalogVersion &b,
                                const QString &absA, const QString &absB)
{
  VersionDiff d;
  d.versionA = a.versionNumber;
  d.versionB = b.versionNumber;
  d.stageA = a.stage;
  d.stageB = b.stage;
  d.shaA = a.sha256;
  d.shaB = b.sha256;
  d.sameSha = !a.sha256.isEmpty() && a.sha256 == b.sha256;
  const auto statOf = [](const QString &p) -> qint64 {
    const QFileInfo fi(p);
    return fi.exists() ? fi.size() : -1;
  };
  const qint64 sa = statOf(absA), sb = statOf(absB);
  if (sa >= 0 && sb >= 0)
    d.sizeDelta = sb - sa;
  if (a.managed != b.managed)
    d.fieldNotes << QObject::tr("存储方式：%1 → %2")
                        .arg(a.managed ? QObject::tr("受管") : QObject::tr("外链"),
                             b.managed ? QObject::tr("受管") : QObject::tr("外链"));
  if (a.stage != b.stage)
    d.fieldNotes << QObject::tr("阶段：%1 → %2").arg(versionStageLabel(a.stage),
                                                     versionStageLabel(b.stage));
  if (d.sameSha)
    d.fieldNotes << QObject::tr("内容相同（SHA-256 一致）");
  return d;
}

class PALEO_DOMAIN_UI_WORKSPACE_EXPORT VersionDiffDialog : public PaleoDialog
{
  Q_OBJECT
public:
  explicit VersionDiffDialog(QWidget *parent = nullptr)
    : PaleoDialog(parent)
  {
    setObjectName(QStringLiteral("versionDiffDialog"));
    setHeaderTitle(tr("版本比较"));
    setModeBadge(tr("只读"), NoticeKind::Neutral);
    setModal(true);
    auto *lay = contentLayout();
    m_text = new QPlainTextEdit(this);
    m_text->setObjectName(QStringLiteral("versionDiffText"));
    m_text->setReadOnly(true);
    lay->addWidget(m_text, 1);
    setAcceptButton(QString());
    setRejectButton(tr("关闭"));
  }
  void showDiff(const VersionDiff &d)
  {
    QStringList lines;
    lines << QObject::tr("v%1（%2） ↔ v%3（%4）")
                 .arg(d.versionA)
                 .arg(versionStageLabel(d.stageA))
                 .arg(d.versionB)
                 .arg(versionStageLabel(d.stageB));
    if (d.sameSha)
      lines << QObject::tr("· 内容一致（SHA-256 相同）");
    else
    {
      lines << QObject::tr("· 大小差：%1 KB").arg(double(d.sizeDelta) / 1024.0, 0, 'f', 1);
      lines << QObject::tr("· SHA：%1… ↔ %2…")
                   .arg(d.shaA.left(8), d.shaB.left(8));
    }
    lines << QObject::tr("· 字段差异：");
    lines << (d.fieldNotes.isEmpty() ? QStringList{QObject::tr("  （无）")} : d.fieldNotes);
    m_text->setPlainText(lines.join(QLatin1Char('\n')));
  }

private:
  QPlainTextEdit *m_text = nullptr;
};

// ---- D4.5 关联拓扑小图 ------------------------------------------------------------
// 实体（左列）↔ 资产（右列）二部图；边 = 链接（未决虚线）。点击节点发定位。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT TopologyGraph : public QGraphicsView
{
  Q_OBJECT
public:
  explicit TopologyGraph(QWidget *parent = nullptr)
    : QGraphicsView(parent)
  {
    setObjectName(QStringLiteral("topologyGraph"));
    setAccessibleName(tr("关联拓扑图"));
    setScene(&m_scene);
    setRenderHint(QPainter::Antialiasing);
    setMinimumHeight(180);
  }
  ~TopologyGraph() override { setScene(nullptr); }

  struct Node
  {
    QString id;      // 实体 id 或资产 id
    bool isEntity = false;
    QString label;
    QGraphicsEllipseItem *item = nullptr;
  };

  void loadTopology(DataCatalog *cat, const EntityOverrideStore &overrides,
                    const QString &entityId = {}, const QString &assetId = {})
  {
    m_scene.clear();
    m_nodes.clear();
    m_entityNodeIdx.clear();
    m_assetNodeIdx.clear();
    if (!cat)
      return;
    QVector<CatalogEntity> ents;
    QVector<CatalogAsset> assets;
    QVector<EntityAssetLink> links;
    // Sidebar is a bounded one-hop context; full work-area topology belongs to
    // the background data graph. Never create thousands of GUI items here.
    if (!assetId.isEmpty()) links = cat->linksForAsset(assetId);
    else if (!entityId.isEmpty()) links = cat->linksForEntity(entityId);
    QSet<QString> entitiesSeen, assetsSeen;
    const auto addEntity = [&](const QString &id) {
      if (id.isEmpty() || entitiesSeen.contains(id) || ents.size() >= 64) return;
      const auto e = cat->entityById(id); if (e.id.isEmpty()) return;
      ents.append(e); entitiesSeen.insert(id);
    };
    const auto addAsset = [&](const QString &id) {
      if (id.isEmpty() || assetsSeen.contains(id) || assets.size() >= 64) return;
      const auto a = cat->assetById(id); if (a.id.isEmpty()) return;
      assets.append(a); assetsSeen.insert(id);
    };
    addEntity(entityId); addAsset(assetId);
    for (const auto &link : links) { addEntity(link.entityId); addAsset(link.assetId); }
    setToolTip(tr("当前资料 / 实体的一层关联，最多各 64 项；完整关联请打开资料图谱"));
    const int n = qMax(ents.size(), assets.size());
    if (n == 0)
      return;
    const double vGap = 34.0;
    const double height = qMax(220.0, n * vGap + 40);
    int row = 0;
    for (const CatalogEntity &e : ents)
    {
      const QString name = overrides.displayName(e);
      auto *g = m_scene.addEllipse(6, 20 + row * vGap, 14, 14,
                                   QPen(PaleoTheme::tokens().text, 2),
                                   QBrush(PaleoTheme::tokens().surface));
      auto *t = m_scene.addSimpleText(name.isEmpty() ? e.id : name);
      t->setPos(26, 16 + row * vGap);
      Node nd;
      nd.id = e.id;
      nd.isEntity = true;
      nd.label = name;
      nd.item = g;
      g->setData(0, e.id);
      g->setData(1, QStringLiteral("entity"));
      m_nodes.append(nd);
      m_entityNodeIdx.insert(e.id, m_nodes.size() - 1);
      ++row;
    }
    row = 0;
    for (const CatalogAsset &a : assets)
    {
      auto *g = m_scene.addEllipse(300, 20 + row * vGap, 14, 14,
                                   QPen(PaleoTheme::tokens().textMuted, 2),
                                   QBrush(PaleoTheme::tokens().surface));
      auto *t = m_scene.addSimpleText(a.displayName);
      t->setPos(320, 16 + row * vGap);
      Node nd;
      nd.id = a.id;
      nd.isEntity = false;
      nd.label = a.displayName;
      nd.item = g;
      g->setData(0, a.id);
      g->setData(1, QStringLiteral("asset"));
      m_nodes.append(nd);
      m_assetNodeIdx.insert(a.id, m_nodes.size() - 1);
      ++row;
    }
    // 边：链接（未决 = 虚线 warning 色）。
    for (const EntityAssetLink &l : links)
    {
      const Node *en = nodeById(l.entityId, true);
      const Node *an = nodeById(l.assetId, false);
      if (!en || !an || !en->item || !an->item)
        continue;
      QPen pen(l.unresolved ? PaleoTheme::tokens().warning : PaleoTheme::tokens().textMuted,
               l.isPrimary && !l.unresolved ? 2 : 1);
      if (l.unresolved)
        pen.setStyle(Qt::DashLine);
      m_scene.addLine(en->item->rect().right(), en->item->rect().center().y(),
                      an->item->rect().left(), an->item->rect().center().y(), pen);
    }
    m_scene.setSceneRect(0, 0, 460, height);
  }

  // 索引查找（O(1)）：链接遍历每条要查两端节点，旧裸线性扫让 loadTopology
  // 总代价 O(L×(N+M))——1200 实体实测 52-67ms 同步占 UI 线程（方向20 轮5）。
  const Node *nodeById(const QString &id, bool entity) const
  {
    const QHash<QString, int> &idx = entity ? m_entityNodeIdx : m_assetNodeIdx;
    const auto it = idx.constFind(id);
    if (it == idx.constEnd() || it.value() >= m_nodes.size())
      return nullptr;
    return &m_nodes.at(it.value());
  }
  int nodeCount() const { return m_nodes.size(); }

signals:
  // moc uses _t1/_t2 in the generated definition; public names describe the payload.
  void nodeClicked(const QString &id, bool isEntity); // NOLINT(readability-inconsistent-declaration-parameter-name)

protected:
  void mousePressEvent(QMouseEvent *event) override
  {
    const QPointF p = mapToScene(event->pos());
    QGraphicsItem *it = m_scene.itemAt(p, QTransform());
    if (it && !it->data(0).toString().isEmpty())
      emit nodeClicked(it->data(0).toString(), it->data(1).toString() == QLatin1String("entity"));
    QGraphicsView::mousePressEvent(event);
  }

private:
  QGraphicsScene m_scene;
  QVector<Node> m_nodes;
  QHash<QString, int> m_entityNodeIdx; // 实体 id → m_nodes 下标（nodeById 索引面）
  QHash<QString, int> m_assetNodeIdx;  // 资产 id → m_nodes 下标
};

// ---- D4.6 实体 CRUD ---------------------------------------------------------------
// 新建实体对话框：类型下拉（well/auxiliary/seismic_survey/sequence_boundary）
// + 名称（必填，重名校验由装配方做）+ 井坐标（well 类型时）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT EntityCreateDialog : public PaleoDialog
{
  Q_OBJECT
public:
  explicit EntityCreateDialog(QWidget *parent = nullptr)
    : PaleoDialog(parent)
  {
    setObjectName(QStringLiteral("entityCreateDialog"));
    setHeaderTitle(tr("新建实体"));
    setModeBadge(tr("新建"), NoticeKind::Info);
    setModal(true);
    auto *lay = contentLayout();
    auto *form = new QFormLayout();
    paleo::ui::configureFormLayout(form);
    m_type = new QComboBox(this);
    m_type->setObjectName(QStringLiteral("entityTypeCombo"));
    m_type->addItem(tr("井"), QStringLiteral("well"));
    m_type->addItem(tr("辅助资料"), QStringLiteral("auxiliary"));
    m_type->addItem(tr("地震工区"), QStringLiteral("seismic_survey"));
    m_type->addItem(tr("层序界面"), QStringLiteral("sequence_boundary"));
    m_type->addItem(tr("计划井（布井候选）"), QStringLiteral("planned"));
    form->addRow(tr("类型:"), m_type);
    m_name = new QLineEdit(this);
    m_name->setObjectName(QStringLiteral("entityNameEdit"));
    form->addRow(tr("名称:"), m_name);
    m_coordinates = new PaleoCoordinateEditor(this);
    m_coordinates->setObjectName(QStringLiteral("entityCoordinateEditor"));
    m_coordinates->xEdit()->setObjectName(QStringLiteral("entityXSpin"));
    m_coordinates->yEdit()->setObjectName(QStringLiteral("entityYSpin"));
    m_coordinates->xEdit()->setFont(PaleoTheme::monoFont());
    m_coordinates->yEdit()->setFont(PaleoTheme::monoFont());
    m_coordinates->mapPickButton()->hide();
    m_coordRow = m_coordinates->widget();
    setStorageContext();
    form->addRow(tr("井口坐标（输入 → 工程存储）:"), m_coordRow);
    lay->addLayout(form);
    m_note = new QLabel(this);
    m_note->setObjectName(QStringLiteral("entityCreateNote"));
    PaleoTheme::styleMutedCaption(m_note);
    lay->addWidget(m_note);
    // 既有测试经 findChild<QDialogButtonBox *>() 点击 Ok，保留按钮盒并托管到底座页脚。
    setAcceptButton(QString());
    setRejectButton(QString());
    // 隐藏的底座按钮不得再充当默认按钮，避免回车绕过按钮盒上的校验槽。
    if (auto *hiddenAccept = acceptButton()) { hiddenAccept->setDefault(false); hiddenAccept->setAutoDefault(false); }
    if (auto *hiddenReject = rejectButton()) { hiddenReject->setDefault(false); hiddenReject->setAutoDefault(false); }
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    addFooterWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
      QPointF point;
      QString error;
      if (!m_coordinates->targetPoint(&point, &error))
      {
        m_coordinates->showError(error);
        return;
      }
      accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_type, &QComboBox::currentIndexChanged, this, [this] {
      // 井与计划井都有井口坐标；计划井是虚拟部署实体，
      // 绝不进入单因素/编图/剖面计算输入（方向 34 隔离红线）。
      const QString t = m_type->currentData().toString();
      m_coordRow->setVisible(t == QLatin1String("well") || t == QLatin1String("planned"));
    });
    m_coordRow->setVisible(true);
  }
  QString chosenType() const { return m_type->currentData().toString(); }
  QString chosenName() const { return m_name->text().trimmed(); }
  double chosenX() const
  {
    QPointF point;
    return m_coordinates->targetPoint(&point) ? point.x() : std::numeric_limits<double>::quiet_NaN();
  }
  double chosenY() const
  {
    QPointF point;
    return m_coordinates->targetPoint(&point) ? point.y() : std::numeric_limits<double>::quiet_NaN();
  }
  void setNote(const QString &n) { m_note->setText(n); }
  void setStorageContext(QgisProjectService *project = nullptr)
  {
    m_coordinates->setProjectStorage(project);
    m_coordinates->setPoint(QPointF());
    m_coordinates->widget()->setToolTip(tr("输入真实来源 CRS 的井口位置，确认后转换到 %1 保存。")
        .arg(m_coordinates->targetCrsDefinition()));
  }

private:
  QComboBox *m_type = nullptr;
  QLineEdit *m_name = nullptr;
  PaleoCoordinateEditor *m_coordinates = nullptr;
  QWidget *m_coordRow = nullptr;
  QLabel *m_note = nullptr;
};

// 删除实体的资产处置选择（D4.6：删除时选择资产的处置）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT EntityDeleteDialog : public PaleoDialog
{
  Q_OBJECT
public:
  explicit EntityDeleteDialog(int assetCount, QWidget *parent = nullptr)
    : PaleoDialog(parent)
  {
    setObjectName(QStringLiteral("entityDeleteDialog"));
    setHeaderTitle(tr("删除实体"));
    setModeBadge(tr("删除"), NoticeKind::Warning);
    setModal(true);
    auto *lay = contentLayout();
    auto *head = new QLabel(tr("该实体关联 %1 个资产。删除实体（软删，可从可回收清单"
                               "恢复）时，资产如何处置？")
                                .arg(assetCount), this);
    head->setWordWrap(true);
    lay->addWidget(head);
    m_keep = new QRadioButton(tr("保留资产（解除全部关联，资产转为未挂接）"), this);
    m_soft = new QRadioButton(tr("资产一并移入可回收清单"), this);
    m_keep->setChecked(true);
    lay->addWidget(m_keep);
    lay->addWidget(m_soft);
    setAcceptButton(tr("删除"));
    setRejectButton(tr("取消"));
  }
  bool assetsToRecycle() const { return m_soft->isChecked(); }

private:
  QRadioButton *m_keep = nullptr;
  QRadioButton *m_soft = nullptr;
};

// 实体内联编辑对话框（D4.1/D4.2：名称 + 坐标 + 备注；写回 override store）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT EntityEditDialog : public PaleoDialog
{
  Q_OBJECT
public:
  explicit EntityEditDialog(QWidget *parent = nullptr)
    : PaleoDialog(parent)
  {
    setObjectName(QStringLiteral("entityEditDialog"));
    setHeaderTitle(tr("编辑实体"));
    setModeBadge(tr("编辑"), NoticeKind::Info);
    setModal(true);
    auto *lay = contentLayout();
    auto *form = new QFormLayout();
    paleo::ui::configureFormLayout(form);
    m_name = new QLineEdit(this);
    m_name->setObjectName(QStringLiteral("entityEditName"));
    form->addRow(tr("名称:"), m_name);
    m_coordinates = new PaleoCoordinateEditor(this);
    m_coordinates->setObjectName(QStringLiteral("entityEditCoordinateEditor"));
    m_coordinates->xEdit()->setObjectName(QStringLiteral("entityEditXEdit"));
    m_coordinates->yEdit()->setObjectName(QStringLiteral("entityEditYEdit"));
    m_coordinates->xEdit()->setFont(PaleoTheme::monoFont());
    m_coordinates->yEdit()->setFont(PaleoTheme::monoFont());
    m_coordinates->mapPickButton()->hide();
    setStorageContext();
    form->addRow(tr("坐标（输入 → 工程存储）:"), m_coordinates->widget());
    m_note = new QPlainTextEdit(this);
    m_note->setObjectName(QStringLiteral("entityEditNote"));
    m_note->setMaximumHeight(72);
    form->addRow(tr("备注:"), m_note);
    lay->addLayout(form);
    m_err = new QLabel(this);
    m_err->setObjectName(QStringLiteral("entityEditError"));
    m_err->hide();
    PaleoTheme::styleTextRole(m_err, PaleoTheme::TextRole::Error);
    lay->addWidget(m_err);
    // 既有测试经 findChild<QDialogButtonBox *>() 点击 Ok，保留按钮盒并托管到底座页脚。
    setAcceptButton(QString());
    setRejectButton(QString());
    // 隐藏的底座按钮不得再充当默认按钮，避免回车绕过按钮盒上的校验槽。
    if (auto *hiddenAccept = acceptButton()) { hiddenAccept->setDefault(false); hiddenAccept->setAutoDefault(false); }
    if (auto *hiddenReject = rejectButton()) { hiddenReject->setDefault(false); hiddenReject->setAutoDefault(false); }
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    addFooterWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
      // D4.1 校验：非空 + 非法字符（路径段规则同 catalog isSafePathSegment 语义）。
      const QString n = m_name->text().trimmed();
      if (n.isEmpty())
      {
        m_err->setText(tr("名称不能为空"));
        m_err->show();
        return;
      }
      if (n.contains(QLatin1Char('/')) || n.contains(QLatin1Char('\\')) ||
          n.contains(QStringLiteral("..")))
      {
        m_err->setText(tr("名称含非法字符（/ \\ ..）"));
        m_err->show();
        return;
      }
      // 无坐标实体未填坐标时允许直接确认（仅改名/备注），不强制把 (0,0)
      // 变成合法坐标；输入任一字段或原本有坐标则照常校验。
      const bool hasInput =
          !m_coordinates->xEdit()->text().trimmed().isEmpty() ||
          !m_coordinates->yEdit()->text().trimmed().isEmpty();
      if (hasInput || m_original.hasCoords)
      {
        QPointF point;
        QString error;
        if (!m_coordinates->targetPoint(&point, &error))
        {
          m_coordinates->showError(error);
          return;
        }
      }
      accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
  }
  void setStorageContext(QgisProjectService *project = nullptr)
  {
    m_coordinates->setProjectStorage(project);
    m_coordinates->setPoint(QPointF());
    m_coordinates->widget()->setToolTip(tr("输入真实来源 CRS 的位置，确认后转换到 %1 保存。")
        .arg(m_coordinates->targetCrsDefinition()));
  }
  void loadEntity(const CatalogEntity &e, const EntityOverride &ov)
  {
    m_original = ov;
    m_original.hasCoords = ov.hasCoords || e.hasSurface;
    m_original.surfaceX = ov.hasCoords ? ov.surfaceX : e.surfaceX;
    m_original.surfaceY = ov.hasCoords ? ov.surfaceY : e.surfaceY;
    m_name->setText(ov.name.isEmpty() ? e.name : ov.name);
    if (m_original.hasCoords)
      m_coordinates->setPoint(QPointF(m_original.surfaceX, m_original.surfaceY));
    else
    {
      // 无坐标实体不得以 (0,0) 预填成合法坐标（否则仅改名也会写出 0,0）。
      m_coordinates->xEdit()->clear();
      m_coordinates->yEdit()->clear();
      m_coordinates->showError(QString());
    }
    m_note->setPlainText(ov.note);
  }
  EntityEditDialog &edited(EntityOverride *out) const
  {
    out->name = m_name->text().trimmed();
    QPointF point;
    if (m_coordinates->targetPoint(&point))
    {
      out->hasCoords = true;
      out->surfaceX = point.x();
      out->surfaceY = point.y();
    }
    else
    {
      out->hasCoords = m_original.hasCoords;
      out->surfaceX = m_original.surfaceX;
      out->surfaceY = m_original.surfaceY;
    }
    out->note = m_note->toPlainText().trimmed();
    return const_cast<EntityEditDialog &>(*this);
  }
  QString editedName() const { return m_name->text().trimmed(); }
  double editedX() const
  {
    QPointF point;
    if (m_coordinates->targetPoint(&point)) return point.x();
    return m_original.hasCoords ? m_original.surfaceX : std::numeric_limits<double>::quiet_NaN();
  }
  double editedY() const
  {
    QPointF point;
    if (m_coordinates->targetPoint(&point)) return point.y();
    return m_original.hasCoords ? m_original.surfaceY : std::numeric_limits<double>::quiet_NaN();
  }
  QString editedNote() const { return m_note->toPlainText().trimmed(); }

private:
  QLineEdit *m_name = nullptr;
  PaleoCoordinateEditor *m_coordinates = nullptr;
  QPlainTextEdit *m_note = nullptr;
  QLabel *m_err = nullptr;
  EntityOverride m_original;
};

// ---- D4.10 最近操作历史小窗 --------------------------------------------------------
// 会话内（不落盘）：撤销/重做/批量/编辑操作推入，最新在前；点击历史条目
// 不回放（审计面，不是执行面）。
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT OperationsHistoryDialog : public PaleoDialog
{
  Q_OBJECT
public:
  explicit OperationsHistoryDialog(QWidget *parent = nullptr)
    : PaleoDialog(parent)
  {
    setObjectName(QStringLiteral("operationsHistoryDialog"));
    setHeaderTitle(tr("最近操作"));
    setModeBadge(tr("只读"), NoticeKind::Neutral);
    setModal(false);
    setPreferredSize(420, 300);
    auto *lay = contentLayout();
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("operationsHistoryList"));
    lay->addWidget(m_list, 1);
    setAcceptButton(QString());
    setRejectButton(tr("关闭"));
  }
  void setEntries(const QStringList &entries)
  {
    m_list->clear();
    m_list->addItems(entries);
  }

private:
  QListWidget *m_list = nullptr;
};

} // namespace paleo::dataops
