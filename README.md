# Kachet

Fill in and sign PDF forms on KDE Plasma, even forms with no fill-in fields, without
making the file bigger. Free software (GPL-3.0-or-later), built natively with Qt 6 and
KDE Frameworks 6.

Named after the *cachet*, the wax seal pressed onto a document to sign it.

![Kachet showing a printed-only form filled in with typed answers, a check mark, a signature and the date](docs/screenshots/printed-form.png)

| A form with its own fields | A digitally signed copy |
|---|---|
| ![A form with its own fields, adding up the total and checking a date](docs/screenshots/fill-in-form.png) | ![A digitally signed copy, checked when it opens](docs/screenshots/digital-signature.png) |

**Status:** 0.2.1. Kachet fills in and signs everyday forms; see the
roadmap for what's next. The screenshots are made from made-up documents with
`build/bin/kachet-screenshots docs/screenshots`.

## Principles

- **The page stays the page.** Kachet never turns a page into a picture. The text you
  type is saved as real text in Helvetica, one of the fonts built into every PDF reader,
  so no font goes into the file. It stays sharp, searchable and copyable. Other alphabets
  (Polish, Greek, Cyrillic, Chinese, Hebrew, Arabic, Hindi and so on) are saved as real
  text too, with just the characters used embedded: a few kilobytes for a name or an
  address.
- **A signature costs kilobytes, once.** A signature is cleaned up when you add it
  (transparent paper, trimmed, size capped) and stored in the PDF once, however many
  times you place it. A 2-page form with a signature placed three times and a typed name
  grows by about 5 KB (`autotests/overlaywritertest.cpp`).
- **The blank form is safe.** Save writes a copy (`form-filled.pdf`), and your original
  is left alone unless you save over it. Each save keeps the original's bytes exactly
  and adds what you added after them, as a PDF incremental update, so saving twice never
  stacks copies.
- **A saved copy stays editable.** Kachet leaves a small record in the copy of what it
  added (pointing at the streams and images already there, so nothing is stored twice).
  Open the copy again and those boxes come back, ready to move or change. If another
  program has edited those pages since, Kachet leaves the file as it is and says so.
- **What you see is what you get.** The editor draws text with Nimbus Sans and marks with
  D050000L, the Helvetica and ZapfDingbats clones PDF readers use, so the saved text lands on the same pixels
  (`autotests/wysiwygtest.cpp`). Rotated and cropped pages are handled.
