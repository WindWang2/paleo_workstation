// 层：视图
#include "layertreeadddialog.h"

#include "../notifications/paleonotify.h"
#include "../paleoicons.h"
#include "../paleotheme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include "../paleofiledialog.h"
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace
{

bool skipModalFileDialog()
{
  return QGuiApplication::platformName() == QLatin1String("offscreen");
}

QString formatCandidateText(const QgisAuxiliaryLayerHelper::AuxiliaryCandidate &c)
{
  QString text = c.title;
  QStringList meta;
  if (!c.groupLabel.isEmpty())
    meta << c.groupLabel;
  if (!c.horizonOrUnit.isEmpty())
    meta << c.horizonOrUnit;
  if (c.alreadyLoaded)
    meta << LayerTreeAddDialog::tr("已加载");
  if (!meta.isEmpty())
    text += QStringLiteral("  ·  ") + meta.join(QStringLiteral(" / "));
  return text;
}

void fillListItem(QListWidget *list, const QgisAuxiliaryLayerHelper::AuxiliaryCandidate &c,
                  int index)
{
  auto *item = new QListWidgetItem(formatCandidateText(c), list);
  item->setData(Qt::UserRole, index);
  if (!c.sourcePath.isEmpty())
    item->setToolTip(c.sourcePath);
}

} // namespace

LayerTreeAddDialog::LayerTreeAddDialog(
    const QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate> &candidates,
    QWidget *parent)
    : QDialog(parent), m_candidates(candidates)
{
  setObjectName(QStringLiteral("layerTreeAddDialog"));
  setWindowTitle(tr("引入辅助 / 参考图层"));
  resize(620, 440);

  const auto &t = PaleoTheme::tokens();
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(t.spacingMd, t.spacingMd, t.spacingMd, t.spacingMd);
  root->setSpacing(t.spacingSm);

  m_tabs = new QTabWidget(this);
  m_tabs->setObjectName(QStringLiteral("layerTreeAddTabs"));
  buildRecommendedTab(m_tabs);
  buildProjectTab(m_tabs);
  buildExternalTab(m_tabs);
  buildXyzTab(m_tabs);
  root->addWidget(m_tabs, 1);

  auto *footer = new QHBoxLayout();
  m_lockCheck = new QCheckBox(tr("以只读参考方式引入（防误编辑）"), this);
  m_lockCheck->setObjectName(QStringLiteral("addAsLockedCheck"));
  m_lockCheck->setChecked(true);
  footer->addWidget(m_lockCheck);
  footer->addStretch(1);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("引入"));
  buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  footer->addWidget(buttons);
  root->addLayout(footer);

  if (m_recommendedList->count() == 0)
    m_tabs->setCurrentIndex(1);
}

void LayerTreeAddDialog::buildRecommendedTab(QTabWidget *tabs)
{
  auto *page = new QWidget(tabs);
  auto *lay = new QVBoxLayout(page);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *hint = new QLabel(
      tr("根据当前地层格架单元 / 层位筛选的推荐辅助层（源汇系统、单因素图、古地理图、地震标注点）："),
      page);
  hint->setWordWrap(true);
  lay->addWidget(hint);

  m_recommendedList = new QListWidget(page);
  m_recommendedList->setObjectName(QStringLiteral("recommendedLayerList"));
  m_recommendedList->setAccessibleName(tr("本单元推荐参考图层列表"));
  m_recommendedList->setSelectionMode(QAbstractItemView::ExtendedSelection);
  for (int i = 0; i < m_candidates.size(); ++i)
  {
    if (m_candidates.at(i).recommended)
      fillListItem(m_recommendedList, m_candidates.at(i), i);
  }
  lay->addWidget(m_recommendedList, 1);

  m_recommendedEmpty = new QLabel(
      tr("当前单元暂无推荐图层，可切换到「工程图层与资产」或「外部文件」引入。"), page);
  m_recommendedEmpty->setObjectName(QStringLiteral("recommendedLayerEmptyLabel"));
  m_recommendedEmpty->setVisible(m_recommendedList->count() == 0);
  PaleoTheme::styleMutedCaption(m_recommendedEmpty);
  lay->addWidget(m_recommendedEmpty);

  tabs->addTab(page, tr("本单元推荐"));
}

