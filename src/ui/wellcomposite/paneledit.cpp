// 层：视图
// 综合图面板·编辑会话与导出（编辑模式/保存派生/sidecar/分层指派/导出打印预设）——自 wellcompositepanel.cpp 拆出（方向 66，行为零变更）
#include "wellcompositepanel.h"
#include "editsession.h"
#include "stratassignment.h"
#include <QDialog>
#include <QDir>
#include <QFile>
#include "../paleofiledialog.h"
#include <QFileInfo>
#include "../notifications/paleonotify.h"
#include <QPrintDialog>
#include <QPrinter>
#include <QSignalBlocker>

namespace WellComposite
{
// ----------------------------------------------------------------------------
// D3.x 编辑模式
// ----------------------------------------------------------------------------
void WellCompositePanel::setEditMode(bool on)
{
  if (m_boundaryAnnotationMode) on = m_boundaryAnnotationEditable;
  if (readOnlyActive() && on)
  {
    // D3.15 只读降级：拒绝进入并给出原因
    if (m_btnEdit)
    {
      const QSignalBlocker blocker(m_btnEdit);
      m_btnEdit->setChecked(false);
    }
    PaleoNotify::information(this, tr("不可编辑"), readOnlyMessage());
    return;
  }
  // 外部以 on=false 调用（只读降级/重装数据）同样回写按钮勾选态，避免按钮
  // 显示编辑中而画布已退出；屏蔽 toggled 防止回环。
  if (m_btnEdit && !m_boundaryAnnotationMode && m_btnEdit->isChecked() != on)
  {
    const QSignalBlocker blocker(m_btnEdit);
    m_btnEdit->setChecked(on);
  }
  m_canvas->setEditMode(on);
}

bool WellCompositePanel::editMode() const
{
  return m_canvas->editMode();
}

// F7-1：只读态（工程只读由 WellCompositeView::setReadOnly 下发；资产只读经
// EditSession）。两者任一成立都拒绝附属 sidecar 写入并刷新控件可用态。
void WellCompositePanel::setReadOnly(bool readOnly, const QString &reason)
{
  m_readOnly = readOnly;
  m_readOnlyReason = readOnly ? reason : QString();
  if (readOnly)
    setEditMode(false);
  if (m_editSession)
    m_editSession->setReadOnly(readOnly, m_readOnlyReason);
  refreshReadOnlyControls();
}

bool WellCompositePanel::readOnlyActive() const
{
  return m_readOnly || (m_editSession && m_editSession->isReadOnly());
}

QString WellCompositePanel::readOnlyMessage() const
{
  if (!m_readOnlyReason.isEmpty())
    return m_readOnlyReason;
  if (m_editSession && !m_editSession->readOnlyReason().isEmpty())
    return m_editSession->readOnlyReason();
  return m_readOnly ? tr("当前工程为只读状态，无法写入井组合附属数据。")
                    : tr("当前资产为只读（原始版本，或路径未授权）。");
}

void WellCompositePanel::refreshReadOnlyControls()
{
  const bool locked = readOnlyActive();
  if (m_btnEdit)
  {
    m_btnEdit->blockSignals(true);
    if (locked)
      m_btnEdit->setChecked(false);
    m_btnEdit->blockSignals(false);
    m_btnEdit->setEnabled(!locked && !m_boundaryAnnotationMode);
  }
  if (m_btnSaveDerived)
    m_btnSaveDerived->setEnabled(!locked && !m_boundaryAnnotationMode);
  // 道配置/曲线覆盖层写入口：只读下禁用（openCurveConfigDialog /
  // onTrackConfigRequested 入口亦有守卫）。
  if (m_btnConfigCurves)
    m_btnConfigCurves->setEnabled(!locked);
  // 书签按钮保留可用（跳转只读安全），菜单内的添加/清除写动作按只读态隐藏。
}

void WellCompositePanel::setBoundaryAnnotationMode(bool on, bool editable)
{
  m_boundaryAnnotationMode = on;
  m_boundaryAnnotationEditable = on && editable;
  m_btnEdit->setEnabled(!on && !readOnlyActive());
  m_btnSaveDerived->setVisible(!on);
  // 并排比较中读数换行不得改变某一井的道体起点，避免基准面像素错位。
  if (on) m_lblStatus->setFixedHeight(m_lblStatus->fontMetrics().lineSpacing()*2);
  else { m_lblStatus->setMinimumHeight(0); m_lblStatus->setMaximumHeight(QWIDGETSIZE_MAX); }
  m_canvas->setEditMode(on && editable);
}

bool WellCompositePanel::saveDerived()
{
  if (readOnlyActive())
  {
    if (m_lblStatus)
      m_lblStatus->setText(readOnlyMessage());
    return false;
  }
  if (!m_editSession || !m_editSession->isDirty())
    return false;

  // D3.3 派生文档 + manifest 风格摘要（落盘由壳接 derivedDocumentReady；测试
  // 直接断言信号携带的文档内容与审计摘要）
  const ComprehensiveWellData derived = m_editSession->buildDerivedDocument();
  const QString summary = m_editSession->buildManifestStyleSummary();

  // D3.11 审计摘要同步 sidecar（auditLog 在各编辑操作时已逐条累积）。
  // sidecar 保存失败不得 markSaved()——否则脏态被清掉，钉注/书签/编辑审计
  // 静默丢失且没有重试路径（保存失败后状态残留即重试入口）。
  // 先写 sidecar 再登记派生：旧序先 emit 登记 DERIVED 版本、后写 sidecar，
  // sidecar 失败后重试会重复登记同内容版本（或提示失败但 catalog 已落库）。
  const bool sidecarOk = !m_store || persistSidecar();
  if (!sidecarOk)
    return false;

  // D1（wave/deepen-perf）：审计逐条随行——壳侧登记写「编辑审计」工作表。
  // #1386：登记结果经 completeDerivedSave 同步回填（直连信号）；失败不得
  // markSaved——否则脏态被清掉，再保存报「没有可保存的编辑」、关窗不再询问，
  // 编辑静默丢失且没有重试路径。
  m_derivedSaveReported = false;
  m_derivedSaveOk = false;
  m_derivedSaveError.clear();
  emit derivedDocumentReady(derived, summary, m_editSession->auditLines());
  // 视图内面板（WellCompositeView）须接入派生 sink：无接收者时不得假成功清脏
  //（否则 DERIVED 版本未登记、编辑静默丢失）。
  if (!m_derivedSaveReported && property("paleo.requireDerivedSink").toBool())
  {
    m_lblStatus->setText(tr("派生版本登记未完成：未接入派生保存"));
    return false;
  }
  if (m_derivedSaveReported && !m_derivedSaveOk)
  {
    m_lblStatus->setText(tr("派生版本登记失败：%1").arg(m_derivedSaveError));
    return false;
  }

  m_editSession->markSaved();
  return true;
}

void WellCompositePanel::completeDerivedSave(bool ok, const QString &error)
{
  m_derivedSaveReported = true;
  m_derivedSaveOk = ok;
  m_derivedSaveError = error;
}

bool WellCompositePanel::hasUnsavedDerivedEdits() const
{
  return m_editSession && m_editSession->isDirty();
}

bool WellCompositePanel::resolveUnsavedEdits()
{
  if (!hasUnsavedDerivedEdits())
    return true;
  const auto choice = PaleoNotify::askSaveDiscard(
      this, PaleoNotify::AskIcon::Question, tr("TOP 编辑尚未保存"),
      tr("本预览有未保存的 TOP 编辑。关闭前是否保存派生？"),
      tr("保存派生"), tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  if (choice == PaleoNotify::SaveChoice::Save)
    return saveDerived();
  return true;
}

void WellCompositePanel::setHighContrast(bool on)
{
  m_highContrast = on;
  m_canvas->setHighContrast(on);
}

void WellCompositePanel::onMarkerMoved(const QString &name, double newDepth, bool freePlacement)
{
  if (m_boundaryAnnotationMode) {
    if (m_boundaryAnnotationEditable) emit boundaryDepthEdited(name, newDepth, freePlacement);
    return;
  }
  if (!m_editSession)
    return;

  // D3.10 源冲突检测：编辑时源文件被动过 → 警告（重载/分叉由用户选）
  if (!m_sourceDataPath.isEmpty())
  {
    const qint64 cur = QFileInfo(m_sourceDataPath).lastModified().toMSecsSinceEpoch();
    if (m_editSession->sourceChanged(cur))
      m_editSession->checkSourceConflict(cur); // 内部发 sourceConflictDetected
  }

  m_editSession->moveMarker(name, newDepth); // undo 栈 + 审计；documentChanged → 重同步
}

// ----------------------------------------------------------------------------
// sidecar
// ----------------------------------------------------------------------------
void WellCompositePanel::loadSidecar()
{
  if (!m_store)
    return;

  m_canvas->setPins(m_store->pins());
  m_bookmarks = m_store->bookmarks();

  // D3.12 曲线量程/单位覆盖层应用（源 LAS 不动）
  const QVariantMap ov = m_store->curveOverrides();
  if (!ov.isEmpty())
  {
    for (const auto &t : m_canvas->tracks())
    {
      if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
      {
        QVector<CurveData> curves = ct->curves();
        for (auto &c : curves)
        {
          const QVariantMap o = ov.value(c.name).toMap();
          if (!o.isEmpty())
            c = applyCurveOverride(c, o);
        }
        ct->setCurves(curves);
      }
    }
  }

  // D3.6 地层指派应用（stratigraphyIntervals 补齐未识别层名的系/统）
  const auto assigns = m_store->stratAssignments();
  if (!assigns.isEmpty() && m_editSession)
  {
    for (const auto &t : m_canvas->tracks())
    {
      if (auto sc = std::dynamic_pointer_cast<StratigraphyCompoundTrack>(t))
        sc->setIntervals(StratAssign::applyAssignments(sc->intervals(), assigns));
    }
  }
  m_canvas->updateAll();
}

bool WellCompositePanel::persistSidecar()
{
  if (!m_store)
    return false;
  if (readOnlyActive())
  {
    // F7-1：只读工程/只读会话不得写 <源>.wc.json（逻辑只读边界，非文件系统
    // 只读）。入口统一拒绝并给状态行提示，调用方保留未持久化态。
    const QString reason = readOnlyMessage();
    if (m_lblStatus)
      m_lblStatus->setText(reason);
    return false;
  }
  QString blocked;
  if (agentSidecarWriteBlocked(&blocked))
  {
    // K2：助手只读打开遇到坏 sidecar 未修复——如实失败，不覆盖源旁文件。
    PaleoNotify::warning(this, tr("井组合数据保存失败"), blocked);
    if (m_lblStatus)
      m_lblStatus->setText(blocked);
    return false;
  }
  if (m_store->save())
    return true;
  // 保存失败如实上报：旧实现在全部 8 处调用点丢弃 save() 的 bool，钉注/书签/
  // 地层指派/曲线覆盖层写不上去却毫无提示，用户以为已持久化。
  PaleoNotify::warning(this, tr("井组合数据保存失败"),
                       tr("无法写入 %1，本次修改未持久化，请重试或检查目录权限。")
                           .arg(QDir::toNativeSeparators(m_store->sidecarPath())));
  if (m_lblStatus)
    m_lblStatus->setText(tr("保存失败: %1").arg(QDir::toNativeSeparators(m_store->sidecarPath())));
  return false;
}

void WellCompositePanel::saveSidecar()
{
  if (!m_store || readOnlyActive())
    return;
  m_store->setPins(m_canvas->pins());
  m_store->setBookmarks(m_bookmarks);
  persistSidecar();
}

void WellCompositePanel::applyStratAssignments(QVector<FormationInterval> *formations) const
{
  // 遗留接口兼容（指派直接作用于 stratigraphyIntervals 展示层，不污染源数据）
  Q_UNUSED(formations);
}

// ----------------------------------------------------------------------------
// 导出（D4.x；引擎实现见 exportengine）
// ----------------------------------------------------------------------------
void WellCompositePanel::exportCurrent(ExportEngine::Format format)
{
  QString filter;
  QString ext;
  switch (format)
  {
  case ExportEngine::Format::Png: filter = tr("PNG 图像 (*.png)"); ext = QStringLiteral("png"); break;
  case ExportEngine::Format::Svg: filter = tr("SVG 矢量 (*.svg)"); ext = QStringLiteral("svg"); break;
  default: filter = tr("PDF 文档 (*.pdf)"); ext = QStringLiteral("pdf"); break;
  }

  const QString suggested = QStringLiteral("%1_综合柱状图.%2").arg(m_wellName.isEmpty() ? QStringLiteral("well") : m_wellName, ext);
  QString path = PaleoFileDialog::getSaveFileName(this, tr("导出综合柱状图"), suggested, filter);
  if (path.isEmpty())
    return;

  ExportEngine::Options opt;
  opt.scaleRatio = m_canvas->scaleRatio();
  opt.topDepth = m_canvas->minDepth();
  opt.bottomDepth = m_canvas->maxDepth();
  opt.includeHeader = true;
  opt.includeLegend = true;
  opt.dpi = 300;
  opt.wellName = m_wellName;
  opt.projectName = m_projectName;

  const QString err = ExportEngine::exportCanvas(*m_canvas, m_data, format, path, opt);
  if (!err.isEmpty())
    PaleoNotify::warning(this, tr("导出失败"), err);
  else
    m_lblStatus->setText(tr("已导出: %1").arg(path));
}

void WellCompositePanel::printCurrent()
{
  // D3（wave/deepen-perf）原生打印接线：有系统打印机 → QPrintDialog + QPrinter
  //（与 PDF 导出同一分页渲染管线 exportToPagedDevice；取消 = 用户意图静默返回）。
  // 无打印环境（offscreen/无打印服务）→ 降级为 PDF 导出（QPdfWriter 即打印
  // 数据流，wave/wellcomposite D4.8 决策语义保持）。
  if (ExportEngine::nativePrintAvailable())
  {
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Portrait,
                                      QMarginsF(12, 14, 12, 14), QPageLayout::Millimeter));
    printer.setDocName(QStringLiteral("%1_综合柱状图").arg(
        m_wellName.isEmpty() ? QStringLiteral("well") : m_wellName));
    QPrintDialog dlg(&printer, this);
    dlg.setWindowTitle(tr("打印综合柱状图"));
    if (dlg.exec() != QDialog::Accepted)
      return;

    ExportEngine::Options opt;
    opt.scaleRatio = m_canvas->scaleRatio();
    opt.topDepth = m_canvas->minDepth();
    opt.bottomDepth = m_canvas->maxDepth();
    opt.includeHeader = true;
    opt.includeLegend = true;
    opt.wellName = m_wellName;
    opt.projectName = m_projectName;
    const QString err = ExportEngine::exportToPagedDevice(*m_canvas, m_data, printer, opt);
    if (!err.isEmpty())
      PaleoNotify::warning(this, tr("打印失败"), err);
    else
      m_lblStatus->setText(tr("已发送到打印机: %1").arg(printer.printerName()));
    return;
  }
  m_lblStatus->setText(tr("未检测到系统打印机——打印降级为导出 PDF"));
  exportCurrent(ExportEngine::Format::Pdf);
}

void WellCompositePanel::manageExportPresets()
{
  if (!m_store)
  {
    PaleoNotify::information(this, tr("导出预设"), tr("加载井数据后可用（预设按源数据 sidecar 保存）。"));
    return;
  }

  QStringList rows;
  const auto presets = m_store->exportPresets();
  for (const auto &p : presets)
    rows << QStringLiteral("%1 [%2 %3dpi]").arg(p.name, p.format, QString::number(p.dpi));
  PaleoNotify::report(this, tr("导出预设"),
                           rows.isEmpty() ? tr("暂无预设。导出一次后可经 sidecar 保存。")
                                          : rows.join(QLatin1Char('\n')));
}

} // namespace WellComposite
