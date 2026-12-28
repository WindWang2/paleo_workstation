// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ai/aiassistdock.h"
#include "../metadata/paleoprojectstore.h"
#include "../qgis/qgisprojectservice.h"
#include "../workflow/aichatcontroller.h"
#include "../workflow/folderimport.h"
#include <QDir>
#include "paleofiledialog.h"
#include "paleoprompt.h"
#include <QFileInfo>
#include <QStatusBar>
#include "paleonotify.h"

namespace {
QString outcomeText(const FolderRowResult &row) {
  switch (row.outcome) {
  case FolderRowResult::Outcome::Imported: return PaleoMainWindow::tr("已导入");
  case FolderRowResult::Outcome::Unresolved: return PaleoMainWindow::tr("已登记，关联待解析");
  case FolderRowResult::Outcome::Failed: return PaleoMainWindow::tr("导入失败");
  case FolderRowResult::Outcome::Skipped:
    return row.assetId.isEmpty() ? PaleoMainWindow::tr("已跳过") : PaleoMainWindow::tr("项目中已有相同内容");
  }
  return {};
}

QString importReceipt(const QString &project, const QVector<FolderRowResult> &rows,
                      const QString &error, bool cancelled) {
  QStringList lines{PaleoMainWindow::tr("工程「%1」文件导入结果").arg(project)};
  if (cancelled) lines << PaleoMainWindow::tr("已取消导入。");
  if (!error.isEmpty()) lines << PaleoMainWindow::tr("导入遇到错误。");
  constexpr int visibleRows = 12;
  for (int i = 0; i < qMin<qsizetype>(rows.size(), visibleRows); ++i) {
    const auto &row = rows.at(i);
    QStringList fields{QFileInfo(row.path).fileName().simplified().left(128), outcomeText(row)};
    if (!row.classifiedType.isEmpty()) fields << row.classifiedType;
    if (!row.assetId.isEmpty()) fields << PaleoMainWindow::tr("资产 ID %1").arg(row.assetId);
    lines << fields.join(QStringLiteral(" · "));
  }
  if (rows.size() > visibleRows)
    lines << PaleoMainWindow::tr("共 %1 项，已列出前 %2 项。").arg(rows.size()).arg(visibleRows);
  return lines.join(QLatin1Char('\n'));
}
}

namespace {
QString legacySender(QWidget *window) {
  if (!window) return QString{};
  PaleoPrompt::TextOptions opt;
  opt.allowEmpty = true; // 原 QInputDialog 无 ok 出参：确认空串与取消都返回空串
  return PaleoPrompt::getText(window, PaleoMainWindow::tr("旧包的来源工程"),
      PaleoMainWindow::tr("输入发送方的稳定工程标识。再次接收同一工程的资料时请使用相同标识。"),
      opt).value_or(QString{});
}
QString receiptSummary(qsizetype count, qsizetype reused, const QString &error, bool cancelled) {
  QString text = PaleoMainWindow::tr("原件已收 %1 份，其中 %2 份为此前收件。").arg(count).arg(reused);
  if (cancelled) text += PaleoMainWindow::tr("接收已取消。");
  if (!error.isEmpty()) text += QLatin1Char('\n') + error;
  return text;
}
}

void PaleoMainWindow::pickOriginalPackage(quint64 session) {
  if (!folderImportWorkflow()) {
    paleo::ui::PaleoNotify::statusHint(this, tr("文件导入编排未注入，无法接收原件包"), 8000);
    return;
  }
  const QString directory = PaleoFileDialog::getExistingDirectory(this, tr("选择 LAS 或 SEG-Y 原件包目录"));
  if (directory.isEmpty()) return;
  const QPointer<PaleoMainWindow> window(this);
  const auto current = [window, session] {
    return window && window->agentImportUnavailableReason().isEmpty() &&
           window->m_impl->m_projectSvc->sessionId() == session;
  };
  folderImportWorkflow()->receiveOriginalPackage(directory, current,
    [window, current](const QStringList &files, qsizetype reused, const QString &error, bool cancelled) {
      if (!window || !current()) return;
      paleo::ui::PaleoNotify::statusHint(window, receiptSummary(files.size(), reused, error, cancelled), 15000);
      if (!files.isEmpty() && !cancelled)
        window->runFilesImportAt(window->m_impl->m_importSvc, files, QStringLiteral("files"));
    }, [window] { return legacySender(window); });
}

