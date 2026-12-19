// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include "../services/agentseismic3ddisplayaccess.h"
#include "seismic3d/seismic3dviewpanel_agent.h"

namespace seismic {
class Seismic3DViewPanel;
}

// ui/agentseismic3ddisplayadapter.h — M5：主三维地震场景显示与缓存检查的视图侧
// 适配器。只登记主窗持有的 Seismic3DViewPanel，签发进程内临时引用；不扫描
// 全应用、不创建/显示视图、不导航切片、不加载体、不写 Catalog/QSettings。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT AgentSeismic3DDisplayAdapter : public QObject,
                                     public paleo::agent::seismic3ddisplay::Access
{
    Q_OBJECT
public:
    explicit AgentSeismic3DDisplayAdapter(seismic::Seismic3DViewPanel *panel,
                                          QObject *parent = nullptr);
    ~AgentSeismic3DDisplayAdapter() override;

    void registerPanel(seismic::Seismic3DViewPanel *panel);
    static QString sanitizeText(const QString &text);

    QString unavailabilityReason(const QString &name) const override;
    QJsonObject list(const QJsonObject &request) override;
    QJsonObject get(const QString &viewRef, const QJsonObject &pageRequest) override;
    QJsonObject inspect(const QJsonObject &request) override;
    QJsonObject setCamera(const QString &viewRef, const QString &contentRef,
                          const QString &stateToken, const QJsonObject &patch,
                          const Completion &done) override;
    QJsonObject setRender(const QString &viewRef, const QString &contentRef,
                          const QString &stateToken, const QJsonObject &patch,
                          const Completion &done) override;
    QJsonObject setTransfer(const QString &viewRef, const QString &contentRef,
                            const QString &stateToken, const QJsonObject &patch,
                            const Completion &done) override;
    QJsonObject setOverlays(const QString &viewRef, const QString &contentRef,
                            const QString &stateToken, const QJsonObject &patch,
                            const Completion &done) override;
    QJsonObject clearOverrides(const QString &viewRef, const QString &contentRef,
                               const QString &stateToken, const Completion &done) override;
    void cancelPending() override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct View {
        QPointer<seismic::Seismic3DViewPanel> panel;
        QString viewRef;
        QString contentRef;
        quint64 contentSerial = 0;
        quint64 observedStateRevision = 0;
        bool lastVisible = false;
        bool documentOpen = false;
        quint64 documentGeneration = 0;
        bool bridgeHooked = false;
        QHash<QString, seismic::AgentSeismic3DPanelState> bases;
        QSet<QString> owned;
        QSet<QString> takenOver;
    };
    struct Pending {
        quint64 serial = 0;
        QPointer<seismic::Seismic3DViewPanel> panel;
        QString viewRef;
        QString contentRef;
        Completion done;
        QString operation;
        QStringList changed;
        QStringList failedSlots;
        QJsonObject requested;
        QTimer *timer = nullptr;
        QElapsedTimer elapsed;
        quint64 targetContentRevision = 0;
        quint64 targetStateRevision = 0;
        quint64 targetRenderRevision = 0;
        quint64 targetCacheRevision = 0;
        QString backend;
        QString stateToken;
        bool visible = false;
        bool applied = true;
        bool fallback = false;
        bool userTookOver = false;
    };

    void syncViews();
    View *viewByRef(const QString &viewRef);
    bool viewVisible(const View &view) const;
    void observeVisibility(View &view);
    void invalidateLifetime(View &view);
    void hookBridge(View &view);
    void syncContent(View &view);
    QString contentRefFor(View &view);
    QString stateTokenFor(View &view) const;
    QString planeRefFor(View &view, int slot) const;
    QJsonObject precheck(const QString &viewRef, const QString &contentRef,
                         const QString &stateToken, View *&view, bool requireToken = true,
                         bool allowEmptyContent = false);
    void capture(View &view, const QString &group);
    void eraseOwned(View &view, const QString &group, bool userTakeover);
    QStringList ownedGroups(View &view) const;
    void restoreGroups(View &view, const QStringList &groups);
    void restoreAll(View &view);
    void onUserField(View &view, const QString &group);
    void onBeforeContentChange(View &view);
    void onBeforeOverlayChange(View &view);
    void onBridgeAdvanced(View &view);
    void onUnsupported(View &view, const QString &reason);

    QJsonObject viewFacts(View &view) const;
    QJsonObject sourceFacts(View &view) const;
    QJsonObject planeFacts(View &view, int slot) const;
    QJsonObject renderFacts(View &view) const;
    QJsonObject cameraFacts(View &view) const;
    QJsonObject overlayFacts(View &view, const QJsonObject &pageRequest, QString *errorCode);
    QJsonObject capabilitiesFacts(View &view) const;
    QJsonObject mutationFacts(View &view, const QStringList &changed,
                              const QStringList &failedSlots) const;

    QJsonObject beginMutation(View &view, const QString &operation,
                              const QStringList &changed, const QStringList &failedSlots,
                              const Completion &done, const QJsonObject &requested = {});
    void pollPending();
    void finishPending(bool presented, const QString &status, const QString &reason = {});
    void abortPending(const QString &code, const QString &detail = {});

    QList<View *> m_views;
    Pending *m_pending = nullptr;
    QByteArray m_pepper;
    quint64 m_sequence = 0;
};
