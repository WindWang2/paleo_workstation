// 层：视图
#include "offlinebasemapdialog.h"
#include "../paleotheme_tokens.h"
#include "../notifications/paleonotify.h"
#include "../../workflow/offlinebasemapimport.h"
#include "../../qgis/qgisprojectservice.h"
#include "../../services/paleotaskservice.h"
#include <QCheckBox>
#include <QComboBox>
#include "../paleofiledialog.h"
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include "ui/common/layouthelpers.h"
OfflineBasemapDialog::OfflineBasemapDialog(bool registered, QWidget *parent) : PaleoDialog(parent) {
  setObjectName("offlineBasemapImportDialog");
  setHeaderTitle(tr("导入工程离线底图"));
  setSubtitle(tr("导入已下载的 MBTiles、GeoTIFF、IMG、栅格 GeoPackage 或已配准图片。底图及定位／样式文件会复制进工程，移动整个工程后仍可离线使用。"));
  setModeBadge(registered ? tr("导入") : tr("警告"), registered ? NoticeKind::Info : NoticeKind::Warning);
  if (!registered)
    setNoticeBanner(tr("工程尚未配准：可以先导入保存，完成“文件 → 工程坐标与底图”设置后再显示。"), NoticeKind::Warning);
  auto *layout = contentLayout();
  auto *form = new QFormLayout;
  paleo::ui::configureFormLayout(form);
  m_path = new QLineEdit(this); m_path->setObjectName("offlineBasemapPath"); m_path->setPlaceholderText(tr("选择底图文件或粘贴完整路径"));
  auto *browse = new QPushButton(tr("选择文件…"), this); browse->setObjectName("offlineBasemapBrowse");
  form->addRow(tr("底图文件"), paleo::ui::makeInlineFieldRow(m_path, browse));
  m_role = new QComboBox(this); m_role->setObjectName("offlineBasemapRole"); m_role->addItems({tr("地形／影像底图"), tr("地形阴影")}); form->addRow(tr("用作"), m_role); layout->addLayout(form);
  m_display = new QCheckBox(tr("导入后显示工程离线底图"), this); m_display->setObjectName("offlineBasemapDisplay"); m_display->setChecked(registered); layout->addWidget(m_display);
  auto *note = new QLabel(tr("同一用途的新底图替换当前选择，已有文件保留。普通 PNG／JPG 需带定位文件和坐标系；VRT 请先导出为 GeoTIFF。"), this); note->setWordWrap(true); layout->addWidget(note);
  m_error = new QLabel(this);
  m_error->setObjectName("offlineBasemapError");
  m_error->setTextFormat(Qt::PlainText);
  m_error->setWordWrap(true);
  m_error->hide();
  layout->addWidget(m_error);
  m_progress = new QProgressBar(this); m_progress->setRange(0, 0); m_progress->hide(); layout->addWidget(m_progress);
  m_import = setAcceptButton(tr("导入并保存"));
  m_import->setObjectName("offlineBasemapConfirm");
  m_import->disconnect(this);
  connect(m_import, &QPushButton::clicked, this, &OfflineBasemapDialog::importRequested);
  setPrimaryEnabled(false);
  setRejectButton(tr("取消"));
  setPreferredSize(620, 360);
  connect(m_path, &QLineEdit::textChanged, this, [this] { m_import->setEnabled(!path().isEmpty()); m_error->clear(); setValidationMessage(QString()); });
  connect(browse, &QPushButton::clicked, this, [this] {
    const auto selected = PaleoFileDialog::getOpenFileName(this, tr("选择离线底图"), m_path->text(),
        tr("离线栅格底图 (*.mbtiles *.tif *.tiff *.img *.gpkg *.png *.jpg *.jpeg);;所有文件 (*)"));
    if (!selected.isEmpty()) m_path->setText(selected);
  });
}
QString OfflineBasemapDialog::path() const { return m_path->text().trimmed(); }
bool OfflineBasemapDialog::hillshade() const { return m_role->currentIndex() == 1; }
bool OfflineBasemapDialog::display() const { return m_display->isChecked(); }
void OfflineBasemapDialog::setBusy(bool busy) {
  m_path->setEnabled(!busy); m_role->setEnabled(!busy); m_display->setEnabled(!busy);
  findChild<QPushButton *>("offlineBasemapBrowse")->setEnabled(!busy);
  m_import->setEnabled(!busy && !path().isEmpty()); m_progress->setVisible(busy);
}
void OfflineBasemapDialog::showError(const QString &error) { m_error->setText(error); m_error->hide(); setValidationMessage(error); }
void openOfflineBasemapImport(QgisProjectService *project, QgisLayerService *layers, PaleoTaskService *tasks, QWidget *parent) {
  QString blocked;
  if (!project || (!project->isOpening() && project->projectPath().isEmpty()))
    blocked = QObject::tr("请先打开工程，再导入离线底图。");
  else if (project->isOpening())
    blocked = QObject::tr("工程正在打开，请稍候再导入离线底图。");
  else if (project->isReadOnly())
    blocked = QObject::tr("工程为只读，不能导入离线底图。");
  if (!blocked.isEmpty()) {
    PaleoNotify::warning(parent, QObject::tr("导入工程离线底图"), blocked);
    return;
  }
  auto *dialog = new OfflineBasemapDialog(project->mapConfiguration().georeference.has_value(), parent);
  dialog->setAttribute(Qt::WA_DeleteOnClose); QPointer<OfflineBasemapDialog> view(dialog);
  const auto session = project->sessionId();
  QObject::connect(dialog, &OfflineBasemapDialog::importRequested, dialog, [=] {
    if (project->sessionId() != session) { dialog->showError(QObject::tr("工程已切换，请重新打开导入。")); return; }
    QString error;
    auto *task = PaleoOfflineBasemap::importFile(project, layers, tasks, {dialog->path(), dialog->hillshade(), dialog->display()}, dialog,
        [view](bool success, const QString &error) { if (!view) return; view->setBusy(false); if (success) view->accept(); else view->showError(error); }, &error);
    if (!task) { dialog->showError(error); return; }
    dialog->showError(QString()); dialog->setBusy(true);
    QObject::connect(dialog, &QDialog::rejected, task, &PaleoTask::requestCancel);
    QObject::connect(dialog, &QObject::destroyed, task, &PaleoTask::requestCancel);
  });
  dialog->open();
}
