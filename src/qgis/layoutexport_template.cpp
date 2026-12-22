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
  const auto r = captureLayout(static_cast<QgsLayout *>(layout), out);
  if (!r && error)
    *error = r.message();
  return static_cast<bool>(r);
}

paleo::VoidResult captureLayout(QgsLayout *layout, LayoutSnapshot &out) {
  const auto fail = [](const QString &why) {
    return paleo::VoidResult::error(QStringLiteral("layout_snapshot_failed"), why,
                                   QVariantMap{{QStringLiteral("operation"), QStringLiteral("captureLayout")}});
  };
  if (!layout)
    return fail(QObject::tr("图件版面缺失"));
  QString reason;
  if (!captureProjectSnapshot(layout->project(), out.project, &reason))
    return fail(reason);
  QgsReadWriteContext context;
  out.xml.appendChild(layout->writeXml(out.xml, context));
  // 图面引用的图层 id（去重，保序）：worker 侧据此核对数据源可用性，并按同
  // 一顺序导出所选图层的成果数据。
  for (auto *item : layout->items())
    if (auto *map = dynamic_cast<QgsLayoutItemMap *>(item))
      for (auto *layer : map->layers())
        if (layer && !out.requiredLayerIds.contains(layer->id()))
          out.requiredLayerIds << layer->id();
  return paleo::VoidResult::ok(paleo::Unit{});
}

void deleteLayout(QgsPrintLayout *layout) {
  delete layout;
}

paleo::VoidResult captureLayoutObj(QObject *layout, LayoutSnapshot &out) {
  return captureLayout(qobject_cast<QgsLayout *>(layout), out);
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
  const auto r = saveLayoutTemplate(static_cast<QgsLayout *>(layout), path);
  if (!r && error)
    *error = r.message();
  return static_cast<bool>(r);
}

paleo::VoidResult saveLayoutTemplate(QgsLayout *layout, const QString &path) {
  const auto errR = [](const QString &msg) {
    return paleo::VoidResult::error(QStringLiteral("layout_template_failed"), msg,
                                   QVariantMap{{QStringLiteral("operation"), QStringLiteral("saveLayoutTemplate")}});
  };
  if (!layout)
    return errR(QObject::tr("图件版面缺失"));
  QgsReadWriteContext context;
  if (!layout->saveAsTemplate(path, context))
    return errR(QObject::tr("无法写出版面模板"));
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult loadLayoutTemplate(QgsLayout *layout, const QDomDocument &doc, bool clearExisting) {
  const auto errR = [](const QString &msg) {
    return paleo::VoidResult::error(QStringLiteral("layout_template_failed"), msg,
                                   QVariantMap{{QStringLiteral("operation"), QStringLiteral("loadLayoutTemplate")}});
  };
  if (!layout)
    return errR(QObject::tr("图件版面缺失"));
  bool loaded = false;
  layout->loadFromTemplate(doc, QgsReadWriteContext(), clearExisting, &loaded);
  if (!loaded)
    return errR(QObject::tr("模板套用失败"));
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult saveLayoutTemplateObj(QObject *layout, const QString &path) {
  return saveLayoutTemplate(qobject_cast<QgsLayout *>(layout), path);
}

paleo::VoidResult loadLayoutTemplateObj(QObject *layout, const QDomDocument &doc, bool clearExisting) {
  return loadLayoutTemplate(qobject_cast<QgsLayout *>(layout), doc, clearExisting);
}

ExportOutcome exportLayoutObj(QObject *layout, const QString &outPath, Format format,
                              double dpi, const PageRange &range,
                              const ExportOptions &options) {
  return exportLayout(qobject_cast<QgsLayout *>(layout), outPath, format, dpi, range, options);
}

} // namespace PaleoLayoutExport
