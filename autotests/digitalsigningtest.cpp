// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Signs and checks real signatures with a personal certificate made for the test in a
// throwaway GnuPG home (GNUPGHOME), so the user's own keys are never touched.

#include "digitalsigning.h"
#include "formfixture.h"
#include "overlaywriter.h"
#include "quietgnupg.h"
#include "pdfinspector.h"

#include <KLocalizedString>

#include <QBuffer>
#include <QFile>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
QByteArray letter()
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setResolution(72);
    QPainter p(&writer);
    p.drawText(QPointF(72, 72), u"Agreement"_s);
    p.drawLine(QPointF(72, 650), QPointF(300, 650));
    p.end();
    return bytes;
}

QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

int ink(const QImage &img, const QRect &r)
{
    int n = 0;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            n += qGray(img.pixel(x, y)) < 120;
    return n;
}
} // namespace

class DigitalSigningTest : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_home{QDir::tempPath() + u"/kachet-gnupg-XXXXXX"_s};
    QTemporaryDir m_out;
    DigitalSigning::Certificate m_cert;

private Q_SLOTS:
    void initTestCase()
    {
        // Before anything touches GnuPG or Poppler's signing.
        QVERIFY(m_home.isValid());
        useQuietGnupgHome(m_home.path()); // never a dialog on the user's screen
        KLocalizedString::setApplicationDomain("kachet");
        if (QStandardPaths::findExecutable(u"gpgsm"_s).isEmpty())
            QSKIP("gpgsm is not installed");

        const DigitalSigning::Result made = DigitalSigning::createPersonalCertificate({u"Kachet Test Signer"_s, u"signer@example.invalid"_s, u"Kachet"_s, false});
        QVERIFY2(made.ok, qPrintable(made.error));
        for (const DigitalSigning::Certificate &c : DigitalSigning::certificates())
            if (c.store == DigitalSigning::Store::GnuPG && c.name == u"Kachet Test Signer"_s)
                m_cert = c;
        QVERIFY2(!m_cert.id.isEmpty(), "the new certificate should be listed");
        // (Poppler's GnuPG store doesn't report whether a certificate is self-signed; NSS does.)
        QCOMPARE(m_cert.email, u"signer@example.invalid"_s);
        QVERIFY(m_cert.validUntil.date() > QDate::currentDate().addYears(4));
        QCOMPARE(m_cert.label(), u"Kachet Test Signer <signer@example.invalid>"_s);
    }

    void cleanupTestCase()
    {
        stopQuietGnupgHome(m_home.path());
    }

    void signInANewBox()
    {
        const QByteArray pdf = letter();
        QCOMPARE(inspectPdf(pdf).hasDigitalSignatures, false);

        QImage handwritten(600, 200, QImage::Format_ARGB32);
        handwritten.fill(Qt::transparent);
        QPainter(&handwritten).fillRect(30, 80, 540, 24, QColor(0x1a, 0x3d, 0x9c));
        DigitalSigning::Request request;
        request.certificate = m_cert;
        request.page = 0;
        request.box = QRectF(72, 655, 198, 58);
        request.pageSize = QSizeF(612, 792);
        request.reason = u"I agree"_s;
        request.location = u"Home"_s;
        request.appearance = DigitalSigning::appearance(handwritten, m_cert.name, QDateTime::currentDateTime(), request.reason, request.location, request.box.size());
        const QString out = m_out.filePath(u"signed.pdf"_s);
        const DigitalSigning::Result r = DigitalSigning::sign(pdf, out, request);
        QVERIFY2(r.ok, qPrintable(r.error));

        const QByteArray signedPdf = read(out);
        QVERIFY(signedPdf.startsWith(pdf.left(pdf.size() - 64))); // signing appends: the original bytes stay
        QCOMPARE(inspectPdf(signedPdf).hasDigitalSignatures, true);
        const QList<DigitalSigning::Signature> found = DigitalSigning::verify(signedPdf);
        QCOMPARE(found.size(), 1);
        QVERIFY(found.at(0).valid);
        QVERIFY(found.at(0).wholeDocument);
        QVERIFY(found.at(0).trusted); // trusted on this computer, which made it
        QVERIFY(found.at(0).signer.contains(u"Kachet Test Signer"_s));
        QCOMPARE(found.at(0).page, 0);
        QVERIFY(qAbs(found.at(0).signedAt.secsTo(QDateTime::currentDateTime())) < 120);

        // The box shows the handwriting (left) and the note (right), where it was put.
        const QImage page = Poppler::Document::loadFromData(signedPdf)->page(0)->renderToImage(72, 72);
        QVERIFY(ink(page, QRect(80, 675, 90, 15)) > 200);
        QVERIFY(ink(page, QRect(190, 660, 75, 45)) > 20);
        QCOMPARE(ink(page, QRect(300, 400, 200, 100)), 0);
    }

    void otherReadersCanCheckIt()
    {
        // Okular, and Poppler on a fresh start, check with NSS rather than GnuPG. NSS
        // doesn't have the signer's certificate, so the signature has to carry it.
        if (!Poppler::availableCryptoSignBackends().contains(Poppler::CryptoSignBackend::NSS))
            QSKIP("Poppler has no NSS backend");
        DigitalSigning::Request request;
        request.certificate = m_cert;
        request.box = QRectF(72, 655, 198, 58);
        request.pageSize = QSizeF(612, 792);
        const QString out = m_out.filePath(u"for-others.pdf"_s);
        const DigitalSigning::Result r = DigitalSigning::sign(letter(), out, request);
        QVERIFY2(r.ok, qPrintable(r.error));

        QVERIFY(Poppler::setActiveCryptoSignBackend(Poppler::CryptoSignBackend::NSS));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(read(out));
        Poppler::FormFieldSignature *signature = nullptr;
        std::vector<std::unique_ptr<Poppler::FormField>> fields = doc->page(0)->formFields();
        for (const std::unique_ptr<Poppler::FormField> &f : fields)
            if (f->type() == Poppler::FormField::FormSignature)
                signature = static_cast<Poppler::FormFieldSignature *>(f.get());
        QVERIFY(signature);
        const auto [info, pending] = signature->validateAsync(Poppler::FormFieldSignature::ValidateWithoutOCSPRevocationCheck);
        QCOMPARE(info.signatureStatus(), Poppler::SignatureValidationInfo::SignatureValid);
        QVERIFY2(info.signerName().contains(u"Kachet Test Signer"_s), qPrintable(info.signerName()));

        // Signing told gpgsm to include the certificate (its own setting, through gpgconf).
        QProcess gpgconf;
        gpgconf.start(u"gpgconf"_s, {u"--list-options"_s, u"gpgsm"_s});
        QVERIFY(gpgconf.waitForFinished());
        QVERIFY(gpgconf.readAllStandardOutput().contains("\ninclude-certs:"));
        QFile conf(m_home.filePath(u"gpgsm.conf"_s));
        QVERIFY(conf.open(QIODevice::ReadOnly));
        QVERIFY(conf.readAll().contains("include-certs -1"));

        // And Kachet says so whichever backend happens to be active.
        const QList<DigitalSigning::Signature> found = DigitalSigning::verify(read(out));
        QCOMPARE(found.size(), 1);
        QVERIFY(found.at(0).valid);
        QVERIFY(!found.at(0).changed);
        QCOMPARE(Poppler::activeCryptoSignBackend(), std::optional(Poppler::CryptoSignBackend::NSS)); // left as it was

        // A signature that can't be read is "couldn't be checked", not "changed".
        QByteArray damaged = read(out);
        const qsizetype contents = damaged.lastIndexOf("/Contents <");
        QVERIFY(contents > 0);
        qsizetype end = damaged.indexOf('>', contents + 11); // the signature value is last, then zero padding
        while (damaged.at(end - 1) == '0')
            --end;
        for (qsizetype i = end - 60; i < end - 20; ++i)
            damaged[i] = damaged.at(i) == 'f' ? 'e' : 'f'; // in the signature itself, outside the signed bytes
        const QList<DigitalSigning::Signature> unreadable = DigitalSigning::verify(damaged);
        QCOMPARE(unreadable.size(), 1);
        QVERIFY(!unreadable.at(0).valid);
        QVERIFY(!unreadable.at(0).changed);
    }

    void signAnEmptySignatureField()
    {
        const QByteArray form = makeFormPdf(0, true);
        const PdfInfo before = inspectPdf(form);
        QCOMPARE(before.hasDigitalSignatures, false); // an empty field isn't a signature
        QCOMPARE(before.emptySignatureFields, 1);

        DigitalSigning::Request request;
        request.certificate = m_cert;
        request.field = u"signature"_s;
        request.appearance = DigitalSigning::appearance({}, m_cert.name, QDateTime::currentDateTime(), {}, {}, QSizeF(200, 50));
        const QString out = m_out.filePath(u"form-signed.pdf"_s);
        const DigitalSigning::Result r = DigitalSigning::sign(form, out, request);
        QVERIFY2(r.ok, qPrintable(r.error));
        const QList<DigitalSigning::Signature> found = DigitalSigning::verify(read(out));
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.at(0).field, u"signature"_s);
        QVERIFY(found.at(0).valid && found.at(0).wholeDocument);
        QCOMPARE(inspectPdf(read(out)).emptySignatureFields, 0);

        // Signing it again: refused.
        request.field = u"signature"_s;
        const DigitalSigning::Result again = DigitalSigning::sign(read(out), m_out.filePath(u"twice.pdf"_s), request);
        QVERIFY(!again.ok);
        QVERIFY(!again.error.isEmpty());
    }

    void changesAfterSigningShow()
    {
        DigitalSigning::Request request;
        request.certificate = m_cert;
        request.box = QRectF(72, 655, 198, 58);
        request.pageSize = QSizeF(612, 792);
        const QString out = m_out.filePath(u"to-tamper.pdf"_s);
        QVERIFY(DigitalSigning::sign(letter(), out, request).ok);
        const QByteArray good = read(out);

        // A byte inside what was signed changed: the signature is broken.
        QByteArray changed = good;
        QVERIFY(changed.startsWith("%PDF-"));
        changed[7] = changed[7] == '4' ? '3' : '4'; // the version digit: signed, still readable
        const auto broken = DigitalSigning::verify(changed);
        QCOMPARE(broken.size(), 1);
        QVERIFY(!broken.at(0).valid);

        // Something added after signing: the signature still checks out, but no longer
        // covers the whole file.
        const QByteArray appended = good + "\n% added later\n";
        const auto added = DigitalSigning::verify(appended);
        QCOMPARE(added.size(), 1);
        QVERIFY(added.at(0).valid);
        QVERIFY(!added.at(0).wholeDocument);
    }

    void addingToASignedCopyKeepsTheSignature()
    {
        DigitalSigning::Request request;
        request.certificate = m_cert;
        request.box = QRectF(72, 655, 198, 58);
        request.pageSize = QSizeF(612, 792);
        const QString out = m_out.filePath(u"signed-then-added.pdf"_s);
        QVERIFY(DigitalSigning::sign(letter(), out, request).ok);
        const QByteArray signedPdf = read(out);

        // Text added after signing goes after the signed bytes.
        Overlay note;
        note.kind = Overlay::Kind::Text;
        note.text = u"Received 2026-12-02"_s;
        note.rect = QRectF(72, 100, 160, 14);
        const OverlayWriter::Result r = OverlayWriter::write(signedPdf, {note});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.incremental);
        QVERIFY(r.pdf.startsWith(signedPdf));

        const auto found = DigitalSigning::verify(r.pdf);
        QCOMPARE(found.size(), 1);
        QVERIFY(found.at(0).valid); // what was signed is unchanged
        QVERIFY(!found.at(0).changed);
        QVERIFY(!found.at(0).wholeDocument); // and the note came after
    }

    void aSecondSignatureKeepsTheFirst()
    {
        DigitalSigning::Request first;
        first.certificate = m_cert;
        first.box = QRectF(72, 655, 198, 58);
        first.pageSize = QSizeF(612, 792);
        const QString once = m_out.filePath(u"signed-once.pdf"_s);
        QVERIFY(DigitalSigning::sign(letter(), once, first).ok);

        // The second signer's copy as Kachet makes it: their text added, then signed.
        Overlay date;
        date.kind = Overlay::Kind::Text;
        date.text = u"Approved"_s;
        date.rect = QRectF(320, 640, 100, 14);
        const OverlayWriter::Result added = OverlayWriter::write(read(once), {date});
        QVERIFY(added.incremental);
        DigitalSigning::Request second = first;
        second.box = QRectF(320, 655, 198, 58);
        const QString twice = m_out.filePath(u"signed-twice.pdf"_s);
        const DigitalSigning::Result r = DigitalSigning::sign(added.pdf, twice, second);
        QVERIFY2(r.ok, qPrintable(r.error));

        const auto found = DigitalSigning::verify(read(twice));
        QCOMPARE(found.size(), 2);
        int whole = 0;
        for (const DigitalSigning::Signature &s : found) {
            QVERIFY2(s.valid, qPrintable(s.field));
            whole += s.wholeDocument;
        }
        QCOMPARE(whole, 1); // the second covers everything, the first what came before it
    }

    void cannotWriteIsAnError()
    {
        DigitalSigning::Request request;
        request.certificate = m_cert;
        request.box = QRectF(72, 655, 198, 58);
        request.pageSize = QSizeF(612, 792);
        const DigitalSigning::Result r = DigitalSigning::sign(letter(), u"/nonexistent-dir/signed.pdf"_s, request);
        QVERIFY(!r.ok);
        QVERIFY(!r.error.isEmpty());
    }
};

QTEST_MAIN(DigitalSigningTest)
#include "digitalsigningtest.moc"
