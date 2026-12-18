// 层：数据
#pragma once

#include "../domain/seismic/seismicsectionobject.h"
#include <QString>

class PaleoProjectStore;

namespace metadata {

// metadata/seismicsectionobjectstore — 地震剖面一级数据对象在 project.sqlite 的持久化面。
// 表 seismic_section_objects 经 MetaStore user_version 门与 FaultSetStore/WellSectionStore 共库；
// 写一律经 PaleoProjectStore::enqueueWrite（无注入时同步直写供单元测试使用）。
class SeismicSectionObjectStore {
public:
  explicit SeismicSectionObjectStore(const QString &metaSqlitePath = QString(),
                                       PaleoProjectStore *projectStore = nullptr);

  bool open(QString *error = nullptr);
  void rebind(const QString &metaSqlitePath, PaleoProjectStore *projectStore);

  void setReadOnly(bool readOnly) { m_readOnly = readOnly; }
  bool isReadOnly() const { return m_readOnly; }
  QString dbPath() const { return m_dbPath; }

  bool loadAll(paleo::seismicobj::SeismicSectionCollection *out, QString *error = nullptr) const;
  bool saveSection(const paleo::seismicobj::SeismicSectionObject &section, QString *error = nullptr);
  bool removeSection(const QString &sectionId, QString *error = nullptr);
  bool saveAll(const paleo::seismicobj::SeismicSectionCollection &collection, QString *error = nullptr);

private:
  QString m_dbPath;
  PaleoProjectStore *m_store = nullptr;
  bool m_readOnly = false;
};

} // namespace metadata
