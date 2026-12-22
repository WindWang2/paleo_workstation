// 层：功能
#pragma once

#include "domain/paleoexport.h"
#include "../domain/stratigraphicunit.h"

// #978：分析单元与分析侧队列旗标状态组件。
// generation（工程代次）仅在 resetForProject() 时递增；unitRevision（单元代次）仅在分析单元真实改变时递增，
// 两项计数互不干扰，便于缓存消费方按各自关注维度做失效判断。纯值状态，无 QGIS / DataCatalog 依赖。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingAnalysisUnitState
{
  public:
    MappingAnalysisUnitState() = default;
    ~MappingAnalysisUnitState() = default;

    quint64 generation() const { return m_generation; }
    quint64 unitRevision() const { return m_unitRevision; }

    paleo::strat::UnitSelection &unit() { return m_unit; }
    const paleo::strat::UnitSelection &unit() const { return m_unit; }

    bool &syncFlag() { return m_catalogSyncQueued; }
    const bool &syncFlag() const { return m_catalogSyncQueued; }

    bool &consFlag() { return m_consistencyQueued; }
    const bool &consFlag() const { return m_consistencyQueued; }

    // 仅在单元值真实变化时赋值并推进 unitRevision；返回是否发生变化。
    bool setUnitValue(const paleo::strat::UnitSelection &unit);

    // 工程切换（bindCatalog 的同步合并旗标复位）：复位 syncQueued 并推进工程代次（不动当前分析单元选择）。
    void resetForProject();

  private:
    paleo::strat::UnitSelection m_unit;
    bool m_catalogSyncQueued = false;
    bool m_consistencyQueued = false;
    quint64 m_generation = 0;
    quint64 m_unitRevision = 0;
};
