// 层：视图
#include "paleoprompt.h"

#include "paleodialog.h"
#include "paleotheme.h"

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWidget>

namespace PaleoPrompt
{
namespace
{
QString emptyMessage()
{
    return QCoreApplication::translate("PaleoPrompt", "内容不能为空");
}

QLabel *makeLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

void applyAcceptText(PaleoDialog &dlg, const QString &text)
{
    if (!text.isEmpty())
        dlg.setAcceptButton(text);
}

QFormLayout *makeForm(PaleoDialog &dlg)
{
    const auto &t = PaleoTheme::tokens();
    auto *form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(t.spacingMd);
    form->setVerticalSpacing(t.spacingSm);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    dlg.contentLayout()->addLayout(form);
    return form;
}

// 单个文本框的校验状态。
struct TextRule
{
    bool allowEmpty = false;
    TextValidator validator;
};

// 返回错误提示；空串 = 通过。初始空白只禁用主按钮，不先显示红字。
QString textProblem(const QString &raw, const TextRule &rule, bool pristine)
{
    const QString value = raw.trimmed();
    if (value.isEmpty())
    {
        if (rule.allowEmpty || pristine)
            return QString();
        return emptyMessage();
    }
    return rule.validator ? rule.validator(value) : QString();
}

bool textAcceptable(const QString &raw, const TextRule &rule)
{
    const QString value = raw.trimmed();
    if (value.isEmpty())
        return rule.allowEmpty;
    return !rule.validator || rule.validator(value).isEmpty();
}

// P1：数值框宽度。Qlementine 风格的步进按钮画在右侧 20px，QFormLayout 对
// 非 Expanding 的数值框只给 sizeHint，sizeHint 又没给后缀留够余量，
// 「2310.5 m」的后缀会被步进按钮遮住。这里按「最长可能文本 + 步进区 + 内边距」
// 设最小宽度，并允许随表单变宽，保证带后缀的数值永不裁切。
constexpr int kSpinStepperWidth = 20;

void fitSpinWidth(QAbstractSpinBox *spin, const QStringList &samples)
{
    const QFontMetrics fm(spin->fontMetrics());
    int textWidth = 0;
    for (const QString &sample : samples)
        textWidth = qMax(textWidth, fm.horizontalAdvance(sample));
    if (!spin->specialValueText().isEmpty())
        textWidth = qMax(textWidth, fm.horizontalAdvance(spin->specialValueText()));
    const auto &t = PaleoTheme::tokens();
    const bool hasButtons = spin->buttonSymbols() != QAbstractSpinBox::NoButtons;
    const int chrome = (hasButtons ? kSpinStepperWidth : 0) + 2 * t.spacingMd + t.spacingXs;
    spin->setMinimumWidth(textWidth + chrome);
    spin->setSizePolicy(QSizePolicy::MinimumExpanding, spin->sizePolicy().verticalPolicy());
}

QString doubleSample(const QDoubleSpinBox *spin, double value)
{
    return spin->prefix() + spin->locale().toString(value, 'f', spin->decimals()) + spin->suffix();
}

void fitDoubleSpin(QDoubleSpinBox *spin)
{
    fitSpinWidth(spin, {doubleSample(spin, spin->minimum()), doubleSample(spin, spin->maximum()),
                        spin->text()});
}

QString intSample(const QSpinBox *spin, int value)
{
    return spin->prefix() + spin->locale().toString(value) + spin->suffix();
}

void fitIntSpin(QSpinBox *spin)
{
    fitSpinWidth(spin, {intSample(spin, spin->minimum()), intSample(spin, spin->maximum()), spin->text()});
}
template <typename Refresh>
void wireDependentFields(PaleoDialog &dlg, const QVector<Field> &fields, const QVector<QWidget *> &editors,
                         const Refresh &refresh)
{
    // 级联选项：依赖字段切换时重建本字段选项。
    for (int i = 0; i < fields.size(); ++i)
    {
        const Field &f = fields.at(i);
        const bool itemDep = f.kind == FieldKind::Item && static_cast<bool>(f.itemsFor);
        const bool numberDep = f.kind == FieldKind::Double && static_cast<bool>(f.numberFor);
        if (f.dependsOn.isEmpty() || !(itemDep || numberDep))
            continue;
        const int parentIndex = [&fields, &f] {
            for (int j = 0; j < fields.size(); ++j)
                if (fields.at(j).id == f.dependsOn && fields.at(j).kind == FieldKind::Item)
                    return j;
            return -1;
        }();
        if (parentIndex < 0 || parentIndex >= i)
            continue;
        auto *parentCombo = qobject_cast<QComboBox *>(editors.at(parentIndex));
        QWidget *child = editors.at(i);
        const auto provider = f.itemsFor;
        const auto numbers = f.numberFor;
        QObject::connect(parentCombo, &QComboBox::currentIndexChanged, &dlg,
                         [parentCombo, child, provider, numbers, itemDep, refresh](int) {
                             const int index = parentCombo->currentIndex();
                             if (itemDep)
                             {
                                 auto *childCombo = qobject_cast<QComboBox *>(child);
                                 const QSignalBlocker block(childCombo);
                                 childCombo->clear();
                                 childCombo->addItems(provider(index));
                                 if (childCombo->count() > 0)
                                     childCombo->setCurrentIndex(0);
                             }
                             else if (auto *spin = qobject_cast<QDoubleSpinBox *>(child))
                             {
                                 spin->setValue(numbers(index));
                             }
                             refresh(false);
                         });
    }

}

FormResult collectFormResult(const QVector<Field> &fields, const QVector<QWidget *> &editors)
{
    FormResult result;
    result.fields = fields;
    for (int i = 0; i < fields.size(); ++i)
    {
        const Field &f = fields.at(i);
        int itemIndex = -1;
        QVariant value;
        switch (f.kind)
        {
        case FieldKind::Text:
        {
            const auto *edit = qobject_cast<QLineEdit *>(editors.at(i));
            value = edit->text().trimmed();
            break;
        }
        case FieldKind::Item:
        {
            const auto *combo = qobject_cast<QComboBox *>(editors.at(i));
            value = combo->currentText();
            itemIndex = combo->currentIndex();
            break;
        }
        case FieldKind::Double:
        {
            auto *spin = qobject_cast<QDoubleSpinBox *>(editors.at(i));
            spin->interpretText();
            value = spin->value();
            break;
        }
        case FieldKind::Int:
        {
            auto *spin = qobject_cast<QSpinBox *>(editors.at(i));
            spin->interpretText();
            value = spin->value();
            break;
        }
        case FieldKind::Bool:
            value = qobject_cast<QCheckBox *>(editors.at(i))->isChecked();
            break;
        }
        result.values.append(value);
        result.itemIndexes.append(itemIndex);
    }
    return result;
}

} // namespace

Field Field::makeText(const QString &id, const QString &label, const QString &value)
{
    Field f;
    f.id = id;
    f.label = label;
    f.kind = FieldKind::Text;
    f.text = value;
    return f;
}

Field Field::makeItem(const QString &id, const QString &label, const QStringList &items, int current)
{
    Field f;
    f.id = id;
    f.label = label;
    f.kind = FieldKind::Item;
    f.items = items;
    f.currentIndex = current;
    return f;
}

Field Field::makeReal(const QString &id, const QString &label, double value, double minimum, double maximum,
                  int decimals, const QString &suffix)
{
    Field f;
    f.id = id;
    f.label = label;
    f.kind = FieldKind::Double;
    f.number = value;
    f.minimum = minimum;
    f.maximum = maximum;
    f.decimals = decimals;
    f.suffix = suffix;
    return f;
}

Field Field::makeInteger(const QString &id, const QString &label, int value, int minimum, int maximum,
                     const QString &suffix)
{
    Field f;
    f.id = id;
    f.label = label;
    f.kind = FieldKind::Int;
    f.number = value;
    f.minimum = minimum;
    f.maximum = maximum;
    f.decimals = 0;
    f.suffix = suffix;
    return f;
}

Field Field::makeBoolean(const QString &id, const QString &label, bool checked)
{
    Field f;
    f.id = id;
    f.label = label;
    f.kind = FieldKind::Bool;
    f.checked = checked;
    return f;
}

int FormResult::indexOf(const QString &id) const
{
    for (int i = 0; i < fields.size(); ++i)
        if (fields.at(i).id == id)
            return i;
    return -1;
}

QString FormResult::text(const QString &id) const
{
    const int i = indexOf(id);
    return i >= 0 ? values.at(i).toString() : QString();
}

int FormResult::itemIndex(const QString &id) const
{
    const int i = indexOf(id);
    return i >= 0 ? itemIndexes.at(i) : -1;
}

double FormResult::real(const QString &id) const
{
    const int i = indexOf(id);
    return i >= 0 ? values.at(i).toDouble() : 0.0;
}

int FormResult::integer(const QString &id) const
{
    const int i = indexOf(id);
    return i >= 0 ? values.at(i).toInt() : 0;
}

bool FormResult::boolean(const QString &id) const
{
    const int i = indexOf(id);
    return i >= 0 && values.at(i).toBool();
}

std::optional<QString> getText(QWidget *parent, const QString &title, const QString &label,
                               const TextOptions &options)
{
    PaleoDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("paleoPromptText"));
    dlg.setHeaderTitle(title);
    dlg.setSubtitle(options.subtitle);
    applyAcceptText(dlg, options.acceptText);

