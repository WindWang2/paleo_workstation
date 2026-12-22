// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "ui/host/ipaleoview.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class QLabel;

namespace paleo::ui {
class FittedImageView;
}

namespace paleo::workspace {
class ViewLinkageHub;
}

struct ImageRefPayload {
  bool ok = false;
  QString title;
  QString absPath;
  QString error;
};

struct ImageRefViewHooks {
  QPointer<paleo::workspace::ViewLinkageHub> linkageHub;
  std::function<ImageRefPayload(const paleo::workspace::DataItemRef &)> resolveImage;
};

// 多实例图像参考视图（实现 IPaleoView，替代 kImageGeoref 占位视图）。
// 复用 FittedImageView（ZoomAndPan），零 QGIS 依赖，支持适应窗口/1:1/缩放与视图状态持久化。
class PALEO_DOMAIN_UI_WELLS_EXPORT ImageRefView final
    : public QWidget,
      public paleo::workspace::IPaleoView {
  Q_OBJECT
public:
  explicit ImageRefView(const QString &instanceId,
                        ImageRefViewHooks hooks = {},
                        QWidget *parent = nullptr);
  ~ImageRefView() override;

  bool loadImageFile(const QString &absPath, const QString &displayTitle = {});
  paleo::ui::FittedImageView *imageView() const { return m_view; }

  // IPaleoView contract
  QString viewInstanceId() const override { return m_instanceId; }
  QString viewTypeId() const override;
  QWidget *widget() const override { return const_cast<ImageRefView *>(this); }
  paleo::workspace::DataItemRef primaryItem() const override { return m_primaryItem; }
  QList<paleo::workspace::DataItemRef> boundItems() const override;
  paleo::VoidResult bindPrimary(const paleo::workspace::DataItemRef &item) override;
  QString title() const override;
  bool isDirty() const override { return false; }
  bool mayClose() override { return true; }
  paleo::workspace::ViewStatusReadout statusReadout() const override { return m_statusReadout; }
  paleo::workspace::LinkageChannel linkageChannel() const override { return m_channel; }
  void setLinkageChannel(paleo::workspace::LinkageChannel channel) override;
  QVariantMap saveViewState() const override;
  paleo::VoidResult restoreViewState(const QVariantMap &state) override;

signals:
  void statusReadoutChanged(const paleo::workspace::ViewStatusReadout &readout);
  void titleChanged(const QString &title);

private:
  void refreshReadout(double zoom);

  QString m_instanceId;
  ImageRefViewHooks m_hooks;
  paleo::workspace::DataItemRef m_primaryItem;
  QString m_title;
  QString m_errorText;
  QSize m_imageSize;
  double m_zoomFactor = 1.0;
  bool m_fitMode = true;
  QLabel *m_summaryLabel = nullptr;
  paleo::ui::FittedImageView *m_view = nullptr;
  paleo::workspace::LinkageChannel m_channel = paleo::workspace::LinkageChannel::None;
  paleo::workspace::ViewStatusReadout m_statusReadout;
};

PALEO_DOMAIN_UI_WELLS_EXPORT std::shared_ptr<paleo::workspace::IPaleoViewFactory>
createImageRefViewFactory(ImageRefViewHooks hooks = {});
