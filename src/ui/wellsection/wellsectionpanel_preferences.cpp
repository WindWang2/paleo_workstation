// 层：视图
#include "wellsectionpanel.h"

#include "../notifications/paleonotify.h"
#include "linkage/selectioncontext.h"

#include <QCryptographicHash>
#include <QLabel>
#include <QToolButton>
#include <QJsonDocument>
#include <QSettings>

namespace {
QSettings panelSettings() { return QSettings(QStringLiteral("paleo"),
                                             QStringLiteral("paleo")); }
} // namespace

QString WellSectionPanel::projectPreferenceKey(const QString &projectKey,
                                               const QString &name)
{
  if (projectKey.isEmpty() || name.isEmpty())
    return QString();
  const QString digest = QString::fromLatin1(
      QCryptographicHash::hash(projectKey.toUtf8(), QCryptographicHash::Sha1)
          .toHex());
  return QStringLiteral("wellSection/project/%1/%2").arg(digest, name);
}

QString WellSectionPanel::scopedProjectKey(const QString &name) const
{
  return projectPreferenceKey(m_projectKey, name);
}

void WellSectionPanel::writeProjectPref(const QString &name, const QVariant &value)
{
  const QString key = scopedProjectKey(name);
  if (key.isEmpty())
    return; // 无工程作用域：不把 ast-N / 层名写进全局键
  panelSettings().setValue(key, value);
}

void WellSectionPanel::loadProjectPreferences()
{
  QString tops;
  wellsection::Datum datum;
  auto spacing = wellsection::SpacingMode::Equal;
  auto domain = wellsection::DepthDomain::MD;
  wellsection::SectionTemplate tpl = wellsection::SectionTemplate::defaults();
  if (!m_projectKey.isEmpty())
  {
    QSettings s = panelSettings();
    tops = s.value(scopedProjectKey(QStringLiteral("topsSource"))).toString();
    const int mode = s.value(scopedProjectKey(QStringLiteral("datumMode")),
                             int(wellsection::DatumMode::Depth))
                         .toInt();
    datum.mode = mode == int(wellsection::DatumMode::Elevation)
                     ? wellsection::DatumMode::Elevation
                     : (mode == int(wellsection::DatumMode::Flatten)
                            ? wellsection::DatumMode::Flatten
                            : wellsection::DatumMode::Depth);
    if (datum.mode == wellsection::DatumMode::Flatten)
      datum.flattenTop =
          s.value(scopedProjectKey(QStringLiteral("datumTop"))).toString();
    spacing = s.value(scopedProjectKey(QStringLiteral("spacing")),
                      int(wellsection::SpacingMode::Equal))
                      .toInt() == int(wellsection::SpacingMode::Proportional)
                  ? wellsection::SpacingMode::Proportional
                  : wellsection::SpacingMode::Equal;
    domain = s.value(scopedProjectKey(QStringLiteral("depthDomain")),
                     int(wellsection::DepthDomain::MD))
                     .toInt() == int(wellsection::DepthDomain::TVD)
                 ? wellsection::DepthDomain::TVD
                 : wellsection::DepthDomain::MD;
    const QByteArray tj =
        s.value(scopedProjectKey(QStringLiteral("template"))).toByteArray();
    if (!tj.isEmpty())
      tpl = wellsection::SectionTemplate::fromJson(
          QJsonDocument::fromJson(tj).object());
  }
  // 程序化回灌：不发用户改动信号、不写设置（恢复路径）。
  m_topsSourceId = tops;
  if (datum != m_datum)
    setDatum(datum);
  if (spacing != m_spacing)
    setSpacingMode(spacing);
  if (domain != m_domain)
  {
    m_domain = domain;
    rebuildFiltered();
    applyLayout();
    if (m_autofit)
      fitToView();
    syncToolbarState();
  }
  if (tpl.toJson() != m_tpl.toJson())
  {
    m_tpl = tpl;
    rebuildFiltered();
    applyLayout();
    if (m_header)
      m_header->update();
  }
  syncToolbarState();
}

void WellSectionPanel::setProjectScope(const QString &projectKey)
{
  if (m_projectKey == projectKey)
    return;
  m_projectKey = projectKey;
  loadProjectPreferences();
}

QStringList WellSectionPanel::generateFromSelection()
{
  const auto explainTooFew = [this](const QString &reason) {
    if (m_status)
      m_status->setText(reason);
    if (m_fromSelBtn)
      m_fromSelBtn->setToolTip(reason);
    if (isVisible())
      PaleoNotify::information(this, tr("按地图选井成剖面"), reason);
  };
  if (!m_ctx) {
    explainTooFew(tr("没有选井来源，无法按地图选井成剖面"));
    return {};
  }
  const QStringList selected = m_ctx->selectedIds();
  // 平面/树选中 ∩ 可选井（保选择序）。
  QStringList usable;
  for (const QString &id : selected) {
    for (const auto &c : m_choices)
      if (c.id == id) {
        usable << id;
        break;
      }
  }
  if (usable.size() < 2) {
    explainTooFew(usable.isEmpty()
                      ? tr("地图或图层树里没有选中可用井，至少需要两口井")
                      : tr("只选中一口可用井，连井剖面至少需要两口井"));
    return {};
  }
  if (m_fromSelBtn)
    m_fromSelBtn->setToolTip(tr("用地图/图层树选中的井生成剖面（按井位排序）"));
  // 井位 PCA 序（缺坐标保选序排末）。
  QVector<wellsection::Well> positioned;
  for (const auto &c : m_choices)
    if (c.hasCoordinates) {
      wellsection::Well w;
      w.id = c.id;
      w.x = c.x;
      w.y = c.y;
      positioned << w;
    }
  const QStringList ordered = wellsection::orderWellsByPosition(usable, positioned);
  if (ordered == m_ids) {
    updateStatus();
    return ordered;
  }
  notifyAgentStructuralChange();
  m_ids = ordered;
  m_wells.clear();
  clearStrip();
  rebuildFiltered();
  rebuildItems();
  updateStatus();
  emit wellIdsChanged(m_ids);
  emit dataRequested(m_ids, m_tpl.mnemonics());
  return ordered;
}
