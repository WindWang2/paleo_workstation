// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "../services/agentwellsectiondisplayaccess.h"

class WellSectionPanel;

// ui/agentwellsectiondisplayadapter.h — M2：已加载主连井图件显示与检查原子的
// 视图侧适配器。
//
// 仅登记主 WellSectionPanel（由 PaleoMainWindow 明确传入，不扫描 QObject 树，
// 不登记 WellSectionFenceWidget 子面板）；以 WellSectionAgentDisplay 与
// Panel/RenderState 为唯一事实源签发随机临时句柄与 state_token / frame_ref。
class PALEO_DOMAIN_UI_WELLS_EXPORT AgentWellSectionDisplayAdapter : public QObject,
                                         public paleo::agent::wellsectiondisplay::Access {
  Q_OBJECT
public:
  explicit AgentWellSectionDisplayAdapter(QWidget *hostWidget, WellSectionPanel *panel,
                                          QObject *parent = nullptr);
  ~AgentWellSectionDisplayAdapter() override;

  // 允许补充登记宿主级测试构造的主面板（上限 kMaxViews）；fence 不得登记。
  void registerPanel(QWidget *hostWidget, WellSectionPanel *panel);

  QString unavailabilityReason(const QString &name) const override;
  QJsonObject list(const QJsonObject &request) override;
  QJsonObject get(const QString &viewRef, const QJsonObject &pageArgs) override;
  QJsonObject inspect(const QString &viewRef, const QString &contentRef,
                      const QString &stateToken, const QJsonObject &request) override;
  QJsonObject setLayout(const QString &viewRef, const QString &contentRef,
                        const QString &stateToken, const QJsonObject &patch) override;
  QJsonObject setTracks(const QString &viewRef, const QString &contentRef,
                        const QString &stateToken, const QJsonObject &request) override;
  QJsonObject setDatum(const QString &viewRef, const QString &contentRef,
                       const QString &stateToken, const QJsonObject &request) override;
  QJsonObject setWindow(const QString &viewRef, const QString &contentRef,
                        const QString &stateToken, const QJsonObject &request) override;
  QJsonObject clearOverrides(const QString &viewRef, const QString &contentRef,
                             const QString &stateToken, const QJsonObject &request) override;
  void cancelPending() override;

  static QString sanitizeText(const QString &text);

private:
  struct View {
    QPointer<QWidget> hostWidget;
    QPointer<WellSectionPanel> panel;
    QString viewRef;
    QString contentRef;
    QString frameRef;
    quint64 contentSerial = 0;
    quint64 frameSerial = 0;
    bool lastVisible = false;
    bool documentOpen = false;
    quint64 documentGeneration = 0;

    QStringList wellRefs;
    QHash<QString, int> wellIndexByRef;
    QStringList trackRefs;
    QHash<QString, int> trackBaseByRef;
    QVector<QStringList> curveRefs;
    QHash<QString, QPair<int, int>> curveTargetByRef;
    QStringList gapRefs;
    QHash<QString, int> gapIndexByRef;
    QHash<QString, QString> datumTopByRef;
    QHash<QString, QString> datumRefByTop;
    QHash<QPair<int, int>, QString> topRefByKey;
  };

  void syncViews();
  View *viewByRef(const QString &viewRef);
  bool eventFilter(QObject *watched, QEvent *event) override;
  bool viewVisible(const View &view) const;
  void observeVisibility(View &view);
  void invalidateLifetime(View &view);
  void syncContentHandles(View &view);
  QString contentRefFor(View &view);
  QString frameRefFor(View &view);
  QString tokenFor(View &view) const;
  QString presentationOf(const View &view) const;
  QString signCursor(const View &view, const QString &scope, int offset) const;
  bool verifyCursor(const View &view, const QString &cursor, const QString &scope,
                    int *offset) const;
  QJsonObject precheck(const QString &viewRef, const QString &contentRef,
                       const QString &stateToken, View *&view, bool checkContent,
                       bool requireToken = true);
  QJsonArray visibleWellRefs(const View &view) const;
  QJsonObject buildReadbackJson(View &view) const;
  QJsonObject buildWellsPage(View &view, int offset, int limit) const;
  QJsonObject buildTracksPage(View &view, int offset, int limit) const;
  QJsonObject buildDatumPage(View &view, int offset, int limit) const;
  QJsonObject buildGapsPage(View &view, int offset, int limit) const;
  QString topHandleFor(View &view, int wellIdx, int topIdx);

  QList<View *> m_views;
  QByteArray m_pepper;
};