void LayerTreeAddDialog::buildProjectTab(QTabWidget *tabs)
{
  auto *page = new QWidget(tabs);
  auto *lay = new QVBoxLayout(page);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);

  auto *filterRow = new QHBoxLayout();
  m_filterEdit = new QLineEdit(page);
  m_filterEdit->setObjectName(QStringLiteral("projectLayerFilterEdit"));
  m_filterEdit->setAccessibleName(tr("搜索工程图层与资产"));
  m_filterEdit->setPlaceholderText(tr("按名称、层位或类别筛选…"));
  m_filterEdit->setClearButtonEnabled(true);
  filterRow->addWidget(m_filterEdit, 1);

  m_categoryCombo = new QComboBox(page);
  m_categoryCombo->setObjectName(QStringLiteral("projectLayerCategoryCombo"));
  m_categoryCombo->setAccessibleName(tr("按类别过滤"));
  m_categoryCombo->addItem(tr("全部类别"), QString());
  m_categoryCombo->addItem(tr("源汇系统"), QStringLiteral("source_sink"));
  m_categoryCombo->addItem(tr("古地理 / 相图"), QStringLiteral("paleomap"));
  m_categoryCombo->addItem(tr("单因素图"), QStringLiteral("factor"));
  m_categoryCombo->addItem(tr("等值线"), QStringLiteral("contour"));
  m_categoryCombo->addItem(tr("地震 / 剖面"), QStringLiteral("seismic"));
  m_categoryCombo->addItem(tr("矢量图层"), QStringLiteral("vector"));
  m_categoryCombo->addItem(tr("栅格图层"), QStringLiteral("raster"));
  filterRow->addWidget(m_categoryCombo);
  lay->addLayout(filterRow);

  m_projectList = new QListWidget(page);
  m_projectList->setObjectName(QStringLiteral("projectLayerList"));
  m_projectList->setAccessibleName(tr("工程图层与资产列表"));
  m_projectList->setSelectionMode(QAbstractItemView::ExtendedSelection);
  lay->addWidget(m_projectList, 1);

  connect(m_filterEdit, &QLineEdit::textChanged, this, &LayerTreeAddDialog::refreshProjectList);
  connect(m_categoryCombo, &QComboBox::currentIndexChanged, this,
          &LayerTreeAddDialog::refreshProjectList);
  refreshProjectList();

  tabs->addTab(page, tr("工程图层与资产"));
}

void LayerTreeAddDialog::buildExternalTab(QTabWidget *tabs)
{
  auto *page = new QWidget(tabs);
  auto *form = new QFormLayout(page);
  form->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *pathRow = new QWidget(page);
  auto *pathLay = new QHBoxLayout(pathRow);
  pathLay->setContentsMargins(0, 0, 0, 0);
  pathLay->setSpacing(PaleoTheme::tokens().spacingXs);

  m_externalPathsEdit = new QLineEdit(pathRow);
  m_externalPathsEdit->setObjectName(QStringLiteral("externalFilePathsEdit"));
  m_externalPathsEdit->setAccessibleName(tr("外部图层文件路径"));
  m_externalPathsEdit->setPlaceholderText(tr("多个文件用分号 ; 分隔"));
  pathLay->addWidget(m_externalPathsEdit, 1);

  auto *browseBtn = new QPushButton(
      PaleoIcons::qgisTheme(QStringLiteral("mIconFolderOpen.svg")), tr("浏览…"), pathRow);
  browseBtn->setObjectName(QStringLiteral("browseExternalFileButton"));
  connect(browseBtn, &QPushButton::clicked, this, &LayerTreeAddDialog::browseExternalFiles);
  pathLay->addWidget(browseBtn);
  form->addRow(tr("文件路径"), pathRow);

  m_externalTitleEdit = new QLineEdit(page);
  m_externalTitleEdit->setObjectName(QStringLiteral("externalTitleEdit"));
  m_externalTitleEdit->setAccessibleName(tr("显示名称"));
  m_externalTitleEdit->setPlaceholderText(tr("留空则使用文件名（仅单文件时生效）"));
  form->addRow(tr("显示名称"), m_externalTitleEdit);

  auto *note = new QLabel(
      tr("支持格式：GeoPackage (.gpkg)、Shapefile (.shp)、GeoJSON (.geojson/.json)、"
         "GeoTIFF (.tif/.tiff)、影像 (.png/.jpg) 等；引入后归入 06_Reference 参考组。"),
      page);
  note->setWordWrap(true);
  PaleoTheme::styleMutedCaption(note);
  form->addRow(QString(), note);

  tabs->addTab(page, tr("外部文件"));
}

