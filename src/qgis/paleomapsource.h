// 层：QGIS 封装
#pragma once
#include "domain/result.h"
#include <QVariantMap>
#include <QVector>
#include <functional>
namespace PaleoMapSource {
// Inspect private providers; unreferenced pictures remain reference documents.
QVariantMap inspect(const QString &path, QString *error);
// Empty result with no error means this is not a recognized microfacies polygon.
QVariantMap normalizeFacies(const QString &source, const QString &output, const QVariantList &schema,
                           const QString &microField, const std::function<bool()> &cancelled, QString *error, const QString &targetCrs = {});
double surveyArea(const QVector<QVector<QPair<double, double>>> &polygons);
// Render a vector/raster map source directly to PNG without touching QgsProject.
paleo::VoidResult renderPreviewPng(const QString &sourcePath, const QString &suffix, const QString &outPngPath,
                                   QString *layerNameOut = nullptr, QString *crsOut = nullptr,
                                   int width = 640, int height = 480,
                                   bool overwrite = true);
}
