# WCMICONS.DLL icon assets

Reproducible, pixel-accurate extraction of every icon group and cursor group in `WCMICONS.DLL`.

* Source: `D:\Tools\Total Commander 11.58.1\Total Commander\totalcmd\WCMICONS.DLL` (638,736 bytes)
* SHA-256: `23498765aeb0f74007ecd45a8eb83d64d839ad8cacfce59f1d77621583dd61ef`
* Generated: 2026-12-13T20:29:38+00:00
* Extractor: `TCClone\tools\extract_wcmicons.py` (Python 3.14.3, pefile 2024.8.26, Pillow 12.2.0)
* Manifest: `manifest.json`

## Counts

| Item | Count |
|---|---:|
| RT_GROUP_ICON groups | 87 |
| Icon PNGs (one per embedded image) | 522 |
| Canonical size PNGs | 261 |
| Multi-size `.ico` files | 87 |
| RT_GROUP_CURSOR groups | 0 |
| Cursor `.cur` files | 0 |
| Cursor 32x32 previews | 0 |

Embedded images by size: 16x16=174, 24x24=174, 32x32=174.
Embedded images by bit depth: 4bpp=261, 8bpp=261.
Distinct native-size combinations per group: 16+24+32 (87 groups).

## 0-based index mapping

Total Commander addresses icons by a 0-based index. This tree uses the same convention:

`index` is the position of the `RT_GROUP_ICON` resource after sorting its numeric resource ID ascending. Thus `idx000` is resource ID 1, `idx001` is resource ID 2, ... `idx086` is resource ID 87.

`idxNNN_idRRR_16.png` therefore means: 0-based index `NNN`, resource ID `RRR`, native 16x16 image. Cursors use a separate 0-based sequence over `RT_GROUP_CURSOR`.

## Files

* `idxNNN_idRRR_<size>.png` - canonical PNG for each distinct native size.
  Canonical means the highest bit depth available at that size; no image is ever resized from another size.
* `entries/idxNNN_idRRR_<W>x<H>_<bpp>bpp.png` - one PNG for *every* embedded image, including lower-bit-depth variants that share a size with a higher-quality one.
* `idxNNN_idRRR.ico` - multi-size ICO containing every source image. Directory entries are ordered by size and highest bit depth first; DIB payloads are normalized by stripping only trailing alignment padding so standard decoders find the AND mask.
* `cursors/idxNNN_idRRR.cur` plus `_32.png` - cursor group and 32x32 preview.
* `contact_16.png`, `contact_32.png` - 4x nearest-neighbor contact sheets, labelled with index and resource ID.
* `manifest.json` - per-group IDs, sizes, hashes, source entries, validation.

## Sizes and variants

This library contains no 48x48 or 256x256 images. The canonical set is limited to the native sizes actually present; missing sizes were not synthesized.

WCMICONS.DLL stores two renditions at each of 16, 24 and 32 px: a 4-bpp version and an 8-bpp version. The 8-bpp rendition is canonical (that is what Windows selects on a modern display); both renditions are kept under `entries/` and inside every `.ico`.

## Cursors

No `RT_CURSOR` or `RT_GROUP_CURSOR` resources exist in this DLL. The `cursors/` folder contains only a short note, and `manifest.json` has `cursor_count: 0` and an empty `cursors` array.

## Validation and anomalies

* Failed groups: **0**; error records: **0**.
* ICO validation: 87/87 accepted by Pillow and Win32 `LoadImageW` at every native size.
* Groups with only one native size: **0**.
* Informational records: **13** (see `issues` in `manifest.json`).
* 13 groups (IDs 6, 7, 10, 11, 14, 22, 25, 26, 34, 37, 42, 53, 58) store their RT_ICON payloads in language 2055 while the group resource is language 0; lookup by resource ID resolved these, and each affected group is recorded in `manifest.json`.
* All DIB payloads carry 8 trailing alignment bytes. They are ignored by the decoder and stripped when assembling `.ico`/`.cur` files; pixel data is unchanged.
* The `.ico` files contain both the 4-bpp and 8-bpp rendition at each size. Pillow's ICO reader selects the 4-bpp entry by default; use the canonical `_16.png`/`_24.png`/`_32.png` files (or `IcoImageFile.getimage(size, bpp=8)`) for the 8-bpp rendition.

## Reproduce

```bat
py -3 TCClone\tools\extract_wcmicons.py
```

The script rebuilds only `TCClone\assets\wcmicons`, `TCClone\assets\wcmicon2` and this extractor's output. Add `--only wcmicons` or `--only wcmicon2` to rebuild one library, or `--keep-existing` to leave existing files in place before overwriting.
