// 层：功能
#pragma once

#include "domain/paleoexport.h"
#include "closureeditstack.h"

// #978：工作台视图/属性撤销状态组件（显示比例、上图视野抑制旗标、会话外属性撤销栈）。
// 独立于 MappingWorkbench，可通过纯 QtCore 窄测试直接实例化验证。
// generation 仅在 resetForProject()（工程切换清空撤销栈）时递增；普通显示比例/旗标读写不抖动代次。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingViewState
{
  public:
    MappingViewState() = default;
    ~MappingViewState() = default;
    MappingViewState(const MappingViewState &) = delete;
    MappingViewState &operator=(const MappingViewState &) = delete;

    quint64 generation() const { return m_generation; }

    paleo::workflow::ClosureEditStack &edits() { return m_propertyEdits; }
    const paleo::workflow::ClosureEditStack &edits() const { return m_propertyEdits; }

    double &scale() { return m_displayScale; }
    const double &scale() const { return m_displayScale; }
    void setDisplayScale(double scale) { m_displayScale = scale; }

    bool &supFlag() { return m_suppressNextProductZoom; }
    const bool &supFlag() const { return m_suppressNextProductZoom; }

    bool &presFlag() { return m_preserveEditingView; }
    const bool &presFlag() const { return m_preserveEditingView; }

    // 与 MappingWorkbench 原内联 consumeSuppressedProductZoom 同式：读后只清 suppress 旗标，preserve 由 RAII 作用域恢复。
    bool consumeSuppressedProductZoom() noexcept
    {
      const bool v = m_suppressNextProductZoom || m_preserveEditingView;
      m_suppressNextProductZoom = false;
      return v;
    }

    // 工程切换（bindCatalog）：清空属性撤销历史并推进代次；不清 suppress 旗标（与既有 bindCatalog 行为一致）。
    void resetForProject();

  private:
    paleo::workflow::ClosureEditStack m_propertyEdits;
    double m_displayScale = 0;
    bool m_suppressNextProductZoom = false;
    bool m_preserveEditingView = false;
    quint64 m_generation = 0;
};
