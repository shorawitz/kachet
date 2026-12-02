// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "formfields.h"
#include "mainwindow.h"
#include "formfixture.h"
#include "overlayreader.h"
#include "overlaywriter.h"
#include "pageview.h"

#include <KLocalizedString>
#include <KMessageWidget>

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QLineEdit>
#include <QMenu>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <qpdf/QPDFAcroFormDocumentHelper.hh>

#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
int dark(const QImage &img, const QRectF &area)
{
    int n = 0;
    const QRect r = area.toRect();
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            n += qGray(img.pixel(x, y)) < 100;
    return n;
}

// The values a fresh Poppler reads back from saved bytes, by field name.
QMap<QString, QString> valuesIn(const QByteArray &pdf)
{
    QMap<QString, QString> values;
    auto doc = Poppler::Document::loadFromData(pdf);
    int radio = 0;
    for (auto &f : doc->page(0)->formFields()) {
        if (f->type() == Poppler::FormField::FormText)
            values[f->fullyQualifiedName()] = static_cast<Poppler::FormFieldText *>(f.get())->text();
        else if (f->type() == Poppler::FormField::FormButton) {
            const bool on = static_cast<Poppler::FormFieldButton *>(f.get())->state();
            const QString key = f->fullyQualifiedName() == u"size"_s ? (radio++ ? u"size/large"_s : u"size/small"_s) : f->fullyQualifiedName();
            values[key] = on ? u"on"_s : u"off"_s;
        } else if (f->type() == Poppler::FormField::FormChoice) {
            auto *c = static_cast<Poppler::FormFieldChoice *>(f.get());
            values[f->fullyQualifiedName()] = c->currentChoices().isEmpty() ? QString() : c->choices().value(c->currentChoices().constFirst());
        }
    }
    return values;
}
} // namespace

class FormFieldTest : public QObject
{
    Q_OBJECT
private:
    std::unique_ptr<PageView> view;
    QByteArray original;

    FormFieldItem *field(const QString &name, int nth = 0) const
    {
        for (FormFieldItem *f : view->formFields())
            if (f->field()->fullyQualifiedName() == name && nth-- == 0)
                return f;
        return nullptr;
    }

    QPoint centreOf(FormFieldItem *f) const
    {
        return view->mapFromScene(f->mapToScene(f->boundingRect().center()));
    }

    QImage shownPage() const
    {
        return Poppler::Document::loadFromData(view->pdfWithFieldValues(original))->page(0)->renderToImage(72, 72);
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void init()
    {
        original = makeFormPdf();
        view = std::make_unique<PageView>();
        view->resize(800, 900);
        view->show();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        QString error;
        QVERIFY2(view->load(original, &error), qPrintable(error));
        view->setZoom(1.0);
        view->setFocus();
    }

    void fieldsAreFoundWhereTheyAre()
    {
        QCOMPARE(view->formFields().size(), 5);
        // The text field's /Rect is (150,690)-(400,710) on a 792 pt tall page.
        QCOMPARE(field(u"name"_s)->kind(), FormFieldItem::Kind::Text);
        const QRectF name = field(u"name"_s)->mapRectToParent(field(u"name"_s)->boundingRect());
        QVERIFY(qAbs(name.left() - 150) < 0.5 && qAbs(name.top() - 82) < 0.5 && qAbs(name.width() - 250) < 0.5 && qAbs(name.height() - 20) < 0.5);
        QCOMPARE(field(u"agree"_s)->kind(), FormFieldItem::Kind::CheckBox);
        QCOMPARE(field(u"size"_s, 1)->kind(), FormFieldItem::Kind::Radio);
        QCOMPARE(field(u"colour"_s)->kind(), FormFieldItem::Kind::Choice);
    }

    void onARotatedPageToo()
    {
        QString error;
        QVERIFY(view->load(makeFormPdf(90), &error));
        // Turned a quarter: the text field runs down the page at x 690-710, y 150-400.
        const QRectF name = field(u"name"_s)->mapRectToParent(field(u"name"_s)->boundingRect());
        QVERIFY2(qAbs(name.left() - 690) < 0.5 && qAbs(name.top() - 150) < 0.5 && qAbs(name.width() - 20) < 0.5 && qAbs(name.height() - 250) < 0.5,
                 qPrintable(u"%1,%2 %3x%4"_s.arg(name.left()).arg(name.top()).arg(name.width()).arg(name.height())));
    }

    void typingIntoATextField()
    {
        FormFieldItem *name = field(u"name"_s);
        const QRectF area = name->mapRectToParent(name->boundingRect());
        QCOMPARE(dark(shownPage(), area), 0);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(name));
        auto *editor = qobject_cast<QLineEdit *>(view->fieldEditor());
        QVERIFY(editor);
        QTest::keyClicks(view->viewport(), u"Jane Exampel"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Backspace); // Backspace edits, doesn't remove anything
        QTest::keyClick(view->viewport(), Qt::Key_Backspace);
        QTest::keyClicks(view->viewport(), u"le"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Return);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(name->value().toString(), u"Jane Example"_s);
        QCOMPARE(view->undoStack()->undoText(), u"Fill In “name”"_s);
        QVERIFY2(dark(shownPage(), area) > 50, "Poppler should draw the new value");
        view->undoStack()->undo();
        QCOMPARE(name->value().toString(), QString());
        view->undoStack()->redo();
        QCOMPARE(valuesIn(view->pdfWithFieldValues(original)).value(u"name"_s), u"Jane Example"_s);
    }

