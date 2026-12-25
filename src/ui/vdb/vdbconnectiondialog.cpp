// 层：视图
#include "vdbconnectiondialog.h"
#include "../paleotheme.h"
#include "vdberrortext.h"
#include "../../workflow/vdbexchangeworkflow.h"
#include "ui/common/screenfit.h"
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QUrl>

namespace {
void messageStyle(QLabel *label) {
  PaleoTheme::applyThemedStyleSheet(label, [label] {
    const auto &tokens = PaleoTheme::tokens();
    const QColor color = label->property("vdbMessageKind").toInt() == 2 ? tokens.successText : tokens.errorText;
    return PaleoTheme::metricStyleSheet(QStringLiteral("QLabel { color: %1; }"))
        .arg(color.name().toUpper());
  });
}
}

VdbConnectionDialog::VdbConnectionDialog(const paleo::vdb::VdbConnectionSettings &settings, QWidget *parent)
    : QDialog(parent) {
  setObjectName(QStringLiteral("vdbConnectionDialog"));
  setWindowTitle(tr("VDB 数据交换连接"));
  setProperty("vdbMaxDownloadBytes", settings.maxDownloadBytes);
  paleo::ui::resizeWithinScreen(this, 620, 460);
  auto *layout = new QVBoxLayout(this);
  const auto &tokens = PaleoTheme::tokens();
  layout->setContentsMargins(tokens.spacingMd, tokens.spacingMd, tokens.spacingMd, tokens.spacingMd);
  layout->setSpacing(tokens.spacingSm);

  auto *hint = new QLabel(tr("平台地址和本机代理只用于当前工作站；凭据由数智 CEC 管理，不保存在这里。"), this);
  hint->setWordWrap(true);
  PaleoTheme::styleMutedCaption(hint);
  layout->addWidget(hint);

  m_environment = new QComboBox(this);
  m_environment->setObjectName(QStringLiteral("vdbEnvironment"));
  m_environment->addItem(tr("生产平台"), QStringLiteral("production"));
  m_environment->addItem(tr("现场平台"), QStringLiteral("site"));
  m_environment->addItem(tr("本地模拟器"), QStringLiteral("local"));
  m_environment->addItem(tr("测试平台（内网 HTTP）"), QStringLiteral("test"));
  const QString host = QUrl(settings.baseUrl).host();
  const int initialIndex =
      (settings.allowTestHttp && settings.developmentHttp &&
       host != QLatin1String("127.0.0.1") && host != QLatin1String("localhost"))
          ? 3
          : ((host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost"))
                 ? 2
                 : (settings.trustAnchorFile.isEmpty() ? 0 : 1));
  m_environment->setCurrentIndex(initialIndex);
  setProperty("vdbPresetActive", m_environment->currentIndex());
  if (m_environment->currentIndex() != 2) {
    setProperty("vdbSavedBaseUrl", settings.baseUrl);
    setProperty("vdbSavedSoftware", settings.software);
    setProperty("vdbSavedSoftwareVersion", settings.softwareVersion);
    setProperty("vdbSavedHelperPort", settings.helperPort);
  }

  auto *form = new QFormLayout;
  form->setSpacing(tokens.spacingSm);
  form->addRow(tr("环境"), m_environment);
  const auto line = [this, form](const QString &label, const char *name, const QString &value) {
    auto *edit = new QLineEdit(value, this);
    edit->setObjectName(QLatin1String(name));
    form->addRow(label, edit);
    return edit;
  };
  m_software = line(tr("软件代码"), "vdbSoftware", settings.software);
  m_softwareVersion = line(tr("软件版本"), "vdbSoftwareVersion", settings.softwareVersion);
  m_baseUrl = line(tr("平台地址"), "vdbBaseUrl", settings.baseUrl);
  m_trustAnchor = line(tr("根证书文件"), "vdbTrustAnchor", settings.trustAnchorFile);
  m_intermediateCa = line(tr("下级 CA 文件"), "vdbIntermediateCa", settings.intermediateCaFile);
  m_helperPort = new QSpinBox(this);
  m_helperPort->setObjectName(QStringLiteral("vdbHelperPort"));
  m_helperPort->setRange(1, 65535);
  m_helperPort->setValue(settings.helperPort);
  form->addRow(tr("本机代理端口"), m_helperPort);
  m_timeout = new QSpinBox(this);
  m_timeout->setObjectName(QStringLiteral("vdbTimeout"));
  m_timeout->setRange(1000, 600000);
  m_timeout->setSingleStep(1000);
  m_timeout->setValue(settings.inactivityTimeoutMs);
  form->addRow(tr("空闲超时（毫秒）"), m_timeout);
  layout->addLayout(form);

  m_entryEnabled = new QCheckBox(tr("在功能区显示 VDB 数据交换入口"), this);
  m_entryEnabled->setObjectName(QStringLiteral("vdbEntryEnabled"));
  m_entryEnabled->setChecked(settings.entryEnabled);
  layout->addWidget(m_entryEnabled);

  m_error = new QLabel(this);
  m_error->setObjectName(QStringLiteral("vdbDialogError"));
  m_error->setTextFormat(Qt::PlainText);
  m_error->setWordWrap(true);
  layout->addWidget(m_error);

  auto *buttons = new QHBoxLayout;
  buttons->setSpacing(tokens.spacingSm);
  m_verify = new QPushButton(tr("验证"), this);
  m_verify->setObjectName(QStringLiteral("vdbVerifyButton"));
  m_save = new QPushButton(tr("保存"), this);
  m_save->setObjectName(QStringLiteral("vdbSaveButton"));
  auto *cancel = new QPushButton(tr("取消"), this);
  cancel->setObjectName(QStringLiteral("vdbCancelButton"));
  buttons->addStretch(1);
  buttons->addWidget(m_verify);
  buttons->addWidget(m_save);
  buttons->addWidget(cancel);
  layout->addLayout(buttons);

  connect(m_environment, &QComboBox::currentIndexChanged, this, &VdbConnectionDialog::applyPreset);
  connect(m_verify, &QPushButton::clicked, this, [this] { emit applyRequested(false); });
  connect(m_save, &QPushButton::clicked, this, [this] { emit applyRequested(true); });
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  const auto clearMessage = [this] {
    m_error->clear();
    m_error->setProperty("vdbMessageKind", 0);
  };
  for (QLineEdit *edit : findChildren<QLineEdit *>()) connect(edit, &QLineEdit::textChanged, this, clearMessage);
  connect(m_helperPort, &QSpinBox::valueChanged, this, clearMessage);
  connect(m_timeout, &QSpinBox::valueChanged, this, clearMessage);
  connect(m_entryEnabled, &QCheckBox::toggled, this, clearMessage);
}

paleo::vdb::VdbConnectionSettings VdbConnectionDialog::settings() const {
  paleo::vdb::VdbConnectionSettings result;
  result.software = m_software->text().trimmed();
  result.softwareVersion = m_softwareVersion->text().trimmed();
  result.baseUrl = m_baseUrl->text().trimmed();
  result.trustAnchorFile = m_trustAnchor->text().trimmed();
  result.intermediateCaFile = m_intermediateCa->text().trimmed();
  result.helperPort = m_helperPort->value();
  result.inactivityTimeoutMs = m_timeout->value();
  result.developmentHttp = QUrl(result.baseUrl).scheme() == QLatin1String("http");
  result.allowTestHttp = result.developmentHttp && m_environment->currentIndex() == 3;
  result.maxDownloadBytes = property("vdbMaxDownloadBytes").toLongLong();
  result.entryEnabled = m_entryEnabled->isChecked();
  return result;
}

void VdbConnectionDialog::applyPreset(int index) {
  const int prev = property("vdbPresetActive").toInt();
  setProperty("vdbPresetActive", index);
  const QString baseUrl = QStringLiteral("http://127.0.0.1:19877/vdb/sim");
  const QString testBaseUrl = QStringLiteral("http://10.39.255.82:9065");
  const QString software = QStringLiteral("paleo-vdb-fixture");
  const QString softwareVersion = QStringLiteral("1.0.0");
  if (index == 2) {
    if (prev != 2 && prev != 3) {
      setProperty("vdbSavedBaseUrl", m_baseUrl->text());
      setProperty("vdbSavedSoftware", m_software->text());
      setProperty("vdbSavedSoftwareVersion", m_softwareVersion->text());
      setProperty("vdbSavedHelperPort", m_helperPort->value());
    }
    m_baseUrl->setText(baseUrl);
    m_software->setText(software);
    m_softwareVersion->setText(softwareVersion);
    m_helperPort->setValue(19876);
    return;
  }
  if (index == 3) {
    if (prev != 2 && prev != 3) {
      setProperty("vdbSavedBaseUrl", m_baseUrl->text());
      setProperty("vdbSavedSoftware", m_software->text());
      setProperty("vdbSavedSoftwareVersion", m_softwareVersion->text());
      setProperty("vdbSavedHelperPort", m_helperPort->value());
    }
    if (m_baseUrl->text().trimmed().isEmpty() || prev == 2)
      m_baseUrl->setText(testBaseUrl);
    return;
  }
  if (prev == 2 || prev == 3) {
    // 离开本地模拟器：还原进入前快照，避免把 localhost/fixture 当生产/现场配置提交。
    m_baseUrl->setText(property("vdbSavedBaseUrl").toString());
    m_software->setText(property("vdbSavedSoftware").toString());
    m_softwareVersion->setText(property("vdbSavedSoftwareVersion").toString());
    const int port = property("vdbSavedHelperPort").toInt();
    if (port > 0) m_helperPort->setValue(port);
  }
}

void VdbConnectionDialog::setBusy(bool busy) {
  m_busy = busy;
  setProperty("vdbBusy", busy);
  m_environment->setEnabled(!busy);
  for (QLineEdit *edit : findChildren<QLineEdit *>()) edit->setEnabled(!busy);
  m_helperPort->setEnabled(!busy);
  m_timeout->setEnabled(!busy);
  m_entryEnabled->setEnabled(!busy);
  m_verify->setEnabled(!busy);
  m_save->setEnabled(!busy);
  findChild<QPushButton *>(QStringLiteral("vdbCancelButton"))->setEnabled(!busy);
}

void VdbConnectionDialog::showError(const QString &error) {
  m_error->setText(error);
  m_error->setProperty("vdbMessageKind", 1);
  messageStyle(m_error);
}

void VdbConnectionDialog::showVerified(const QString &summary) {
  m_error->setText(summary);
  m_error->setProperty("vdbMessageKind", 2);
  messageStyle(m_error);
}

void VdbConnectionDialog::reject() {
  if (m_busy) return;
  QDialog::reject();
}

void VdbConnectionDialog::closeEvent(QCloseEvent *event) {
  if (m_busy) {
    event->ignore();
    return;
  }
  QDialog::closeEvent(event);
}

void openVdbConnectionDialog(paleo::vdb::VdbExchangeWorkflow *workflow, QWidget *parent) {
  if (!workflow) return;
  auto *dialog = new VdbConnectionDialog(workflow->settings(), parent);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  QPointer<VdbConnectionDialog> view(dialog);
  QObject::connect(dialog, &VdbConnectionDialog::applyRequested, dialog, [view, workflow](bool save) {
    if (!view || view->property("vdbBusy").toBool()) return;
    view->setBusy(true);
    view->showError(QString());
    workflow->applySettings(view->settings(), save,
        [view, save](const paleo::vdb::VdbError &error, const paleo::vdb::VdbCatalogSnapshot &snapshot) {
          if (!view) return;
          view->setBusy(false);
          if (error.has()) {
            view->showError(paleo::vdb::vdbErrorText(error));
            return;
          }
          if (save) {
            view->accept();
            return;
          }
          view->showVerified(QCoreApplication::translate("VdbConnectionDialog",
                                                          "连接验证成功：%1（下载数据集 %2 个）")
                                 .arg(snapshot.loginName)
                                 .arg(snapshot.datasets.size()));
        });
  });
  dialog->open();
}
