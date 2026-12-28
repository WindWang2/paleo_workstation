// 层：视图
#include "paleofiledialog.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace PaleoFileDialog
{
namespace
{
constexpr auto kSettingsGroup = "PaleoFileDialog/lastDirectory/";

QString effectiveKey(const QString &scopeKey, const QString &caption)
{
    QString key = scopeKey.trimmed().isEmpty() ? caption.trimmed() : scopeKey.trimmed();
    if (key.isEmpty())
        key = QStringLiteral("default");
    // QSettings 以 '/' 分层；分组键里的斜杠会改变层级，统一替换。
    key.replace(QLatin1Char('/'), QLatin1Char('_'));
    key.replace(QLatin1Char('\\'), QLatin1Char('_'));
    return key;
}

QString fallbackDirectory()
{
    const QString home = QDir::homePath();
    if (!home.isEmpty() && QFileInfo(home).isDir())
        return home;
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (!docs.isEmpty() && QFileInfo(docs).isDir())
        return docs;
    return QDir::currentPath();
}

QString startDirectory(const QString &scopeKey, const QString &caption)
{
    const QString remembered = lastDirectory(effectiveKey(scopeKey, caption));
    if (!remembered.isEmpty() && QFileInfo(remembered).isDir())
        return remembered;
    return fallbackDirectory();
}

void rememberFromFile(const QString &scopeKey, const QString &caption, const QString &file)
{
    if (file.isEmpty())
        return;
    const QString dir = QFileInfo(file).absolutePath();
    if (!dir.isEmpty())
        rememberDirectory(effectiveKey(scopeKey, caption), dir);
}
} // namespace

QString lastDirectory(const QString &scopeKey)
{
    if (scopeKey.trimmed().isEmpty())
        return QString();
    QSettings settings;
    return settings.value(QLatin1String(kSettingsGroup) + effectiveKey(scopeKey, QString())).toString();
}

void rememberDirectory(const QString &scopeKey, const QString &directory)
{
    if (scopeKey.trimmed().isEmpty() || directory.isEmpty())
        return;
    QSettings settings;
    settings.setValue(QLatin1String(kSettingsGroup) + effectiveKey(scopeKey, QString()), QDir::cleanPath(directory));
}

QString initialPath(const QString &dir, const QString &scopeKey, const QString &caption)
{
    if (!dir.isEmpty())
    {
        const QFileInfo info(dir);
        if (info.isAbsolute())
            return dir;
        // 相对路径（通常是建议文件名）：放到记忆目录下。
        return QDir(startDirectory(scopeKey, caption)).filePath(dir);
    }
    return startDirectory(scopeKey, caption);
}

QString getOpenFileName(QWidget *parent, const QString &caption, const QString &dir, const QString &filter,
                        QString *selectedFilter, QFileDialog::Options options, const QString &scopeKey)
{
    const QString path = QFileDialog::getOpenFileName(parent, caption, initialPath(dir, scopeKey, caption), filter,
                                                      selectedFilter, options);
    rememberFromFile(scopeKey, caption, path);
    return path;
}

QStringList getOpenFileNames(QWidget *parent, const QString &caption, const QString &dir, const QString &filter,
                             QString *selectedFilter, QFileDialog::Options options, const QString &scopeKey)
{
    const QStringList paths = QFileDialog::getOpenFileNames(parent, caption, initialPath(dir, scopeKey, caption),
                                                            filter, selectedFilter, options);
    if (!paths.isEmpty())
        rememberFromFile(scopeKey, caption, paths.first());
    return paths;
}

QString getSaveFileName(QWidget *parent, const QString &caption, const QString &dir, const QString &filter,
                        QString *selectedFilter, QFileDialog::Options options, const QString &scopeKey)
{
    const QString path = QFileDialog::getSaveFileName(parent, caption, initialPath(dir, scopeKey, caption), filter,
                                                      selectedFilter, options);
    rememberFromFile(scopeKey, caption, path);
    return path;
}

QString getExistingDirectory(QWidget *parent, const QString &caption, const QString &dir,
                             QFileDialog::Options options, const QString &scopeKey)
{
    const QString path = QFileDialog::getExistingDirectory(parent, caption, initialPath(dir, scopeKey, caption), options);
    if (!path.isEmpty())
        rememberDirectory(effectiveKey(scopeKey, caption), path);
    return path;
}

} // namespace PaleoFileDialog
