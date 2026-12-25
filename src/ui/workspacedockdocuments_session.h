// 层：视图
#pragma once

#include <QByteArray>
#include <QVariantList>
#include <QString>
#include <QStringList>

class QSettings;

QVariantList loadViewSession(QSettings &settings, const QString &projectPath);
void saveViewSession(QSettings &settings, const QString &projectPath,
                     const QVariantList &session, const QStringList &recentProjects);
QByteArray loadViewDockLayout(QSettings &settings, const QString &projectPath);
void saveViewDockLayout(QSettings &settings, const QString &projectPath,
                        const QByteArray &layout, const QStringList &recentProjects);
