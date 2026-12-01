// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QImage>
#include <QList>
#include <QString>

// The user's saved signatures (and initials), kept as small transparent PNGs in
// ~/.local/share/kachet/signatures so they are ready for any document.
class SignatureLibrary
{
public:
    struct Entry {
        QString name; // file name without .png
        QString path;
    };

    explicit SignatureLibrary(const QString &directory = defaultDirectory());

    static QString defaultDirectory();
    QString directory() const { return m_directory; }

    QList<Entry> entries() const;
    bool contains(const QString &name) const;
    // A name not in the library yet: `base`, then "base 2", "base 3", ...
    QString unusedName(const QString &base) const;

    // Cleans up a scan or photo and stores it. Returns the new entry's path, or empty on failure.
    QString import(const QImage &source, const QString &name);
    // Stores a signature drawn on a transparent background: trimmed and size-capped.
    QString store(const QImage &drawn, const QString &name);
    bool remove(const QString &name);

    // A scan or photo of a signature made ready to place: the paper turns transparent,
    // the ink keeps its color, the edges are trimmed and the size is capped, so the
    // image adds only a few kilobytes to a PDF.
    static QImage clean(const QImage &source, int maxWidth = 900);
    // Crops a transparent image to its ink (plus a little margin) and caps its width.
    static QImage trim(const QImage &transparent, int maxWidth = 900);

private:
    QString save(const QImage &image, const QString &name);

    QString m_directory;
};
