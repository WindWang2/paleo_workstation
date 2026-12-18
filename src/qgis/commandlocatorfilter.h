// 层：QGIS 封装
// qgis/commandlocatorfilter — Ctrl+K 命令搜索（UI 重设计 U1）。
//
// 列出 CommandRegistry 里带 Locator 入口的全部命令：可用的按匹配度排前，禁用的
// 照样列出并在说明里写原因（§35 禁用必带原因）；选中即经 CommandDispatcher 触发。
// 前缀 "cmd"（井位 "well"，层位 "hor"）；不带前缀时也参与搜索。
#pragma once
#include "domain/paleoexport.h"

#include "commandlocatorentry.h"

#include <qgslocatorfilter.h>

#include <QVector>

#include <functional>

class QgsFeedback;

class PALEO_DATA_GIS_EXPORT CommandLocatorFilter : public QgsLocatorFilter
{
  Q_OBJECT
public:
  using Entry = CommandLocatorEntry;
  using ListFn = std::function<QVector<Entry>()>;
  using TriggerFn = std::function<void(const QString &commandId)>;

  CommandLocatorFilter(ListFn list, TriggerFn trigger, QObject *parent = nullptr);
  QString name() const override { return QStringLiteral("paleo_commands"); }
  QString displayName() const override { return tr("命令"); }
  Priority priority() const override { return High; }
  QString prefix() const override { return QStringLiteral("cmd"); }
  QgsLocatorFilter::Flags flags() const override { return FlagFast; }
  CommandLocatorFilter *clone() const override { return new CommandLocatorFilter(m_list, m_trigger); }
  void fetchResults(const QString &string, const QgsLocatorContext &context, QgsFeedback *feedback) override;
  void triggerResult(const QgsLocatorResult &result) override;

  // 纯函数（测试用）：按查询串过滤并打分；空串 = 全部（供前缀 "cmd" 下列清单）。
  static QVector<QPair<Entry, double>> match(const QVector<Entry> &entries, const QString &query);

private:
  ListFn m_list;
  TriggerFn m_trigger;
};