    auto *edit = new QLineEdit(&dlg);
    edit->setObjectName(QStringLiteral("paleoPromptTextEdit"));
    edit->setText(options.text);
    edit->setPlaceholderText(options.placeholder);
    edit->setClearButtonEnabled(true);
    if (!label.isEmpty())
    {
        auto *caption = makeLabel(label, &dlg);
        dlg.contentLayout()->addWidget(caption);
        caption->setBuddy(edit);
    }
    dlg.contentLayout()->addWidget(edit);

    const TextRule rule{options.allowEmpty, options.validator};
    const auto refresh = [&dlg, edit, rule](bool pristine) {
        dlg.setPrimaryEnabled(textAcceptable(edit->text(), rule));
        dlg.setValidationMessage(textProblem(edit->text(), rule, pristine));
    };
    refresh(true);
    QObject::connect(edit, &QLineEdit::textChanged, &dlg, [refresh] { refresh(false); });
    edit->setFocus();
    edit->selectAll();

    if (dlg.exec() != QDialog::Accepted)
        return std::nullopt;
    const QString value = edit->text();
    return options.trim ? value.trimmed() : value;
}

std::optional<QString> getItem(QWidget *parent, const QString &title, const QString &label,
                               const QStringList &items, const ItemOptions &options)
{
    PaleoDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("paleoPromptItem"));
    dlg.setHeaderTitle(title);
    dlg.setSubtitle(options.subtitle);
    applyAcceptText(dlg, options.acceptText);

    if (!label.isEmpty())
        dlg.contentLayout()->addWidget(makeLabel(label, &dlg));
    if (!options.description.isEmpty())
    {
        auto *desc = makeLabel(options.description, &dlg);
        PaleoTheme::styleMutedCaption(desc);
        dlg.contentLayout()->addWidget(desc);
    }

    const int current = (options.current >= 0 && options.current < items.size()) ? options.current : 0;
    QComboBox *combo = nullptr;
    QListWidget *list = nullptr;
    if (options.useList)
    {
        list = new QListWidget(&dlg);
        list->setObjectName(QStringLiteral("paleoPromptItemList"));
        list->addItems(items);
        list->setMinimumHeight(PaleoTheme::tokens().spacing2xl * 4);
        if (!items.isEmpty())
            list->setCurrentRow(current);
        dlg.contentLayout()->addWidget(list, 1);
        QObject::connect(list, &QListWidget::itemDoubleClicked, &dlg, [&dlg] { dlg.accept(); });
    }
    else
    {
        combo = new QComboBox(&dlg);
        combo->setObjectName(QStringLiteral("paleoPromptItemCombo"));
        combo->addItems(items);
        if (!items.isEmpty())
            combo->setCurrentIndex(current);
        dlg.contentLayout()->addWidget(combo);
    }
    dlg.setPrimaryEnabled(!items.isEmpty());
    if (items.isEmpty())
        dlg.setValidationMessage(QCoreApplication::translate("PaleoPrompt", "没有可选项"));

    if (dlg.exec() != QDialog::Accepted || items.isEmpty())
        return std::nullopt;
    if (list)
        return list->currentItem() ? std::optional<QString>(list->currentItem()->text()) : std::nullopt;
    return combo->currentText();
}

