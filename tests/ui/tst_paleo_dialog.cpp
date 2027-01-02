// 层：测试壳
// UI 优化 P0：PaleoDialog / PaleoPrompt 统一对话框底座。
#include <QtTest>

#include <QApplication>
#include <QStyle>
#include <QStyleOptionSpinBox>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QPainter>
#include <QPoint>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include <functional>

#include "../../src/ui/pages/pageshared.h"

#include "../../src/ui/paleoconfirm.h"
#include "../../src/ui/paleodialog.h"
#include "../../src/ui/paleofiledialog.h"
#include "../../src/ui/paleoprompt.h"
#include "../../src/ui/paleotheme.h"

namespace
{
// 在模态对话框出现后执行 drive；超时则拒绝，避免测试悬挂。
void driveModal(const std::function<void(QDialog *)> &drive)
{
    auto *timer = new QTimer(qApp);
    timer->setInterval(10);
    auto *tries = new int(0);
    QObject::connect(timer, &QTimer::timeout, qApp, [timer, tries, drive] {
        ++*tries;
        auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dlg && *tries < 200)
            return;
        timer->stop();
        timer->deleteLater();
        delete tries;
        if (dlg)
        {
            drive(dlg);
            // 回调内的 QVERIFY/QCOMPARE 失败只从 lambda 返回，不会关窗；
            // 这里兜底关闭，避免 exec() 无人关闭把断言失败拖成 ctest 超时。
            if (dlg->isVisible())
                dlg->done(QDialog::Rejected);
        }
        else if (auto *stuck = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            stuck->reject();
        else
        {
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *d = qobject_cast<QDialog *>(w); d && d->isVisible())
                    d->reject();
        }
    });
    timer->start();
}

QPushButton *button(QDialog *dlg, const char *name)
{
    return dlg->findChild<QPushButton *>(QLatin1String(name));
}
} // namespace

