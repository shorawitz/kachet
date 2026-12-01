// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "signaturelibrary.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <algorithm>

SignatureLibrary::SignatureLibrary(const QString &directory)
    : m_directory(directory)
{
}

QString SignatureLibrary::defaultDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/signatures");
}

QList<SignatureLibrary::Entry> SignatureLibrary::entries() const
{
    QList<Entry> list;
    const QFileInfoList files = QDir(m_directory).entryInfoList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
    for (const QFileInfo &f : files)
        list.append({f.completeBaseName(), f.absoluteFilePath()});
    return list;
}

bool SignatureLibrary::contains(const QString &name) const
{
    for (const Entry &e : entries())
        if (e.name == name.trimmed())
            return true;
    return false;
}

QString SignatureLibrary::unusedName(const QString &base) const
{
    QString name = base;
    for (int n = 2; contains(name); ++n)
        name = base + QLatin1Char(' ') + QString::number(n);
    return name;
}

QString SignatureLibrary::import(const QImage &source, const QString &name)
{
    return save(clean(source), name);
}

bool SignatureLibrary::remove(const QString &name)
{
    return QFile::remove(m_directory + QLatin1Char('/') + name + QStringLiteral(".png"));
}

QImage SignatureLibrary::clean(const QImage &source, int maxWidth)
{
    if (source.isNull())
        return {};
    QImage img = source.convertToFormat(QImage::Format_ARGB32);

    // A picture that is already transparent (a signature exported as a PNG) has no paper
    // to take away: keep its ink as it is. Its see-through pixels can hold any colour,
    // often black, which would otherwise be mistaken for ink or paper.
    qsizetype seeThrough = 0;
    for (int y = 0; y < img.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            seeThrough += qAlpha(line[x]) < 250;
    }
    if (seeThrough * 50 >= qsizetype(img.width()) * img.height()) // 2% or more
        return trim(img, maxWidth);

    // Paper is the lightest part of the image; ink is anything clearly darker.
    // Light pixels fade out smoothly so the strokes keep soft, anti-aliased edges.
    int paper = 0;
    for (int y = 0; y < img.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            paper = std::max(paper, qGray(line[x]));
    }
    const int inkEdge = std::max(0, paper - 140); // fully opaque at or below this
    const int paperEdge = std::max(inkEdge + 1, paper - 40); // fully transparent at or above this

    for (int y = 0; y < img.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb p = line[x];
            const int g = qGray(p);
            int a = g <= inkEdge ? 255 : g >= paperEdge ? 0 : 255 * (paperEdge - g) / (paperEdge - inkEdge);
            a = a * qAlpha(p) / 255;
            line[x] = qRgba(qRed(p), qGreen(p), qBlue(p), a);
        }
    }
    return trim(img, maxWidth);
}

QImage SignatureLibrary::trim(const QImage &source, int maxWidth)
{
    const QImage img = source.convertToFormat(QImage::Format_ARGB32);
    int left = img.width(), top = img.height(), right = -1, bottom = -1;
    for (int y = 0; y < img.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(line[x]) > 24) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    }
    if (right < 0)
        return {}; // no ink found

    const int pad = 4;
    const QRect box = QRect(QPoint(left, top), QPoint(right, bottom)).adjusted(-pad, -pad, pad, pad).intersected(img.rect());
    QImage trimmed = img.copy(box);
    if (trimmed.width() > maxWidth)
        trimmed = trimmed.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    return trimmed;
}

QString SignatureLibrary::store(const QImage &drawn, const QString &name)
{
    return save(trim(drawn), name);
}

QString SignatureLibrary::save(const QImage &image, const QString &name)
{
    QString safe = name.trimmed();
    safe.replace(QLatin1Char('/'), QLatin1Char('-'));
    if (image.isNull() || safe.isEmpty() || !QDir().mkpath(m_directory))
        return {};
    const QString path = m_directory + QLatin1Char('/') + safe + QStringLiteral(".png");
    return image.save(path, "PNG") ? path : QString();
}