    void escapeCancels()
    {
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"name"_s)));
        QTest::keyClicks(view->viewport(), u"oops"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Escape);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(field(u"name"_s)->value().toString(), QString());
        QCOMPARE(view->undoStack()->count(), 0);
    }

    void clickingAwayKeepsWhatWasTyped()
    {
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"name"_s)));
        QTest::keyClicks(view->viewport(), u"Jane"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(field(u"name"_s)->parentItem()->mapToScene(QPointF(400, 400))));
        QTRY_VERIFY(!view->fieldEditor());
        QCOMPARE(field(u"name"_s)->value().toString(), u"Jane"_s);
    }

    void checkBoxAndRadioButtons()
    {
        FormFieldItem *agree = field(u"agree"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(agree));
        QCOMPARE(agree->value().toBool(), true);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(agree));
        QCOMPARE(agree->value().toBool(), false);
        view->undoStack()->undo();
        QCOMPARE(agree->value().toBool(), true);

        FormFieldItem *small = field(u"size"_s, 0);
        FormFieldItem *large = field(u"size"_s, 1);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(large));
        QCOMPARE(large->value().toBool(), true);
        QCOMPARE(small->value().toBool(), false);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(small));
        QCOMPARE(small->value().toBool(), true);
        QCOMPARE(large->value().toBool(), false);
        view->undoStack()->undo(); // back to Large, and only Large
        QCOMPARE(large->value().toBool(), true);
        QCOMPARE(small->value().toBool(), false);

        const QMap<QString, QString> saved = valuesIn(view->pdfWithFieldValues(original));
        QCOMPARE(saved.value(u"agree"_s), u"on"_s);
        QCOMPARE(saved.value(u"size/large"_s), u"on"_s);
        QCOMPARE(saved.value(u"size/small"_s), u"off"_s);
    }

    void dropDownChoice()
    {
        // Pick "Blue" from the list the click opens.
        QTimer::singleShot(50, [] {
            QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QCOMPARE(menu->actions().size(), 3);
            for (int i = 0; i < 3; ++i)
                QTest::keyClick(menu, Qt::Key_Down);
            QTest::keyClick(menu, Qt::Key_Return);
        });
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"colour"_s)));
        QCOMPARE(valuesIn(view->pdfWithFieldValues(original)).value(u"colour"_s), u"Blue"_s);
        QCOMPARE(view->undoStack()->undoText(), u"Fill In “colour”"_s);
    }

    void placingThingsOverAFieldDoesNotFillItIn()
    {
        view->armMark(u"✔"_s, u"Add Check Mark"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"name"_s)));
        QVERIFY(!view->fieldEditor());
        QCOMPARE(view->overlays().size(), 1);
        QCOMPARE(field(u"name"_s)->value().toString(), QString());
    }

    void savedWithOverlaysAndReopenedForEditing()
    {
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"name"_s)));
        QTest::keyClicks(view->viewport(), u"Jane Example"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Return);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centreOf(field(u"agree"_s)));
        QImage sig(300, 100, QImage::Format_ARGB32);
        sig.fill(Qt::black);
        view->armImage(sig, "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(field(u"name"_s)->parentItem()->mapToScene(QPointF(300, 400))));

        // Save the way the window does: field values first, then what was added.
        const QByteArray withFields = view->pdfWithFieldValues(original);
        const OverlayWriter::Result saved = OverlayWriter::write(withFields, view->overlays());
        QVERIFY2(saved.ok, qPrintable(saved.error));
        // Both go after the original's bytes: Poppler's update with the values, then Kachet's.
        QVERIFY(withFields.startsWith(original));
        QVERIFY(saved.incremental);
        QVERIFY(saved.pdf.startsWith(withFields));
        QCOMPARE(valuesIn(saved.pdf).value(u"name"_s), u"Jane Example"_s);
        QCOMPARE(valuesIn(saved.pdf).value(u"agree"_s), u"on"_s);

        // Reopened: the signature comes back to edit, the fields keep their values.
        const OverlayReader::Result reopened = OverlayReader::read(saved.pdf);
        QVERIFY2(reopened.found, qPrintable(reopened.problem));
        QCOMPARE(reopened.overlays.size(), 1);
        QCOMPARE(reopened.cleanPdf, withFields);
        QCOMPARE(valuesIn(reopened.cleanPdf).value(u"name"_s), u"Jane Example"_s);
        QString error;
        QVERIFY(view->load(reopened.cleanPdf, &error));
        QCOMPARE(field(u"name"_s)->value().toString(), u"Jane Example"_s);
        QCOMPARE(field(u"agree"_s)->value().toBool(), true);
    }

    void printedWithTheFieldsFilledIn()
    {
        // What Print gets from the window: open the form, fill the name in, ask for it.
        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(original);
        out.close();
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.openFile(path));
        PageView *v = window.pageView();
        FormFieldItem *name = nullptr;
        for (FormFieldItem *f : v->formFields())
            if (f->field()->fullyQualifiedName() == u"name"_s)
                name = f;
        QVERIFY(name);
        v->activateField(name);
        QVERIFY(v->fieldEditor());
        QTest::keyClicks(v->fieldEditor(), u"Jane Example"_s);
        QTest::keyClick(v->fieldEditor(), Qt::Key_Return);
        QCOMPARE(valuesIn(window.filledPdf()).value(u"name"_s), u"Jane Example"_s);
    }

    void tabOrderIsReadingOrder()
    {
        QStringList order;
        for (FormFieldItem *f : view->fieldsInTabOrder())
            order << f->field()->fullyQualifiedName() + (f->kind() == FormFieldItem::Kind::Radio ? (f->pos().x() < 180 ? u"/small"_s : u"/large"_s) : QString());
        QCOMPARE(order, QStringList({u"name"_s, u"agree"_s, u"size/small"_s, u"size/large"_s, u"colour"_s}));
    }

    void tabbingThroughTheForm()
    {
        QWidget *keys = view->viewport();
        // Tab with nothing chosen yet: the first field, its editor open.
        QTest::keyClick(keys, Qt::Key_Tab);
        QVERIFY(view->fieldEditor());
        QTest::keyClicks(keys, u"Jane Example"_s);
        // Tab on: the name is kept, the check box gets the outline.
        QTest::keyClick(keys, Qt::Key_Tab);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(field(u"name"_s)->value().toString(), u"Jane Example"_s);
        QCOMPARE(view->focusedField(), field(u"agree"_s));
        QVERIFY(field(u"agree"_s)->hasFocusRing());
        QTest::keyClick(keys, Qt::Key_Space);
        QCOMPARE(field(u"agree"_s)->value().toBool(), true);
        // The radio buttons, left one first; Space picks.
        QTest::keyClick(keys, Qt::Key_Tab);
        QCOMPARE(view->focusedField(), field(u"size"_s, 0));
        QVERIFY(!field(u"agree"_s)->hasFocusRing());
        QTest::keyClick(keys, Qt::Key_Tab);
        QCOMPARE(view->focusedField(), field(u"size"_s, 1));
        QTest::keyClick(keys, Qt::Key_Space);
        QCOMPARE(field(u"size"_s, 1)->value().toBool(), true);
        // Back one, then forward past the end: round to the name again.
        QTest::keyClick(keys, Qt::Key_Tab, Qt::ShiftModifier);
        QCOMPARE(view->focusedField(), field(u"size"_s, 0));
        QTest::keyClick(keys, Qt::Key_Tab);
        QTest::keyClick(keys, Qt::Key_Tab);
        QCOMPARE(view->focusedField(), field(u"colour"_s));
        QTest::keyClick(keys, Qt::Key_Tab);
        QVERIFY(view->fieldEditor());
        QCOMPARE(qobject_cast<QLineEdit *>(view->fieldEditor())->text(), u"Jane Example"_s);
        // Shift+Tab from an open editor goes back to the last field.
        QTest::keyClick(keys, Qt::Key_Backtab, Qt::ShiftModifier);
        QVERIFY(!view->fieldEditor());
        QCOMPARE(view->focusedField(), field(u"colour"_s));
        // Esc ends it.
        QTest::keyClick(keys, Qt::Key_Escape);
        QVERIFY(!view->focusedField());
        QVERIFY(!field(u"colour"_s)->hasFocusRing());
        // Every change was its own undo step: name, agree, Large.
        QCOMPARE(view->undoStack()->count(), 3);
    }

    void enterOpensTheChoiceTabbedTo()
    {
        for (int i = 0; i < 5; ++i)
            QTest::keyClick(view->viewport(), Qt::Key_Tab);
        QCOMPARE(view->focusedField(), field(u"colour"_s));
        QTimer::singleShot(50, [] {
            QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QTest::keyClick(menu, Qt::Key_Down);
            QTest::keyClick(menu, Qt::Key_Down);
            QTest::keyClick(menu, Qt::Key_Return);
        });
        QTest::keyClick(view->viewport(), Qt::Key_Return);
        QCOMPARE(valuesIn(view->pdfWithFieldValues(original)).value(u"colour"_s), u"Green"_s);
    }

    void tabInsideAnAddedTextBoxStaysThere()
    {
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(field(u"name"_s)->parentItem()->mapToScene(QPointF(300, 400))));
        QTest::keyClicks(view->viewport(), u"Note"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Tab);
        QTest::keyClicks(view->viewport(), u"s"_s);
        QVERIFY(!view->fieldEditor());
        QVERIFY(!view->focusedField());
        // No tab character (the PDF font can't show one): Tab types nothing.
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(field(u"name"_s)->parentItem()->mapToScene(QPointF(400, 700))));
        QCOMPARE(view->overlays().constFirst().text, u"Notes"_s);
    }

    void clickingElsewhereEndsTheOutline()
    {
        QTest::keyClick(view->viewport(), Qt::Key_Tab);
        QTest::keyClick(view->viewport(), Qt::Key_Tab);
        QCOMPARE(view->focusedField(), field(u"agree"_s));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(field(u"name"_s)->parentItem()->mapToScene(QPointF(400, 700))));
        QVERIFY(!view->focusedField());
    }

    void lockedFieldsAreSaidToBeLocked_data()
    {
        QTest::addColumn<QStringList>("lock");
        QTest::addColumn<int>("fillable");
        QTest::addColumn<QString>("says");
        QTest::newRow("all locked (a finished record)") << QStringList{u"name"_s, u"agree"_s, u"size"_s, u"colour"_s} << 0 << u"locked by whoever made it, so they can't be changed"_s;
        QTest::newRow("one locked") << QStringList{u"name"_s} << 4 << u"(1 more is locked by whoever made it)"_s;
        QTest::newRow("none locked") << QStringList() << 5 << u"click one, or press Tab, to fill it in."_s;
    }

    void lockedFieldsAreSaidToBeLocked()
    {
        QFETCH(QStringList, lock);
        QFETCH(int, fillable);
        QFETCH(QString, says);
        // The test form with some fields marked read-only (/Ff bit 1), as their maker might.
        QPDF pdf;
        pdf.processMemoryFile("form", original.constData(), size_t(original.size()));
        for (QPDFFormFieldObjectHelper &f : QPDFAcroFormDocumentHelper(pdf).getFormFields()) {
            QPDFObjectHandle field = f.getObjectHandle();
            while (!field.hasKey("/T") && field.hasKey("/Parent"))
                field = field.getKey("/Parent");
            if (lock.contains(QString::fromStdString(field.getKey("/T").getUTF8Value())))
                field.replaceKey("/Ff", QPDFObjectHandle::newInteger(field.getKey("/Ff").isInteger() ? (field.getKey("/Ff").getIntValue() | 1) : 1));
        }
        QPDFWriter w(pdf);
        w.setOutputMemory();
        w.write();
        auto buf = w.getBufferSharedPointer();
        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(reinterpret_cast<const char *>(buf->getBuffer()), qint64(buf->getSize()));
        out.close();

        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.openFile(path));
        QCOMPARE(window.pageView()->formFields().size(), fillable);
        auto *notice = window.findChild<KMessageWidget *>();
        QVERIFY(notice);
        QVERIFY2(notice->text().contains(says), qPrintable(notice->text()));
    }

    void unchangedFieldsLeaveTheFileAlone()
    {
        QCOMPARE(view->pdfWithFieldValues(original), original);
    }
};

QTEST_MAIN(FormFieldTest)
#include "formfieldtest.moc"
