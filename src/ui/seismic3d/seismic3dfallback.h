// 层：视图
#pragma once
#include "domain/paleoexport.h"

#include <QImage>
#include <QWidget>

#include <array>
#include <functional>

namespace seismic {

// D3.9 OpenGL 回退：GL 不可用时以 2D 切片拼接替代 3D 视口（不崩、不空白）。
// 三向切片并排 CPU 渲染 + 说明条；切片槽位数据由面板在回填时喂入。
class PALEO_DOMAIN_UI_SEISMIC_EXPORT Seismic3DFallbackWidget : public QWidget {
    Q_OBJECT

public:
    struct SliceReceipt {
        bool imageSet = false;
        bool painted = false;
        bool presented = false;
        quint64 contentRevision = 0;
        quint64 cacheRevision = 0;
        quint64 renderRevision = 0;
    };

    struct Receipt {
        bool visible = false;
        bool exposed = false;
        quint64 contentRevision = 0;
        quint64 renderRevision = 0;
        quint64 paintSerial = 0;
        std::array<SliceReceipt, 3> sliceReceipts{};
    };

    explicit Seismic3DFallbackWidget(QWidget *parent = nullptr);

    // 槽位切片（IL/XL/T）；数据到达即重绘
    void setSlice(int slot, const QImage &image, const QString &label);
    void setSlice(int slot, const QImage &image, const QString &label,
                  quint64 contentRevision, quint64 cacheRevision, quint64 renderRevision);
    void clearSlices();
    void prepareContent(quint64 contentRevision);
    [[nodiscard]] Receipt receipt() const;
    void setRenderAdvancedCallback(std::function<void()> callback);

    QSize minimumSizeHint() const override { return QSize(400, 260); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::array<QImage, 3> slices_;
    std::array<QString, 3> labels_;
    std::array<SliceReceipt, 3> sliceReceipts_{};
    quint64 contentRevision_ = 0;
    quint64 renderRevision_ = 0;
    quint64 paintSerial_ = 0;
    std::function<void()> renderAdvancedCallback_;
};

} // namespace seismic
