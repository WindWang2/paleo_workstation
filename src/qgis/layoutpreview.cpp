// 层：QGIS 封装
#include "layoutpreview.h"

#include <QVBoxLayout>
#include <QWidget>
#include <qgslayoutview.h>
#include <qgsprintlayout.h>

namespace {

class PaleoLayoutPreview final : public QWidget {
public:
  explicit PaleoLayoutPreview(QWidget *parent = nullptr) : QWidget(parent) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_view = new QgsLayoutView(this);
    outer->addWidget(m_view);
  }

  ~PaleoLayoutPreview() override = default;

  // QGIS 4.2：setCurrentLayout 不接受空布局——调用方先把替换版面建好再切换，
  // 且应在旧场景仍存活时绑定替换（见 geologicalexportdialog::rebuild 注释）。
  void setCurrentLayout(QgsPrintLayout *layout) {
    m_view->setCurrentLayout(layout);
  }

  void zoomFull() {
    m_view->zoomFull();
  }

private:
  QgsLayoutView *m_view = nullptr;
};

} // namespace

namespace PaleoLayoutExport {

QWidget *createLayoutPreview(QWidget *parent) {
  return new PaleoLayoutPreview(parent);
}

// 回收本厂产物用 dynamic_cast 而非 qobject_cast：PaleoLayoutPreview 无信号槽、
// 不带 Q_OBJECT（不为其引入 moc 依赖）。preview 非本厂产物时安全 no-op。
void setLayoutPreviewLayout(QWidget *preview, QgsPrintLayout *layout) {
  if (auto *shell = dynamic_cast<PaleoLayoutPreview *>(preview))
    shell->setCurrentLayout(layout);
}

void zoomLayoutPreviewFull(QWidget *preview) {
  if (auto *shell = dynamic_cast<PaleoLayoutPreview *>(preview))
    shell->zoomFull();
}

} // namespace PaleoLayoutExport
