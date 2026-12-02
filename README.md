# Kachet

Fill in and sign PDF forms on KDE Plasma, even forms with no fill-in fields, without
making the file bigger. Free software (GPL-3.0-or-later), built natively with Qt 6 and
KDE Frameworks 6.

Named after the *cachet*, the wax seal pressed onto a document to sign it.

![Kachet showing a printed-only form filled in with typed answers, a check mark, a signature and a date](docs/screenshot.png)

The form above had no fill-in fields. Blank, it is 11.6 KB; filled in and signed, 20.4 KB.

**Status:** early development, not released yet. It works for filling in and signing; see the
roadmap for what v1 still needs.

## Principles

- **The page stays the page.** Kachet never turns a page into a picture. The text you
  type is saved as real text in Helvetica, one of the fonts built into every PDF reader,
  so no font goes into the file. It stays sharp, searchable and copyable.
- **A signature costs kilobytes, once.** A signature is cleaned up when you add it
  (transparent paper, trimmed, size capped) and stored in the PDF once, however many
  times you place it. A 2-page form with a signature placed three times and a typed name
  grows by about 5 KB (`autotests/overlaywritertest.cpp`).
- **The blank form is safe.** Save writes a copy (`form-filled.pdf`), and your original
  is left alone unless you save over it. Each save writes the original plus what you
  added, so saving twice never stacks copies.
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
- **KDE first.** KXmlGui menus, toolbars and shortcuts, Breeze icons, standard dialogs.

## How it works

| Piece | Library | Job |
|---|---|---|
| `src/ui/pageview` | Poppler-Qt6 | Draws the pages; the overlays are items on top, positioned in PDF points |
| `src/core/overlaywriter` | qpdf | Adds one content stream per page with the text (`Tj`, Helvetica) and images (`Do`), wrapped in `q…Q`, records what it added under `/KachetOverlays` in the catalog, and saves with object streams |
| `src/core/overlayreader` | qpdf | Opens a saved copy: checks the record still matches the pages, takes Kachet's streams back out, and returns the blank pages plus the overlays |
| `src/core/pagegeometry` | — | Maps a box on the page as shown to the page's own coordinates (`/Rotate`, CropBox) |
| `src/core/signaturelibrary` | — | Turns a scan or phone photo into a small transparent PNG in `~/.local/share/kachet/signatures` |
| `src/core/pdfinspector` | qpdf | Spots digitally signed PDFs and PDFs that have real form fields |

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

## Using it

1. Once: **Insert > Signatures > Draw New Signature…** and sign with the mouse or a pen
   tablet, or **New Signature from Image…** with a scan or phone photo of your signature
   (dark ink on light paper). Add your initials the same way.
2. Open the PDF. **Add Text** (Ctrl+T), click where the answer goes and type.
   **Add Check Mark** (Ctrl+K) and click a box to tick it. **Add Today's Date** (Ctrl+D)
   and click the date line. **Add Signature** (Ctrl+G), then click where it goes and drag
   its corner to size it.
3. **Save** (Ctrl+S). The status bar shows the new size next to the original's.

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

### v1
- [x] Open any PDF; pages drawn by Poppler; zoom and fit to width
- [x] Text anywhere: click and type, several lines, any size; saved as real text
- [x] Signature library: import a scan or photo once; cleaned and kept small
- [x] Place, move and resize signatures and images (resizing keeps the proportions)
- [x] Save a filled copy; each image stored once; new size shown after saving
- [x] Correct placement on rotated and cropped pages
- [x] Warnings for digitally signed PDFs (saving breaks their signatures) and for PDFs
      with real fill-in fields
- [x] Undo / redo for everything you add, move, resize, retype or remove
- [x] ✔ and ✘ marks for check boxes (ZapfDingbats, also built in: still no embedded font)
- [x] Today's date in one click, in the format you pick (12/01/2026, December 1, 2026
      or 2026-12-01, following your locale's order)
- [x] Keep editing a copy Kachet saved: open it and what Kachet added comes back as
      boxes you can move, edit or remove; Save writes back to that copy, and saving
      again and again doesn't make it grow
- [x] Text colour: black, ballpoint blue or any colour, for text, dates and marks, or
      just the words you select while typing
- [x] Draw a signature with the mouse or a pen tablet (pen pressure sets the line width)
- [x] Pages panel with thumbnails (showing what you added); only the pages near the
      screen are rendered, so long documents stay light
- [x] Drag and drop: a PDF onto the window opens it; pictures onto a page are placed there
- [ ] Print; Settings dialog (default text size, save name)

- [x] Forms with their own fill-in fields: shown in blue; click to type, tick, choose a
      radio button or pick from a list; saved as the form's own values, undoable

- [x] Tab / Shift+Tab between fill-in fields, in reading order; Space ticks or picks

- [x] Digital signing with a certificate (NSS or GnuPG): in a box you draw or a form's
      signature field, showing your handwritten signature; signed files are checked
      when opened; Kachet can create a personal certificate

### Later
- Incremental save, which keeps existing digital signatures valid
- Text outside Latin-1 (needs an embedded font subset)

## License

Kachet is free software under the [GNU General Public License v3.0 or later](LICENSE)
(`LICENSES/GPL-3.0-or-later.txt`). The AppStream metadata file is CC0-1.0
(`LICENSES/CC0-1.0.txt`). Each source file carries an SPDX header.

## Third-party code

- **Poppler** (GPL-2.0-or-later), page rendering, system library
- **qpdf** (Apache-2.0), PDF writing, system library
