// 层：视图
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

class MappingReferencePanel;

namespace paleo::workbench {

// Explicit registry for reference views. Controllers never walk the window tree.
class MappingReferencePanelRegistry final : public QObject
{
  public:
    explicit MappingReferencePanelRegistry(QObject *parent = nullptr) : QObject(parent) {}
    void add(MappingReferencePanel *panel);
    void remove(MappingReferencePanel *panel);
    QList<MappingReferencePanel *> panels() const;

  private:
    QList<QPointer<MappingReferencePanel>> m_panels;
};

} // namespace paleo::workbench
