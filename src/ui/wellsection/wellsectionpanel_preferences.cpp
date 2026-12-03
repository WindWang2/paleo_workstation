// 层：视图
#include "wellsectionpanel.h"

#include <QCryptographicHash>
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
