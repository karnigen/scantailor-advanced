# ScanTailor project XML keys: format 3 vs. format 4

## Scope

This document compares project-format XML used by ScanTailor releases. Format 3 is the format
used by `v1.1.1`; format 4 starts with `v1.2.0`. Both formats use XML under the `<project>` root,
not JSON.

The table is about serialized keys and compatibility behavior. It is not a complete XML schema.
Runtime validation and migration must be verified with real project files.

## Root and path keys

| Key | Format 3 | Format 4 | Meaning / compatibility |
|---|---|---|---|
| `<project version>` | `3` | `4` | Format number. The reader supports formats 3 and 4; saving a v3 project writes format 4. |
| `<project outputDirectory>` | Absolute path in older v3 files; may be relative in later v3 files | Relative path when possible, including `..` | Directory for generated output. The v4 writer stores it relative to the project file when the path is on the same filesystem/drive. |
| `<project layoutDirection>` | `LTR` or `RTL` | `LTR` or `RTL` | User-interface layout direction. |
| `<directory path>` | Absolute path in older v3 files | Relative path when possible, including `..` | Directory containing source files. The reader resolves v4-relative paths from the project-file directory. |

## Filter keys

| XML location / key | Format 3 | Format 4 | Meaning |
|---|---|---|---|
| `<fix-orientation><image-settings>...` | Rotations and settings | Still supported | Per-image orientation and fix-stage data. |
| `<fix-orientation><image><trim enabled left right top bottom>` | Not part of the format-3 writer | Optional in v4 | Inward crop from the source image edges, in source pixels. `enabled="1"` enables trimming. |
| `<deskew algoContentBased>` | Present in v1.1.1 source | Present | `1` selects content-based deskew behavior; `0` uses the alternative/top-edge behavior. |
| `<deskew><params angle>` | Present | Present | Deskew angle in degrees. |
| `<deskew><params mode>` | `auto` or `manual` | `auto` or `manual` | Deskew algorithm/parameter mode. |
| `<deskew><params oblique>` | Present in later v3 files; absent in pages saved before oblique existed | Present | Oblique/shear angle in degrees. When `oblique`, `oblique-mode`, and `autoOblique` are all absent, the reader keeps oblique correction off at angle 0. |
| `<deskew><params><dependencies algoContentBased>` | Not written | `1` or `0` when known | Records which deskew algorithm produced the automatic angles. Missing data is treated as stale so automatic results are recomputed. |
| `<deskew><params oblique-mode>` | Not written | `auto` or `manual` | Separate mode for automatic or manual oblique correction. Off is stored as `manual` plus `oblique-disabled="1"` so older readers do not enable shear. |
| `<deskew><params oblique-disabled>` | Not written | `1` only for Off | Distinguishes Off from Manual at 0°. The current reader checks this before `oblique-mode`. |
| `<deskew><params autoOblique>` | Legacy boolean in an intermediate v4 implementation | Reader compatibility fallback | Legacy `1`/`0` representation for automatic oblique correction. The current reader prefers `oblique-disabled`, then `oblique-mode`, then `autoOblique`; it falls back to `mode` only when an `oblique` value exists. |
| `<page-layout><page><params placementWarning>` | Not written | Optional `1` | The previous content position could not be preserved after changing the content box. A manual margins adjustment clears the warning; a missing attribute means no warning. |
| `<page-number-check><page><region><point x y>` | Not written | Four points when a per-page region is stored | Region corners normalized to the original scan. Legacy regions without points use the surrounding `region` rectangle. Pending copies use `region-space="filtered"` and are resolved when the target page is processed. |
| `<page-number-check><page confirmed-number>` | Not written | `1` or `0` | A confirmed manual or OCR page label remains valid when OCR settings or the region change and is not overwritten by OCR. If absent, a nonempty manual label is treated as confirmed for compatibility. `processed="0"` marks a stale OCR candidate, which is still preserved for review. |
| `<page-number-check><page page-warp-key>` | Not written | Optional | Dewarp geometry at the time of OCR. A change makes unconfirmed OCR results stale. Result bounds remain relative to the original Page Number Check preview. |
| `<page-number-check filtered-characters>` | Not written | String, possibly empty | Characters removed from OCR page labels. An absent attribute uses the default punctuation filter. Manual labels are not filtered. Changing the filter makes unconfirmed OCR results stale. |
| `<dewarp><page id mode depth auto-key><curves>` | Not written | Optional per-page dewarp settings | Mode is `off`, `auto`, or `manual`. Curves are stored in original scan coordinates. `auto-key` identifies the source, page geometry, depth, and detector revision used for automatic detection. Legacy Output dewarp options are ignored. |
| `<output-params><image page-warp-key>` | Not written | Present only for dewarped output | Identifies the nonlinear transform used to generate the output image so a guide or depth change invalidates it. |
| `<document-ocr languages><page id geometry model confirmed>` | Not written | Optional document OCR | `id` maps to the original project `PageId` (source image, source page and logical sub-page), not to a recognized text position. `model` identifies the editable result, normally `tesseract`. `geometry` fingerprints the processed OCR raster pixels, dimensions and DPI. |
| `<paragraph block ocr-language language-override text-language><line><word>` | Not written | Editable document text | Paragraphs, lines and words are stored in reading order with pixel boxes on the OCR page. Line baselines use hOCR slope and intercept. A paragraph's requested model override, models actually used and human language label are distinct. |
| `<recognition-statistics>` under a document OCR page | Not written | Optional Tesseract run metadata | Stores the single Tesseract pass's word-box count and elapsed time. Legacy Otsu/Ovis statistics remain readable for existing projects. |
| `<ocr-results><result model geometry>` under a document OCR page | Not written | Optional named OCR results | Results are keyed by engine and kept separate from editable text. New full-page Tesseract runs save their original paragraph, line, and word structure; docTR runs save a separate structure, word confidence, raster size and DPI, and model identifiers when supplied by the helper. The `geometry` key identifies the exact processed raster for each result. A legacy result may instead contain Markdown or a flat word list. Legacy `<gpt-6-luna>` entries are loaded into this collection. Older application versions may discard the new structured results when saving. |
| `<ocr-review-approvals><approval geometry output-model>` | Not written | Optional review markers | Marks unchanged output by geometry, model, box and exact text; it does not change PDF text. |
| `<ocr-comparison-review geometry output-model pending>` | Not written | Optional comparison summary | Holds the remaining actionable differences for the last complete comparison of the current OCR results. It does not confirm or lock the page. |
| `<ocr-corrections><correction omitted omission-model omission-source>` | Not written | Optional omission metadata | An omitted correction removes the matched source text only for the recorded output model and source; mismatches block PDF export. Older application versions do not understand omissions and may export omitted text. |
| `<ocr-corrections><correction anchor-model anchor-source anchor-count>` | Not written | Optional group anchor | Identifies the selected source group when nearby punctuation would otherwise cause ambiguous geometric matches. Other models or changed text do not use this disambiguation. |

