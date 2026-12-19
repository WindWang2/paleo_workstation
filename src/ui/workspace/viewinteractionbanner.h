// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <QWidget>

class QLabel;
class QToolButton;

// Non-displacing TopEdge overlay banner shown while a view has an active editing/picking tool.
class PALEO_DOMAIN_UI_WELLS_EXPORT ViewInteractionBanner final : public QWidget {
  Q_OBJECT
public:
  explicit ViewInteractionBanner(
      QWidget *parent = nullptr,
      const QString &bannerObjectName = QStringLiteral("viewInteractionBanner"),
      const QString &hintObjectName = QStringLiteral("viewInteractionHint"),
      const QString &stopObjectName = QStringLiteral("stopViewToolButton"));

  void setOperationState(bool active,
                         const QString &mode,
                         const QString &target,
                         const QString &hint,
                         const QString &stopTip = {});
  bool isOperationActive() const { return m_active; }
  QToolButton *stopButton() const { return m_stop; }
  QLabel *hintLabel() const { return m_hint; }

signals:
  void stopRequested();

private:
  QLabel *m_hint = nullptr;
  QToolButton *m_stop = nullptr;
  bool m_active = false;
};
