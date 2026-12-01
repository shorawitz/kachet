// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pdfinspector.h"

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

#include <exception>

PdfInfo inspectPdf(const QByteArray &pdf)
{
    PdfInfo info;
    try {
        QPDF q;
        q.setSuppressWarnings(true);
        q.processMemoryFile("document", pdf.constData(), size_t(pdf.size()));
        info.pageCount = int(QPDFPageDocumentHelper(q).getAllPages().size());

        const QPDFObjectHandle acroForm = q.getRoot().getKey("/AcroForm");
        if (acroForm.isDictionary()) {
            const QPDFObjectHandle fields = acroForm.getKey("/Fields");
            info.hasFormFields = fields.isArray() && fields.getArrayNItems() > 0;
            for (QPDFFormFieldObjectHelper &field : QPDFAcroFormDocumentHelper(q).getFormFields()) {
                const std::string type = field.getFieldType();
                if (type == "/Sig" || (type == "/Btn" && field.isPushbutton()))
                    continue;
                ++info.fillInFields;
                if (field.getFlags() & 1) // ReadOnly
                    ++info.lockedFields;
            }
            const QPDFObjectHandle sigFlags = acroForm.getKey("/SigFlags");
            info.hasDigitalSignatures = sigFlags.isInteger() && (sigFlags.getIntValue() & 1);
        }
        info.valid = true;
    } catch (const std::exception &e) {
        info.error = QString::fromUtf8(e.what());
    }
    return info;
}
