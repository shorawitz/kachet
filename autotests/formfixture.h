// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Builds a one-page Letter PDF with its own fill-in fields (AcroForm), like a real form:
// a text field "name", a check box "agree", a radio group "size" (Small, Large) and a
// drop-down "colour" (Red, Green, Blue). `rotate` sets the page's /Rotate; with
// `signatureField`, also an empty signature field "signature" waiting to be signed.
#pragma once
#include <QByteArray>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>
#include <string>

inline QByteArray makeFormPdf(int rotate = 0, bool signatureField = false)
{
    QPDF pdf;
    pdf.emptyPDF();
    auto name = [](const char *n) { return QPDFObjectHandle::newName(n); };
    auto str = [](const char *s) { return QPDFObjectHandle::newUnicodeString(s); };
    auto rect = [](double a, double b, double c, double d) { return QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(a, b, c, d)); };
    QPDFObjectHandle helv = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/Helvetica")}, {"/Encoding", name("/WinAnsiEncoding")}}));
    QPDFObjectHandle zadb = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/ZapfDingbats")}}));
    QPDFObjectHandle dr = QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}, {"/ZaDb", zadb}})}});
    QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Page")}, {"/MediaBox", rect(0, 0, 612, 792)},
        {"/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}})}})},
        {"/Contents", pdf.newStream("BT /Helv 12 Tf 72 700 Td (Name:) Tj ET BT /Helv 12 Tf 72 650 Td (Agree:) Tj ET\n")},
    }));
    if (rotate) page.replaceKey("/Rotate", QPDFObjectHandle::newInteger(rotate));
    auto onOff = [&](const char *on, double w, double h) {
        QPDFObjectHandle yes = pdf.newStream(std::string("q BT /ZaDb ") + std::to_string(int(h - 2)) + " Tf 1 2 Td (4) Tj ET Q\n");
        yes.getDict().replaceKey("/BBox", rect(0, 0, w, h));
        yes.getDict().replaceKey("/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/ZaDb", zadb}})}}));
        QPDFObjectHandle off = pdf.newStream("");
        off.getDict().replaceKey("/BBox", rect(0, 0, w, h));
        return QPDFObjectHandle::newDictionary({{"/N", QPDFObjectHandle::newDictionary({{on, yes}, {"/Off", off}})}});
    };
    // Text field "name" at (150,690)-(400,710)
    QPDFObjectHandle text = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Tx")}, {"/T", str("name")},
        {"/Rect", rect(150, 690, 400, 710)}, {"/DA", str("/Helv 12 Tf 0 g")}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
    }));
    // Checkbox "agree" at (150,645)-(164,659)
    QPDFObjectHandle check = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Btn")}, {"/T", str("agree")},
        {"/Rect", rect(150, 645, 164, 659)}, {"/V", name("/Off")}, {"/AS", name("/Off")}, {"/AP", onOff("/Yes", 14, 14)},
        {"/MK", QPDFObjectHandle::newDictionary({{"/CA", str("4")}})}, {"/DA", str("/ZaDb 0 Tf 0 g")}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
    }));
    // Radio group "size": small (150,600) / large (200,600)
    QPDFObjectHandle radio = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/FT", name("/Btn")}, {"/T", str("size")}, {"/Ff", QPDFObjectHandle::newInteger(49152)}, {"/V", name("/Off")}}));
    QPDFObjectHandle kids = QPDFObjectHandle::newArray();
    for (auto [on, x] : {std::pair{"/Small", 150.0}, std::pair{"/Large", 200.0}}) {
        QPDFObjectHandle kid = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/Parent", radio}, {"/Rect", rect(x, 600, x + 14, 614)},
            {"/AS", name("/Off")}, {"/AP", onOff(on, 14, 14)}, {"/MK", QPDFObjectHandle::newDictionary({{"/CA", str("l")}})},
            {"/DA", str("/ZaDb 0 Tf 0 g")}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
        }));
        kids.appendItem(kid);
    }
    radio.replaceKey("/Kids", kids);
    // Combo "colour" at (150,550)-(300,570)
    QPDFObjectHandle combo = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Ch")}, {"/T", str("colour")}, {"/Ff", QPDFObjectHandle::newInteger(131072)},
        {"/Opt", QPDFObjectHandle::newArray({str("Red"), str("Green"), str("Blue")})}, {"/Rect", rect(150, 550, 300, 570)},
        {"/DA", str("/Helv 12 Tf 0 g")}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
    }));
    // An empty signature field "signature" at (300,100)-(500,150), if asked for.
    QPDFObjectHandle sig = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Sig")}, {"/T", str("signature")},
        {"/Rect", rect(300, 100, 500, 150)}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
    }));
    QPDFObjectHandle annots = QPDFObjectHandle::newArray({text, check});
    for (int i = 0; i < kids.getArrayNItems(); ++i) annots.appendItem(kids.getArrayItem(i));
    annots.appendItem(combo);
    if (signatureField)
        annots.appendItem(sig);
    page.replaceKey("/Annots", annots);
    QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
    pdf.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({{"/Fields", signatureField ? QPDFObjectHandle::newArray({text, check, radio, combo, sig}) : QPDFObjectHandle::newArray({text, check, radio, combo})}, {"/DR", dr}, {"/DA", str("/Helv 0 Tf 0 g")}}));
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

