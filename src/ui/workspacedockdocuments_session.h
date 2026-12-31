// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantList>

class QSettings;

PALEO_DOMAIN_UI_WELLS_EXPORT QVariantList loadViewSession(QSettings &settings, const QString &projectPath);
PALEO_DOMAIN_UI_WELLS_EXPORT void saveViewSession(QSettings &settings, const QString &projectPath,
                                                  const QVariantList &session,
                                                  const QStringList &recentProjects);
PALEO_DOMAIN_UI_WELLS_EXPORT QByteArray loadViewDockLayout(QSettings &settings, const QString &projectPath);
PALEO_DOMAIN_UI_WELLS_EXPORT void saveViewDockLayout(QSettings &settings, const QString &projectPath,
                                                     const QByteArray &layout,
                                                     const QStringList &recentProjects);
PALEO_DOMAIN_UI_WELLS_EXPORT QByteArray loadGlobalDockLayout(QSettings &settings);
PALEO_DOMAIN_UI_WELLS_EXPORT void saveGlobalDockLayout(QSettings &settings, const QByteArray &layout);
PALEO_DOMAIN_UI_WELLS_EXPORT QString encodeProjectDockLayout(const QByteArray &layout);
PALEO_DOMAIN_UI_WELLS_EXPORT QByteArray decodeProjectDockLayout(const QString &encoded);
PALEO_DOMAIN_UI_WELLS_EXPORT QList<QByteArray> candidateDockLayouts(QSettings &settings,
                                                                    const QString &projectPath,
                                                                    const QString &projectEncoded = {});
