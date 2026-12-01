// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>

class QPrinter;

// Prints a PDF (Kachet passes the file as it would be saved, overlays and all).
// `fromPage`/`toPage` are 1-based and inclusive; 0 means the whole document.
// Each page is fitted to the paper, turned a quarter if that fits it better, and
// rendered at the printer's resolution, capped at `maxDpi` to keep memory bounded.
// Returns the number of pages printed.
int printPdf(QPrinter *printer, const QByteArray &pdf, int fromPage = 0, int toPage = 0, int maxDpi = 300);
