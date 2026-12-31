# Installing optional docTR and PERO OCR

ScanTailor can run docTR and PERO as external OCR programs. Neither engine,
its Python environment, nor its model weights are included with ScanTailor or
its C++ build. Install and configure each OCR project separately.

## Shared requirements

- Python 3.12
- [uv](https://docs.astral.sh/uv/) for creating and synchronizing each project environment
- Internet access for installing Python packages and obtaining model files

Keep docTR and PERO in separate project directories and virtual environments.
Their dependency sets differ; in particular, PERO requires `numpy<2.5`, while
the documented docTR environment uses NumPy 2.5.5. Do not install either
engine into ScanTailor's build environment or a shared system Python.

If Python 3.12 is not already available through uv, install it with:

```sh
uv python install 3.12
```

## docTR

The standalone launcher and its setup instructions are in
[local-doctr-ocr](https://github.com/karnigen/local-doctr-ocr).

```sh
git clone https://github.com/karnigen/local-doctr-ocr.git
cd local-doctr-ocr
uv sync
```

This creates the project's isolated `.venv` and installs docTR 0.11.0,
PyTorch 2.6.0, and torchvision 0.21.0. The configured PyTorch packages use
the CUDA 11.8 index. A compatible NVIDIA driver is needed for GPU inference;
the CUDA toolkit is not installed by this project. On first inference,
docTR downloads its configured model weights from Hugging Face.

The default configuration uses a GPU. To run on CPU, edit `config.toml` and
set `device = "cpu"`. Check the model repositories' licenses before using or
redistributing their weights.

In ScanTailor, open **Settings → External tools**, set the docTR executable to
the project's `doctr.sh` launcher, then use **Test OCR** to verify the setup.
The first test may take time while models are downloaded and loaded.

## PERO

The standalone launcher and adapter are in
[local-pero-ocr](https://github.com/karnigen/local-pero-ocr).

```sh
git clone https://github.com/karnigen/local-pero-ocr.git
cd local-pero-ocr
uv sync
```

This creates a separate `.venv` and installs PERO OCR 0.8.0, PyTorch 2.6.0,
and torchvision 0.21.0. The PyTorch packages use the CUDA 11.8 index. A
compatible NVIDIA driver is needed for GPU inference; the CUDA toolkit is not
installed by this project.

PERO model weights and engine configuration are distributed separately.
Download and extract a model bundle from the
[PERO model documentation](https://github.com/DCGM/pero-ocr#available-models);
the local adapter repository does not contain the weights. For the Czech
printed-newspaper model, its project README links the bundle and demonstrates
using `config_cpu.ini` for CPU inference.

In ScanTailor, open **Settings → External tools**, set the PERO executable to
the project's `pero.sh`, select the model's `config.ini`, and choose CPU or
GPU. For CPU inference, use the model bundle's CPU configuration when it
provides one. Use **Test OCR** to verify the launcher, configuration, and
model together.

## Chandra Markdown comparison

Chandra currently runs separately from ScanTailor, for example in a dedicated
GPU environment on a remote machine. ScanTailor does not install Chandra or
start its inference. After processing an Output raster, place Chandra's
page-level Markdown and any extracted assets in this layout:

```text
<output-directory>/
  <page-name>.tif
  chandra/
    <page-name>/
      <page-name>.md
      <other Chandra output files and image assets>
```

For example, `out/scan_0060.tif` uses
`out/chandra/scan_0060/scan_0060.md`. **Compare OCR results…** loads that
Markdown when available. For a selected word, ScanTailor suggests a reading
when two or more current OCR engines agree; if they all differ, it looks for a
unique match using nearby words from the page. **Apply consensus suggestion**
replaces only the selected word in editable Tesseract output text; applying is
disabled while docTR or PERO is the selected PDF output. The separately saved
engine results remain unchanged. Missing or unreadable Markdown is reported in
the comparison dialog.

## Keep the local data separate

The OCR repositories contain only source code and documentation. Keep model
weights, scan images, OCR output, local engine configuration, and each
project's `.venv` on the local machine; obtain model files from their
respective upstream sources. Each launcher uses its own project's `.venv` and
does not install dependencies automatically. Chandra Markdown and extracted
assets are generated data; keep them with the scan output, not in source
control.
