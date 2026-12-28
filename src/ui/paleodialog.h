// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QDialog>
#include <QString>

class QLabel;
class QPushButton;
class QVBoxLayout;
class QHBoxLayout;
class QWidget;
class QMessageBox;

// ui/paleodialog — 统一 Office 风格模态对话框底座（UI 优化 P0）。
//
// 结构：标题（可选副标题）→ 细分隔线 → 内容区 → 细分隔线 → 内联校验行 + 底部按钮行。
// 按钮行固定为「取消（次）在左、主动词按钮在右」，主动词按钮经
// PaleoTheme::markPrimaryButton 标为主按钮并设为默认键；Esc 取消，Enter 触发默认主按钮。
// 校验反馈走内联文字 + setPrimaryEnabled，不再叠弹 QMessageBox。
// 外观全部来自 PaleoTheme token 与 SafeQlementineStyle，不新增 QSS。
class PALEO_UI_KIT_EXPORT PaleoDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PaleoDialog(QWidget *parent = nullptr);
    ~PaleoDialog() override;

    void setHeaderTitle(const QString &title);
    void setSubtitle(const QString &subtitle);
    QString headerTitle() const;
    QString subtitle() const;

    // 内容区布局（调用方往里加控件）。
    QVBoxLayout *contentLayout() const { return m_contentLayout; }

    // 底部按钮。acceptText 为空时不显示主按钮；rejectText 为空时不显示取消按钮。
    QPushButton *setAcceptButton(const QString &text);
    QPushButton *setRejectButton(const QString &text);
    QPushButton *acceptButton() const { return m_acceptButton; }
    QPushButton *rejectButton() const { return m_rejectButton; }
    // 在取消按钮左侧追加自定义按钮（如「恢复默认」）。
    void addFooterWidget(QWidget *widget);

    void setPrimaryEnabled(bool enabled);
    bool isPrimaryEnabled() const;
    // 内联校验提示；空串隐藏该行。
    void setValidationMessage(const QString &message);
    QString validationMessage() const;

    // 让 QMessageBox（PaleoNotify 模态框）的默认按钮与底部间距对齐 PaleoDialog。
    static void alignMessageBox(QMessageBox *box);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void syncHeader();

    QLabel *m_titleLabel = nullptr;
    QLabel *m_subtitleLabel = nullptr;
    QLabel *m_validationLabel = nullptr;
    QWidget *m_headerDivider = nullptr;
    QVBoxLayout *m_contentLayout = nullptr;
    QHBoxLayout *m_footerLayout = nullptr;
    QPushButton *m_acceptButton = nullptr;
    QPushButton *m_rejectButton = nullptr;
    int m_footerInsertIndex = 0;
};
