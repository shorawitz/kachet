// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Form fields with Acrobat's formats and checks (numbers, dates, ranges, required),
// filled in through the page view and the window.

#include "formfields.h"
#include "formfixture.h"
#include "mainwindow.h"
#include "pageview.h"

#include <KLocalizedString>
#include <KMessageWidget>

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <qpdf/QPDFAcroFormDocumentHelper.hh>

#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
// The text drawn in a field's appearance (what every reader shows), from saved bytes.
QByteArray appearanceOf(const QByteArray &pdf, const std::string &fieldName)
{
    QPDF q;
    q.processMemoryFile("form", pdf.constData(), size_t(pdf.size()));
    for (QPDFFormFieldObjectHelper &f : QPDFAcroFormDocumentHelper(q).getFormFields()) {
        if (f.getFullyQualifiedName() != fieldName)
            continue;
        QPDFObjectHandle normal = f.getObjectHandle().getKey("/AP").getKey("/N");
        if (normal.isStream()) {
            const auto data = normal.getStreamData();
            return QByteArray(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize()));
        }
    }
    return {};
}

// Answers the next modal dialog by clicking the button whose text contains `button`.
void answerDialog(const QString &button, bool *seen)
{
    auto *timer = new QTimer;
    timer->setInterval(20);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, button, seen] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        for (QPushButton *b : dialog->findChildren<QPushButton *>()) {
            if (QString(b->text()).remove(u'&').contains(button)) {
                timer->deleteLater();
                *seen = true;
                b->click();
                return;
            }
        }
    });
    timer->start();
}
} // namespace

