// qgis_app.h — paleo shim replacing QGIS's app export macros.
// The vendored editing tools are compiled into paleo_data_gis, not libqgis_app,
// so all APP_EXPORT symbols resolve inside the same shared library.
#ifndef QGIS_APP_H
#define QGIS_APP_H

#define APP_EXPORT
#define APP_NO_EXPORT

#endif // QGIS_APP_H
