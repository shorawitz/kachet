// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QList>
#include <QRectF>
#include <QString>

// Certificate-based (cryptographic) signing and checking of PDFs, through Poppler: the
// kind of signature Acrobat and Okular show as valid or broken, not a picture.
// Certificates come from both stores Poppler can use: NSS (the store Okular and Firefox
// use) and GnuPG (gpgsm).
namespace DigitalSigning
{
enum class Store { NSS, GnuPG };

struct Certificate {
    Store store = Store::NSS;
    QString id; // the store's nickname or fingerprint
    QString name;
    QString email;
    QString organisation;
    QDateTime validUntil;
    bool selfSigned = false; // reported by the NSS store only
    QString label() const; // "Name <email>"
};

// Where the NSS store is; empty for the default (~/.pki/nssdb). Poppler only accepts
// this before its first signature operation, so call it at startup.
void setNssDirectory(const QString &directory);

QList<Certificate> certificates();

struct Request {
    Certificate certificate;
    QString password; // for NSS stores that have one; GnuPG asks through its own dialog
    // Either an empty signature field of the form, by its full name...
    QString field;
    // ...or a new box: page (0-based), box in points on the page as shown, page size.
    int page = 0;
    QRectF box;
    QSizeF pageSize;
    QString reason;
    QString location;
    QImage appearance; // what the box shows (see appearance()); empty: Poppler's own
};

struct Result {
    bool ok = false;
    QString error;
};

// Signs `pdf` into a new file at `outputPath` (the signature covers that file exactly).
Result sign(const QByteArray &pdf, const QString &outputPath, const Request &request);

// The picture for the box: the handwritten signature (or the signer's name) on the left,
// "Digitally signed by … / Date / Reason / Location" on the right. `box` in points.
QImage appearance(const QImage &handwritten, const QString &signer, const QDateTime &when, const QString &reason, const QString &location, const QSizeF &box);

struct Signature {
    QString field;
    int page = -1;
    QString signer;
    QDateTime signedAt;
    bool valid = false;          // checked: the signed bytes are unchanged
    bool changed = false;        // checked: the signed bytes were changed
                                 // (neither: it couldn't be checked here)
    bool wholeDocument = false;  // nothing was added to the file after signing
    bool trusted = false;        // the certificate is one this computer trusts
};
QList<Signature> verify(const QByteArray &pdf);

// A self-signed certificate in GnuPG (gpgsm) for signing on this computer, trusted here.
// With `passphrase`, gpgsm asks for one through its own dialog to protect the key.
struct NewCertificate {
    QString name;
    QString email;
    QString organisation;
    bool passphrase = true;
};
Result createPersonalCertificate(const NewCertificate &certificate);
}
