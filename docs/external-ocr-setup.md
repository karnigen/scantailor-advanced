# Installing optional docTR and PERO OCR

ScanTailor can run docTR and PERO as external OCR programs. Neither engine,
its Python environment, nor its model weights are included with ScanTailor or
its C++ build. Install and configure each OCR project separately.

In Document OCR, **Cancel** stops the current recognition and any remaining
pages. Previously completed page results are kept; the interrupted page is
not applied. A docTR server may still finish a request after its client is
stopped. The documented launchers replace their shell with the OCR client;
custom launchers should do the same so cancellation can stop the client.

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

## Chandra OCR over SSH

Chandra 2 runs on a separate machine through SSH. The ScanTailor machine needs
Python 3.10 or newer and the OpenSSH `ssh` command on `PATH`. Configure key-based,
noninteractive SSH access first; ScanTailor does not collect passwords. On the
remote Linux machine, create a separate uv project with Python 3.12 and
`chandra-ocr[hf]`, a compatible GPU driver, and the Chandra 2 model weights.
The [Chandra project](https://github.com/datalab-to/chandra) documents its
dependencies and the model's separate license. Docker is not required.
When launching ScanTailor through a symbolic link, the Chandra helper scripts
must remain alongside the original build or installation.

For a new remote project, one possible setup is:

```sh
mkdir -p ~/devel-ocr/chandra-test
cd ~/devel-ocr/chandra-test
uv init --bare
uv python pin 3.12
uv add 'chandra-ocr[hf]==0.3.0'
HF_HOME="$PWD/cache/huggingface" uv run python -c \
  'from huggingface_hub import snapshot_download; snapshot_download("datalab-to/chandra-ocr-2", revision="main")'
uv run python -c 'import torch; print("CUDA available:", torch.cuda.is_available())'
```

The model download is several gigabytes. The worker requires CUDA and reports
an error rather than silently falling back to CPU. Check that CUDA is
available and the remote GPU has sufficient free memory before a large batch.
The transferred per-page PNG must not exceed 64 MiB.

The worker expects `<remote-project>/.venv/bin/python` and the downloaded
`datalab-to/chandra-ocr-2` model in
`<remote-project>/cache/huggingface/hub/`, including its `refs/main` and the
referenced snapshot. The remote model and its Python environment are not
installed or downloaded automatically. In **Settings → External tools**,
enter the SSH host and the absolute remote project path. For example, the
test environment uses host `gls` and project `/home/ujp/devel-ocr/chandra-test`.
ScanTailor then deploys its own worker automatically under the remote project's
`.scantailor-chandra/` directory.

In **Document OCR**, use **Chandra** for this page or choose a page scope.
Confirmed pages are skipped. In the page-scope dialog, **Skip pages with an
existing current Chandra result** is checked by default. It skips recognition
for pages whose saved result matches the current Output image without
contacting the remote host or checking whether the remote model has changed.
The saved page Markdown must still be present and match the project result;
otherwise the page is reported rather than silently replaced. Uncheck the
option to retrieve results again. An unchanged page may still be served from
the remote cache, so unchecking does not force inference.

The remote worker loads the model on the first cache miss and remains
available briefly for subsequent pages; it exits after five minutes idle.
Its SQLite cache is stored under the remote project's
`cache/scantailor-chandra/`. Cache identity includes the input image hash,
model revision, relevant software versions, worker version, and inference
options. The database holds Markdown, HTML, layout data, and extracted images,
not the source page. A temporary input image is removed after loading. A hit
does not upload the input image or rerun inference.
The cache is not pruned automatically; manage its disk usage on the remote
machine when needed. Markdown produced separately is not automatically
imported into this cache.

The resulting layout is:

```text
<output-directory>/
  <page-name>.tif
  chandra/
    <page-name>/
      <page-name>.md
      <other Chandra output files and image assets>
```

For example, `out/scan_0060.tif` uses
`out/chandra/scan_0060/scan_0060.md`. A successful full-project run also
produces `out/chandra/document.md`; a page subset produces
`out/chandra/selection.md`. Both preserve page order and refer to images in
the individual page folders. The combined document is not updated if a page
fails before assembly, or if page results use different model versions or
inference settings. Chandra recognizes pages independently: joining Markdown
does not automatically reconcile tables spanning pages. Locally skipped pages
are included in the combined document; their generated assets must still be
present and unchanged. A subset run leaves any previous `document.md` unchanged.

Existing generated output that differs is preserved under
`out/chandra/.scantailor-chandra-backups/` before replacement. If a
page file is modified while a combined document is being assembled, the
merge fails explicitly instead of overwriting the old combined document.
Cancelling stops the local request and remaining pages. An inference already
running remotely may finish and enter the cache, and output already written
before cancellation remains on disk.

Chandra does not automatically run Tesseract, docTR, or PERO; run the engines
you want to compare. **Compare OCR results…** shows the available results for
the current page, a scan crop, and a list of differences. A unique majority
is a suggestion, not proof: review it and explicitly approve any correction.
After approval, review continues at the next output word; approved items remain
marked in the list and can be revisited. Use the buttons below the OCR columns
or `Ctrl+1` (Tesseract), `Ctrl+2` (PERO), `Ctrl+3` (docTR), and `Ctrl+4`
(Chandra) to apply a matching reading immediately. `Ctrl+Enter` applies the
prepared correction, or approves the unchanged output if the correction field
is empty. An unchanged approval is a review marker, not a PDF text change.
Unavailable, stale, or ambiguously matched readings cannot be applied.
The line above the differences shows how many are approved and how many
remain. Use `Ctrl+Up` and `Ctrl+Down` to jump between differences awaiting
review without approving them.

For pages with current output and another current OCR result, the thumbnails
show `?` if comparison is needed and `!` if differences still need review.
The tooltip gives the remaining difference count. Document OCR statistics
show clickable page counts for both states, separately from page confirmation.
Only differences you can approve and unresolved saved corrections count;
informational “missing from output” entries do not. Rerunning OCR or changing
the output engine requires a new comparison.

Use **Omit selected text** to exclude a hallucinated word or selected group
from the output and PDF without changing the original OCR or scan. Select the
omitted entry in the list and use **Restore omitted text…** to undo it. An
omission is tied to the output engine and recognized source text; if these
change, PDF export is blocked until the omission is restored or reviewed.
Chandra Markdown can contribute only where its words are unambiguously matched
using surrounding context. Unverified or externally modified Markdown is
displayed but does not contribute to suggestions.
When the engines split text differently, a unique context match can suggest a
whole group, for example replacing `500 C.` with `500°C.`. The displayed crop
and reading cover the whole group; approval is still required. Group matching
is limited to up to three words within a single OCR line and needs matching
context on both sides. At an OCR line break, matching word parts can also
confirm a hyphenated reading. Chandra may show the whole word for context,
but applying a reading edits only the selected part, not the next line.

If a split word is listed as separate differences, select its parts directly
in **Selected output (used for PDF)**. You can select two or three neighboring
words on the same OCR line. The crop and preview show the full selected words.
Enter the joined word (for example, `martenzitu` for `martenzi tu`) and press
`Ctrl+Enter` or click **Apply correction to PDF**. The new box covers all selected
words; the original OCR stays unchanged.

Approved text replacements are saved separately from the original engine
results and apply to the selected PDF output, including after switching engines. The
ordinary word editor remains disabled. If a correction cannot be matched
unambiguously after changing the output or rerunning OCR, it is listed for
review and PDF export is blocked until it is resolved or removed. Confirmed
pages cannot be changed.

## Keep the local data separate

The OCR repositories contain only source code and documentation. Keep model
weights, scan images, OCR output, local engine configuration, and each
project's `.venv` on the local machine; obtain model files from their
respective upstream sources. Each launcher uses its own project's `.venv` and
does not install dependencies automatically. Chandra Markdown and extracted
assets are generated data; keep them with the scan output, not in source
control.
