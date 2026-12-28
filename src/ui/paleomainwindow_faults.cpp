// 层：视图
// paleomainwindow_faults — goal/fault-interpretation 壳接线：
// 剖面 dock 挂断层编排器 + 右栏断层管理面板 dock。面板是纯视图，
// 意图全走 FaultInterpretationController。
#include "faults/faultmanagerpanel.h"
#include "edittools/editingtoolbar.h"
#include "edittools/undogrouprouter.h"
#include "notifications/paleonotify.h"
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "seismic3d/faultsurfacerenderer.h"
#include "seismic3d/seismic3dviewpanel.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "workflow/faultinterpretationcontroller.h"
#include "workflow/faultsurfaceworkflow.h"
#include "workspacedockdocuments.h"

#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>

void PaleoMainWindow::attachFaults(paleo::fault::FaultInterpretationController *controller)
{
    if (m_impl->m_seismicSectionDock)
        m_impl->m_seismicSectionDock->setFaultController(controller); // 剖面拾取 → FaultSet

    if (!m_impl->m_faultPanelDock) {
        m_impl->m_faultPanel = new paleo::fault::FaultManagerPanel(controller, m_impl->m_canvasCtl, this);
        m_impl->m_faultPanelDock = new PaleoDockWidget(tr("断层解释"), this);
        m_impl->m_faultPanelDock->setObjectName(QStringLiteral("faultPanelDock"));
        m_impl->m_faultPanelDock->setWidget(m_impl->m_faultPanel);
        m_impl->m_faultPanel->setUndoReadOnly(m_impl->m_isProjectReadOnly);
        auto *router = undoRouter();
        router->registerScope(m_impl->m_faultPanelDock, nullptr, m_impl->m_faultPanel->undoTarget());
        connect(m_impl->m_faultPanel, &paleo::fault::FaultManagerPanel::undoStateChanged,
                router, &PaleoUndoGroupRouter::targetChanged);
        connect(m_impl->m_faultPanelDock, &QDockWidget::visibilityChanged, router, [dock = m_impl->m_faultPanelDock, router](bool visible) {
            if (!visible)
                router->clearScopeFocus(dock);
        });
        connect(m_impl->m_faultPanel, &paleo::fault::FaultManagerPanel::importWorldFaultRequested, this, [this] {
            const QString path = QFileDialog::getOpenFileName(
                this, tr("导入三维断层 JSON (VDB_302)"), QString(),
                tr("三维断层 JSON (*.json *.bin);;所有文件 (*.*)"));
            if (path.isEmpty())
                return;
            paleo::faultsurf::FaultSurfaceWorkflow wf;
            const auto loaded = wf.loadWorldFaultJson(path);
            if (!loaded.ok) {
                PaleoNotify::warning(this, tr("三维断层导入失败"), loaded.error);
                return;
            }
            if (!m_impl->m_seismic3dPanel) {
                PaleoNotify::warning(this, tr("三维视口不可用"), tr("未找到三维地震视口面板"));
                return;
            }
            seismic::FaultSceneBuildOptions opts;
            opts.normalizeForScene = true;
            opts.useDepthColormap = true;
            opts.showBoundsBox = true;
            opts.stickCount = loaded.stickCount;
            opts.title = loaded.faultName.isEmpty()
                             ? QFileInfo(path).completeBaseName()
                             : (loaded.surveyName.isEmpty()
                                    ? loaded.faultName
                                    : QStringLiteral("%1 · %2").arg(loaded.faultName, loaded.surveyName));
            if (m_impl->m_workspaceDocuments)
                m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismic3dDock"));
            m_impl->m_seismic3dPanel->showWorldFaultSurface(seismic::makeFaultSceneMesh(loaded.mesh, opts));
        });
        bindUndoGroup(findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")));
        addDockWidget(Qt::RightDockWidgetArea, m_impl->m_faultPanelDock);
        if (m_impl->m_rightDock)
            tabifyDockWidget(m_impl->m_rightDock, m_impl->m_faultPanelDock);
        m_impl->m_faultPanelDock->hide(); // 跟其他专业 dock 同惯例：按需唤出
    }
}