// A form whose text fields carry Acrobat's format and validation scripts, as forms made
// in Acrobat do: "amount" (money: $1,234.50, required), "born" (a date, mm/dd/yyyy),
// "ssn" (a social security number), "age" (a whole number from 18 to 120) and "notes"
// (plain, required).
inline QByteArray makeFormatsPdf()
{
    QPDF pdf;
    pdf.emptyPDF();
    auto name = [](const char *n) { return QPDFObjectHandle::newName(n); };
    auto str = [](const char *s) { return QPDFObjectHandle::newUnicodeString(s); };
    auto rect = [](double a, double b, double c, double d) { return QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(a, b, c, d)); };
    auto js = [&](const char *script) { return QPDFObjectHandle::newDictionary({{"/S", name("/JavaScript")}, {"/JS", str(script)}}); };
    QPDFObjectHandle helv = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/Helvetica")}, {"/Encoding", name("/WinAnsiEncoding")}}));
    QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Page")}, {"/MediaBox", rect(0, 0, 612, 792)},
        {"/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}})}})},
    }));
    struct Spec {
        const char *name;
        double y;
        const char *keystroke;
        const char *format;
        const char *validate;
        bool required;
    };
    const Spec specs[] = {
        {"amount", 690, "AFNumber_Keystroke(2, 0, 0, 0, \"$\", true);", "AFNumber_Format(2, 0, 0, 0, \"$\", true);", nullptr, true},
        {"born", 640, "AFDate_KeystrokeEx(\"mm/dd/yyyy\");", "AFDate_FormatEx(\"mm/dd/yyyy\");", nullptr, false},
        {"ssn", 590, "AFSpecial_Keystroke(3);", "AFSpecial_Format(3);", nullptr, false},
        {"age", 540, "AFNumber_Keystroke(0, 1, 0, 0, \"\", true);", "AFNumber_Format(0, 1, 0, 0, \"\", true);", "AFRange_Validate(true, 18, true, 120);", false},
        {"notes", 490, nullptr, nullptr, nullptr, true},
    };
    QPDFObjectHandle fields = QPDFObjectHandle::newArray();
    for (const Spec &s : specs) {
        QPDFObjectHandle aa = QPDFObjectHandle::newDictionary();
        if (s.keystroke) aa.replaceKey("/K", js(s.keystroke));
        if (s.format) aa.replaceKey("/F", js(s.format));
        if (s.validate) aa.replaceKey("/V", js(s.validate));
        QPDFObjectHandle field = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Tx")}, {"/T", str(s.name)},
            {"/Rect", rect(150, s.y, 350, s.y + 20)}, {"/DA", str("/Helv 12 Tf 0 g")}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
        }));
        if (aa.getKeys().size()) field.replaceKey("/AA", aa);
        if (s.required) field.replaceKey("/Ff", QPDFObjectHandle::newInteger(2));
        fields.appendItem(field);
    }
    page.replaceKey("/Annots", fields);
    QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
    pdf.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({{"/Fields", fields}, {"/DR", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}})}})}, {"/DA", str("/Helv 0 Tf 0 g")}}));
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