QString PaleoMainWindow::agentImportUnavailableReason() const {
  if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty()) return tr("请先打开可写工程");
  if (m_impl->m_projectSvc->isOpening()) return tr("工程正在切换，请稍后再导入");
  if (isProjectReadOnly() || m_impl->m_projectSvc->isReadOnly()) return tr("当前工程只读，无法导入文件");
  if (!m_impl->m_importSvc) return tr("工程导入服务未接入");
  if (!m_impl->m_folderImportWf) return tr("文件导入编排未注入");
  return {};
}

void PaleoMainWindow::wireAgentFileImport(AiAssistDock *dock) {
  const auto refresh = [this, dock] {
    dock->setFileImportContext(m_impl->m_projectSvc ? m_impl->m_projectSvc->sessionId() : 0, agentImportUnavailableReason());
  };
  refresh();
  if (m_impl->m_projectSvc) {
    connect(m_impl->m_projectSvc, &QgisProjectService::openActiveChanged, dock, refresh);
    connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, dock, refresh);
    connect(m_impl->m_projectSvc, &QgisProjectService::projectClosed, dock, refresh);
    connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, dock, [dock] {
      dock->setFileImportContext(0, tr("工程正在切换，请稍后再导入"));
    });
  }
  if (m_impl->m_projectStore)
    connect(m_impl->m_projectStore, &PaleoProjectStore::readOnlyChanged, dock, refresh);
  connect(dock, &AiAssistDock::importFilesRequested, this,
    [this, dock](const QStringList &paths, quint64 projectSession) {
      const QPointer<PaleoMainWindow> window(this);
      const QPointer<AiChatController> chat(dock->controller());
      const QPointer<AiAssistDock> panel(dock);
      const auto current = [window, projectSession] {
        return window && window->agentImportUnavailableReason().isEmpty() &&
               window->m_impl->m_projectSvc->sessionId() == projectSession;
      };
      if (!current() || !chat || paths.isEmpty()) {
        dock->showFileImportStatus(tr("无法导入；请在当前可写工程中重新选择文件。"));
        return;
      }
      const QString session = chat->session().id;
      const QString project = QFileInfo(m_impl->m_projectSvc->projectPath()).dir().dirName().simplified().left(128);
      const auto record = [chat, session, window](const QString &text) {
        if (!chat) return;
        QString error;
        if (!chat->recordImportReceipt(session, text, &error) && window)
          paleo::ui::PaleoNotify::statusHint(window, tr("文件导入记录未能保存：%1").arg(error), 10000);
      };
      record(tr("已选择 %1 个文件导入工程「%2」。").arg(paths.size()).arg(project));
      if (!current() || !panel) {
        record(tr("工程已变化，所选文件尚未导入。"));
        return;
      }
      panel->showFileImportStatus(tr("正在识别并导入所选文件…"));
      const FileImportReport report = [current, chat, session, panel, record, project](
          const QVector<FolderRowResult> &rows, const QString &error, bool cancelled) {
        if (rows.isEmpty() && error.isEmpty() && !cancelled)
          return;
        record(importReceipt(project, rows, error, cancelled));
        if (!current() || !panel || !chat || panel->controller() != chat || chat->session().id != session)
          return;
        QStringList details;
        if (!error.isEmpty()) details << error.left(240);
        for (const auto &row : rows) {
          if (details.size() >= 3) break;
          if (row.outcome == FolderRowResult::Outcome::Failed && !row.message.isEmpty())
            details << tr("%1：%2").arg(QFileInfo(row.path).fileName(), row.message.left(240));
        }
        panel->showFileImportStatus(details.join(QLatin1Char('\n')));
      };
      folderImportWorkflow()->importAgentAttachments(paths, current, report,
        [window, current, projectSession, panel, chat, session, report](const QVector<FolderPreviewRow> &preview) {
          if (!current() || preview.isEmpty()) return;
          if (panel && chat && panel->controller() == chat && chat->session().id == session)
            panel->showFileImportStatus(tr("请核对待确认文件的类型或关联。"));
          QStringList reviewPaths;
          for (const auto &row : preview) reviewPaths << row.path;
          window->confirmFileImport(reviewPaths, preview, {}, projectSession, report);
        }, [current, chat, session, panel, record](const QStringList &files, qsizetype reused, const QString &error, bool cancelled) {
          const auto summary = receiptSummary(files.size(), reused, error, cancelled);
          record(summary);
          if (current() && panel && chat && panel->controller() == chat && chat->session().id == session)
            panel->showFileImportStatus(summary);
        }, [current, window] { return current() ? legacySender(window) : QString{}; });
    });
}
