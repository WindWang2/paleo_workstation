// 层：组装根
// appcontext_factories — 逐次操作对象工厂：对象仍随操作/面板创建，依赖装配统一归组装根。
#include "appcontext.h"

#include "../workflow/projectsetup.h"
#include "../workflow/wellsectionworkflow.h"

ProjectSetupWorkflow *AppContext::createProjectSetupWorkflow(QObject *parent) const
{
  auto *workflow = new ProjectSetupWorkflow(m_projectSvc, m_folderImportWf, parent);
  workflow->setRequiredProjectRoot(ProjectSetupWorkflow::defaultProjectVolume()); workflow->setMapImportServices(m_layerSvc, m_taskSvc);
  return workflow;
}

WellSectionWorkflow *AppContext::createWellSectionWorkflow(DataCatalog *catalog, QObject *parent) const
{
  auto *workflow = new WellSectionWorkflow(catalog, parent);
  workflow->setTaskService(m_taskSvc);
  workflow->setSeismicTaskService(m_seismicTaskSvc);
  return workflow;
}
