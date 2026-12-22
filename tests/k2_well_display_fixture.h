// 层：测试壳
// tests/k2_well_display_fixture.h — K2 宿主级共享夹具：真实 DataPreviewTabs +
// 主干导入的受管 LAS + 视图适配器（AgentWellDisplayAdapter）+ 编排器
//（AgentWellDisplay），以及 LAS 文本生成与模态驱动器。
//
// 供 tst_k2_well_display_views / _model / _pi 使用：没有任何测试注入的视图句柄、
// 路径或伪造回包——view_ref/track_ref/curve_ref/state_token 全部取自工具回执。
#pragma once
#include "helpers/previewfixture.h"
#include "k2_well_display_outcome.h"
#include "k2_well_display_warnspy.h"

#include "catalog/datacatalog.h"
#include "services/agentwelldisplayaccess.h"
#include "services/paleotaskservice.h"
#include "ui/agentwelldisplayadapter.h"
#include "ui/datapreview/datapreviewtabs.h"
#include "ui/wellcomposite/wellcompositecanvas.h"
#include "ui/wellcomposite/wellcompositepanel.h"
#include "workflow/agentwelldisplay.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageBox>
#include <QPointer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>

namespace k2_fixture
{

namespace wd = paleo::agent::welldisplay;

using paleo::tests::preview::Imported;
using paleo::tests::preview::PreviewStack;

// 模态驱动器：原生对话框 exec() 期间由定时器在嵌套事件循环里找到活动模态框，
// 先让 onModal 改写（模拟用户输入）再关闭。
struct ModalDriver
{
  std::function<void(QWidget *)> onModal;
  QTimer timer;
  int closed = 0;
  ModalDriver() {
    QObject::connect(&timer, &QTimer::timeout, [this] {
      QWidget *modal = QApplication::activeModalWidget();
      if (!modal)
        return;
      if (onModal)
        onModal(modal);
      ++closed;
      if (auto *box = qobject_cast<QMessageBox *>(modal))
        box->accept();
      else if (auto *dialog = qobject_cast<QDialog *>(modal))
        dialog->accept();
      else
        modal->close();
    });
    timer.start(5);
  }
};

struct CurveColumn
{
  QString mnemonic, unit;
};

// 经典 LAS 2.0 文本：DEPT 深度列 + 若干曲线列；DEPT 单位由调用方给出（M / F /
// 未知单位）。truncated = 在 ~A 段中途截断（头可解、整份解析失败）。
inline QByteArray lasText(const QString &well, const QString &depthUnit, int rows, double top,
                          double step, const QVector<CurveColumn> &columns, bool truncated = false)
{
  const QStringList curveNames{QStringLiteral("GR"), QStringLiteral("RHOB")};
  QString text;
  text += QStringLiteral("~Version Information\nVERS. 2.0 : CWLS LOG ASCII STANDARD\nWRAP. NO : One line per depth step\n");
  text += QStringLiteral("~Well Information\nSTRT.%1 %2 : START DEPTH\nSTOP.%1 %3 : STOP DEPTH\nSTEP.%1 %4 : STEP\nNULL. -99999 : NULL VALUE\nWELL. %5 : WELL\nFLD. : FIELD\n");
  const QString stop = QString::number(top + step * (rows - 1), 'f', 4);
  text = text.arg(depthUnit, QString::number(top, 'f', 4), stop, QString::number(step, 'f', 4), well);
  text += QStringLiteral("~Curve Information\nDEPT.%1 : DEPTH\n").arg(depthUnit);
  for (const CurveColumn &column : columns)
    text += QStringLiteral("%1.%2 : %1\n").arg(column.mnemonic, column.unit);
  text += QStringLiteral("~Parameter Information\n~ASCII\n");
  QStringList lines;
  for (int i = 0; i < rows; ++i) {
    QStringList row{QString::number(top + step * i, 'f', 4)};
    for (int c = 0; c < columns.size(); ++c)
      row.append(QString::number(50.0 + c * 2.0 + (i % 37) * 0.25, 'f', 4));
    lines.append(row.join(QLatin1Char(' ')));
  }
  if (truncated)
    lines = lines.mid(0, lines.size() / 2);
  text += lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
  return text.toUtf8();
}

// 真实宿主里下一次工具调用总在事件循环之后；同步装配的页面此刻还没布局。等到
// 画布视口达到可信高度（面板口径 ≥ 80px）再放行——视口几何才是真实的。
inline bool settleViewport(WellComposite::WellCompositePanel *panel, int timeoutMs = 5000) {
  for (int elapsed = 0; elapsed < timeoutMs; elapsed += 20) {
    QWidget *body = panel ? panel->canvas()->depthViewport() : nullptr;
    if (body && body->height() >= 80)
      return true;
    QTest::qWait(20);
  }
  return false;
}

// 真实 DataPreviewTabs + 主干导入的受管 LAS（testdata/project_area/A1.Las 已决到井
// A1）+ 视图适配器 + 编排器。
struct ViewsFixture
{
  QTemporaryDir tmp;
  std::unique_ptr<PreviewStack> stack;
  Imported ids;
  PaleoProjectStore taskStore;
  std::unique_ptr<PaleoTaskService> taskSvc; // 非空 = 异步两段式装配
  std::unique_ptr<AgentWellDisplayAdapter> adapter;
  paleo::agent::welldisplay::AgentWellDisplay display;
  QString error;

