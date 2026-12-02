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
            QPDFObjectHandle order = acroForm.getKey("/CO");
            if (order.isArray())
                for (QPDFObjectHandle field : order.getArrayAsVector())
                    if (field.isDictionary())
                        info.calculationOrder << QString::fromStdString(QPDFFormFieldObjectHelper(field).getFullyQualifiedName());
            // One pass over the fields: fill-in ones (and how many their maker locked),
            // signatures, and signature fields still waiting to be signed. Signed means a
            // signature field holding a signature (/V), not just /SigFlags: forms often
            // come with empty signature fields.
            for (QPDFFormFieldObjectHelper &field : QPDFAcroFormDocumentHelper(q).getFormFields()) {
                const std::string type = field.getFieldType();
                if (type == "/Sig") {
                    if (field.getValue().isDictionary())
                        info.hasDigitalSignatures = true;
                    else
                        ++info.emptySignatureFields;
                    continue;
                }
                if (type == "/Btn" && field.isPushbutton())
                    continue;
                ++info.fillInFields;
                if (field.getFlags() & 1) // ReadOnly
                    ++info.lockedFields;
                else if (field.getFlags() & 2) // Required
                    info.requiredFields << QString::fromStdString(field.getFullyQualifiedName());
            }
        }
        info.valid = true;
    } catch (const std::exception &e) {
        info.error = QString::fromUtf8(e.what());
    }
    return info;
}