| `<color-or-grayscale fillOutsidePageBox>` | Not written | `1` or `0`; default `0` | Fill areas outside the original page box instead of only regular margins/offcut areas. |
| `<color-or-grayscale wienerCoef>` | Already written by `v1.1.1` | Present | Wiener denoising coefficient. Valid range is approximately `0..1`; values outside the range are reset to `0`. |
| `<color-or-grayscale wienerWinSize>` | Already written by `v1.1.1` | Present | Wiener filter window size. Values below `3` are reset to the default `5`. |
| `<color-or-grayscale fillingColor>` | `background`, `white`, or `black` | Same | Requested filling color. |

### Optional docTR OCR

Configure the local docTR launcher under **Settings → External tools**, or make
`doctr` available on the application's `PATH`. The launcher accepts an input PNG
and `--output` JSON in the docTR export format; models and Python dependencies
are managed separately; see [Installing optional docTR and PERO OCR](external-ocr-setup.md)
for setup requirements. The green launcher status only checks whether it is
executable; **Test OCR** runs a sample through the models and may take longer.
With a compatible docTR launcher on POSIX, the local server reuses the loaded
models and exits after five minutes idle or after its last client exits.
**Stop docTR server** refuses to stop it while another client or OCR is using it.
After full-page Tesseract OCR, **Run docTR on this page**
saves its result without changing editable text or manual corrections. A failed
or empty run keeps the previous result. Confirmed pages must first be unlocked.
The results are stored in the project; model weights and credentials are not.
**Compare OCR results** displays both originals and the editable PDF text.
It groups overlapping word boxes to highlight differences, including unmatched
words and differences in segmentation, and can replace a selected editable word
with a word selected in docTR. Older projects may not contain the Tesseract
original; results from a different OCR input are marked outdated and cannot
be applied.

