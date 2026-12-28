// 层：视图
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <functional>
#include <optional>

class QWidget;

// ui/paleoprompt — 取代原生 QInputDialog 的统一输入/选择弹窗（UI 优化 P0）。
// 全部基于 PaleoDialog。返回 std::optional：用户取消（Esc / 取消 / 关窗）时为 std::nullopt，
// 不使用 QString *ok 之类的出参。
//
// getForm 把「连续弹两三个 QInputDialog」合并成一个多字段表单，供 P1 迁移
// 层序格架、地层对比选项、源汇方位等流程。
namespace PaleoPrompt
{

using TextValidator = std::function<QString(const QString &)>;

struct TextOptions
{
    QString text;                 // 初始值
    QString placeholder;
    QString label;                // 输入框上方说明；空则用对话框副标题位置之外不显示
    QString subtitle;
    QString acceptText;           // 空 = 「确定」
    bool allowEmpty = false;      // false 时空白（去首尾空格后）禁用主按钮
    bool trim = true;
    TextValidator validator;      // 返回非空字符串 = 错误提示
};

struct ItemOptions
{
    int current = 0;
    QString subtitle;
    QString description;          // 列表上方说明
    QString acceptText;
    bool useList = false;         // true 用列表，false 用下拉框
};

struct DoubleOptions
{
    double value = 0.0;
    double minimum = -2147483647.0;
    double maximum = 2147483647.0;
    int decimals = 2;
    double step = 1.0;
    QString suffix;
    QString subtitle;
    QString acceptText;
};

struct IntOptions
{
    int value = 0;
    int minimum = -2147483647;
    int maximum = 2147483647;
    int step = 1;
    QString suffix;
    QString subtitle;
    QString acceptText;
};

enum class FieldKind
{
    Text,
    Item,
    Double,
    Int,
    Bool,
};

struct Field
{
    QString id;
    QString label;
    FieldKind kind = FieldKind::Text;
    QString text;
    QString placeholder;
    QStringList items;
    int currentIndex = 0;
    double number = 0.0;
    double minimum = -2147483647.0;
    double maximum = 2147483647.0;
    int decimals = 2;
    double step = 1.0;
    QString suffix;
    bool checked = false;
    bool allowEmpty = false;
    TextValidator validator;
    // 级联选项（P1）：Item 字段可依赖同一表单里更靠前的 Item 字段。
    // 依赖字段变化时，本字段的选项由 itemsFor 按依赖字段当前下标重新生成，并回到第 0 项。
    QString dependsOn;
    std::function<QStringList(int)> itemsFor;
    // Double 字段依赖某个 Item 字段时：依赖字段变化后按新下标重置数值（例如切换源点后显示该源点当前方位）。
    std::function<double(int)> numberFor;

    static Field makeText(const QString &id, const QString &label, const QString &value = QString());
    static Field makeItem(const QString &id, const QString &label, const QStringList &items, int current = 0);
    static Field makeReal(const QString &id, const QString &label, double value, double minimum,
                      double maximum, int decimals = 2, const QString &suffix = QString());
    static Field makeInteger(const QString &id, const QString &label, int value, int minimum, int maximum,
                         const QString &suffix = QString());
    static Field makeBoolean(const QString &id, const QString &label, bool checked = false);
};

// 表单结果：按字段顺序保存值。Text/Item 为 QString（Item 为所选文字），
// Double 为 double，Int 为 int，Bool 为 bool。itemIndexes 与字段一一对应，非 Item 字段为 -1。
class PALEO_UI_KIT_EXPORT FormResult
{
public:
    QVector<Field> fields;
    QVector<QVariant> values;
    QVector<int> itemIndexes;

    int indexOf(const QString &id) const;
    QString text(const QString &id) const;
    int itemIndex(const QString &id) const;
    double real(const QString &id) const;
    int integer(const QString &id) const;
    bool boolean(const QString &id) const;
};

struct FormOptions
{
    QString subtitle;
    QString acceptText;
};

PALEO_UI_KIT_EXPORT std::optional<QString> getText(QWidget *parent, const QString &title,
                                                   const QString &label,
                                                   const TextOptions &options = {});
PALEO_UI_KIT_EXPORT std::optional<QString> getItem(QWidget *parent, const QString &title,
                                                   const QString &label, const QStringList &items,
                                                   const ItemOptions &options = {});
PALEO_UI_KIT_EXPORT std::optional<double> getDouble(QWidget *parent, const QString &title,
                                                    const QString &label,
                                                    const DoubleOptions &options = {});
PALEO_UI_KIT_EXPORT std::optional<int> getInt(QWidget *parent, const QString &title,
                                              const QString &label,
                                              const IntOptions &options = {});
PALEO_UI_KIT_EXPORT std::optional<FormResult> getForm(QWidget *parent, const QString &title,
                                                      const QVector<Field> &fields,
                                                      const FormOptions &options = {});

} // namespace PaleoPrompt
