# WCMICON2.DLL icon assets

Reproducible, pixel-accurate extraction of every icon group and cursor group in `WCMICON2.DLL`.

* Source: `D:\Tools\Total Commander 11.58.1\Total Commander\totalcmd\WCMICON2.DLL` (1,553,920 bytes)
* SHA-256: `ab8de3d06f75c658cb6f5d50e4b1665ac29413d13a24bf3c9f050068a2467103`
* Generated: 2026-12-13T20:29:40+00:00
* Extractor: `TCClone\tools\extract_wcmicons.py` (Python 3.14.3, pefile 2024.8.26, Pillow 12.2.0)
* Manifest: `manifest.json`

## Counts

| Item | Count |
|---|---:|
| RT_GROUP_ICON groups | 87 |
| Icon PNGs (one per embedded image) | 348 |
| Canonical size PNGs | 348 |
| Multi-size `.ico` files | 87 |
| RT_GROUP_CURSOR groups | 0 |
| Cursor `.cur` files | 0 |
| Cursor 32x32 previews | 0 |

Embedded images by size: 16x16=87, 24x24=87, 32x32=87, 48x48=87.
Embedded images by bit depth: 32bpp=348.
Distinct native-size combinations per group: 16+24+32+48 (87 groups).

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

This library contains no 256x256 images. The canonical set is limited to the native sizes actually present; 256px images were not synthesized.

WCMICON2.DLL stores one 32-bpp rendition at each of 16, 24, 32 and 48 px.

## Cursors

No `RT_CURSOR` or `RT_GROUP_CURSOR` resources exist in this DLL. The `cursors/` folder contains only a short note, and `manifest.json` has `cursor_count: 0` and an empty `cursors` array.

## Validation and anomalies

* Failed groups: **0**; error records: **0**.
* ICO validation: 87/87 accepted by Pillow and Win32 `LoadImageW` at every native size.
* Groups with only one native size: **0**.

## Reproduce

```bat
py -3 TCClone\tools\extract_wcmicons.py
```

The script rebuilds only `TCClone\assets\wcmicons`, `TCClone\assets\wcmicon2` and this extractor's output. Add `--only wcmicons` or `--only wcmicon2` to rebuild one library, or `--keep-existing` to leave existing files in place before overwriting.
