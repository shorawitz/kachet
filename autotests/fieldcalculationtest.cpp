// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Calculated fields (totals and the like) worked out as the form is filled in.

#include "formfields.h"
#include "formfixture.h"
#include "mainwindow.h"
#include "pageview.h"

#include <KLocalizedString>
#include <KMessageWidget>

#include <QFile>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
// Every text field's value, as a fresh Poppler reads it from saved bytes.
QMap<QString, QString> valuesIn(const QByteArray &pdf)
{
    QMap<QString, QString> values;
    auto doc = Poppler::Document::loadFromData(pdf);
    for (auto &f : doc->page(0)->formFields())
        if (f->type() == Poppler::FormField::FormText)
            values[f->fullyQualifiedName()] = static_cast<Poppler::FormFieldText *>(f.get())->text();
    return values;
}
} // namespace

class FieldCalculationTest : public QObject
{
    Q_OBJECT
private:
    std::unique_ptr<PageView> view;
    QByteArray original;

    FormFieldItem *field(const QString &name) const
    {
        for (FormFieldItem *f : view->formFields())
            if (f->field()->fullyQualifiedName() == name)
                return f;
        return nullptr;
    }

    void fill(const QString &name, const QString &text)
    {
        FormFieldItem *f = field(name);
        QVERIFY2(f, qPrintable(name));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(f->mapToScene(f->boundingRect().center())));
        auto *editor = qobject_cast<QLineEdit *>(view->fieldEditor());
        QVERIFY(editor);
        editor->selectAll();
        if (text.isEmpty())
            QTest::keyClick(editor, Qt::Key_Backspace);
        else
            QTest::keyClicks(editor, text);
        QTest::keyClick(editor, Qt::Key_Return);
        QVERIFY(!view->fieldEditor());
    }

    QMap<QString, QString> saved() const
    {
        return valuesIn(view->pdfWithFieldValues(original));
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void init()
    {
        original = makeCalculationPdf();
        view = std::make_unique<PageView>();
        view->resize(800, 900);
        view->show();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        QString error;
        QVERIFY2(view->load(original, &error), qPrintable(error));
        view->setZoom(1.0);
        view->setFocus();
    }

    void totalsFollowWhatIsFilledIn()
    {
        // The calculated fields are locked: not offered for typing.
        QVERIFY(!field(u"total"_s) && !field(u"subtotal"_s));
        QCOMPARE(view->uncalculatedFields(), 1);

        fill(u"qty"_s, u"3"_s);
        fill(u"price"_s, u"2.50"_s);
        // In the form's order: subtotal first, so the total already has it.
        QCOMPARE(saved().value(u"subtotal"_s), u"7.5"_s);
        QCOMPARE(saved().value(u"total"_s), u"7.5"_s);
        fill(u"shipping"_s, u"5"_s);
        const QByteArray pdf = view->pdfWithFieldValues(original);
        QCOMPARE(valuesIn(pdf).value(u"total"_s), u"12.5"_s);
        // Shown the way the form formats it, as every reader will show it.
        QVERIFY(appearanceOf(pdf, "total").contains("$12.50"));
        QVERIFY(appearanceOf(pdf, "subtotal").contains("$7.50"));

        // Undo takes the total back with it; redo brings it again.
        view->undoStack()->undo();
        QCOMPARE(saved().value(u"total"_s), u"7.5"_s);
        view->undoStack()->redo();
        QCOMPARE(saved().value(u"total"_s), u"12.5"_s);
        // Only what was typed is on the undo stack: three fields filled in.
        QCOMPARE(view->undoStack()->count(), 3);

        // The form's own script: left as it was.
        QCOMPARE(saved().value(u"custom"_s), u"kept"_s);
    }

    void aGroupAddsUp()
    {
        fill(u"line.1"_s, u"4"_s);
        fill(u"line.2"_s, u"$1,000.50"_s);
        QCOMPARE(saved().value(u"lines"_s), u"1004.5"_s);
        fill(u"line.1"_s, QString()); // emptied: counts as 0
        QCOMPARE(saved().value(u"lines"_s), u"1000.5"_s);
    }

    void openingChangesNothing()
    {
        // Calculations run as fields change, not on opening: nothing to save yet.
        QCOMPARE(view->pdfWithFieldValues(original), original);
    }

    void theWindowSaysWhatIsntCalculated()
    {
        view.reset();
        QTemporaryDir dir;
        const QString path = dir.filePath(u"order.pdf"_s);
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(makeCalculationPdf());
        f.close();
        MainWindow window;
        QVERIFY(window.openFile(path));
        const QString notice = window.findChild<KMessageWidget *>()->text();
        QVERIFY2(notice.contains(u"1 field is worked out by a script Kachet doesn't run"_s), qPrintable(notice));
        QVERIFY(!window.isWindowModified());
    }
};

QTEST_MAIN(FieldCalculationTest)
#include "fieldcalculationtest.moc"
