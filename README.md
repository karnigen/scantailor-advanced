# ScanTailor Advanced

## Description

ScanTailor is an interactive post-processing tool for scanned pages. 
It performs operations such as:
  - [page splitting](https://github.com/scantailor/scantailor/wiki/Split-Pages), 
  - [deskewing](https://github.com/scantailor/scantailor/wiki/Deskew), 
  - [adding/removing borders](https://github.com/scantailor/scantailor/wiki/Page-Layout), 
  - [selecting content](https://github.com/scantailor/scantailor/wiki/Select-Content) 
  - ... and others. 
  
You give it raw scans, and you get pages ready to be printed or assembled into a PDF 
or [DjVu](http://elpa.gnu.org/packages/djvu.html) file. Scanning, optical character recognition, 
and assembling multi-page documents are out of scope of this project.

## Current workflow

Process scans interactively through page splitting, deskewing, content selection, page layout, and output. Most image-processing stages also support batch operation. Document OCR is interactive and works one page at a time; scanning and assembling multi-page searchable documents are outside its scope.

Page Number Check can use Tesseract or Ollama to recognize page labels; it does not create a searchable document. In Settings → External tools, select and test the Tesseract, `pdfimages`, and `pdftocairo` executables. An empty path uses the environment and PATH. For Tesseract, the optional language-data directory must contain the `.traineddata` files; an empty directory setting preserves `TESSDATA_PREFIX` or Tesseract's default.

**Document OCR** (`Ctrl+8`) runs local Tesseract on demand on the source-resolution page after layout and dewarping. Select the installed project languages (for example `ces+deu`) and recognize a page. Select a paragraph to override the project languages and recognize just that area. Correct words, split paragraphs and confirm the result before saving the project. Changing the project languages does not rewrite existing text. If the page image or geometry changes, the saved text is retained for review; recognize the new page before exporting it.

The OCR editor exports the displayed page as a single searchable PDF at the chosen DPI. Its image is the OCR preview, **not** the cleaned or binarized Output image. Changing the export DPI does not rerun OCR. Project OCR data includes word boxes, baselines, paragraph order, language settings, edits and run statistics.

For comparison, **Run GPT-6 Luna (cloud)** sends the processed page raster to GitHub Copilot CLI (`copilot` on `PATH`, authenticated, with access to `gpt-6-luna`). This is an explicit per-page action; its Markdown, estimated word boxes, uncertain readings and available usage/timing statistics are saved separately in the project and do not replace Tesseract+Ovis text. **Compare OCR results** shows both texts and their word-token edit distance; **Show word-box comparison** overlays the provider boxes and highlights overlaps with matching or differing text. GPT box coordinates are model estimates, not independently measured geometry. The edit distance measures output divergence, not accuracy; accuracy requires a verified reference transcription. The **Use only local models** preference disables GPT-6 Luna and prevents Ovis requests to a non-loopback Ollama host.

Use **Dewarp** (`Ctrl+6`) before **Page Number Check** (`Ctrl+7`), **Document OCR** (`Ctrl+8`) and **Output** (`Ctrl+9`) to straighten lines bent near a book spine. It is off by default. Choose **Auto** to estimate curvature from text lines, or **Manual** and drag the upper and lower guides over representative lines in **Before / guides**. Editing the automatic guides switches the page to Manual. Compare the result in **After** and adjust **Depth** if the horizontal stretch needs correction. **Apply to ...** copies only the Auto or Off mode to the chosen pages, not guides or depth. Auto picks a stable pair of curves separately for each page; if none fits, the original geometry is used. Dewarp settings are saved per page; legacy Output dewarp settings are not carried over. The corrected image is generated independently of Output DPI.

Page Number Check keeps the original preview and search regions so that they can still be edited near the page edges. OCR and region export use the dewarped crop when it fits inside the corrected page, otherwise they use the original geometry to avoid clipping the crop. Changing Dewarp marks unconfirmed OCR results as stale without changing confirmed numbers or pages marked as unnumbered.

## Building

For build requirements, package workflows, and local instructions, see [Building and packaging](docs/building.md). For test instructions, see [TESTING.md](TESTING.md).

## Documentation

- [Project and feature history](docs/history.md)
- [Project format and architecture documentation overview](docs/project-format-and-architecture-overview.md)
- [ScanTailor project XML keys: format 3 vs. format 4](docs/scan-tailor-project-keys.md)

## License

This software is licensed under [GNU GPLv3 (29 June 2007)](https://www.gnu.org/licenses/gpl-3.0.html).
A full copy is included in the repository's [LICENSE](LICENSE) file and in release packages.
