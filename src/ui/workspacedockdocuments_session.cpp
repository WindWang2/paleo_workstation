// 层：视图
#include "workspacedockdocuments_session.h"

#include <QCryptographicHash>
#include <QSet>
#include <QSettings>

namespace {
QString projectKey(const QString &projectPath)
{
  const QByteArray digest =
      QCryptographicHash::hash(projectPath.toUtf8(), QCryptographicHash::Sha1).toHex();
  return QStringLiteral("viewDocuments/project/%1/session").arg(QString::fromLatin1(digest));
}

QString projectDockLayoutKey(const QString &projectPath)
{
  const QByteArray digest =
      QCryptographicHash::hash(projectPath.toUtf8(), QCryptographicHash::Sha1).toHex();
  return QStringLiteral("viewDocuments/project/%1/dockLayout").arg(QString::fromLatin1(digest));
}

void pruneRecentGroups(QSettings &settings, const QStringList &recentProjects)
{
  QSet<QString> recent;
  for (const QString &path : recentProjects) {
    const QByteArray digest =
        QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex();
    recent.insert(QString::fromLatin1(digest));
  }
  settings.beginGroup(QStringLiteral("viewDocuments/project"));
  const QStringList groups = settings.childGroups();
  for (const QString &group : groups)
    if (!recent.contains(group)) settings.remove(group);
  settings.endGroup();
}
} // namespace

QVariantList loadViewSession(QSettings &settings, const QString &projectPath)
{
  if (projectPath.isEmpty()) return {};
  return settings.value(projectKey(projectPath)).toList();
}

void saveViewSession(QSettings &settings, const QString &projectPath,
                     const QVariantList &session, const QStringList &recentProjects)
{
  if (projectPath.isEmpty()) return;
  pruneRecentGroups(settings, recentProjects);
  settings.setValue(projectKey(projectPath), session);
}

QByteArray loadViewDockLayout(QSettings &settings, const QString &projectPath)
{
  if (projectPath.isEmpty()) return {};
  return settings.value(projectDockLayoutKey(projectPath)).toByteArray();
}

void saveViewDockLayout(QSettings &settings, const QString &projectPath,
                        const QByteArray &layout, const QStringList &recentProjects)
{
  if (projectPath.isEmpty()) return;
  pruneRecentGroups(settings, recentProjects);
  if (layout.isEmpty())
    settings.remove(projectDockLayoutKey(projectPath));
  else
    settings.setValue(projectDockLayoutKey(projectPath), layout);
}
