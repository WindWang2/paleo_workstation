// 层：测试壳
// tests/k2_well_display_warnspy.h — K2：原生提示的取证夹具。
//
// 离屏平台下 PaleoNotify::warning 不弹模态框、只写 qWarning（无全局 ErrorHub 时），
// 所以「原生提示如实报告」按告警文本取证：收集 [PaleoNotify::warning] 前缀的告警，
// 其余消息转发给原处理器（测试日志不变）。
#pragma once
#include <QtGlobal>

#include <QStringList>

namespace k2_fixture
{

struct WarningSpy
{
  QStringList warnings;
  QtMessageHandler previous = nullptr;
  static inline WarningSpy *current = nullptr; // 头文件内联定义（多个测试共用）
  explicit WarningSpy() {
    current = this;
    previous = qInstallMessageHandler(&handle);
  }
  ~WarningSpy() {
    qInstallMessageHandler(previous);
    current = nullptr;
  }
  WarningSpy(const WarningSpy &) = delete;
  WarningSpy &operator=(const WarningSpy &) = delete;
  static void handle(QtMsgType type, const QMessageLogContext &context, const QString &text) {
    if (current && type == QtWarningMsg &&
        text.startsWith(QLatin1String("[PaleoNotify::warning]"))) {
      current->warnings << text;
      return;
    }
    if (current && current->previous)
      current->previous(type, context, text);
  }
  int count(const QString &needle) const {
    int n = 0;
    for (const QString &text : warnings)
      if (text.contains(needle))
        ++n;
    return n;
  }
};

} // namespace k2_fixture
