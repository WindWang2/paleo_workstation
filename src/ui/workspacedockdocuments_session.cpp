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
  settings.setValue(projectKey(projectPath), session);
}
