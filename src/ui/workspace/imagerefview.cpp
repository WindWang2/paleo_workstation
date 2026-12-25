// 层：视图
#include "ui/workspace/imagerefview.h"

#include "linkage/viewlinkagehub.h"
#include "ui/common/fittedimageview.h"
#include "ui/paleotheme.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QGraphicsScene>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

namespace {

using namespace paleo::workspace;

constexpr int kToolbarHeight = 26;
constexpr int kMaxDecodeDim = 4096;

class ImageMiniToolbar final : public QWidget {
public:
  explicit ImageMiniToolbar(QWidget *parent = nullptr) : QWidget(parent) {
    setObjectName(QStringLiteral("imageRefMiniToolbar"));
    setFixedHeight(kToolbarHeight);
    setAutoFillBackground(false);
  }

protected:
  void paintEvent(QPaintEvent *) override {
    const auto &t = PaleoTheme::tokens();
    QPainter p(this);
    p.fillRect(rect(), t.surfaceAlt);
    p.fillRect(0, height() - 1, width(), 1, t.border);
  }
};

class ImageRefViewFactory final : public IPaleoViewFactory {
public:
  explicit ImageRefViewFactory(ImageRefViewHooks hooks) : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kImageGeoref);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "图像参考视图");
    m_desc.iconName = QStringLiteral("mActionAddRasterLayer.svg");
    m_desc.capabilities = ViewCapability::MultiInstance | ViewCapability::SupportsExport;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kCatalogAsset),
         QStringLiteral("image_reference"),
         ViewBindingRole::Primary,
         20},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("image_ref:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new ImageRefView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  ImageRefViewHooks m_hooks;
};

} // namespace

ImageRefView::ImageRefView(const QString &instanceId,
                           ImageRefViewHooks hooks,
                           QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("imageRefView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  auto *bar = new ImageMiniToolbar(this);
  auto *row = new QHBoxLayout(bar);
  const int gap = PaleoTheme::tokens().spacingXs;
  row->setContentsMargins(gap, 0, gap, 0);
  row->setSpacing(gap);

  auto mkBtn = [bar](const QString &obj, const QString &text, const QString &tip) {
    auto *b = new QToolButton(bar);
    b->setObjectName(obj);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    return b;
  };
  auto *fitBtn = mkBtn(QStringLiteral("imageRefFitBtn"), tr("适应"), tr("缩放以适应窗口"));
  auto *oneBtn = mkBtn(QStringLiteral("imageRefOneBtn"), tr("1:1"), tr("原始像素比例"));
  auto *inBtn = mkBtn(QStringLiteral("imageRefZoomInBtn"), tr("+"), tr("放大图像"));
  auto *outBtn = mkBtn(QStringLiteral("imageRefZoomOutBtn"), tr("−"), tr("缩小图像"));
  m_summaryLabel = new QLabel(tr("未绑定参考图像"), bar);
  m_summaryLabel->setObjectName(QStringLiteral("imageRefSummaryLabel"));
  PaleoTheme::applyThemedStyleSheet(m_summaryLabel, [] {
    return PaleoTheme::mutedCaptionStyleSheet();
  });

  row->addWidget(fitBtn);
  row->addWidget(oneBtn);
  row->addWidget(inBtn);
  row->addWidget(outBtn);
  row->addStretch(1);
  row->addWidget(m_summaryLabel);
  lay->addWidget(bar);

  m_view = new paleo::ui::FittedImageView(paleo::ui::FittedImageView::Mode::ZoomAndPan, this);
  m_view->setObjectName(QStringLiteral("imageRefCanvas"));
  m_view->setMinimumSize(0, 0);
  m_view->zoomChanged = [this](double zoom) { refreshReadout(zoom); };
  lay->addWidget(m_view, 1);

  connect(fitBtn, &QToolButton::clicked, this, [this] {
    m_fitMode = true;
    m_view->fitPhoto();
  });
  connect(oneBtn, &QToolButton::clicked, this, [this] {
    m_fitMode = false;
    m_view->originalSize();
  });
  connect(inBtn, &QToolButton::clicked, this, [this] {
    m_fitMode = false;
    m_view->zoomBy(1.25);
  });
  connect(outBtn, &QToolButton::clicked, this, [this] {
    m_fitMode = false;
    m_view->zoomBy(0.8);
  });

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(m_instanceId, m_channel, ViewCapability::None, {});
  }
}

