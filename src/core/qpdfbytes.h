// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFWriter.hh>

#include <string>

// Saves a document the way Kachet always does: compressed streams and object streams,
// which is what keeps a filled-in form close to the size of the blank one.
inline QByteArray qpdfBytes(QPDF &pdf)
{
    QPDFWriter writer(pdf);
    writer.setOutputMemory();
    writer.setObjectStreamMode(qpdf_o_generate);
    writer.setCompressStreams(true);
    writer.write();
    const std::shared_ptr<Buffer> buffer = writer.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buffer->getBuffer()), qsizetype(buffer->getSize()));
}

inline std::string qpdfString(const QByteArray &b)
{
    return std::string(b.constData(), size_t(b.size()));
}

// Where Kachet records what it added, in the document catalog.
inline constexpr const char *KachetRecordKey = "/KachetOverlays";