- **Real forms too.** A PDF with its own fill-in fields shows them in blue: click one to
  fill it in, as in Okular. The values are saved into the fields themselves, and anything
  added on top is saved as usual. The form's own formats and checks apply: numbers and
  money ($1,234.50), dates, times, ZIP codes, phone and social security numbers, patterns
  and ranges (Acrobat's `AF…` functions; Kachet runs no other JavaScript). A value that
  doesn't fit isn't taken, with a note saying what is wanted, and required fields are
  outlined in red until filled in. Totals and other calculated fields follow as you fill
  in, in the form's own order: sums, products, averages, minimums and maximums, and
  Acrobat's simplified field notation (`Qty * Price + Shipping`).
- **Digital signatures too.** Sign Digitally signs a copy with your certificate, so anyone
  can check it wasn't changed afterwards; the box shows your handwritten signature and
  who signed. Place the box, move or resize it like anything else, then double-click it
  to sign. Opening a signed PDF shows whether its signatures still hold. With a
  GnuPG certificate, Kachet sets gpgsm's `include-certs` to `-1` (through `gpgconf`) so
  each signature carries its certificate and other readers, such as Okular, can check it.
  Filling in, adding to or signing a PDF that's already signed adds after the
  signatures, so they stay valid for what they signed: a second person can sign after
  the first.
- **KDE first.** KXmlGui menus, toolbars and shortcuts, Breeze icons, standard dialogs.

## How it works

| Piece | Library | Job |
|---|---|---|
| `src/ui/pageview` | Poppler-Qt6 | Draws the pages; the overlays are items on top, positioned in PDF points |
| `src/core/overlaywriter` | qpdf, QPdfWriter | Adds one content stream per page with the text (`Tj`, Helvetica) and images (`Do`). Text Helvetica's built-in encoding can't show is drawn by Qt's PDF writer with the editor's own layout (`src/core/overlaytext`), which embeds just the characters used, and placed as a Form XObject (`Do`); boxes share their fonts, wrapped in `q…Q`, and records what it added under `/KachetOverlays` in the catalog |
| `src/core/incrementalsave` | qpdf | Saves as an incremental update: the original's bytes, then only the objects that changed or are new, with an index of the same kind as the original's (xref table or stream). Encrypted or damaged files are rewritten with object streams instead. Reopening a Kachet copy cuts it back to the original's bytes |
| `src/core/overlayreader` | qpdf | Opens a saved copy: checks the record still matches the pages, takes Kachet's streams back out, and returns the blank pages plus the overlays |
| `src/core/pagegeometry` | — | Maps a box on the page as shown to the page's own coordinates (`/Rotate`, CropBox) |
| `src/core/signaturelibrary` | — | Turns a scan or phone photo into a small transparent PNG in `~/.local/share/kachet/signatures` |
| `src/core/pdfinspector` | qpdf | Spots digitally signed PDFs and PDFs that have real form fields, and reads their required fields and calculation order |
| `src/core/fieldformat` | — | Reads a field's Acrobat format and check scripts (`AFNumber_*`, `AFDate_*`, `AFSpecial_*`, `AFRange_Validate`) and checks and formats what is typed |
| `src/core/fieldcalc` | — | Reads calculated fields (`AFSimple_Calculate`, simplified field notation) and works them out |
| `src/ui/digitalsigning` | Poppler-Qt6 | Signs with an NSS or GnuPG certificate and checks signatures |

## Build

```bash
scripts/install-deps.sh          # once, needs sudo
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build   # tests (always off-screen)
./build/bin/kachet [file.pdf]

# Install for your user (app menu entry + `kachet` on PATH); re-run after rebuilding
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local   # once
cmake --install build
```

### Flatpak

`io.github.shorawitz.Kachet.yml` builds Kachet as a Flatpak from this source tree, on
the KDE runtime, with its own Poppler (NSS and GnuPG signing) and qpdf. It needs the KDE
6.11 SDK and flatpak-builder from Flathub:

```bash
flatpak install --user flathub org.kde.Sdk//6.11 org.kde.Platform//6.11 org.flatpak.Builder
flatpak run org.flatpak.Builder --user --install --force-clean flatpak-build io.github.shorawitz.Kachet.yml
flatpak run io.github.shorawitz.Kachet [file.pdf]
```

The Flatpak can read and write PDFs anywhere in your home folder, and signs with the
certificates in `~/.pki/nssdb` and `~/.gnupg`, asking for passphrases through the
system's GnuPG agent. It keeps its own settings and signature library, in
`~/.var/app/io.github.shorawitz.Kachet/`.

## Using it

1. Once: **Insert > Signatures > Draw New Signature…** and sign with the mouse or a pen
   tablet, or **New Signature from Image…** with a scan or phone photo of your signature
   (dark ink on light paper). Add your initials the same way.
2. Open the PDF. **Add Text** (Ctrl+T), click where the answer goes and type.
   **Add Check Mark** (Ctrl+K) and click a box to tick it. **Add Today's Date** (Ctrl+D)
   and click the date line. **Add Signature** (Ctrl+G), then click where it goes and drag
   its corner to size it.
3. **Save** (Ctrl+S). The status bar shows the new size next to the original's.

**A form with its own fields** shows them in blue: click one (or press Tab) and type,
tick or choose. Fields marked required are outlined in red until filled in, totals add
up as you go, and a value the form can't take (a date it can't read, say) is explained
in a red bar; Esc puts back what was there.

**To sign digitally**, choose **Insert > Sign Digitally…**, drag a box (or click a yellow
signature field), move or resize the box, and double-click it. The first time, Kachet
offers to make you a personal certificate. The signed copy opens, checked.

## Shortcuts

