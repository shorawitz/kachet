// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Makes the screenshots in docs/screenshots (README, AppStream, release notes) from
// made-up documents, with the real window, off-screen:
//
//   build/bin/kachet-screenshots docs/screenshots
//
// It uses its own settings and a throwaway GnuPG home: nothing of the user's is read or
// changed, and no dialog ever opens.

#include "digitalsigning.h"
#include "formfields.h"
#include "kachetsettings.h"
#include "mainwindow.h"
#include "overlay.h"
#include "overlayitems.h"
#include "overlaywriter.h"
#include "pageview.h"
#include "quietgnupg.h"

#include <KAboutData>
#include <KActionCollection>
#include <KLocalizedString>

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsScene>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QProcess>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace
{
const QSize WindowSize(1200, 800);

void settle(int ms = 500)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QApplication::processEvents(QEventLoop::AllEvents, 50);
}

bool write(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// A form made to be printed: no fill-in fields, just lines and a box.
QByteArray printedForm(const QString &path)
{
    {
        QPdfWriter writer(path);
        writer.setPageSize(QPageSize(QPageSize::Letter));
        writer.setPageMargins(QMarginsF(0, 0, 0, 0));
        writer.setResolution(72);
        QPainter p(&writer);
        QFont title(u"Nimbus Sans"_s);
        title.setPixelSize(26);
        title.setBold(true);
        p.setFont(title);
        p.drawText(QPointF(72, 100), u"Volunteer Release Form"_s);
        QFont body(u"Nimbus Sans"_s);
        body.setPixelSize(11);
        p.setFont(body);
        p.drawText(QRectF(72, 118, 468, 60), Qt::TextWordWrap,
                   u"I agree to follow the event guidelines and release the organizers from liability for injuries that occur while "
                   "volunteering. This form has no fill-in fields: it was made to be printed."_s);
        p.setPen(QPen(Qt::gray, 0.6));
        const QStringList labels = {u"Full name"_s, u"Address"_s, u"Phone"_s, u"Email"_s};
        for (int i = 0; i < labels.size(); ++i) {
            const qreal y = 230 + i * 36;
            p.setPen(Qt::black);
            p.drawText(QPointF(72, y), labels.at(i));
            p.setPen(QPen(Qt::gray, 0.6));
            p.drawLine(QPointF(160, y + 4), QPointF(540, y + 4));
        }
        p.setPen(QPen(Qt::black, 0.8));
        p.drawRect(QRectF(72, 371, 10, 10));
        p.drawText(QPointF(90, 380), u"I am 18 or older"_s);
        p.setPen(QPen(Qt::gray, 0.6));
        p.drawLine(QPointF(72, 460), QPointF(330, 460));
        p.drawLine(QPointF(370, 460), QPointF(540, 460));
        p.setPen(Qt::black);
        p.drawText(QPointF(72, 476), u"Signature"_s);
        p.drawText(QPointF(370, 476), u"Date"_s);
    }
    return read(path);
}

// A handwritten-looking signature, drawn in ballpoint blue on transparent paper.
QImage handwriting()
{
    QImage img(700, 200, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0x1a, 0x3d, 0x9c), 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path(QPointF(30, 150));
    path.cubicTo(60, 20, 90, 20, 95, 140);
    path.cubicTo(110, 60, 150, 60, 160, 120);
    path.cubicTo(180, 70, 210, 70, 225, 120);
    path.cubicTo(250, 60, 280, 70, 300, 110);
    path.cubicTo(330, 60, 360, 70, 380, 105);
    path.cubicTo(420, 50, 460, 80, 470, 95);
    path.cubicTo(520, 60, 560, 80, 600, 70);
    p.drawPath(path);
    QPainterPath underline(QPointF(60, 180));
    underline.cubicTo(250, 170, 450, 168, 640, 172);
    p.drawPath(underline);
    return img;
}

// The printed form, filled in by Kachet: what reopens as boxes to move and edit.
QByteArray filledPrintedForm(const QByteArray &blank)
{
    QList<Overlay> overlays;
    const auto text = [&overlays](const QString &t, qreal x, qreal y, qreal w) {
        Overlay o;
        o.text = t;
        o.fontSize = 12;
        o.rect = QRectF(x, y, w, 15);
        overlays << o;
    };
    text(u"Alex Example"_s, 164, 218, 200);
    text(u"123 Main Street, Springfield"_s, 164, 254, 260);
    text(u"(555) 010-0142"_s, 164, 290, 140);
    text(u"alex@example.com"_s, 164, 326, 160);
    Overlay tick;
    tick.text = u"✔"_s;
    tick.font = Overlay::Font::ZapfDingbats;
    tick.fontSize = 11;
    tick.rect = QRectF(72.5, 370, 10, 12);
    overlays << tick;
    Overlay date;
    date.text = u"December 2, 2026"_s;
    date.fontSize = 12;
    date.rect = QRectF(374, 443, 120, 15);
    overlays << date;
    Overlay signature;
    signature.kind = Overlay::Kind::Image;
    signature.image = handwriting();
    signature.imageKey = "signature";
    signature.rect = QRectF(80, 412, 175, 50);
    overlays << signature;
    return OverlayWriter::write(blank, overlays).pdf;
}

// A form with its own fields that formats money and dates and adds up a total, as
// forms made in Acrobat do.
QByteArray orderForm()
{
    QPDF pdf;
    pdf.emptyPDF();
    auto name = [](const char *n) { return QPDFObjectHandle::newName(n); };
    auto str = [](const QString &s) { return QPDFObjectHandle::newUnicodeString(s.toStdString()); };
    auto rect = [](double a, double b, double c, double d) { return QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(a, b, c, d)); };
    auto js = [&](const char *script) { return QPDFObjectHandle::newDictionary({{"/S", name("/JavaScript")}, {"/JS", str(QString::fromUtf8(script))}}); };
    auto font = [&](const char *base) {
        return pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(
            {{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name(base)}, {"/Encoding", name("/WinAnsiEncoding")}}));
    };
    QPDFObjectHandle helv = font("/Helvetica");
    QPDFObjectHandle bold = font("/Helvetica-Bold");
    std::string content = "BT /HeBo 24 Tf 72 700 Td (Garden Club Seed Order) Tj ET\n"
                          "BT /Helv 11 Tf 72 676 Td (Fill in your order: the amounts and the total add up as you go.) Tj ET\n";
    const auto label = [&content](const char *t, double x, double y, bool heading = false) {
        content += std::string("BT /") + (heading ? "HeBo" : "Helv") + " 11 Tf " + std::to_string(x) + ' ' + std::to_string(y) + " Td (" + t + ") Tj ET\n";
    };
    label("Name", 72, 632);
    label("Date", 360, 632);
    label("Item", 72, 572, true);
    label("Qty", 260, 572, true);
    label("Price", 330, 572, true);
    label("Amount", 440, 572, true);
    content += "0.6 G 72 565 m 540 565 l S\n";
    const char *items[] = {"Tomato seeds", "Basil seeds", "Sunflower seeds"};
    const char *prices[] = {"3.50", "2.25", "4.00"};
    for (int i = 0; i < 3; ++i)
        label(items[i], 72, 540 - i * 30);
    label("Shipping", 330, 450);
    label("Total", 330, 420, true);
    QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Page")}, {"/MediaBox", rect(0, 0, 612, 792)},
        {"/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}, {"/HeBo", bold}})}})},
        {"/Contents", pdf.newStream(content)},
    }));
    const char *money = "AFNumber_Format(2, 0, 0, 0, \"$\", true);";
    const char *moneyKeys = "AFNumber_Keystroke(2, 0, 0, 0, \"$\", true);";
    QPDFObjectHandle fields = QPDFObjectHandle::newArray();
    QPDFObjectHandle order = QPDFObjectHandle::newArray();
    const auto field = [&](const QString &t, double x, double y, double w, const char *keys, const char *format, const char *calculate,
                           const QString &value = {}, bool locked = false, bool required = false) {
        QPDFObjectHandle f = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Tx")}, {"/T", str(t)},
            {"/Rect", rect(x, y - 4, x + w, y + 14)}, {"/DA", str(u"/Helv 11 Tf 0 g"_s)}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
            {"/MK", QPDFObjectHandle::newDictionary({{"/BC", QPDFObjectHandle::newArray({QPDFObjectHandle::newReal(0.6), QPDFObjectHandle::newReal(0.6), QPDFObjectHandle::newReal(0.6)})}})},
        }));
        QPDFObjectHandle aa = QPDFObjectHandle::newDictionary();
        if (keys) aa.replaceKey("/K", js(keys));
        if (format) aa.replaceKey("/F", js(format));
        if (calculate) {
            aa.replaceKey("/C", js(calculate));
            order.appendItem(f);
        }
        if (aa.getKeys().size()) f.replaceKey("/AA", aa);
        if (!value.isEmpty()) f.replaceKey("/V", str(value));
        f.replaceKey("/Ff", QPDFObjectHandle::newInteger((locked ? 1 : 0) | (required ? 2 : 0)));
        fields.appendItem(f);
    };
    field(u"name"_s, 110, 632, 220, nullptr, nullptr, nullptr, {}, false, true);
    field(u"date"_s, 392, 632, 148, "AFDate_KeystrokeEx(\"mm/dd/yyyy\");", "AFDate_FormatEx(\"mm/dd/yyyy\");", nullptr, {}, false, true);
    for (int i = 0; i < 3; ++i) {
        const double y = 540 - i * 30;
        const QString n = QString::number(i + 1);
        field(u"qty"_s + n, 260, y, 50, "AFNumber_Keystroke(0, 1, 0, 0, \"\", true);", nullptr, nullptr);
        field(u"price"_s + n, 330, y, 90, nullptr, money, nullptr, u"$"_s + QString::fromLatin1(prices[i]), true);
        const QByteArray calc = "/** BVCALC qty" + n.toLatin1() + " * price" + n.toLatin1() + " EVCALC **/ event.value = 0;";
        field(u"amount"_s + n, 440, y, 100, nullptr, money, calc.constData(), {}, true);
    }
    field(u"shipping"_s, 440, 450, 100, moneyKeys, money, nullptr);
    field(u"total"_s, 440, 420, 100, nullptr, money, "AFSimple_Calculate(\"SUM\", new Array (\"amount1\", \"amount2\", \"amount3\", \"shipping\"));", {}, true);
    page.replaceKey("/Annots", fields);
    QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
    pdf.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({
        {"/Fields", fields}, {"/CO", order}, {"/NeedAppearances", QPDFObjectHandle::newBool(true)},
        {"/DR", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}})}})}, {"/DA", str(u"/Helv 0 Tf 0 g"_s)},
    }));
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

