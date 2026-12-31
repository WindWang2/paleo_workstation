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
#include "paleofiledialog.h"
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
        router->registerScope(m_impl->m_faultPanel, nullptr, m_impl->m_faultPanel->undoTarget());
        connect(m_impl->m_faultPanel, &paleo::fault::FaultManagerPanel::undoStateChanged,
                router, &PaleoUndoGroupRouter::targetChanged);
        connect(m_impl->m_faultPanelDock, &QDockWidget::visibilityChanged, router, [dock = m_impl->m_faultPanelDock, panel = m_impl->m_faultPanel, router](bool visible) {
            if (!visible) {
                router->clearScopeFocus(dock);
                router->clearScopeFocus(panel);
            }
        });
        connect(m_impl->m_faultPanel, &paleo::fault::FaultManagerPanel::importWorldFaultRequested, this, [this] {
            const QString path = PaleoFileDialog::getOpenFileName(
                this, tr("导入三维断层 JSON (VDB_302)"), QString(),
                tr("三维断层 JSON (*.json *.bin);;所有文件 (*.*)"));
            if (path.isEmpty())
                return;
            paleo::faultsurf::FaultSurfaceWorkflow wf;
            const auto loadedList = wf.loadWorldFaultJsonMulti(path);
            if (loadedList.isEmpty() || !loadedList.first().ok) {
                const QString msg = loadedList.isEmpty() ? tr("断层文件为空") : loadedList.first().error;
                PaleoNotify::warning(this, tr("三维断层导入失败"), msg);
                return;
            }
            if (!m_impl->m_seismic3dPanel) {
                PaleoNotify::warning(this, tr("三维视口不可用"), tr("未找到三维地震视口面板"));
                return;
            }
            const auto &loaded = loadedList.first();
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
            if (loadedList.size() > 1) {
                PaleoNotify::information(
                    this, tr("已识别多条三维断层"),
                    tr("文件共含 %1 条断层，当前三维视口已显示首条：%2")
                        .arg(loadedList.size())
                        .arg(opts.title));
            }
        });
        bindUndoGroup(findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")));
        addDockWidget(Qt::RightDockWidgetArea, m_impl->m_faultPanelDock);
        if (m_impl->m_rightDock)
            tabifyDockWidget(m_impl->m_rightDock, m_impl->m_faultPanelDock);
        m_impl->m_faultPanelDock->hide(); // 跟其他专业 dock 同惯例：按需唤出
        if (m_impl->m_workspaceDocuments) {
            m_impl->m_workspaceDocuments->registerDockDocument(m_impl->m_faultPanelDock);
            connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::documentClosed, this,
                    [panel = m_impl->m_faultPanel, router](const QString &docId) {
                        if (docId == QLatin1String("faultPanelDock"))
                            router->clearScopeFocus(panel);
                    });
        }
    }
}