  DataCatalog *catalog() const { return stack->importSvc->catalog(); }
  DataPreviewTabs *preview() const { return stack->preview.get(); }
  QString version(const QString &asset) const { return catalog()->currentVersion(asset).id; }
  // 资产的已决井关联；恰好一条时返回井实体 ID，否则返回空串。
  QString soleWell(const QString &asset) const {
    QStringList wells;
    for (const EntityAssetLink &link : catalog()->linksForAsset(asset))
      if (link.entityType == QLatin1String("well") && !link.unresolved && !link.entityId.isEmpty())
        wells.append(link.entityId);
    return wells.size() == 1 ? wells.first() : QString();
  }
  QString wellName(const QString &asset) const { return catalog()->entityById(soleWell(asset)).name; }

  // async=true 接上任务服务（LAS 数据行走任务池）；#1170 起缺任务服务拒绝界面线程兜底读数，
  // 默认接上真实任务服务；显式传 false 仅用于验证缺任务服务拒绝路径。
  bool open(bool async = true) {
    if (!tmp.isValid())
      return false;
    stack = paleo::tests::preview::makeStack(tmp.filePath(QStringLiteral("proj")));
    if (!stack)
      return false;
    ids = paleo::tests::preview::importAll(*stack, tmp);
    if (ids.las.isEmpty()) {
      error = QStringLiteral("fixture LAS was not imported");
      return false;
    }
    if (async) {
      taskSvc = std::make_unique<PaleoTaskService>(&taskStore);
      stack->preview->setTaskService(taskSvc.get());
    }
    stack->preview->resize(1100, 800);
    stack->preview->show();
    adapter = std::make_unique<AgentWellDisplayAdapter>(stack->preview.get());
    display.setAccess(adapter.get(), adapter.get());
    return true;
  }

  // 把一段 LAS 文本写盘后经主干导入；WELL. 须与既有井同名才会挂上已决关联。
  QString importLas(const QByteArray &bytes, const QString &name) {
    const QString path = tmp.filePath(name);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
      error = QStringLiteral("cannot write ") + name;
      return QString();
    }
    file.close(); // 小于写缓冲的文件在 close 前还没落盘：导入器会读到空文件
    return stack->importSvc->importProjectFile(path, &error);
  }

  Outcome call(const QString &name, const QJsonObject &args, int timeoutMs = 6000) {
    return runDisplay(display, name, args, catalog(), timeoutMs);
  }
  Outcome openView(const QString &asset, const QString &versionId = QString(),
                   const QString &wellId = QString(), int timeoutMs = 6000) {
    const QString well = wellId.isEmpty() ? soleWell(asset) : wellId;
    Outcome outcome = call(QString::fromLatin1(wd::kOpenCurveViewTool),
                           {{QStringLiteral("asset_id"), asset},
                            {QStringLiteral("version_id"), versionId.isEmpty() ? version(asset) : versionId},
                            {QStringLiteral("well_id"), well}},
                           timeoutMs);
    if (outcome.ok() && !settleViewport(panelOf(asset))) {
      outcome.state->ok = false;
      outcome.state->payload.insert(QStringLiteral("detail"),
                                    QStringLiteral("viewport was never laid out"));
    }
    return outcome;
  }
  // 资产当前登记的面板（页面重建后指针即变）；未登记返回 nullptr。
  WellComposite::WellCompositePanel *panelOf(const QString &asset) const {
    for (const DataPreviewTabs::WellDisplayPage &page : stack->preview->wellDisplayPages())
      if (page.assetId == asset)
        return qobject_cast<WellComposite::WellCompositePanel *>(page.panel);
    return nullptr;
  }
};

} // namespace k2_fixture
