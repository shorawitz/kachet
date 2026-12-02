// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "overlay.h"

#include <QByteArray>
#include <QList>
#include <QString>

// Writes overlays into a PDF as ordinary page content: text as text in a built-in font,
// images as one compressed image object each, reused wherever the same image is placed.
// The original pages are kept as they are (nothing is turned into a picture), so the file
// grows only by what was added. What's added goes after the original file's own bytes, as
// an incremental update, so digital signatures in it stay valid for what they signed.
class OverlayWriter
{
public:
    struct Result {
        bool ok = false;
        QString error;
        QByteArray pdf;
        // Saved as an update after the original's bytes. False when the original couldn't
        // be added to (encrypted or damaged) and was rewritten, which breaks signatures.
        bool incremental = false;
        // Characters a check mark's or cross's font can't show; they were written as '?'.
        // (Typed text in any alphabet is drawn with its characters embedded.)
        QString unsupportedCharacters;
    };

    static Result write(const QByteArray &originalPdf, const QList<Overlay> &overlays);

    // Text in the encoding Helvetica uses in every PDF reader (WinAnsi), '?' for the rest.
    static QByteArray encodeWinAnsi(const QString &text, QString *unsupported = nullptr);
    // Check marks and crosses in ZapfDingbats' built-in encoding, '?' for anything else.
    static QByteArray encodeDingbats(const QString &text, QString *unsupported = nullptr);
    // The other way, for reading back what Kachet wrote.
    static QString decodeWinAnsi(const QByteArray &bytes);
    static QString decodeDingbats(const QByteArray &bytes);
};