class FieldValidationTest : public QObject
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

    QPoint centreOf(FormFieldItem *f) const
    {
        return view->mapFromScene(f->mapToScene(f->boundingRect().center()));
    }

    // Clicks the field, types, and presses Enter.
    void fill(const QString &name, const QString &text)
    {
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(name)));
        auto *editor = qobject_cast<QLineEdit *>(view->fieldEditor());
        QVERIFY(editor);
        editor->selectAll();
        QTest::keyClicks(editor, text);
        QTest::keyClick(editor, Qt::Key_Return);
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void init()
    {
        original = makeFormatsPdf();
        view = std::make_unique<PageView>();
        view->resize(800, 900);
        view->show();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        QString error;
        QVERIFY2(view->load(original, &error), qPrintable(error));
        view->setZoom(1.0);
        view->setFocus();
    }

    void rulesAndRequiredAreRead()
    {
        QCOMPARE(field(u"amount"_s)->rule().kind, FieldFormat::Rule::Kind::Number);
        QCOMPARE(field(u"amount"_s)->rule().currency, u"$"_s);
        QCOMPARE(field(u"born"_s)->rule().pattern, u"mm/dd/yyyy"_s);
        QCOMPARE(field(u"ssn"_s)->rule().special, 3);
        QCOMPARE(field(u"age"_s)->rule().maximum, std::optional(120.0));
        QVERIFY(field(u"notes"_s)->rule().isEmpty());
        QVERIFY(field(u"amount"_s)->isRequired());
        QVERIFY(field(u"notes"_s)->isRequired());
        QVERIFY(!field(u"born"_s)->isRequired());
        QCOMPARE(view->emptyRequiredFields().size(), 2);
    }

    void aValueIsKeptPlainAndShownFormatted()
    {
        fill(u"amount"_s, u"1234.5"_s);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(field(u"amount"_s)->value().toString(), u"1234.5"_s);

        // Saved: the field holds the number, its appearance shows it formatted.
        const QByteArray saved = view->pdfWithFieldValues(original);
        QVERIFY(appearanceOf(saved, "amount").contains("$1,234.50"));
        QVERIFY(!appearanceOf(saved, "amount").contains("1234.5)"));
        auto doc = Poppler::Document::loadFromData(saved);
        for (auto &f : doc->page(0)->formFields())
            if (f->fullyQualifiedName() == u"amount"_s)
                QCOMPARE(static_cast<Poppler::FormFieldText *>(f.get())->text(), u"1234.5"_s);

        // Editing it again starts from the plain value.
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"amount"_s)));
        QCOMPARE(qobject_cast<QLineEdit *>(view->fieldEditor())->text(), u"1234.5"_s);
        QTest::keyClick(view->fieldEditor(), Qt::Key_Escape);

        // Undo and redo bring back the formatted look too.
        fill(u"amount"_s, u"20"_s);
        view->undoStack()->undo();
        QCOMPARE(field(u"amount"_s)->value().toString(), u"1234.5"_s);
        QVERIFY(appearanceOf(view->pdfWithFieldValues(original), "amount").contains("$1,234.50"));
    }

    void datesAndNumbersAreTidied()
    {
        fill(u"born"_s, u"3/5/1990"_s);
        QCOMPARE(field(u"born"_s)->value().toString(), u"03/05/1990"_s);
        fill(u"ssn"_s, u"123 45 6789"_s);
        QCOMPARE(field(u"ssn"_s)->value().toString(), u"123456789"_s);
        QVERIFY(appearanceOf(view->pdfWithFieldValues(original), "ssn").contains("123-45-6789"));
    }

    void whatDoesntFitIsNotTakenAndSaysWhy()
    {
        QSignalSpy problems(view.get(), &PageView::fieldProblem);
        fill(u"born"_s, u"someday"_s);
        // Still open, the text selected to type over, nothing changed.
        auto *editor = qobject_cast<QLineEdit *>(view->fieldEditor());
        QVERIFY(editor);
        QCOMPARE(editor->selectedText(), u"someday"_s);
        QCOMPARE(field(u"born"_s)->value().toString(), QString());
        QCOMPARE(view->undoStack()->count(), 0);
        QVERIFY(!problems.isEmpty());
        QVERIFY2(problems.last().at(0).toString().contains(u"mm/dd/yyyy"_s), qPrintable(problems.last().at(0).toString()));

        // Tab doesn't leave it, nor does a click on another field.
        QTest::keyClick(editor, Qt::Key_Tab);
        QCOMPARE(view->fieldEditor(), editor);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"notes"_s)));
        QTRY_COMPARE(view->fieldEditor(), editor);

        // Fixed: taken, and the message goes.
        editor->selectAll();
        QTest::keyClicks(editor, u"12/31/1999"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(field(u"born"_s)->value().toString(), u"12/31/1999"_s);
        QVERIFY(problems.last().at(0).toString().isEmpty());

        // Esc gives up: what was there stays.
        fill(u"age"_s, u"7"_s); // under 18
        QVERIFY(view->fieldEditor());
        QVERIFY(problems.last().at(0).toString().contains(u"18"_s));
        QTest::keyClick(view->fieldEditor(), Qt::Key_Escape);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(field(u"age"_s)->value().toString(), QString());
        QVERIFY(problems.last().at(0).toString().isEmpty());
    }

    void requiredFieldsAreAskedAboutOnSave()
    {
        view.reset();
        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(makeFormatsPdf());
        f.close();
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(path));
        const QString out = dir.filePath(u"filled.pdf"_s);

        // Two required fields empty: asked, and Cancel doesn't save.
        bool asked = false;
        answerDialog(u"Cancel"_s, &asked);
        QVERIFY(!window.saveTo(out));
        QVERIFY(asked);
        QVERIFY(!QFile::exists(out));

        // "Save Anyway" does.
        asked = false;
        answerDialog(u"Save Anyway"_s, &asked);
        QVERIFY(window.saveTo(out));
        QVERIFY(asked);
        QVERIFY(QFile::exists(out));

        // A value that doesn't fit, still being typed, stops the save and says why.
        PageView *v = window.pageView();
        FormFieldItem *amount = nullptr;
        for (FormFieldItem *ff : v->formFields())
            if (ff->field()->fullyQualifiedName() == u"amount"_s)
                amount = ff;
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->mapFromScene(amount->mapToScene(amount->boundingRect().center())));
        QTest::keyClicks(v->fieldEditor(), u"lots"_s);
        QVERIFY(!window.saveTo(out));
        auto notices = window.findChildren<KMessageWidget *>();
        const bool shown = std::any_of(notices.cbegin(), notices.cend(), [](KMessageWidget *w) {
            return w->isVisible() && w->messageType() == KMessageWidget::Error && w->text().contains(u"$1,234.50"_s);
        });
        QVERIFY(shown);
        QVERIFY(v->fieldEditor());
    }
};

QTEST_MAIN(FieldValidationTest)
#include "fieldvalidationtest.moc"