class TestPaleoDialog : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        PaleoTheme::ensureApplicationFonts();
        PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
    }

    void dialogFooterOrderAndDefaultPrimary()
    {
        PaleoDialog dlg;
        dlg.setHeaderTitle(QStringLiteral("新增层序"));
        dlg.setSubtitle(QStringLiteral("填写名称并选择顶界、底界"));
        QCOMPARE(dlg.headerTitle(), QStringLiteral("新增层序"));
        QCOMPARE(dlg.windowTitle(), QStringLiteral("新增层序"));
        auto *accept = dlg.acceptButton();
        auto *reject = dlg.rejectButton();
        QVERIFY(accept && reject);
        QVERIFY(accept->isDefault());
        QVERIFY(!reject->autoDefault());
        dlg.setAcceptButton(QStringLiteral("创建"));
        QCOMPARE(accept->text(), QStringLiteral("创建"));
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QVERIFY2(reject->x() < accept->x(), "取消应在主按钮左侧");
        QVERIFY(dlg.width() >= 420);
        dlg.reject();
    }

    void validationDisablesPrimaryAndShowsInlineMessage()
    {
        PaleoDialog dlg;
        dlg.setPrimaryEnabled(false);
        QVERIFY(!dlg.isPrimaryEnabled());
        dlg.setValidationMessage(QStringLiteral("名称不能为空"));
        QCOMPARE(dlg.validationMessage(), QStringLiteral("名称不能为空"));
        dlg.setPrimaryEnabled(true);
        QVERIFY(dlg.isPrimaryEnabled());
        dlg.setValidationMessage(QString());
        QVERIFY(dlg.validationMessage().isEmpty());
    }

    void escapeRejectsAndEnterAccepts()
    {
        PaleoDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QSignalSpy rejected(&dlg, &QDialog::rejected);
        QTest::keyClick(&dlg, Qt::Key_Escape);
        QCOMPARE(rejected.count(), 1);
        QCOMPARE(dlg.result(), int(QDialog::Rejected));

        PaleoDialog ok;
        ok.show();
        QVERIFY(QTest::qWaitForWindowExposed(&ok));
        QSignalSpy accepted(&ok, &QDialog::accepted);
        QTest::keyClick(ok.acceptButton(), Qt::Key_Return);
        QCOMPARE(accepted.count(), 1);
    }

    void getTextReturnsTrimmedValueAndRejectsEmpty()
    {
        bool sawDisabled = false;
        bool sawMessage = false;
        driveModal([&](QDialog *d) {
            auto *edit = d->findChild<QLineEdit *>(QStringLiteral("paleoPromptTextEdit"));
            auto *primary = button(d, "paleoDialogAccept");
            QVERIFY(edit && primary);
            sawDisabled = !primary->isEnabled();
            edit->setText(QStringLiteral("   "));
            sawMessage = !qobject_cast<PaleoDialog *>(d)->validationMessage().isEmpty();
            edit->setText(QStringLiteral("  T3y 层序  "));
            QVERIFY(primary->isEnabled());
            primary->click();
        });
        const auto value = PaleoPrompt::getText(nullptr, QStringLiteral("新增层序"), QStringLiteral("层序名称"));
        QVERIFY(value.has_value());
        QCOMPARE(*value, QStringLiteral("T3y 层序"));
        QVERIFY(sawDisabled);
        QVERIFY(sawMessage);
    }

    void getTextCancelReturnsNullopt()
    {
        driveModal([](QDialog *d) { button(d, "paleoDialogReject")->click(); });
        PaleoPrompt::TextOptions opt;
        opt.text = QStringLiteral("旧名");
        const auto value = PaleoPrompt::getText(nullptr, QStringLiteral("重命名"), QStringLiteral("名称"), opt);
        QVERIFY(!value.has_value());
    }

    void getTextCustomValidator()
    {
        driveModal([](QDialog *d) {
            auto *edit = d->findChild<QLineEdit *>(QStringLiteral("paleoPromptTextEdit"));
            auto *dlg = qobject_cast<PaleoDialog *>(d);
            edit->setText(QStringLiteral("ab"));
            QVERIFY(!dlg->isPrimaryEnabled());
            QVERIFY(dlg->validationMessage().contains(QStringLiteral("至少")));
            edit->setText(QStringLiteral("abcd"));
            QVERIFY(dlg->isPrimaryEnabled());
            dlg->acceptButton()->click();
        });
        PaleoPrompt::TextOptions opt;
        opt.validator = [](const QString &s) {
            return s.size() < 3 ? QStringLiteral("至少 3 个字符") : QString();
        };
        const auto value = PaleoPrompt::getText(nullptr, QStringLiteral("名称"), QStringLiteral("名称"), opt);
        QVERIFY(value.has_value());
        QCOMPARE(*value, QStringLiteral("abcd"));
    }

    void getItemComboAndList()
    {
        const QStringList items{QStringLiteral("长兴组"), QStringLiteral("飞仙关组"), QStringLiteral("嘉陵江组")};
        driveModal([](QDialog *d) {
            auto *combo = d->findChild<QComboBox *>(QStringLiteral("paleoPromptItemCombo"));
            QVERIFY(combo);
            QCOMPARE(combo->currentIndex(), 1);
            combo->setCurrentIndex(2);
            button(d, "paleoDialogAccept")->click();
        });
        PaleoPrompt::ItemOptions opt;
        opt.current = 1;
        auto value = PaleoPrompt::getItem(nullptr, QStringLiteral("选择"), QStringLiteral("层位"), items, opt);
        QVERIFY(value.has_value());
        QCOMPARE(*value, QStringLiteral("嘉陵江组"));

        driveModal([](QDialog *d) {
            auto *list = d->findChild<QListWidget *>(QStringLiteral("paleoPromptItemList"));
            QVERIFY(list);
            list->setCurrentRow(0);
            button(d, "paleoDialogAccept")->click();
        });
        opt.useList = true;
        opt.description = QStringLiteral("选择本次使用的资料");
        value = PaleoPrompt::getItem(nullptr, QStringLiteral("选择"), QStringLiteral("资料"), items, opt);
        QVERIFY(value.has_value());
        QCOMPARE(*value, QStringLiteral("长兴组"));
    }

    void getDoubleAndIntRespectRangeAndSuffix()
    {
        driveModal([](QDialog *d) {
            auto *spin = d->findChild<QDoubleSpinBox *>(QStringLiteral("paleoPromptDoubleSpin"));
            QVERIFY(spin);
            QCOMPARE(spin->suffix(), QStringLiteral(" °"));
            spin->setValue(725.0); // 超出上限，夹到 360
            button(d, "paleoDialogAccept")->click();
        });
        PaleoPrompt::DoubleOptions dopt;
        dopt.value = 45.0;
        dopt.minimum = 0.0;
        dopt.maximum = 360.0;
        dopt.suffix = QStringLiteral(" °");
        const auto az = PaleoPrompt::getDouble(nullptr, QStringLiteral("编辑源方位"), QStringLiteral("方位角"), dopt);
        QVERIFY(az.has_value());
        QCOMPARE(*az, 360.0);

        driveModal([](QDialog *d) { button(d, "paleoDialogReject")->click(); });
        const auto page = PaleoPrompt::getInt(nullptr, QStringLiteral("跳转到页"), QStringLiteral("页码"));
        QVERIFY(!page.has_value());

        driveModal([](QDialog *d) {
            auto *spin = d->findChild<QSpinBox *>(QStringLiteral("paleoPromptIntSpin"));
            QVERIFY(spin);
            spin->setValue(3);
            button(d, "paleoDialogAccept")->click();
        });
        PaleoPrompt::IntOptions iopt;
        iopt.minimum = 1;
        iopt.maximum = 10;
        const auto n = PaleoPrompt::getInt(nullptr, QStringLiteral("跳转到页"), QStringLiteral("页码"), iopt);
        QVERIFY(n.has_value());
        QCOMPARE(*n, 3);
    }

    void getFormCollectsAllFieldKinds()
    {
        driveModal([](QDialog *d) {
            auto *name = d->findChild<QLineEdit *>(QStringLiteral("paleoPromptField.name"));
            auto *top = d->findChild<QComboBox *>(QStringLiteral("paleoPromptField.top"));
            auto *base = d->findChild<QDoubleSpinBox *>(QStringLiteral("paleoPromptField.base"));
            auto *order = d->findChild<QSpinBox *>(QStringLiteral("paleoPromptField.order"));
            auto *flag = d->findChild<QCheckBox *>(QStringLiteral("paleoPromptField.flag"));
            auto *primary = button(d, "paleoDialogAccept");
            QVERIFY(name && top && base && order && flag && primary);
            QVERIFY2(!primary->isEnabled(), "名称为空时主按钮应禁用");
            name->setText(QStringLiteral("SQ1"));
            QVERIFY(primary->isEnabled());
            top->setCurrentIndex(1);
            base->setValue(1234.5);
            order->setValue(2);
            flag->setChecked(true);
            primary->click();
        });
        const QStringList horizons{QStringLiteral("顶界 A"), QStringLiteral("顶界 B")};
        QVector<PaleoPrompt::Field> fields{
            PaleoPrompt::Field::makeText(QStringLiteral("name"), QStringLiteral("层序名称")),
            PaleoPrompt::Field::makeItem(QStringLiteral("top"), QStringLiteral("顶界"), horizons),
            PaleoPrompt::Field::makeReal(QStringLiteral("base"), QStringLiteral("底界深度"), 0.0, -10000.0, 10000.0, 1,
                                     QStringLiteral(" m")),
            PaleoPrompt::Field::makeInteger(QStringLiteral("order"), QStringLiteral("序号"), 1, 1, 99),
            PaleoPrompt::Field::makeBoolean(QStringLiteral("flag"), QStringLiteral("锁定"), false),
        };
        PaleoPrompt::FormOptions opt;
        opt.subtitle = QStringLiteral("一次填写名称、顶界与底界");
        opt.acceptText = QStringLiteral("创建");
        const auto result = PaleoPrompt::getForm(nullptr, QStringLiteral("新增层序"), fields, opt);
        QVERIFY(result.has_value());
        QCOMPARE(result->text(QStringLiteral("name")), QStringLiteral("SQ1"));
        QCOMPARE(result->text(QStringLiteral("top")), QStringLiteral("顶界 B"));
        QCOMPARE(result->itemIndex(QStringLiteral("top")), 1);
        QCOMPARE(result->real(QStringLiteral("base")), 1234.5);
        QCOMPARE(result->integer(QStringLiteral("order")), 2);
        QVERIFY(result->boolean(QStringLiteral("flag")));
    }



    void numericFieldsFitSuffixWithoutClipping()
    {
        // P1：带后缀的数值框必须宽到能完整显示「数值 + 后缀」，不被右侧步进按钮遮住。
        const auto checkSpin = [](QAbstractSpinBox *spin) {
            QVERIFY(spin);
            auto *edit = spin->findChild<QLineEdit *>();
            QVERIFY(edit);
            QStyleOptionSpinBox opt;
            opt.initFrom(spin);
            opt.rect = spin->rect();
            opt.buttonSymbols = spin->buttonSymbols();
            opt.frame = spin->hasFrame();
            const QRect field =
                spin->style()->subControlRect(QStyle::CC_SpinBox, &opt, QStyle::SC_SpinBoxEditField, spin);
            const int textWidth = spin->fontMetrics().horizontalAdvance(spin->text());
            const int margins = edit->textMargins().left() + edit->textMargins().right();
            QVERIFY2(field.width() - margins >= textWidth,
                     qPrintable(QStringLiteral("'%1' needs %2px, edit field %3px")
                                    .arg(spin->text()).arg(textWidth).arg(field.width() - margins)));
        };
        driveModal([&](QDialog *d) {
            QTest::qWait(30);
            checkSpin(d->findChild<QDoubleSpinBox *>(QStringLiteral("paleoPromptField.base")));
            checkSpin(d->findChild<QSpinBox *>(QStringLiteral("paleoPromptField.order")));
            button(d, "paleoDialogReject")->click();
        });
        QVector<PaleoPrompt::Field> fields{
            PaleoPrompt::Field::makeReal(QStringLiteral("base"), QStringLiteral("底界深度"), 2310.5, 0.0, 9000.0, 1,
                                         QStringLiteral(" m")),
            PaleoPrompt::Field::makeInteger(QStringLiteral("order"), QStringLiteral("序号"), 12, 0, 100000,
                                           QStringLiteral(" 层")),
        };
        PaleoPrompt::getForm(nullptr, QStringLiteral("新增层序"), fields);

        driveModal([&](QDialog *d) {
            QTest::qWait(30);
            checkSpin(d->findChild<QDoubleSpinBox *>(QStringLiteral("paleoPromptDoubleSpin")));
            button(d, "paleoDialogReject")->click();
        });
        PaleoPrompt::DoubleOptions opt;
        opt.value = 2310.5;
        opt.minimum = 0.0;
        opt.maximum = 9000.0;
        opt.decimals = 1;
        opt.suffix = QStringLiteral(" m");
        PaleoPrompt::getDouble(nullptr, QStringLiteral("深度"), QStringLiteral("底界深度"), opt);
    }

    void dependentItemFieldFollowsParentChoice()
    {
        driveModal([](QDialog *d) {
            auto *type = d->findChild<QComboBox *>(QStringLiteral("paleoPromptField.type"));
            auto *resource = d->findChild<QComboBox *>(QStringLiteral("paleoPromptField.resource"));
            auto *az = d->findChild<QDoubleSpinBox *>(QStringLiteral("paleoPromptField.azimuth"));
            QVERIFY(type && resource && az);
            QCOMPARE(resource->count(), 2);
            type->setCurrentIndex(1);
            QCOMPARE(resource->count(), 3);
            QCOMPARE(resource->currentIndex(), 0);
            QCOMPARE(az->value(), 200.0);
            button(d, "paleoDialogAccept")->click();
        });
        auto type = PaleoPrompt::Field::makeItem(QStringLiteral("type"), QStringLiteral("类型"),
                                                 {QStringLiteral("A"), QStringLiteral("B")});
        auto resource = PaleoPrompt::Field::makeItem(QStringLiteral("resource"), QStringLiteral("资料"),
                                                     {QStringLiteral("a1"), QStringLiteral("a2")});
        resource.dependsOn = QStringLiteral("type");
        resource.itemsFor = [](int index) {
            return index == 0 ? QStringList{QStringLiteral("a1"), QStringLiteral("a2")}
                              : QStringList{QStringLiteral("b1"), QStringLiteral("b2"), QStringLiteral("b3")};
        };
        auto az = PaleoPrompt::Field::makeReal(QStringLiteral("azimuth"), QStringLiteral("方位"), 30.0, 0.0, 360.0, 1,
                                               QStringLiteral("°"));
        az.dependsOn = QStringLiteral("type");
        az.numberFor = [](int index) { return index == 0 ? 30.0 : 200.0; };
        const auto result = PaleoPrompt::getForm(nullptr, QStringLiteral("选择"), {type, resource, az});
        QVERIFY(result.has_value());
        QCOMPARE(result->itemIndex(QStringLiteral("type")), 1);
        QCOMPARE(result->text(QStringLiteral("resource")), QStringLiteral("b1"));
        QCOMPARE(result->real(QStringLiteral("azimuth")), 200.0);
    }

    void previewCapture()
    {
        const QString out = qEnvironmentVariable("PALEO_DIALOG_PREVIEW");
        if (out.isEmpty())
            QSKIP("[optional] PALEO_DIALOG_PREVIEW not set");
        QList<QImage> shots;
        for (auto theme : {PaleoTheme::Theme::Light, PaleoTheme::Theme::Dark})
        {
            PaleoTheme::applyTheme(theme);
            driveModal([&](QDialog *d) {
                auto *name = d->findChild<QLineEdit *>(QStringLiteral("paleoPromptField.name"));
                QVERIFY(name);
                name->setText(QStringLiteral("SQ2 长兴组"));
                QTest::qWait(50);
                shots.append(d->grab().toImage());
                button(d, "paleoDialogReject")->click();
            });
            QVector<PaleoPrompt::Field> fields{
                PaleoPrompt::Field::makeText(QStringLiteral("name"), QStringLiteral("层序名称")),
                PaleoPrompt::Field::makeItem(QStringLiteral("top"), QStringLiteral("顶界层序界面"),
                                             {QStringLiteral("长兴组顶"), QStringLiteral("飞仙关组顶")}),
                PaleoPrompt::Field::makeReal(QStringLiteral("base"), QStringLiteral("底界深度"), 2310.5, 0.0, 9000.0, 1,
                                             QStringLiteral(" m")),
                PaleoPrompt::Field::makeBoolean(QStringLiteral("lock"), QStringLiteral("锁定顶底界"), true),
            };
            PaleoPrompt::FormOptions opt;
            opt.subtitle = QStringLiteral("一次填写名称、顶界与底界，替代连续弹出的多个输入框");
            opt.acceptText = QStringLiteral("创建");
            PaleoPrompt::getForm(nullptr, QStringLiteral("新增层序"), fields, opt);

            driveModal([&](QDialog *d) {
                QTest::qWait(50);
                shots.append(d->grab().toImage());
                button(d, "paleoDialogReject")->click();
            });
            PaleoPrompt::TextOptions topt;
            topt.placeholder = QStringLiteral("例如：T3y");
            PaleoPrompt::getText(nullptr, QStringLiteral("重命名数据对象"), QStringLiteral("新名称"), topt);
        }
        PaleoTheme::applyTheme(PaleoTheme::Theme::Light);
        int w = 24, rowH = 0;
        for (const auto &im : shots) { w += im.width() + 24; rowH = qMax(rowH, im.height()); }
        QImage canvas(w, rowH + 48, QImage::Format_ARGB32);
        canvas.fill(QColor(0xE5, 0xE9, 0xEE));
        QPainter pt(&canvas);
        int x = 24;
        for (const auto &im : shots) { pt.drawImage(x, 24, im); x += im.width() + 24; }
        pt.end();
        QVERIFY(canvas.save(out));
    }

    void confirmReturnsAcceptAndCancel()
    {
        driveModal([](QDialog *d) {
            QCOMPARE(d->objectName(), QStringLiteral("paleoConfirm"));
            auto *accept = button(d, "paleoDialogAccept");
            auto *reject = button(d, "paleoDialogReject");
            QVERIFY(accept && reject);
            QCOMPARE(accept->property("paleoButtonRole").toString(), QStringLiteral("accept"));
            QCOMPARE(reject->property("paleoButtonRole").toString(), QStringLiteral("reject"));
            QVERIFY(accept->isDefault());
            accept->click();
        });
        QVERIFY(PaleoConfirm::confirm(nullptr, QStringLiteral("覆盖"), QStringLiteral("继续？")));

        driveModal([](QDialog *d) { button(d, "paleoDialogReject")->click(); });
        QVERIFY(!PaleoConfirm::confirm(nullptr, QStringLiteral("覆盖"), QStringLiteral("继续？")));

        driveModal([](QDialog *d) { d->reject(); }); // Esc / 关窗
        QVERIFY(!PaleoConfirm::confirm(nullptr, QStringLiteral("覆盖"), QStringLiteral("继续？")));
    }

    void confirmDestructiveStylesActionAndDefaultsToCancel()
    {
        bool styled = false;
        bool cancelDefault = false;
        QString role;
        driveModal([&](QDialog *d) {
            QCOMPARE(d->objectName(), QStringLiteral("paleoConfirmDestructive"));
            auto *accept = button(d, "paleoDialogAccept");
            auto *reject = button(d, "paleoDialogReject");
            QVERIFY(accept && reject);
            styled = accept->property("paleoDestructive").toBool();
            role = accept->property("paleoButtonRole").toString();
            cancelDefault = reject->isDefault() && !accept->isDefault();
            QCOMPARE(accept->text(), QStringLiteral("清空"));
            accept->click();
        });
        QVERIFY(PaleoConfirm::confirmDestructive(nullptr, QStringLiteral("清空回收站"),
                                                 QStringLiteral("不可恢复"), QStringLiteral("清空")));
        QVERIFY(styled);
        QCOMPARE(role, QStringLiteral("destructive"));
        QVERIFY(cancelDefault);

        driveModal([](QDialog *d) { button(d, "paleoDialogReject")->click(); });
        QVERIFY(!PaleoConfirm::confirmDestructive(nullptr, QStringLiteral("清空回收站"), QStringLiteral("不可恢复")));
    }

    void saveDiscardCancelReturnsEachChoice()
    {
        QString discardRole;
        driveModal([](QDialog *d) {
            QCOMPARE(d->objectName(), QStringLiteral("paleoConfirmSaveDiscard"));
            QVERIFY(button(d, "paleoConfirmDiscard"));
            button(d, "paleoDialogAccept")->click();
        });
        QCOMPARE(PaleoConfirm::confirmSaveDiscardCancel(nullptr, QStringLiteral("未保存"), QStringLiteral("保存更改？")),
                 PaleoConfirm::SaveChoice::Save);

        driveModal([&](QDialog *d) {
            auto *discard = button(d, "paleoConfirmDiscard");
            QVERIFY(discard);
            discardRole = discard->property("paleoButtonRole").toString();
            QVERIFY(discard->property("paleoDestructive").toBool());
            // 放弃在取消左侧、取消在保存左侧。
            auto *cancel = button(d, "paleoDialogReject");
            auto *save = button(d, "paleoDialogAccept");
            QVERIFY(discard->parentWidget() == cancel->parentWidget());
            QVERIFY(cancel && save);
            // 视觉顺序：放弃 → 取消 → 保存（按全局 x 坐标比较）。
            QVERIFY(discard->mapToGlobal(QPoint()).x() < cancel->mapToGlobal(QPoint()).x());
            QVERIFY(cancel->mapToGlobal(QPoint()).x() < save->mapToGlobal(QPoint()).x());
            discard->click();
        });
        QCOMPARE(PaleoConfirm::confirmSaveDiscardCancel(nullptr, QStringLiteral("未保存"), QStringLiteral("保存更改？")),
                 PaleoConfirm::SaveChoice::Discard);
        QCOMPARE(discardRole, QStringLiteral("destructive"));

        driveModal([](QDialog *d) { button(d, "paleoDialogReject")->click(); });
        QCOMPARE(PaleoConfirm::confirmSaveDiscardCancel(nullptr, QStringLiteral("未保存"), QStringLiteral("保存更改？")),
                 PaleoConfirm::SaveChoice::Cancel);

        driveModal([](QDialog *d) { d->reject(); });
        QCOMPARE(PaleoConfirm::confirmSaveDiscardCancel(nullptr, QStringLiteral("未保存"), QStringLiteral("保存更改？")),
                 PaleoConfirm::SaveChoice::Cancel);
    }

    void noticesShowSingleAcceptButton()
    {
        for (int i = 0; i < 3; ++i)
        {
            bool single = false;
            driveModal([&](QDialog *d) {
                auto *accept = button(d, "paleoDialogAccept");
                auto *reject = button(d, "paleoDialogReject");
                single = accept && accept->isVisible() && (!reject || !reject->isVisible());
                if (accept)
                    accept->click();
            });
            if (i == 0)
                PaleoConfirm::info(nullptr, QStringLiteral("提示"), QStringLiteral("完成"));
            else if (i == 1)
                PaleoConfirm::warning(nullptr, QStringLiteral("警告"), QStringLiteral("注意"));
            else
                PaleoConfirm::error(nullptr, QStringLiteral("错误"), QStringLiteral("失败"));
            QVERIFY(single);
        }
    }

    void fileDialogRemembersDirectoryPerScope()
    {
        QTemporaryDir settingsDir;
        QVERIFY(settingsDir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
        QCoreApplication::setOrganizationName(QStringLiteral("paleo-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_paleo_dialog"));

        QTemporaryDir a;
        QTemporaryDir b;
        QVERIFY(a.isValid() && b.isValid());
        QVERIFY(PaleoFileDialog::lastDirectory(QStringLiteral("scope/a")).isEmpty());
        // 无记录：回落用户主目录。
        QCOMPARE(PaleoFileDialog::initialPath(QString(), QStringLiteral("scope/a"), QString()), QDir::homePath());

        PaleoFileDialog::rememberDirectory(QStringLiteral("scope/a"), a.path());
        PaleoFileDialog::rememberDirectory(QStringLiteral("scope/b"), b.path());
        QCOMPARE(QDir(PaleoFileDialog::lastDirectory(QStringLiteral("scope/a"))), QDir(a.path()));
        QCOMPARE(QDir(PaleoFileDialog::lastDirectory(QStringLiteral("scope/b"))), QDir(b.path()));
        QCOMPARE(PaleoFileDialog::initialPath(QString(), QStringLiteral("scope/a"), QString()),
                 QDir::cleanPath(a.path()));
        // 相对建议文件名落在记忆目录下。
        QCOMPARE(PaleoFileDialog::initialPath(QStringLiteral("out.csv"), QStringLiteral("scope/b"), QString()),
                 QDir(b.path()).filePath(QStringLiteral("out.csv")));
        // 显式绝对路径优先。
        QCOMPARE(PaleoFileDialog::initialPath(a.path(), QStringLiteral("scope/b"), QString()), a.path());
        // scopeKey 为空时按 caption 分组。
        PaleoFileDialog::rememberDirectory(QStringLiteral("导出剖面"), a.path());
        QCOMPARE(PaleoFileDialog::initialPath(QString(), QString(), QStringLiteral("导出剖面")),
                 QDir::cleanPath(a.path()));
        // 记忆目录已被删除时回落主目录。
        const QString gone = QDir(b.path()).filePath(QStringLiteral("missing"));
        PaleoFileDialog::rememberDirectory(QStringLiteral("scope/c"), gone);
        QCOMPARE(PaleoFileDialog::initialPath(QString(), QStringLiteral("scope/c"), QString()), QDir::homePath());
        // 持久化到 QSettings。
        QSettings settings;
        QVERIFY(!settings.allKeys().filter(QStringLiteral("PaleoFileDialog/lastDirectory/")).isEmpty());
    }

    void primaryButtonHelperMarksDefault()
    {
        QPushButton b(QStringLiteral("保存"));
        QVERIFY(!b.isDefault());
        PaleoTheme::markPrimaryButton(&b);
        QVERIFY(b.isDefault());
        paleo::pagesinternal::markPrimaryButton(&b);
        QVERIFY(b.isDefault());
        PaleoTheme::markPrimaryButton(nullptr);
    }

    void messageBoxAlignmentMarksDefaultButton()
    {
        QMessageBox box(QMessageBox::Question, QStringLiteral("退出编辑"), QStringLiteral("保存？"),
                        QMessageBox::Yes | QMessageBox::No);
        box.setDefaultButton(QMessageBox::Yes);
        PaleoDialog::alignMessageBox(&box);
        auto *yes = qobject_cast<QPushButton *>(box.button(QMessageBox::Yes));
        QVERIFY(yes);
        QVERIFY(yes->isDefault());
        PaleoDialog::alignMessageBox(nullptr);
    }
};

QTEST_MAIN(TestPaleoDialog)
#include "tst_paleo_dialog.moc"