// The text drawn in a field's appearance (what every reader shows), from saved bytes.
inline QByteArray appearanceOf(const QByteArray &pdf, const std::string &fieldName)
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

// A form that works things out: "qty" and "price" make "subtotal" (simplified field
// notation, qty * price), and "subtotal" and "shipping" make "total" (the sum). Both
// are locked and shown as money. "total" comes first on the page, but the form's
// calculation order (/CO) puts "subtotal" first, as it must be. "line.1" and "line.2"
// make "lines" (the sum of the group "line"); "custom" is worked out by the form's own
// JavaScript, which Kachet doesn't run.
inline QByteArray makeCalculationPdf()
{
    QPDF pdf;
    pdf.emptyPDF();
    auto name = [](const char *n) { return QPDFObjectHandle::newName(n); };
    auto str = [](const char *s) { return QPDFObjectHandle::newUnicodeString(s); };
    auto rect = [](double a, double b, double c, double d) { return QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(a, b, c, d)); };
    auto js = [&](const char *script) { return QPDFObjectHandle::newDictionary({{"/S", name("/JavaScript")}, {"/JS", str(script)}}); };
    QPDFObjectHandle helv = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/Helvetica")}, {"/Encoding", name("/WinAnsiEncoding")}}));
    QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Page")}, {"/MediaBox", rect(0, 0, 612, 792)},
        {"/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}})}})},
    }));
    const char *money = "AFNumber_Format(2, 0, 0, 0, \"$\", true);";
    auto widget = [&](const char *t, double y, bool locked, const char *format, const char *calculate) {
        QPDFObjectHandle f = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Tx")}, {"/T", str(t)},
            {"/Rect", rect(150, y, 350, y + 20)}, {"/DA", str("/Helv 12 Tf 0 g")}, {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
        }));
        QPDFObjectHandle aa = QPDFObjectHandle::newDictionary();
        if (format) aa.replaceKey("/F", js(format));
        if (calculate) aa.replaceKey("/C", js(calculate));
        if (aa.getKeys().size()) f.replaceKey("/AA", aa);
        if (locked) f.replaceKey("/Ff", QPDFObjectHandle::newInteger(1));
        return f;
    };
    QPDFObjectHandle total = widget("total", 700, true, money, "AFSimple_Calculate(\"SUM\", new Array (\"subtotal\", \"shipping\"));");
    QPDFObjectHandle qty = widget("qty", 650, false, nullptr, nullptr);
    QPDFObjectHandle price = widget("price", 600, false, money, nullptr);
    QPDFObjectHandle subtotal = widget("subtotal", 550, true, money,
                                       "/** BVCALC qty * price EVCALC **/ event.value = AFMakeNumber(getField(\"qty\").value) * AFMakeNumber(getField(\"price\").value)");
    QPDFObjectHandle shipping = widget("shipping", 500, false, money, nullptr);
    QPDFObjectHandle lines = widget("lines", 450, true, nullptr, "AFSimple_Calculate(\"SUM\", new Array (\"line\"));");
    QPDFObjectHandle custom = widget("custom", 400, true, nullptr, "event.value = this.getField(\"qty\").value * 2;");
    // The group "line": a parent field with two widgets, "line.1" and "line.2".
    QPDFObjectHandle line = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/FT", name("/Tx")}, {"/T", str("line")}}));
    QPDFObjectHandle line1 = widget("1", 350, false, nullptr, nullptr);
    QPDFObjectHandle line2 = widget("2", 300, false, nullptr, nullptr);
    for (QPDFObjectHandle kid : {line1, line2}) {
        kid.removeKey("/FT");
        kid.replaceKey("/Parent", line);
    }
    line.replaceKey("/Kids", QPDFObjectHandle::newArray({line1, line2}));
    custom.replaceKey("/V", str("kept"));
    page.replaceKey("/Annots", QPDFObjectHandle::newArray({total, qty, price, subtotal, shipping, lines, custom, line1, line2}));
    QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
    pdf.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({
        {"/Fields", QPDFObjectHandle::newArray({total, qty, price, subtotal, shipping, lines, custom, line})},
        {"/CO", QPDFObjectHandle::newArray({subtotal, total, lines, custom})},
        {"/DR", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/Helv", helv}})}})}, {"/DA", str("/Helv 0 Tf 0 g")},
    }));
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}