ImageRefView::~ImageRefView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

bool ImageRefView::loadImageFile(const QString &absPath, const QString &displayTitle) {
  m_title = displayTitle.trimmed().isEmpty() ? QFileInfo(absPath).fileName() : displayTitle.trimmed();
  QImageReader reader(absPath);
  reader.setAutoTransform(true);
  const QSize origSize = reader.size();
  if (origSize.isValid() && (origSize.width() > kMaxDecodeDim || origSize.height() > kMaxDecodeDim)) {
    reader.setScaledSize(origSize.scaled(kMaxDecodeDim, kMaxDecodeDim, Qt::KeepAspectRatio));
  }
  const QImage img = reader.read();
  if (img.isNull()) {
    m_imageSize = {};
    m_zoomFactor = 1.0;
    m_fitMode = true;
    if (m_view && m_view->scene())
      m_view->scene()->clear();
    m_errorText = reader.errorString().isEmpty() ? tr("无法解码图像文件") : reader.errorString();
    m_summaryLabel->setText(m_errorText);
    m_statusReadout.primaryMetrics = m_errorText;
    emit statusReadoutChanged(m_statusReadout);
    emit titleChanged(title());
    return false;
  }
  m_errorText.clear();
  m_imageSize = origSize.isValid() ? origSize : img.size();
  m_fitMode = true;
  m_view->setPhoto(QPixmap::fromImage(img));
  emit titleChanged(title());
  return true;
}

QString ImageRefView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kImageGeoref);
}

QList<DataItemRef> ImageRefView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult ImageRefView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  if (m_hooks.resolveImage) {
    const ImageRefPayload payload = m_hooks.resolveImage(item);
    if (payload.ok && !payload.absPath.isEmpty()) {
      (void)loadImageFile(payload.absPath, payload.title);
    } else {
      m_title = payload.title.trimmed();
      m_imageSize = {};
      m_zoomFactor = 1.0;
      m_fitMode = true;
      if (m_view && m_view->scene())
        m_view->scene()->clear();
      m_errorText = payload.error.isEmpty() ? tr("未找到参考图像文件") : payload.error;
      m_summaryLabel->setText(m_errorText);
      m_statusReadout.primaryMetrics = m_errorText;
      emit statusReadoutChanged(m_statusReadout);
      emit titleChanged(title());
    }
  } else {
    emit titleChanged(title());
  }
  return paleo::VoidResult::ok({});
}

QString ImageRefView::title() const {
  return m_title.isEmpty() ? tr("图像参考视图") : m_title;
}

void ImageRefView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
}

QVariantMap ImageRefView::saveViewState() const {
  return {
      {QStringLiteral("fitMode"), m_fitMode},
      {QStringLiteral("zoomFactor"), m_zoomFactor},
  };
}

paleo::VoidResult ImageRefView::restoreViewState(const QVariantMap &state) {
  if (!m_view) return paleo::VoidResult::ok({});
  const bool fit = state.value(QStringLiteral("fitMode"), true).toBool();
  const double zoom = state.value(QStringLiteral("zoomFactor"), 1.0).toDouble();
  if (fit) {
    m_fitMode = true;
    m_view->fitPhoto();
  } else if (zoom > 0.01) {
    m_fitMode = false;
    m_view->originalSize();
    m_view->zoomBy(zoom);
  }
  return paleo::VoidResult::ok({});
}

void ImageRefView::refreshReadout(double zoom) {
  m_zoomFactor = zoom;
  const int pct = qRound(zoom * 100.0);
  QString text;
  if (m_imageSize.isValid()) {
    text = tr("%1×%2 · %3%").arg(m_imageSize.width()).arg(m_imageSize.height()).arg(pct);
  } else if (!m_errorText.isEmpty()) {
    text = m_errorText;
  } else {
    text = tr("未绑定参考图像");
  }
  m_summaryLabel->setText(text);
  m_statusReadout.primaryMetrics = text;
  emit statusReadoutChanged(m_statusReadout);
}

std::shared_ptr<IPaleoViewFactory> createImageRefViewFactory(ImageRefViewHooks hooks) {
  return std::make_shared<ImageRefViewFactory>(std::move(hooks));
}
