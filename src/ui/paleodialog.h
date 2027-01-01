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

// ui/paleodialog — 统一 Office 风格模态对话框底座（UI 优化 P0 / 视觉统一基座）。
//
// 结构：标题行（标题 + 可选模式徽章/头部控件 + 可选副标题）→ 细分隔线 →
// 可选内联提示横幅（只读/警告/错误/说明）→ 内容区 → 细分隔线 → 内联校验行 + 底部按钮行。
// 按钮行固定为「[左侧状态/辅助控件] ...stretch... [追加操作] [取消（次）] [主动词按钮（主）]」，
// 主动词按钮经 PaleoTheme::markPrimaryButton 标为主按钮并设为默认键；Esc 取消，Enter 触发默认主按钮。
// 校验反馈走内联文字 + setPrimaryEnabled，不再叠弹 QMessageBox。
// 外观全部来自 PaleoTheme token 与 SafeQlementineStyle，不新增 QSS。
class PALEO_UI_KIT_EXPORT PaleoDialog : public QDialog
{
    Q_OBJECT
public:
    enum class NoticeKind
    {
        Neutral,
        Info,
        Success,
        Warning,
        Error,
    };

    explicit PaleoDialog(QWidget *parent = nullptr);
    ~PaleoDialog() override;

    void setHeaderTitle(const QString &title);
    void setSubtitle(const QString &subtitle);
    QString headerTitle() const;
    QString subtitle() const;

    // 标题行右侧模式/状态胶囊（如「只读」「编辑模式」「批量」）；空串隐藏。
    void setModeBadge(const QString &text, NoticeKind kind = NoticeKind::Neutral);
    QString modeBadgeText() const;
    // 在标题行最右侧追加紧凑控件（如模式切换分段控件或快捷操作），避免单独占用一整行。
    void addHeaderWidget(QWidget *widget);

    // 内容区顶部内联提示横幅（只读提示、模式说明、非阻断警告）；空串隐藏。
    void setNoticeBanner(const QString &message, NoticeKind kind = NoticeKind::Neutral);
    QString noticeBannerText() const;

    // 按所在屏幕可用区收紧的期望初始尺寸（保留显式尺寸，不被 showEvent 的 adjustSize 覆盖）。
    void setPreferredSize(int width, int height);

    // 内容区布局（调用方往里加控件）。
    QVBoxLayout *contentLayout() const { return m_contentLayout; }

    // 底部按钮。acceptText 为空时不显示主按钮；rejectText 为空时不显示取消按钮。
    QPushButton *setAcceptButton(const QString &text);
    QPushButton *setRejectButton(const QString &text);
    QPushButton *acceptButton() const { return m_acceptButton; }
    QPushButton *rejectButton() const { return m_rejectButton; }
    // 在底部按钮行最左侧（stretch 之前）追加状态文案/复选框/「恢复默认」按钮，避免单独占一行。
    void addFooterLeadingWidget(QWidget *widget);
    // 在取消按钮左侧（stretch 之后）追加自定义按钮。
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
    QWidget *m_modeBadge = nullptr;
    QWidget *m_noticeBanner = nullptr;
    QLabel *m_validationLabel = nullptr;
    QWidget *m_headerDivider = nullptr;
    QHBoxLayout *m_headerTitleRow = nullptr;
    QVBoxLayout *m_contentLayout = nullptr;
    QHBoxLayout *m_footerLayout = nullptr;
    QPushButton *m_acceptButton = nullptr;
    QPushButton *m_rejectButton = nullptr;
    int m_footerLeadingIndex = 0;
    int m_footerInsertIndex = 0;
    int m_headerExtraCount = 0;
    bool m_hasPreferredSize = false;
};
