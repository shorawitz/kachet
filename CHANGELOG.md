<!-- SPDX-FileCopyrightText: 2026 David Christensen -->
<!-- SPDX-License-Identifier: CC0-1.0 -->

# Changelog

## 0.2.1 (2026-12-02)

Arabic in any font, and ready for translations.

- Kachet can be translated: `po/kachet.pot` holds its text, `scripts/extract-messages.sh`
  refreshes it, and `po/<language>/kachet.po` files are built and installed with the
  app. The README explains how to contribute one.
- Arabic copies and searches as typed whatever Arabic font the system has. Before, fonts
  that don't list their joined letter shapes gave readers no text at all.

## 0.2.0 (2026-12-02)

Signed PDFs stay signed, and text in any alphabet.

- Text in any alphabet: Polish, Greek, Cyrillic, Chinese and so on are saved as real,
  searchable text, with just the characters used embedded, instead of turning into “?”.
  Right-to-left (Hebrew, Arabic) and Indic scripts (Hindi) copy and search as typed.
  Latin-1 text is saved in the built-in Helvetica as before.
- Saving keeps the original file's bytes exactly and adds your changes after them (a PDF
  incremental update). Filling in, adding to or signing a PDF that's already signed no
  longer breaks its signatures, so a second person can sign after the first. Encrypted
  or damaged files are still saved whole.
- A Flatpak build (`io.github.shorawitz.Kachet.yml`) on the KDE runtime. It brings URW's
  Helvetica and ZapfDingbats clones along, so text and marks are shown where the saved
  copy puts them.
- The text you type is shown in TeX Gyre Heros where Nimbus Sans isn't installed. It's
  the font PDF readers then draw the saved Helvetica with.

## 0.1.0 (2026-12-02)

The first release: fill in and sign PDF forms on KDE Plasma without making them bigger.

- **On any page**: text (several lines, any size and colour, single words coloured
  while typing), ✔ and ✘ marks, and today's date in the format you pick. Saved as real
  text in the PDF's built-in fonts: no fonts embedded, no pages turned into pictures.
- **Signatures**: drawn with the mouse or a pen tablet (pressure sets the width) or
  imported from a scan or photo; cleaned up, kept small, and stored once in the file
  however many times they are placed.
- **Editing**: move, resize, retype, recolour and remove anything added, with undo and
  redo. A copy Kachet saved opens with what it added ready to edit again.
- **Forms with their own fields**: type, tick or choose; Tab between fields in reading
  order; the form's number, date and other formats and checks (Acrobat's `AF…`
  functions, without running JavaScript); required fields; calculated totals.
- **Digital signatures** with an NSS or GnuPG certificate, in a box you place or a form's
  own signature field; Kachet can make a personal certificate. Signed PDFs are checked
  when opened.
- Print and print preview, page thumbnails, drag and drop, and settings.
