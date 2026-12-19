// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <qgslocatorfilter.h>

class QgsFeedback;
class QgsLocatorWidget;

class QgisLayerService;
class QgsMapCanvas;

// ui/locator/ — domain locator filters for Ctrl+K (D4: layers + wells +
// horizons + issues). Each is a thin QgsLocatorFilter; fetchResults does the
// lookup, triggerResult performs the action (zoom/select via callbacks).

// Wells: search well ids/names in a declared wells point layer; trigger selects+zooms.
class PALEO_SHELL_EXPORT WellLocatorFilter : public QgsLocatorFilter
{
  Q_OBJECT
  public:
    // resolveWellLayer: returns the wells QgsVectorLayer + id field name on demand.
    using WellLayerProvider = std::function<QPair<class QgsVectorLayer *, QString>()>;
    WellLocatorFilter(WellLayerProvider provider, QgsMapCanvas *canvas, QObject *parent = nullptr);
    QString name() const override { return QStringLiteral("paleo_wells"); }
    QString displayName() const override { return tr("井位"); }
    Priority priority() const override { return Highest; }
    QString prefix() const override { return QStringLiteral("well"); }
    QgsLocatorFilter::Flags flags() const override { return FlagFast; }
    WellLocatorFilter *clone() const override { return new WellLocatorFilter(m_provider, m_canvas); }
    void fetchResults(const QString &string, const QgsLocatorContext &context,
                      QgsFeedback *feedback) override;
    void triggerResult(const QgsLocatorResult &result) override;
  private:
    WellLayerProvider m_provider;
    QgsMapCanvas *m_canvas;
};

// Horizons: match horizon ids/names from the manifest; trigger switches active horizon.
class PALEO_SHELL_EXPORT HorizonLocatorFilter : public QgsLocatorFilter
{
  Q_OBJECT
  public:
    using HorizonListProvider = std::function<QStringList()>;
    using ActivateFn = std::function<void(const QString &)>;
    HorizonLocatorFilter(HorizonListProvider provider, ActivateFn activate, QObject *parent = nullptr);
    QString name() const override { return QStringLiteral("paleo_horizons"); }
    QString displayName() const override { return tr("层位"); }
    QString prefix() const override { return QStringLiteral("hor"); }
    QgsLocatorFilter::Flags flags() const override { return FlagFast; }
    HorizonLocatorFilter *clone() const override { return new HorizonLocatorFilter(m_provider, m_activate); }
    void fetchResults(const QString &string, const QgsLocatorContext &context,
                      QgsFeedback *feedback) override;
    void triggerResult(const QgsLocatorResult &result) override;
  private:
    HorizonListProvider m_provider;
    ActivateFn m_activate;
};

// Issues: match validation issue codes/messages; trigger emits locate intent.
class PALEO_SHELL_EXPORT IssueLocatorFilter : public QgsLocatorFilter
{
  Q_OBJECT
  public:
    struct IssueRef { QString code, message, layerId, wkt; };
    using IssueProvider = std::function<QList<IssueRef>()>;
    using LocateFn = std::function<void(const IssueRef &)>;
    IssueLocatorFilter(IssueProvider provider, LocateFn locate, QObject *parent = nullptr);
    QString name() const override { return QStringLiteral("paleo_issues"); }
    QString displayName() const override { return tr("验证问题"); }
    QString prefix() const override { return QStringLiteral("i"); }
    QgsLocatorFilter::Flags flags() const override { return FlagFast; }
    IssueLocatorFilter *clone() const override { return new IssueLocatorFilter(m_provider, m_locate); }
    void fetchResults(const QString &string, const QgsLocatorContext &context,
                      QgsFeedback *feedback) override;
    void triggerResult(const QgsLocatorResult &result) override;
  private:
    IssueProvider m_provider;
    LocateFn m_locate;
};

// QGIS 定位器把 Tab 留给补全/下一条、Esc 只收结果列表——键盘进了搜索框就出
// 不来。给定位器装键盘出口：空闲（无文本、结果 0 行）时 Tab/Shift+Tab 放
// 行到前/后一个控件，Esc 把焦点还给进入前的控件；有结果行的列表归 QGIS。
void installLocatorKeyboardExit(QgsLocatorWidget *locator);
