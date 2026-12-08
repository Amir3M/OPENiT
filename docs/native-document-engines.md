# Native PDF and Office engines

## Reference implementation

The installed **OPENiT 2.1.1** and its source at `3488c998e170c481dc2be624d97525b273e4884a` are the functional reference. It embeds PDF.js for multi-page viewing, fit width, zoom, and text search. Its writable tools are four-color text highlights and free-text annotations. Its save path serializes edits from PDF.js annotation storage into PDF bytes. Its toolset edits annotations. The older starting worktree is retained as Git provenance.

## PDF migration

The native PDF tab uses Qt PDF and PDF Widgets for continuous page rendering, page navigation, fit width, zoom, outline bookmarks, text search, and password-protected document loading. With qpdf available, use **Highlight** or **Text box**, select an area on the current page, and save an annotated copy. Highlights offer the four colors from the 2.1.1 release. Each operation writes a separate copy. Reopening that copy allows a second annotation to be added while retaining the first and the existing PDF content. [Qt PDF API](https://doc.qt.io/qt-6.8/qtpdf-index.html) · [qpdf JSON updates](https://qpdf.readthedocs.io/en/stable/json.html)

Openit finds `qpdf` beside the executable, on `PATH`, or at an absolute path given in `OPENIT_QPDF`. Viewing remains available without the helper. The annotation writer currently accepts unrotated pages with dimensions matching the rendering engine. Signed or encrypted PDFs, altering existing annotations, and editing page contents are outside the write path. The copy is checked by qpdf and reopened with Qt PDF before the destination is committed with `QSaveFile`.

A Windows Release probe exercised two PDF pages, outline entries, page selection, and text search. With qpdf 12.4.3 it saved a green highlight and Persian free-text annotation to successive copies. Independent MuPDF reopened both, checked the annotation subtypes, text, and visible appearances, and confirmed the existing notes, page text, and outline remained intact. The original source SHA-256 matched after the operations and after rejecting a save to the original path.

## Office migration

Openit reads the textual content of DOCX, DOCM, DOTX, and DOTM and the worksheets in XLSX, XLSM, XLTX, and XLTM with its native reader. Word paragraphs and table text appear in an editable text area with Undo, Redo, Find and Replace. Excel workbooks expose tools to add rows, columns and sheets, edit values and add formulas. Use the formula bar to edit a formula. Imported cached results appear until the workbook changes, then formula cells display their expressions. The package reader processes the relevant XML parts in memory. Embedded macros, objects and links stay in the original file.

Use **Ctrl+S** to save a separate editable DOCX or XLSX. Word copies contain paragraphs and text. Workbook copies contain sheet names, values and standard formulas, with Excel recalculation enabled. Grouped and array formulas require a separate editing workflow. Styles, layout, charts, macros and other advanced features are retained in the original Office file. **Export text copy** also produces UTF-8 TXT or a worksheet TSV. Openit asks about unsaved Office edits before closing.

With LibreOffice available, **Page preview** uses its Writer or Calc PDF export. This also supplies a page preview for legacy DOC, XLS, XLSB, RTF, ODT, and ODS documents. Openit starts the converter on demand with an isolated profile and a temporary copy with macro execution and link updates disabled. The converter exits when its PDF is ready. Closing the tab disposes of the temporary copy and PDF.

The optional engine is discovered via `OPENIT_SOFFICE`, a standard Windows LibreOffice installation, or `PATH`. Set `OPENIT_SOFFICE` to an absolute path to `soffice.com` on Windows or `soffice` on Linux. The separate profile and `--convert-to` arguments are documented by [The Document Foundation](https://help.libreoffice.org/latest/en-GB/text/shared/guide/start_parameters.html?DbPAR=WRITER&System=WIN).

The Windows widget and conversion launcher compiled. The separately extracted LibreOffice 26.2.7.3 responded to `--version` and created its test profile. Conversion stalled on this machine, so the complete Openit-to-LibreOffice preview still needs verification on a machine with a working LibreOffice installation. A Windows Release probe closed an Office tab during conversion. It confirmed the converter process group had exited and the source SHA-256 matched. Linux Office rendering also remains unverified.

The LibreOfficeKit DLL in the extracted Windows build loaded and initialized, then stalled while opening the DOCX fixture. Its upstream documentation describes an experimental tiled API with a separate cursor, selections, and input handling. Workbook and document editing should save to a separate copy until fidelity can be measured against the original. [LibreOfficeKit integration documentation](https://docs.libreoffice.org/libreofficekit.html)

The installed Microsoft Office engines were also evaluated on disposable files on Windows. The Word fixture preserved mixed Persian and English, U+200C, and a table cell edit after saving to a second DOCX and reopening it. The Excel fixture preserved an edited number, a recalculated formula, a cross-sheet formula, two sheets, bold text, colors, and currency formatting after saving to a second XLSX and reopening it. Both engines exported the results to PDF and exited. Independent readers confirmed the DOCX table, XLSX formulas and cached values, two Word pages, and two printed worksheets. [Word export API](https://learn.microsoft.com/en-us/office/vba/api/word.document.exportasfixedformat) · [Excel export API](https://learn.microsoft.com/en-us/office/vba/api/excel.workbook.exportasfixedformat)

Openit's native copy tests saved and reopened a workbook after adding a row, column, formula and worksheet through the editing controls. Independent Python readers also checked the new DOCX and XLSX packages for Persian text, sheet names, dimensions, cell types and formulas.
