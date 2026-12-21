// 层：QGIS 封装
#include "layoutexport.h"

#include <QObject>

#include <memory>

#include <qgis.h>
#include <qgslayout.h>
#include <qgslayoutitemmap.h>
#include <qgsmaplayer.h>
#include <qgsprintlayout.h>
#include <qgsproject.h>
#include <qgsreadwritecontext.h>

namespace PaleoLayoutExport {

QString qgisVersion() { return Qgis::version(); }

bool captureLayout(QgsPrintLayout *layout, LayoutSnapshot &out, QString *error) {
  return captureLayout(static_cast<QgsLayout *>(layout), out, error);
}

bool captureLayout(QgsLayout *layout, LayoutSnapshot &out, QString *error) {
  const auto fail = [error](const QString &why) {
    if (error)
      *error = why;
    return false;
  };
  if (!layout)
    return fail(QObject::tr("图件版面缺失"));
  if (!captureProjectSnapshot(layout->project(), out.project, error))
    return false;
  QgsReadWriteContext context;
  out.xml.appendChild(layout->writeXml(out.xml, context));
  // 图面引用的图层 id（去重，保序）：worker 侧据此核对数据源可用性，并按同
  // 一顺序导出所选图层的成果数据。
  for (auto *item : layout->items())
    if (auto *map = dynamic_cast<QgsLayoutItemMap *>(item))
      for (auto *layer : map->layers())
        if (layer && !out.requiredLayerIds.contains(layer->id()))
          out.requiredLayerIds << layer->id();
  return true;
}

void deleteLayout(QgsPrintLayout *layout) {
  delete layout;
}

bool captureLayoutObj(QObject *layout, LayoutSnapshot &out, QString *error) {
  return captureLayout(qobject_cast<QgsLayout *>(layout), out, error);
}

void deleteLayoutObj(QObject *layout) {
  delete qobject_cast<QgsLayout *>(layout);
}

std::unique_ptr<LayoutHandle> rebuildLayout(QgsProject *project, const QDomDocument &xml,
                                            QString *error) {
  if (!project) {
    if (error)
      *error = QObject::tr("图件工程快照缺失");
    return nullptr;
  }
  std::unique_ptr<QgsPrintLayout> layout(new QgsPrintLayout(project));
  QgsReadWriteContext context;
  if (!layout->readXml(xml.documentElement(), xml, context)) {
    if (error)
      *error = QObject::tr("无法重建图件版面");
    return nullptr;
  }
  return std::make_unique<LayoutHandle>(std::move(layout));
}

bool validateLayoutLayers(QgsPrintLayout *layout, const QStringList &requiredLayerIds, QString *error) {
  if (!layout)
    return false;
  for (const auto &id : requiredLayerIds) {
    auto *layer = layout->project()->mapLayer(id);
    if (!layer || !layer->isValid()) {
      if (error)
        *error = QObject::tr("所选制图图层数据源不可用：%1").arg(id);
      return false;
    }
  }
  return true;
}

bool saveLayoutTemplate(QgsPrintLayout *layout, const QString &path, QString *error) {
  return saveLayoutTemplate(static_cast<QgsLayout *>(layout), path, error);
}

bool saveLayoutTemplate(QgsLayout *layout, const QString &path, QString *error) {
  if (!layout) {
    if (error)
      *error = QObject::tr("图件版面缺失");
    return false;
  }
  QgsReadWriteContext context;
  if (!layout->saveAsTemplate(path, context)) {
    if (error)
      *error = QObject::tr("无法写出版面模板");
    return false;
  }
  return true;
}

bool loadLayoutTemplate(QgsLayout *layout, const QDomDocument &doc, bool clearExisting,
                        QString *error) {
  if (!layout) {
    if (error)
      *error = QObject::tr("图件版面缺失");
    return false;
  }
  bool loaded = false;
  layout->loadFromTemplate(doc, QgsReadWriteContext(), clearExisting, &loaded);
  if (!loaded) {
    if (error)
      *error = QObject::tr("模板套用失败");
    return false;
  }
  return true;
}

bool saveLayoutTemplateObj(QObject *layout, const QString &path, QString *error) {
  return saveLayoutTemplate(qobject_cast<QgsLayout *>(layout), path, error);
}

bool loadLayoutTemplateObj(QObject *layout, const QDomDocument &doc, bool clearExisting,
                           QString *error) {
  return loadLayoutTemplate(qobject_cast<QgsLayout *>(layout), doc, clearExisting, error);
}

ExportOutcome exportLayoutObj(QObject *layout, const QString &outPath, Format format,
                              double dpi, const PageRange &range,
                              const ExportOptions &options) {
  return exportLayout(qobject_cast<QgsLayout *>(layout), outPath, format, dpi, range, options);
}

} // namespace PaleoLayoutExport
