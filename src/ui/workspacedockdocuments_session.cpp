// 层：视图
#include "workspacedockdocuments_session.h"

#include <QCryptographicHash>
#include <QSet>
#include <QSettings>

namespace {
constexpr const char *kGlobalDockLayoutV2Key = "ui/workspace/dockLayoutV2";
constexpr const char *kGlobalDockLayoutLegacyKey = "ui/workspace/dockLayout";
constexpr const char *kProjectLayoutPrefix = "v2:";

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

QByteArray loadGlobalDockLayout(QSettings &settings)
{
  const QByteArray v2 = settings.value(QLatin1String(kGlobalDockLayoutV2Key)).toByteArray();
  if (!v2.isEmpty()) return v2;
  return settings.value(QLatin1String(kGlobalDockLayoutLegacyKey)).toByteArray();
}

void saveGlobalDockLayout(QSettings &settings, const QByteArray &layout)
{
  if (layout.isEmpty())
    settings.remove(QLatin1String(kGlobalDockLayoutV2Key));
  else
    settings.setValue(QLatin1String(kGlobalDockLayoutV2Key), layout);
}

QString encodeProjectDockLayout(const QByteArray &layout)
{
  if (layout.isEmpty()) return {};
  return QLatin1String(kProjectLayoutPrefix) + QString::fromLatin1(layout.toBase64());
}

QByteArray decodeProjectDockLayout(const QString &encoded)
{
  QString trimmed = encoded.trimmed();
  if (trimmed.isEmpty()) return {};
  const QLatin1String prefix(kProjectLayoutPrefix);
  if (trimmed.startsWith(prefix)) trimmed = trimmed.mid(prefix.size());
  if (trimmed.isEmpty()) return {};
  const auto res = QByteArray::fromBase64Encoding(
      trimmed.toLatin1(),
      QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
  if (res.decodingStatus != QByteArray::Base64DecodingStatus::Ok || res.decoded.size() < 8)
    return {};
  return res.decoded;
}

QList<QByteArray> candidateDockLayouts(QSettings &settings, const QString &projectPath,
                                       const QString &projectEncoded)
{
  QList<QByteArray> out;
  auto pushUnique = [&out](const QByteArray &bytes) {
    if (!bytes.isEmpty() && !out.contains(bytes)) out.append(bytes);
  };
  pushUnique(loadViewDockLayout(settings, projectPath));
  pushUnique(decodeProjectDockLayout(projectEncoded));
  pushUnique(loadGlobalDockLayout(settings));
  return out;
}
