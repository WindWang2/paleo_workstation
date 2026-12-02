// 层：功能
// workflow/aichattoolrunner_selection.cpp — M3 paleo.select_tools 异步调度壳。
#include "aichattoolrunner.h"

void AiChatToolRunner::setToolSelectionHandler(SelectionHandler handler, QObject *owner,
                                               std::function<QString()> executionGate) {
  m_selectionHandler = std::move(handler);
  m_selectionOwner = owner;
  m_selectionExecutionGate = std::move(executionGate);
  ++m_bindingRevision;
}

void AiChatToolRunner::runToolSelection(const ChatToolCall &call, const QJsonObject &args) {
  if (!m_selectionHandler || m_selectionOwner.isNull()) {
    finishActive(false, QJsonObject{{QStringLiteral("code"), QStringLiteral("selection_handler_unavailable")}});
    return;
  }
  QJsonObject payload;
  QString error;
  const bool ok = m_selectionHandler(call, args, &payload, &error);
  if (!ok) {
    if (payload.isEmpty())
      payload.insert(QStringLiteral("code"),
                     error.isEmpty() ? QStringLiteral("tool_selection_rejected") : error);
    finishActive(false, payload);
    return;
  }
  finishActive(true, payload);
}
