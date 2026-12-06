// 层：视图
#pragma once

#include <QVariantList>
#include <QString>
#include <QStringList>

class QSettings;

QVariantList loadViewSession(QSettings &settings, const QString &projectPath);
void saveViewSession(QSettings &settings, const QString &projectPath,
                     const QVariantList &session, const QStringList &recentProjects);
