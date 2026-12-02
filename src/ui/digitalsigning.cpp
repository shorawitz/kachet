// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "digitalsigning.h"

#include <KLocalizedString>

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QPainter>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTextStream>

#include <optional>

#include <poppler-converter.h>
#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace DigitalSigning
{
namespace
{
Poppler::CryptoSignBackend backendOf(Store store)
{
    return store == Store::NSS ? Poppler::CryptoSignBackend::NSS : Poppler::CryptoSignBackend::GPG;
}

// gpgsm leaves the top certificate of the chain out of a signature by default, and a
// personal certificate is its own top: without it, readers that don't have the
// certificate (Okular, Acrobat, anyone the file is sent to) can't check the signature
// at all. Asks gpgsm to include every certificate. It's gpgsm's own setting
// (gpgsm.conf), changed through gpgconf; only signatures get bigger, by about a kilobyte.
void includeCertificatesInSignatures()
{
    const QString gpgconf = QStandardPaths::findExecutable(u"gpgconf"_s);
    if (gpgconf.isEmpty())
        return;
    QProcess list;
    list.start(gpgconf, {u"--list-options"_s, u"gpgsm"_s});
    if (!list.waitForFinished(10000))
        return;
    for (const QByteArray &line : list.readAllStandardOutput().split('\n')) {
        // name:flags:level:description:type:alt-type:argname:default:argdef:value
        const QList<QByteArray> fields = line.split(':');
        if (fields.value(0) == "include-certs" && fields.value(9) == "-1")
            return; // already set
    }
    QProcess change;
    change.start(gpgconf, {u"--change-options"_s, u"gpgsm"_s});
    change.write("include-certs:0:-1\n");
    change.closeWriteChannel();
    change.waitForFinished(10000);
}

// The converter and the form field report results with two enums whose values are in a
// different order: map by name, never by number.
Poppler::FormFieldSignature::SigningResult fromConverter(Poppler::PDFConverter::SigningResult r)
{
    using C = Poppler::PDFConverter;
    using F = Poppler::FormFieldSignature;
    switch (r) {
    case C::SigningSuccess:
        return F::SigningSuccess;
    case C::FieldAlreadySigned:
        return F::FieldAlreadySigned;
    case C::InternalError:
        return F::InternalError;
    case C::KeyMissing:
        return F::KeyMissing;
    case C::WriteFailed:
        return F::WriteFailed;
    case C::UserCancelled:
        return F::UserCancelled;
    case C::BadPassphrase:
        return F::BadPassphrase;
    case C::GenericSigningError:
        break;
    }
    return F::GenericSigningError;
}

QString gnupgHome()
{
    const QByteArray env = qgetenv("GNUPGHOME");
    return env.isEmpty() ? QDir::homePath() + u"/.gnupg"_s : QString::fromLocal8Bit(env);
}

// gpgsm with the given arguments and input; returns its output, or an error.
std::pair<bool, QByteArray> gpgsm(const QStringList &arguments, const QByteArray &input, QString *error)
{
    const QString program = QStandardPaths::findExecutable(u"gpgsm"_s);
    if (program.isEmpty()) {
        *error = i18n("GnuPG's gpgsm isn't installed (package gpgsm).");
        return {false, {}};
    }
    QProcess p;
    p.start(program, arguments);
    p.write(input);
    p.closeWriteChannel();
    // Key generation can wait on the passphrase dialog: give the user time.
    if (!p.waitForFinished(10 * 60 * 1000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        *error = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
        if (error->isEmpty())
            *error = i18n("gpgsm failed.");
        return {false, {}};
    }
    return {true, p.readAllStandardOutput()};
}
} // namespace

QString Certificate::label() const
{
    return email.isEmpty() ? name : u"%1 <%2>"_s.arg(name, email);
}

void setNssDirectory(const QString &directory)
{
    if (!directory.isEmpty())
        Poppler::setNSSDir(directory);
}

QList<Certificate> certificates()
{
    QList<Certificate> list;
    for (const Poppler::CryptoSignBackend backend : Poppler::availableCryptoSignBackends()) {
        if (!Poppler::setActiveCryptoSignBackend(backend))
            continue;
        for (const Poppler::CertificateInfo &info : Poppler::getAvailableSigningCertificates()) {
            Certificate c;
            c.store = backend == Poppler::CryptoSignBackend::NSS ? Store::NSS : Store::GnuPG;
            c.id = info.nickName();
            c.name = info.subjectInfo(Poppler::CertificateInfo::CommonName);
            // GnuPG gives "<name@example.com>", NSS the bare address.
            c.email = info.subjectInfo(Poppler::CertificateInfo::EmailAddress).trimmed();
            if (c.email.startsWith(u'<') && c.email.endsWith(u'>'))
                c.email = c.email.mid(1, c.email.size() - 2);
            c.organisation = info.subjectInfo(Poppler::CertificateInfo::Organization);
            c.validUntil = info.validityEnd();
            c.selfSigned = info.isSelfSigned();
            if (c.name.isEmpty())
                c.name = c.id;
            list.append(c);
        }
    }
    return list;
}

QImage appearance(const QImage &handwritten, const QString &signer, const QDateTime &when, const QString &reason, const QString &location, const QSizeF &box)
{
    const qreal scale = 250.0 / 72; // 250 dpi: sharp in print, small in the file
    QImage out(qRound(box.width() * scale), qRound(box.height() * scale), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    p.scale(scale, scale);

    const qreal split = box.width() * 0.58;
    const QRectF left(2, 2, split - 6, box.height() - 4);
    if (!handwritten.isNull()) {
        const QSizeF fit = QSizeF(handwritten.size()).scaled(left.size(), Qt::KeepAspectRatio);
        p.drawImage(QRectF(left.center() - QPointF(fit.width() / 2, fit.height() / 2), fit), handwritten);
    } else {
        // No handwriting: the signer's name, large.
        QFont f(u"Nimbus Sans"_s);
        f.setPixelSize(std::max(6, int(left.height() * 0.32)));
        p.setFont(f);
        p.setPen(QColor(0x1a, 0x3d, 0x9c));
        p.drawText(left, Qt::AlignCenter | Qt::TextWordWrap, signer);
    }
    p.setPen(QPen(QColor(0x1a, 0x3d, 0x9c), 0.6));
    p.drawLine(QPointF(split, 4), QPointF(split, box.height() - 4));

    QStringList lines{i18n("Digitally signed by"), signer, QLocale().toString(when, u"yyyy-MM-dd HH:mm"_s)};
    if (!reason.isEmpty())
        lines << i18n("Reason: %1", reason);
    if (!location.isEmpty())
        lines << i18n("Location: %1", location);
    QFont f(u"Nimbus Sans"_s);
    f.setPixelSize(std::clamp(int(box.height() / (lines.size() + 1.5)), 4, 8));
    p.setFont(f);
    p.setPen(QColor(0x23, 0x26, 0x29));
    p.drawText(QRectF(split + 4, 2, box.width() - split - 5, box.height() - 4), Qt::AlignVCenter | Qt::TextWordWrap, lines.join(u'\n'));
    p.end();
    return out;
}

Result sign(const QByteArray &pdf, const QString &outputPath, const Request &request)
{
    Result result;
    if (request.certificate.store == Store::GnuPG)
        includeCertificatesInSignatures();
    if (!Poppler::setActiveCryptoSignBackend(backendOf(request.certificate.store))) {
        result.error = i18n("This computer can't sign with that kind of certificate.");
        return result;
    }
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
    if (!doc || doc->isLocked()) {
        result.error = i18n("The document could not be read for signing.");
        return result;
    }

    Poppler::PDFConverter::NewSignatureData data;
    data.setCertNickname(request.certificate.id);
    if (!request.password.isEmpty())
        data.setPassword(request.password);
    data.setReason(request.reason);
    data.setLocation(request.location);
    data.setFieldPartialName(u"KachetSignature"_s);
    // Kachet draws the box itself; Poppler adds no text or border of its own. (Poppler
    // refuses an empty text, so a single space.)
    QTemporaryFile picture(QDir::tempPath() + u"/kachet-signature-XXXXXX.png"_s);
    if (!request.appearance.isNull()) {
        if (!picture.open() || !request.appearance.save(&picture, "PNG")) {
            result.error = i18n("Could not prepare the signature's picture.");
            return result;
        }
        picture.close();
        data.setImagePath(picture.fileName());
        data.setSignatureText(u" "_s);
        data.setSignatureLeftText(QString());
        data.setBorderWidth(0);
        data.setBackgroundColor(QColor(255, 255, 255, 0));
    } else {
        data.setSignatureText(i18n("Digitally signed by %1", request.certificate.name));
    }

    Poppler::FormFieldSignature::SigningResult outcome = Poppler::FormFieldSignature::GenericSigningError;
    QString details;
    if (!request.field.isEmpty()) {
        // An empty signature field of the form: sign that one.
        bool found = false;
        for (int i = 0; i < doc->numPages() && !found; ++i) {
            for (const std::unique_ptr<Poppler::FormField> &field : doc->page(i)->formFields()) {
                if (field->type() != Poppler::FormField::FormSignature || field->fullyQualifiedName() != request.field)
                    continue;
                auto *signature = static_cast<Poppler::FormFieldSignature *>(field.get());
                if (signature->signatureType() != Poppler::FormFieldSignature::UnsignedSignature) {
                    result.error = i18n("That signature field is already signed.");
                    return result;
                }
                outcome = signature->sign(outputPath, data);
                details = signature->lastSigningErrorDetails().data.toString();
                found = true;
                break;
            }
        }
        if (!found) {
            result.error = i18n("The signature field “%1” wasn't found.", request.field);
            return result;
        }
    } else {
        data.setPage(request.page);
        // Poppler wants the box as a fraction of the page, measured from the top left.
        data.setBoundingRectangle(QRectF(request.box.x() / request.pageSize.width(), request.box.y() / request.pageSize.height(),
                                         request.box.width() / request.pageSize.width(), request.box.height() / request.pageSize.height()));
        std::unique_ptr<Poppler::PDFConverter> converter = doc->pdfConverter();
        converter->setOutputFileName(outputPath);
        outcome = converter->sign(data) ? Poppler::FormFieldSignature::SigningSuccess : fromConverter(converter->lastSigningResult());
        details = converter->lastSigningErrorDetails().data.toString();
    }

    switch (outcome) {
    case Poppler::FormFieldSignature::SigningSuccess:
        result.ok = true;
        break;
    case Poppler::FormFieldSignature::UserCancelled:
        result.error = i18n("Signing was cancelled.");
        break;
    case Poppler::FormFieldSignature::BadPassphrase:
        result.error = i18n("The password or passphrase wasn't right.");
        break;
    case Poppler::FormFieldSignature::KeyMissing:
        result.error = i18n("The certificate's private key wasn't found.");
        break;
    case Poppler::FormFieldSignature::WriteFailed:
        result.error = i18n("The signed file could not be written.");
        break;
    default:
        result.error = details.isEmpty() ? i18n("Signing failed.") : i18n("Signing failed: %1", details);
        break;
    }
    return result;
}

QList<Signature> verify(const QByteArray &pdf)
{
    // Each of Poppler's stores knows different certificates (NSS: Firefox's and Okular's;
    // GnuPG: gpgsm's), so a signature is checked with each, and the best answer kept: one
    // store may lack the certificate that another has.
    QList<Signature> list;
    const std::optional<Poppler::CryptoSignBackend> active = Poppler::activeCryptoSignBackend();
    const auto rank = [](const Signature &s) {
        return (s.valid ? 4 : 0) + (s.trusted ? 2 : 0) + (s.changed ? 1 : 0); // changed: a sure answer
    };
    for (const Poppler::CryptoSignBackend backend : Poppler::availableCryptoSignBackends()) {
        if (!Poppler::setActiveCryptoSignBackend(backend))
            continue;
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
        if (!doc || doc->isLocked())
            break;
        int n = 0;
        for (int i = 0; i < doc->numPages(); ++i) {
            for (const std::unique_ptr<Poppler::FormField> &field : doc->page(i)->formFields()) {
                if (field->type() != Poppler::FormField::FormSignature)
                    continue;
                auto *signature = static_cast<Poppler::FormFieldSignature *>(field.get());
                if (signature->signatureType() == Poppler::FormFieldSignature::UnsignedSignature)
                    continue;
                const auto options = Poppler::FormFieldSignature::ValidateOptions(Poppler::FormFieldSignature::ValidateVerifyCertificate
                                                                                  | Poppler::FormFieldSignature::ValidateWithoutOCSPRevocationCheck);
                const auto [info, pending] = signature->validateAsync(options);
                Signature s;
                s.field = field->fullyQualifiedName();
                s.page = i;
                s.signer = info.signerName();
                s.signedAt = QDateTime::fromSecsSinceEpoch(info.signingTime());
                s.valid = info.signatureStatus() == Poppler::SignatureValidationInfo::SignatureValid;
                s.changed = info.signatureStatus() == Poppler::SignatureValidationInfo::SignatureDigestMismatch;
                s.wholeDocument = info.signsTotalDocument();
                s.trusted = s.valid && signature->validateResult() == Poppler::SignatureValidationInfo::CertificateTrusted; // waits for the check
                if (n >= list.size())
                    list.append(s);
                else if (rank(s) > rank(list.at(n)))
                    list[n] = s;
                ++n;
            }
        }
    }
    if (active)
        Poppler::setActiveCryptoSignBackend(*active);
    return list;
}

Result createPersonalCertificate(const NewCertificate &certificate)
{
    Result result;
    QString dn = u"CN=%1"_s.arg(QString(certificate.name).replace(u',', u' '));
    if (!certificate.organisation.isEmpty())
        dn += u",O=%1"_s.arg(QString(certificate.organisation).replace(u',', u' '));
    QByteArray parameters = "Key-Type: RSA\nKey-Length: 3072\nKey-Usage: sign\nSerial: random\nHash-Algo: SHA256\n";
    parameters += "Name-DN: " + dn.toUtf8() + '\n';
    if (!certificate.email.isEmpty())
        parameters += "Name-Email: " + certificate.email.toUtf8() + '\n';
    parameters += "Not-After: " + QDate::currentDate().addYears(5).toString(Qt::ISODate).toUtf8() + '\n';
    parameters += "%commit\n";

    QDir().mkpath(gnupgHome());
    // The settings go in a file: standard input carries the passphrase. Without one,
    // gpgsm takes an empty passphrase on standard input ("loopback") and leaves the key
    // unprotected, with no dialog at all. (gpgsm ignores the %no-protection setting.)
    QTemporaryFile settings(QDir::tempPath() + u"/kachet-certificate-XXXXXX"_s);
    if (!settings.open() || settings.write(parameters) != parameters.size() || !settings.flush()) {
        result.error = i18n("Could not prepare the certificate's settings.");
        return result;
    }
    QStringList generate{u"--batch"_s};
    if (!certificate.passphrase)
        generate << u"--pinentry-mode"_s << u"loopback"_s << u"--passphrase-fd"_s << u"0"_s;
    generate << u"--gen-key"_s << settings.fileName();
    const auto [made, pem] = gpgsm(generate, QByteArray(), &result.error);
    if (!made)
        return result;
    const auto [imported, unused] = gpgsm({u"--batch"_s, u"--import"_s}, pem, &result.error);
    Q_UNUSED(unused)
    if (!imported)
        return result;
    // Trust it on this computer (it is its own issuer), so Kachet and Okular show the
    // signatures made with it as trusted here.
    const auto [listed, colons] = gpgsm({u"--batch"_s, u"--with-colons"_s, u"--list-secret-keys"_s, certificate.email.isEmpty() ? certificate.name : certificate.email},
                                        {}, &result.error);
    QString fingerprint;
    if (listed)
        for (const QByteArray &line : colons.split('\n'))
            if (line.startsWith("fpr:"))
                fingerprint = QString::fromLatin1(line.split(':').value(9));
    if (!fingerprint.isEmpty()) {
        QFile trust(gnupgHome() + u"/trustlist.txt"_s);
        if (trust.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream(&trust) << u"# Kachet personal signing certificate: %1\n%2 S relax\n"_s.arg(dn, fingerprint);
        }
    }
    result.error.clear();
    result.ok = true;
    return result;
}
}
