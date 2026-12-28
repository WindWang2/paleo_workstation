// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QFileDialog>
#include <QString>
#include <QStringList>

class QWidget;

// ui/paleofiledialog — 统一文件/目录选择入口（UI 优化 P2）。
// 签名与 QFileDialog 静态函数一致，末尾追加 scopeKey：
//   * dir 为空（或只是相对文件名）时，从上次该 scopeKey 使用的目录开始；
//     没有记录时回落到用户主目录。
//   * dir 为绝对路径时尊重调用方给定的目录/建议文件名。
//   * 用户确认后，把所选文件所在目录（目录选择则为该目录）按 scopeKey 记入 QSettings。
//   * scopeKey 为空时使用 caption 作为分组键。
namespace PaleoFileDialog
{

PALEO_UI_KIT_EXPORT QString getOpenFileName(QWidget *parent = nullptr, const QString &caption = QString(),
                                           const QString &dir = QString(), const QString &filter = QString(),
                                           QString *selectedFilter = nullptr,
                                           QFileDialog::Options options = QFileDialog::Options(),
                                           const QString &scopeKey = QString());

PALEO_UI_KIT_EXPORT QStringList getOpenFileNames(QWidget *parent = nullptr, const QString &caption = QString(),
                                                const QString &dir = QString(), const QString &filter = QString(),
                                                QString *selectedFilter = nullptr,
                                                QFileDialog::Options options = QFileDialog::Options(),
                                                const QString &scopeKey = QString());

PALEO_UI_KIT_EXPORT QString getSaveFileName(QWidget *parent = nullptr, const QString &caption = QString(),
                                           const QString &dir = QString(), const QString &filter = QString(),
                                           QString *selectedFilter = nullptr,
                                           QFileDialog::Options options = QFileDialog::Options(),
                                           const QString &scopeKey = QString());

PALEO_UI_KIT_EXPORT QString getExistingDirectory(QWidget *parent = nullptr, const QString &caption = QString(),
                                                const QString &dir = QString(),
                                                QFileDialog::Options options = QFileDialog::ShowDirsOnly,
                                                const QString &scopeKey = QString());

// 记忆读写（测试与需要主动设置起始目录的调用方使用）。
PALEO_UI_KIT_EXPORT QString lastDirectory(const QString &scopeKey);
PALEO_UI_KIT_EXPORT void rememberDirectory(const QString &scopeKey, const QString &directory);
// 计算对话框起始路径：显式绝对 dir 优先，否则记忆目录，否则用户主目录。
PALEO_UI_KIT_EXPORT QString initialPath(const QString &dir, const QString &scopeKey, const QString &caption);

} // namespace PaleoFileDialog