| Keys | Does |
|---|---|
| Ctrl+P | Print (with everything you added; File > Print Preview to check first) |
| Ctrl+T | Add text: click on the page, then type (Enter for a new line) |
| Ctrl+G | Add your signature: click on the page to place it |
| Ctrl+K / Ctrl+Shift+K | Tick / cross a box: click on it |
| Ctrl+D | Add today's date: click where it goes (format: Insert > Date Format) |
| Double-click text | Edit it again |
| Delete | Remove the selected text or image |
| Ctrl+] / Ctrl+[ | Bigger / smaller text (the selected box, or the next one) |
| Edit > Text Colour | While typing: colour the selected words. Otherwise: colour the selected boxes and new ones (remembered) |
| Ctrl+wheel, Ctrl++ / Ctrl+- | Zoom |
| Tab / Shift+Tab | Next / previous fill-in field (Space ticks a box or picks a button; Enter opens a list) |
| F9 | Show/hide the Pages panel (click a thumbnail to go to that page) |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo (while typing in a box: undo the typing) |
| Esc | Stop placing / stop editing |
| Ctrl+Shift+, | Settings |

## Roadmap

### 0.1.0
- [x] Open any PDF; pages drawn by Poppler; zoom, fit to width, page thumbnails
- [x] Text anywhere, several lines, any size and colour; saved as real text
- [x] ✔ and ✘ marks, and today's date in the format you pick
- [x] Signatures: drawn with the mouse or a pen (pressure sets the width) or imported
      from a scan or photo; cleaned up, kept small and stored once however often placed
- [x] Move, resize, retype, recolour and remove anything added; undo and redo
- [x] Save a filled copy (the blank form stays as it was); saved copies stay editable
- [x] Correct placement on rotated and cropped pages
- [x] Forms with their own fields: type, tick, choose; Tab between fields; the form's
      formats and checks; required fields; calculated totals
- [x] Digital signing with an NSS or GnuPG certificate, in a box you place or a form's
      signature field; signed PDFs are checked when opened
- [x] Print and print preview, drag and drop, settings

### 0.2.0
- [x] Saving keeps the original's bytes and adds changes after them, so digital
      signatures stay valid and a second person can sign
- [x] Text in any alphabet (including right-to-left and Indic scripts), as real text
      with just the characters used embedded
- [x] A Flatpak build from the source tree

### 0.2.1 (this release)
- [x] Arabic copies and searches as typed, whatever Arabic font the system has
- [x] Ready for translations: a template, built and installed with the app

### Later
- Translations into other languages (Kachet is ready for them: see [Translating](#translating))
- Additions to a signed PDF as annotations, if PDF readers' checks call for it
- [Blankett](https://github.com/shorawitz/blankett), a sibling app for making forms:
  adding fields, formats and totals to a PDF

## Translating

Kachet's text is in `po/kachet.pot`, the template translations start from. Each
language is one file, `po/<language>/kachet.po`, built and installed with the app.

```bash
# Start a language (here German), then fill in the msgstr lines with a PO editor
# such as Lokalize, or any text editor
mkdir -p po/de
msginit --input=po/kachet.pot --output=po/de/kachet.po --locale=de_DE.UTF-8

# After Kachet's text changes: refresh the template, then bring a language up to date
scripts/extract-messages.sh
msgmerge --update po/de/kachet.po po/kachet.pot

# Try it: build and install, then run Kachet in that language
cmake --build build && cmake --install build
LANGUAGE=de kachet
```

Send the `.po` file as a pull request. Translations should come from someone who speaks
the language.

## Reporting problems and ideas

Open an issue on [GitHub](https://github.com/shorawitz/kachet/issues/new/choose) with
the bug report or feature request form. The tracker is public: never attach your own
PDFs or screenshots with personal information. If a problem needs a PDF to show, make a
small sample with made-up details.

## License

Kachet is free software under the [GNU General Public License v3.0 or later](LICENSE)
(`LICENSES/GPL-3.0-or-later.txt`). The AppStream metadata file is CC0-1.0
(`LICENSES/CC0-1.0.txt`). Each source file carries an SPDX header.

## Third-party code

- **Poppler** (GPL-2.0-or-later), page rendering, system library
- **qpdf** (Apache-2.0), PDF writing, system library