FormFieldItem *fieldNamed(PageView *view, const QString &name)
{
    for (FormFieldItem *f : view->formFields())
        if (f->field()->fullyQualifiedName() == name)
            return f;
    return nullptr;
}

void type(PageView *view, const QString &name, const QString &text, bool enter = true)
{
    FormFieldItem *f = fieldNamed(view, name);
    if (!f)
        return;
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(f->mapToScene(f->boundingRect().center())));
    if (auto *editor = qobject_cast<QLineEdit *>(view->fieldEditor())) {
        QTest::keyClicks(editor, text);
        if (enter)
            QTest::keyClick(editor, Qt::Key_Return);
    }
}

std::unique_ptr<MainWindow> window(const QString &file)
{
    auto w = std::make_unique<MainWindow>();
    w->resize(WindowSize);
    w->show();
    w->openFile(file);
    settle(300);
    return w;
}

bool save(MainWindow *w, const QString &path)
{
    w->resize(WindowSize);
    if (!w->pageView()->fieldEditor())
        w->pageView()->setFocus(); // as after a click on the page
    settle();
    const bool ok = w->grab().save(path);
    std::printf("%s %s\n", ok ? "wrote" : "FAILED", qPrintable(path));
    return ok;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc < 2) {
        std::fprintf(stderr, "usage: kachet-screenshots <directory>\n");
        return 2;
    }
    const QString out = QDir(QString::fromLocal8Bit(argv[1])).absolutePath();
    QDir().mkpath(out);
    QStandardPaths::setTestModeEnabled(true); // its own settings, not the user's
    // Kachet's own name, so the menus and toolbars (kachetui.rc) are Kachet's.
    KAboutData about(u"kachet"_s, u"Kachet"_s, QStringLiteral(KACHET_VERSION));
    about.setDesktopFileName(u"io.github.shorawitz.Kachet"_s);
    KAboutData::setApplicationData(about);
    QTemporaryDir home(QDir::tempPath() + u"/kachet-screenshots-XXXXXX"_s);
    useQuietGnupgHome(home.path());
    KLocalizedString::setApplicationDomain("kachet");
    KachetSettings::self()->setDefaults();
    KachetSettings::self()->save();
    QTemporaryDir dir;
    bool ok = true;

    // 1. A printed form, filled in: text, a check mark, a signature and the date.
    const QString blank = dir.filePath(u"volunteer-release.pdf"_s);
    const QString filled = dir.filePath(u"volunteer-release-filled.pdf"_s);
    ok &= write(filled, filledPrintedForm(printedForm(blank)));
    {
        auto w = window(filled);
        w->actionCollection()->action(u"show_pages"_s)->setChecked(true);
        settle(200);
        w->pageView()->setZoom(1.25);
        w->pageView()->verticalScrollBar()->setValue(120);
        // The signature selected: what was added stays movable and resizable.
        for (QGraphicsItem *item : w->pageView()->scene()->items())
            if (item->type() == ImageOverlayItem::Type)
                item->setSelected(true);
        ok &= save(w.get(), out + u"/printed-form.png"_s);
    }

    // 2. A form with its own fields: amounts and the total worked out, and a date the
    //    form can't take, with the note saying what it wants.
    const QString order = dir.filePath(u"seed-order.pdf"_s);
    ok &= write(order, orderForm());
    {
        auto w = window(order);
        PageView *view = w->pageView();
        view->setZoom(1.25);
        view->verticalScrollBar()->setValue(90);
        settle(200);
        type(view, u"name"_s, u"Alex Example"_s);
        type(view, u"qty1"_s, u"2"_s);
        type(view, u"qty2"_s, u"1"_s);
        type(view, u"qty3"_s, u"3"_s);
        type(view, u"shipping"_s, u"5"_s);
        type(view, u"date"_s, u"next Tuesday"_s);
        settle(300);
        ok &= save(w.get(), out + u"/fill-in-form.png"_s);
        QTest::keyClick(view->fieldEditor(), Qt::Key_Escape);
    }

    // 3. The filled form, digitally signed: checked when it opens.
    if (QStandardPaths::findExecutable(u"gpgsm"_s).isEmpty()) {
        std::fprintf(stderr, "gpgsm isn't installed: no signed screenshot\n");
        ok = false;
    } else {
        const DigitalSigning::Result made = DigitalSigning::createPersonalCertificate({u"Alex Example"_s, u"alex@example.com"_s, {}, false});
        DigitalSigning::Certificate cert;
        for (const DigitalSigning::Certificate &c : DigitalSigning::certificates())
            if (c.name == u"Alex Example"_s)
                cert = c;
        DigitalSigning::Request request;
        request.certificate = cert;
        request.box = QRectF(360, 500, 198, 58);
        request.pageSize = QSizeF(612, 792);
        request.reason = u"I agree"_s;
        request.appearance = DigitalSigning::appearance(handwriting(), cert.name, QDateTime::currentDateTime(), request.reason, {}, request.box.size());
        const QString signedCopy = dir.filePath(u"volunteer-release-signed.pdf"_s);
        const DigitalSigning::Result r = made.ok ? DigitalSigning::sign(read(filled), signedCopy, request) : made;
        if (!r.ok) {
            std::fprintf(stderr, "signing failed: %s\n", qPrintable(r.error));
            ok = false;
        } else {
            auto w = window(signedCopy);
            w->pageView()->setZoom(1.25);
            w->pageView()->verticalScrollBar()->setValue(330);
            ok &= save(w.get(), out + u"/digital-signature.png"_s);
        }
        QProcess::execute(u"gpgconf"_s, {u"--homedir"_s, home.path(), u"--kill"_s, u"all"_s});
    }
    return ok ? 0 : 1;
}
