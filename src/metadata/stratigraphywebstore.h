// 层：数据
#pragma once

#include <QJsonObject>
#include <QString>

class PaleoProjectStore;

namespace metadata {

struct StratigraphyWebRecord {
  QString interpretationId;
  QString revision;
  QJsonObject payload;
  QString sha256;
  int version = 0;
  QString updatedUtc;
  bool valid() const { return version > 0; }
};

// Versioned Web-compatible stratigraphy extension results, keyed to an exact
// Data_service interpretation revision. Payload is small JSON; large arrays stay
// in Data_service series or managed artifacts.
class StratigraphyWebStore {
public:
  explicit StratigraphyWebStore(const QString &metaSqlitePath = QString(),
                                PaleoProjectStore *projectStore = nullptr);
  bool open(QString *error = nullptr);
  void rebind(const QString &metaSqlitePath, PaleoProjectStore *projectStore);
  void setReadOnly(bool readOnly) { m_readOnly = readOnly; }
  bool isReadOnly() const { return m_readOnly; }

  bool save(const QString &interpretationId, const QString &revision,
            const QJsonObject &payload, int expectedVersion,
            StratigraphyWebRecord &out, QString *error = nullptr);
  StratigraphyWebRecord load(const QString &interpretationId, const QString &revision,
                             QString *error = nullptr) const;

private:
  QString m_dbPath;
  PaleoProjectStore *m_store = nullptr;
  bool m_readOnly = false;
};

} // namespace metadata
