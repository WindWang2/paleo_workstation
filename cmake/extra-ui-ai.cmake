# P2e：paleo_ui_ai —— AI dock / 配置 UI 生产 STATIC 切分。
# 叶子面板：不引入新 RESCAN；壳侧主窗粘合仍留 paleo_ui。

add_library(paleo_ui_ai STATIC)

target_sources(paleo_ui_ai PRIVATE
  src/ui/ai/aiassistdock.cpp
  src/ui/ai/aiassistdock_import.cpp
  src/ui/ai/aiassistdock_layout.cpp
  src/ui/ai/aiassistdock_sessions.cpp
  src/ui/ai/aiassistdock_transcript.cpp
  src/ui/ai/aiconfigurationwiring.cpp
  src/ui/ai/aicontextbar.cpp
  src/ui/ai/aiconversationcard.cpp
  src/ui/ai/aioperationdetailwidget.cpp
  src/ui/ai/aiplanreviewwidget.cpp
  src/ui/ai/aitoolresultview.cpp
  src/ui/ai/aitoolselectionstatus.cpp
  src/ui/ai/llmconfigdialog.cpp
  src/ui/ai/llmdiagnosticspanel.cpp
  src/ui/ai/pythonenvironmentdialog.cpp
)

target_sources(paleo_ui_ai PRIVATE
  src/ui/ai/aiassistdock.h
  src/ui/ai/aiconfigurationwiring.h
  src/ui/ai/aicontextbar.h
  src/ui/ai/aiconversationcard.h
  src/ui/ai/aioperationdetailwidget.h
  src/ui/ai/aiplanreviewwidget.h
  src/ui/ai/aitoolresultview.h
  src/ui/ai/aitoolselectionstatus.h
  src/ui/ai/llmconfigdialog.h
  src/ui/ai/llmdiagnosticspanel.h
  src/ui/ai/pythonenvironmentdialog.h
)


# P4b：巨库吸干
target_sources(paleo_ui_ai PRIVATE
  src/ui/agentnavigationadapter.cpp
  src/ui/agentwelldisplayadapter.cpp
)
target_sources(paleo_ui_ai PRIVATE
  src/ui/agentnavigationadapter.h
  src/ui/agentwelldisplayadapter.h
)

# P4c：巨库吸干
target_sources(paleo_ui_ai PRIVATE
  src/ui/python/pythonconsolepanel.cpp
  src/ui/python/pythonreplpanel.cpp
)
target_sources(paleo_ui_ai PRIVATE
  src/ui/python/pythonconsolepanel.h
  src/ui/python/pythonreplpanel.h
)
target_include_directories(paleo_ui_ai PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_ai
  PUBLIC
    paleo_ui_preview
    paleo_ui_wellcomposite
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_workflow_aichat
    paleo_workflow_llmdiagnostics
    paleo_ai
    paleo_services_piagent
    paleo_services_preview
    Qt6::Widgets
    Qt6::Network
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_ai)

