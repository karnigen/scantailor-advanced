# ScanTailor 2

## Description

ScanTailor is an interactive post-processing tool for scanned pages. 
It performs operations such as:
  - [page splitting](https://github.com/scantailor/scantailor/wiki/Split-Pages), 
  - [deskewing](https://github.com/scantailor/scantailor/wiki/Deskew), 
  - [adding/removing borders](https://github.com/scantailor/scantailor/wiki/Page-Layout), 
  - [selecting content](https://github.com/scantailor/scantailor/wiki/Select-Content) 
  - ... and others. 
  
You give it raw scans, and you get pages ready to be printed or assembled into a PDF 
or [DjVu](http://elpa.gnu.org/packages/djvu.html) file. ScanTailor 2 also provides local Tesseract OCR and can export
the Output pages as a multi-page searchable PDF.

## Current workflow

Process scans interactively through page splitting, deskewing, content selection, page layout, and output. Most image-processing stages also support batch operation. Document OCR can run on one page or a selected scope; generic output batch processing does not trigger OCR. Export OCR input PNGs from the Document OCR panel to `out/ocr` for use with external OCR tools.

Page Number Check can use Tesseract or Ollama to recognize page labels; it does not create a searchable document. In Settings → External tools, select and test the Tesseract, `pdfimages`, and `pdftocairo` executables. An empty path uses the environment and PATH. For Tesseract, the optional language-data directory must contain the `.traineddata` files; an empty directory setting preserves `TESSDATA_PREFIX` or Tesseract's default.

**Document OCR** (`Ctrl+8`) runs one local Tesseract pass using Otsu thresholding on the page after layout and dewarping. Select the installed project languages (for example `ces+deu`) and recognize a page, or use **OCR…** to process a scope of pages; confirmed pages are always skipped. Select a paragraph to override the project languages and recognize just that area. Correct words, split paragraphs and confirm the result before saving the project. A checked **Confirmed page** locks the page against OCR and text edits; clear it to unlock. The panel shows how many project pages remain unconfirmed. **Apply confirmation to…** copies the current confirmation checkbox state to a chosen page scope. Thumbnails use a blue OCR badge for saved OCR and green for confirmed pages. Changing the project languages does not rewrite existing text. If the page image or geometry changes, the saved text is retained for review; recognize the new page before exporting it.

**Export OCR input PNGs…** in the Document OCR panel saves the selected page scope to `out/ocr` at Project DPI; it does not rerun OCR. The export can be canceled; completed images remain in the output directory. The PNGs contain the page image after the upstream transformations, before Output processing. Project OCR data includes word boxes, baselines, paragraph order, language settings, edits and run statistics. Independent results are stored by model name alongside the Tesseract result and remain associated with the original project page; text-only Markdown results do not require word-box coordinates.

**File → Export Processed Pages as Searchable PDF…** combines the saved Output images into one multi-page PDF and adds saved Document OCR word boxes as an invisible searchable text layer. Page size and resolution come from Output; pages without saved OCR remain image-only.

Use **Dewarp** (`Ctrl+6`) before **Page Number Check** (`Ctrl+7`), **Document OCR** (`Ctrl+8`) and **Output** (`Ctrl+9`) to straighten lines bent near a book spine. It is off by default. Choose **Auto** to estimate curvature from text lines, or **Manual** and drag the upper and lower guides over representative lines in **Before / guides**. Editing the automatic guides switches the page to Manual. Compare the result in **After** and adjust **Depth** if the horizontal stretch needs correction. **Apply to ...** copies only the Auto or Off mode to the chosen pages, not guides or depth. Auto picks a stable pair of curves separately for each page; if none fits, the original geometry is used. Dewarp settings are saved per page; legacy Output dewarp settings are not carried over. The corrected image is generated independently of Output DPI.

Page Number Check keeps the original preview and search regions so that they can still be edited near the page edges. OCR and region export use the dewarped crop when it fits inside the corrected page, otherwise they use the original geometry to avoid clipping the crop. Changing Dewarp marks unconfirmed OCR results as stale without changing confirmed numbers or pages marked as unnumbered.

## Building

For build requirements, package workflows, and local instructions, see [Building and packaging](docs/building.md). For test instructions, see [TESTING.md](TESTING.md).

## Configuration migration

On first launch, ScanTailor 2 copies settings and profiles from the previous default configuration directory to the new one without overwriting existing files. The original directory is left intact. If copying fails, the application continues using it and displays a warning.

## Documentation

- [Project and feature history](docs/history.md)
- [Project format and architecture documentation overview](docs/project-format-and-architecture-overview.md)
- [ScanTailor project XML keys: format 3 vs. format 4](docs/scan-tailor-project-keys.md)

## License

This software is licensed under [GNU GPLv3 (29 June 2007)](https://www.gnu.org/licenses/gpl-3.0.html).
A full copy is included in the repository's [LICENSE](LICENSE) file and in release packages.