### Optional PERO OCR

Configure the PERO launcher and model configuration under **Settings → External
tools**. PERO runs as a separate Python project; its dependencies and model
weights are not included with ScanTailor. See
[Installing optional docTR and PERO OCR](external-ocr-setup.md) for installation,
model setup, and CPU/GPU requirements.

## Common project keys

Both versions use the same project-level data model for:

- `<directories>` and `<directory>`
- `<files>` and `<file>`
- `<images>` and `<image>`
- `<pages>` and `<page>`
- `<file-name-disambiguation>`
- `<filters>`
- `<size>` and `<dpi>`
- `<source_file>`
- page and content geometry elements

Attribute order in XML is not significant. Differences in numeric geometry, modification time,
file size, or processing values may result from a separate project or a later processing state;
they do not by themselves prove a format change.

## Format-3 compatibility and saving

The reader accepts format 3 and reports the known format-4 defaults before opening it. Opening
does not modify the source file. Saving writes format 4 and preserves an existing v3 file first
as a unique `<project-file>.v3.bak` (or `.v3.1.bak`, etc. if that name already exists). Save As
to a new file leaves the original v3 file untouched.

The compatibility warning reports the actual missing trim, fill, and oblique-mode data found in
the project, plus path values that the writer will store relatively where possible. Known
defaults are:

- Missing `<trim>` data means `enabled=0`, `left=0`, `top=0`, `right=0`, and `bottom=0`.
- Missing `fillOutsidePageBox` means `0`.
- `oblique-disabled="1"` selects Off. Otherwise, a missing `oblique-mode` falls back to
  `autoOblique` (`1` = auto, `0` = manual). If `autoOblique` is also absent but `oblique` exists,
  the deskew `mode` is used (`manual` = manual; other or missing values = auto). If all three
  oblique attributes are absent, oblique correction is Off at angle 0, regardless of deskew mode.

Default-parameter profiles (`.stp`) also accept versions 3 through the current project version.
Newly written profiles use the current version.

## Is changing only `version="3"` to `version="4"` enough?

It is not necessary for this application: the reader accepts v3 directly and uses the
compatibility behavior above. Manually changing the version string remains an unreliable
workaround for other builds because it does not convert or validate any other project data.

Manual replacement can appear to work when:

- the rest of the XML structure is already compatible;
- missing v4 keys receive valid defaults;
- no v3-only value or representation requires conversion;
- source paths and the project location allow the relative/absolute path data to resolve.

Examples of compatibility behavior:

- Missing `<trim>` data means trimming is disabled.
- Missing `fillOutsidePageBox` means `0`.
- Missing `wienerCoef` reads as `0.0`.
- Missing `wienerWinSize` may be defaulted or validated to `5`.
- Missing `oblique-mode` can fall back to legacy `autoOblique`, or to the deskew `mode` when an
  `oblique` value exists. If `oblique`, `oblique-mode`, and `autoOblique` are all missing, the
  reader selects Off at angle 0. A present `oblique-disabled="1"` explicitly selects Off.

The practical result still depends on the old project and must be tested. Keep the original
backup until the converted project has been opened and verified.

## Adding a key

When documenting or implementing a new serialized key, cover all four surfaces:

1. The C++ field and valid/default value.
2. XML serialization in `toXml()` or `saveSettings()`.
3. XML loading in the constructor or `loadSettings()`.
4. Compatibility behavior when the key is absent.

Prefer backward-compatible defaults and fallback parsing. Do not infer that missing XML keys
have no effect: some missing keys change to automatic mode or enable/disable a feature.
