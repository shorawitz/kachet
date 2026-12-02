// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// What Kachet needs to know about a file before the user starts adding to it.
struct PdfInfo {
    bool valid = false;
    QString error;
    int pageCount = 0;
    // The PDF has real fill-in fields (AcroForm). Kachet still works, but the fields
    // themselves are the better place for typed answers.
    bool hasFormFields = false;
    // Fill-in fields (not signature fields), and how many of them their maker locked
    // (read-only): those can't be changed, only written on top of.
    int fillInFields = 0;
    int lockedFields = 0;
    // The PDF is digitally signed. What Kachet saves goes after the signed bytes, so the
    // signatures stay valid for what they signed; what it added can't be lifted off again.
    bool hasDigitalSignatures = false;
    // Signature fields waiting for a digital signature.
    int emptySignatureFields = 0;
    // The full names of the fields their maker marked required (and didn't lock).
    QStringList requiredFields;
    // The order the form works out its calculated fields in (/CO), as full names.
    QStringList calculationOrder;
};

PdfInfo inspectPdf(const QByteArray &pdf);
