// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QPointer>
#include <QVector>
#include <QWidget>
#include "../../catalog/catalogquery.h" // #977：看板只读目录查询
#include "../../services/previewdoc_api.h" // AreaPlanarRanges（值类型门面）
class QGridLayout;
class QVBoxLayout;
class QScrollArea;
class PaleoDecorationManager;
class PreviewDocService;
class PALEO_DOMAIN_UI_WORKSPACE_EXPORT ProjectStatisticsPage : public QWidget
{
  Q_OBJECT
public:
  // doc 可空（既有测试壳只给 catalog）：空时不取三视图范围，取景回退角点/井位并集。
  explicit ProjectStatisticsPage(CatalogQuery catalog, PreviewDocService *doc = nullptr,
                                 QWidget *parent = nullptr);
signals:
  void surveyMapRequested();

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;

private:
  void refresh();
  void refreshSurveyMap();
  void requestAreaRanges();
  void buildSurveyMapCard();
  void arrangeCards();
  CatalogQuery m_catalog;
  QPointer<PreviewDocService> m_doc;
  QScrollArea *m_scroll = nullptr;
  QVBoxLayout *m_content = nullptr;
  QGridLayout *m_metrics = nullptr;
  QGridLayout *m_horizons = nullptr;
  QPointer<QWidget> m_mapCanvas; // 看板工区地图（src/qgis/dashboardsurveymap 建，PW-004）
  QPointer<PaleoDecorationManager> m_decorations;
  QVector<QWidget *> m_metricCards, m_horizonCards;
  // 工区三视图范围（数据服务探测；catalog 变更后置脏重取，服务侧按库
  // stamp 缓存——同 stamp 命中同步回，不产生额外探测）。
  AreaPlanarRanges m_areaRanges;
  bool m_rangesFetched = false;
  int m_columns = 0;
};