std::optional<double> getDouble(QWidget *parent, const QString &title, const QString &label,
                                const DoubleOptions &options)
{
    PaleoDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("paleoPromptDouble"));
    dlg.setHeaderTitle(title);
    dlg.setSubtitle(options.subtitle);
    applyAcceptText(dlg, options.acceptText);

    auto *spin = new QDoubleSpinBox(&dlg);
    spin->setObjectName(QStringLiteral("paleoPromptDoubleSpin"));
    spin->setDecimals(options.decimals);
    spin->setRange(options.minimum, options.maximum);
    spin->setSingleStep(options.step);
    spin->setSuffix(options.suffix);
    spin->setValue(options.value);
    fitDoubleSpin(spin);
    auto *form = makeForm(dlg);
    form->addRow(label, spin);
    spin->setFocus();
    spin->selectAll();

    if (dlg.exec() != QDialog::Accepted)
        return std::nullopt;
    spin->interpretText();
    return spin->value();
}

std::optional<int> getInt(QWidget *parent, const QString &title, const QString &label,
                          const IntOptions &options)
{
    PaleoDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("paleoPromptInt"));
    dlg.setHeaderTitle(title);
    dlg.setSubtitle(options.subtitle);
    applyAcceptText(dlg, options.acceptText);

    auto *spin = new QSpinBox(&dlg);
    spin->setObjectName(QStringLiteral("paleoPromptIntSpin"));
    spin->setRange(options.minimum, options.maximum);
    spin->setSingleStep(options.step);
    spin->setSuffix(options.suffix);
    spin->setValue(options.value);
    fitIntSpin(spin);
    auto *form = makeForm(dlg);
    form->addRow(label, spin);
    spin->setFocus();
    spin->selectAll();

    if (dlg.exec() != QDialog::Accepted)
        return std::nullopt;
    spin->interpretText();
    return spin->value();
}

