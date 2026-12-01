// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "overlay.h"

#include <QByteArray>
#include <QList>
#include <QString>

// Opens a copy Kachet saved and lifts what Kachet added back off the pages, using the
// record OverlayWriter left in the file: the result is the form as it was before, plus
// the overlays, ready to edit again.
class OverlayReader
{
public:
    struct Result {
        // The file has a usable Kachet record. When false, use the file as it is.
        bool found = false;
        // The file had a record, but another program changed those pages since, so what
        // Kachet added can't be taken back off. Empty when there was no record at all.
        QString problem;
        QByteArray cleanPdf; // the pages without Kachet's additions
        QList<Overlay> overlays;
    };

    static Result read(const QByteArray &pdf);
};
