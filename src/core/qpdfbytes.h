// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "pagegeometry.h"

#include <QByteArray>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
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

// How a page is shown: its CropBox and /Rotate (which is inheritable, so it is looked
// up the page tree).
inline PageGeometry geometryOf(QPDFPageObjectHelper &page)
{
    const QPDFObjectHandle rotate = page.getAttribute("/Rotate", false);
    const auto r = page.getCropBox(false, false).getArrayAsRectangle();
    return PageGeometry::fromBox(r.llx, r.lly, r.urx, r.ury, rotate.isNumber() ? int(rotate.getNumericValue()) : 0);
}

// Where Kachet records what it added, in the document catalog.
inline constexpr const char *KachetRecordKey = "/KachetOverlays";