void LayerTreeAddDialog::buildXyzTab(QTabWidget *tabs)
{
  auto *page = new QWidget(tabs);
  auto *form = new QFormLayout(page);
  form->setSpacing(PaleoTheme::tokens().spacingSm);

  m_xyzPresetCombo = new QComboBox(page);
  m_xyzPresetCombo->setObjectName(QStringLiteral("xyzPresetCombo"));
  m_xyzPresetCombo->setAccessibleName(tr("在线底图预设"));
  m_xyzPresetCombo->addItem(tr("自定义 URL"), QString());
  m_xyzPresetCombo->addItem(tr("OpenStreetMap 标准"),
                            QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png"));
  m_xyzPresetCombo->addItem(
      tr("Esri 影像底图"),
      QStringLiteral("https://server.arcgisonline.com/ArcGIS/rest/services/"
                     "World_Imagery/MapServer/tile/{z}/{y}/{x}"));
  form->addRow(tr("预设"), m_xyzPresetCombo);

  m_xyzTitleEdit = new QLineEdit(page);
  m_xyzTitleEdit->setObjectName(QStringLiteral("xyzTitleEdit"));
  m_xyzTitleEdit->setAccessibleName(tr("底图名称"));
  m_xyzTitleEdit->setPlaceholderText(tr("例如：区域影像底图"));
  form->addRow(tr("名称"), m_xyzTitleEdit);

  m_xyzUrlEdit = new QLineEdit(page);
  m_xyzUrlEdit->setObjectName(QStringLiteral("xyzUrlEdit"));
  m_xyzUrlEdit->setAccessibleName(tr("XYZ 瓦片模板地址"));
  m_xyzUrlEdit->setPlaceholderText(tr("https://example.com/{z}/{x}/{y}.png"));
  form->addRow(tr("瓦片 URL"), m_xyzUrlEdit);

  m_xyzMaxZoomSpin = new QSpinBox(page);
  m_xyzMaxZoomSpin->setObjectName(QStringLiteral("xyzMaxZoomSpin"));
  m_xyzMaxZoomSpin->setAccessibleName(tr("最大缩放级别"));
  m_xyzMaxZoomSpin->setRange(1, 22);
  m_xyzMaxZoomSpin->setValue(18);
  m_xyzMaxZoomSpin->setFont(PaleoTheme::monoFont());
  form->addRow(tr("最大缩放"), m_xyzMaxZoomSpin);

  connect(m_xyzPresetCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
    const QString url = m_xyzPresetCombo->itemData(idx).toString();
    if (!url.isEmpty())
    {
      m_xyzUrlEdit->setText(url);
      if (m_xyzTitleEdit->text().trimmed().isEmpty())
        m_xyzTitleEdit->setText(m_xyzPresetCombo->itemText(idx));
    }
  });

  tabs->addTab(page, tr("在线底图 (XYZ)"));
}

void LayerTreeAddDialog::refreshProjectList()
{
  const QString kw = m_filterEdit ? m_filterEdit->text().trimmed() : QString();
  const QString cat = m_categoryCombo ? m_categoryCombo->currentData().toString() : QString();
  m_projectList->clear();
  for (int i = 0; i < m_candidates.size(); ++i)
  {
    const auto &c = m_candidates.at(i);
    if (!cat.isEmpty() && c.category != cat)
      continue;
    if (!kw.isEmpty())
    {
      const QString haystack = c.title + QLatin1Char(' ') + c.groupLabel + QLatin1Char(' ') +
                               c.horizonOrUnit + QLatin1Char(' ') + c.id;
      if (!haystack.contains(kw, Qt::CaseInsensitive))
        continue;
    }
    fillListItem(m_projectList, c, i);
  }
  if (m_projectList->count() == 0)
  {
    auto *empty = new QListWidgetItem(
        m_candidates.isEmpty() ? tr("工程里还没有可引入的图层，可改用「外部文件」或「在线底图」。")
                               : tr("没有匹配的图层。换个关键字或类别。"),
        m_projectList);
    empty->setData(Qt::UserRole, -1);
    empty->setFlags(Qt::NoItemFlags);
    PaleoTheme::setItemTextColor(empty, PaleoTheme::ItemTextColor::Muted);
  }
}

void LayerTreeAddDialog::browseExternalFiles()
{
  if (skipModalFileDialog())
    return;
  const QStringList files = PaleoFileDialog::getOpenFileNames(
      this, tr("选择要叠加的矢量或栅格文件"), QString(),
      tr("空间数据 (*.gpkg *.shp *.geojson *.json *.tif *.tiff *.img *.asc *.vrt *.png *.jpg);;"
         "所有文件 (*.*)"));
  if (!files.isEmpty())
    m_externalPathsEdit->setText(files.join(QStringLiteral("; ")));
}

QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate>
LayerTreeAddDialog::selectedCandidates() const
{
  QSet<int> indices;
  for (QListWidgetItem *item : m_recommendedList->selectedItems())
    indices.insert(item->data(Qt::UserRole).toInt());
  for (QListWidgetItem *item : m_projectList->selectedItems())
    indices.insert(item->data(Qt::UserRole).toInt());
  QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate> out;
  for (int idx : indices)
  {
    if (idx >= 0 && idx < m_candidates.size())
      out.append(m_candidates.at(idx));
  }
  return out;
}

QStringList LayerTreeAddDialog::externalFilePaths() const
{
  QStringList out;
  const QString raw = m_externalPathsEdit ? m_externalPathsEdit->text() : QString();
  for (const QString &part : raw.split(QLatin1Char(';'), Qt::SkipEmptyParts))
  {
    const QString clean = part.trimmed();
    if (!clean.isEmpty())
      out.append(clean);
  }
  return out;
}

QString LayerTreeAddDialog::externalCustomTitle() const
{
  return m_externalTitleEdit ? m_externalTitleEdit->text().trimmed() : QString();
}

bool LayerTreeAddDialog::hasXyzRequest() const
{
  return m_xyzUrlEdit && !m_xyzUrlEdit->text().trimmed().isEmpty();
}

QString LayerTreeAddDialog::xyzTitle() const
{
  return m_xyzTitleEdit ? m_xyzTitleEdit->text().trimmed() : QString();
}

QString LayerTreeAddDialog::xyzUrl() const
{
  return m_xyzUrlEdit ? m_xyzUrlEdit->text().trimmed() : QString();
}

int LayerTreeAddDialog::xyzMaxZoom() const
{
  return m_xyzMaxZoomSpin ? m_xyzMaxZoomSpin->value() : 18;
}

bool LayerTreeAddDialog::lockOnAdd() const
{
  return !m_lockCheck || m_lockCheck->isChecked();
}

int LayerTreeAddDialog::promptAndAddLayers(QWidget *parent,
                                           QgisProjectService *projectSvc,
                                           QgisCanvasController *canvasCtl,
                                           QgisLayerService *layerSvc,
                                           DataCatalog *catalog,
                                           const QString &projectDir,
                                           const QString &activeHorizon,
                                           const QString &activeUnitId,
                                           QString *statusOut)
{
  if (skipModalFileDialog())
    return 0;
  const auto candidates = QgisAuxiliaryLayerHelper::collectCandidates(
      projectSvc, layerSvc, catalog, activeHorizon, activeUnitId);
  LayerTreeAddDialog dlg(candidates, parent);
  if (dlg.exec() != QDialog::Accepted)
    return 0;

  int added = 0;
  QStringList errors;
  const bool lock = dlg.lockOnAdd();
  for (const auto &cand : dlg.selectedCandidates())
  {
    const auto r = QgisAuxiliaryLayerHelper::addCandidateAsOverlay(
        projectSvc, canvasCtl, layerSvc, catalog, projectDir, cand, lock);
    if (r)
      ++added;
    else if (!r.message().isEmpty())
      errors << r.message();
  }
  const QStringList files = dlg.externalFilePaths();
  for (int i = 0; i < files.size(); ++i)
  {
    const QString title = (files.size() == 1) ? dlg.externalCustomTitle() : QString();
    const auto r = QgisAuxiliaryLayerHelper::addExternalFileAsOverlay(
        projectSvc, canvasCtl, layerSvc, files.at(i), title, lock);
    if (r)
      ++added;
    else if (!r.message().isEmpty())
      errors << r.message();
  }
  if (dlg.hasXyzRequest())
  {
    QgisAuxiliaryLayerHelper::XyzOverlayRequest req{
        dlg.xyzTitle(), dlg.xyzUrl(), dlg.xyzMaxZoom()};
    const auto r = QgisAuxiliaryLayerHelper::addXyzBasemapAsOverlay(projectSvc, canvasCtl, req);
    if (r)
      ++added;
    else if (!r.message().isEmpty())
      errors << r.message();
  }
  if (!errors.isEmpty())
    PaleoNotify::warning(parent, tr("引入辅助图层"), errors.join(QLatin1Char('\n')));
  if (statusOut)
    *statusOut = added > 0 ? tr("已引入 %1 个辅助 / 参考图层").arg(added)
                           : tr("未引入新图层");
  return added;
}