std::optional<FormResult> getForm(QWidget *parent, const QString &title, const QVector<Field> &fields,
                                  const FormOptions &options)
{
    PaleoDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("paleoPromptForm"));
    dlg.setHeaderTitle(title);
    dlg.setSubtitle(options.subtitle);
    applyAcceptText(dlg, options.acceptText);

    auto *form = makeForm(dlg);
    QVector<QWidget *> editors;
    editors.reserve(fields.size());
    for (const Field &f : fields)
    {
        QWidget *editor = nullptr;
        switch (f.kind)
        {
        case FieldKind::Text:
        {
            auto *edit = new QLineEdit(&dlg);
            edit->setText(f.text);
            edit->setPlaceholderText(f.placeholder);
            edit->setClearButtonEnabled(true);
            editor = edit;
            break;
        }
        case FieldKind::Item:
        {
            auto *combo = new QComboBox(&dlg);
            combo->addItems(f.items);
            if (f.currentIndex >= 0 && f.currentIndex < f.items.size())
                combo->setCurrentIndex(f.currentIndex);
            editor = combo;
            break;
        }
        case FieldKind::Double:
        {
            auto *spin = new QDoubleSpinBox(&dlg);
            spin->setDecimals(f.decimals);
            spin->setRange(f.minimum, f.maximum);
            spin->setSingleStep(f.step);
            spin->setSuffix(f.suffix);
            spin->setValue(f.number);
            fitDoubleSpin(spin);
            editor = spin;
            break;
        }
        case FieldKind::Int:
        {
            auto *spin = new QSpinBox(&dlg);
            spin->setRange(static_cast<int>(f.minimum), static_cast<int>(f.maximum));
            spin->setSingleStep(static_cast<int>(f.step));
            spin->setSuffix(f.suffix);
            spin->setValue(static_cast<int>(f.number));
            fitIntSpin(spin);
            editor = spin;
            break;
        }
        case FieldKind::Bool:
        {
            auto *check = new QCheckBox(&dlg);
            check->setChecked(f.checked);
            editor = check;
            break;
        }
        }
        editor->setObjectName(QStringLiteral("paleoPromptField.") + f.id);
        editors.append(editor);
        form->addRow(f.label, editor);
    }

    const auto refresh = [&dlg, &fields, editors](bool pristine) {
        bool ok = true;
        QString message;
        for (int i = 0; i < fields.size(); ++i)
        {
            const Field &f = fields.at(i);
            if (f.kind == FieldKind::Text)
            {
                const auto *edit = qobject_cast<QLineEdit *>(editors.at(i));
                const TextRule rule{f.allowEmpty, f.validator};
                if (!textAcceptable(edit->text(), rule))
                    ok = false;
                if (message.isEmpty())
                {
                    const QString problem = textProblem(edit->text(), rule, pristine);
                    if (!problem.isEmpty())
                        message = f.label.isEmpty() ? problem : f.label + QStringLiteral("：") + problem;
                }
            }
            else if (f.kind == FieldKind::Item)
            {
                const auto *combo = qobject_cast<QComboBox *>(editors.at(i));
                if (combo->count() == 0)
                {
                    ok = false;
                    if (message.isEmpty())
                        message = QCoreApplication::translate("PaleoPrompt", "没有可选项");
                }
            }
        }
        dlg.setPrimaryEnabled(ok);
        dlg.setValidationMessage(message);
    };
    wireDependentFields(dlg, fields, editors, refresh);

    refresh(true);
    for (int i = 0; i < fields.size(); ++i)
    {
        if (fields.at(i).kind == FieldKind::Text)
        {
            auto *edit = qobject_cast<QLineEdit *>(editors.at(i));
            QObject::connect(edit, &QLineEdit::textChanged, &dlg, [refresh] { refresh(false); });
        }
    }
    if (!editors.isEmpty())
        editors.first()->setFocus();

    if (dlg.exec() != QDialog::Accepted)
        return std::nullopt;

    return collectFormResult(fields, editors);
}

} // namespace PaleoPrompt
