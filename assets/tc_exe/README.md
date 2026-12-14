# Total Commander 11.58.1 x64 - extracted executable resources

This tree is a reproducible dump of the icon, cursor and bitmap resources in
`TOTALCMD64.exe` (PE32+, 10,704,608 bytes).

* Source: `D:\Tools\Total Commander 11.58.1\Total Commander\totalcmd\TOTALCMD64.exe`
* SHA-256: `a82a626b1d5bee9b8541e3f01677a50145113bc45bea8c371cdcfde4fe7a896a`
* Generated: 2026-12-13T20:15:34+00:00
* Extractor: `tools/extract_tc_exe_resources.py` (Windows Python 3.14.3, pefile, Pillow)
* Manifest: `manifest.json` (IDs, names, languages, dimensions, byte hashes, file paths)

## Counts

| Resource | Count | Notes |
|---|---:|---|
| RT_GROUP_ICON | 62 | one multi-size `.ico` each |
| RT_ICON | 210 | embedded images, all referenced |
| Icon directory entries | 210 | 210 PNGs (one per entry) |
| RT_GROUP_CURSOR | 20 | one `.cur` each |
| RT_CURSOR | 20 | all referenced |
| RT_BITMAP | 115 | 115 `.bmp` + 115 `.png` |
| Standalone RT_ICON | 0 | not referenced by any group |
| Standalone RT_CURSOR | 0 | not referenced by any group |

Icon directory entries by pixel size: 16px=113, 24px=23, 32px=67, 40px=1, 48px=4, 64px=1, 256px=1.
Bitmap bit depths: 4bpp=64, 24bpp=51.
Cursor image sizes: 32x32=20.

## Main application icon

`MAINICON` is the main application icon group. It is a **named** RT_GROUP_ICON
resource (`id = null`); there is no numeric RT_GROUP_ICON ID 1 in this file.
Its reconstructed multi-size icon is `icons/icon_MAINICON.ico` and contains:

| Size | Depth | Stored as |
|---|---|---|
| 16x16 | 4 bpp | dib |
| 16x16 | 8 bpp | dib |
| 16x16 | 32 bpp | dib |
| 24x24 | 8 bpp | dib |
| 24x24 | 32 bpp | dib |
| 32x32 | 4 bpp | dib |
| 32x32 | 8 bpp | dib |
| 32x32 | 32 bpp | dib |
| 40x40 | 32 bpp | dib |
| 48x48 | 32 bpp | dib |
| 256x256 | 32 bpp | png |

## Naming and layout

* `icons/icon_<id>.ico` or `icons/icon_<NAME>.ico` - reconstructed group icon.
  The directory entries and exact RT_ICON blobs are preserved in group order.
* `icons/icon_<id>_<W>x<H>_<bpp>bpp.png` - one PNG per icon-directory entry.
  When a group has both 4-bpp and 8-bpp images at the same size, both are kept
  (suffix includes bpp). PNG entries are copied byte-for-byte; DIB entries are
  decoded from their palette/alpha/AND mask to RGBA, never upscaled.
* `cursors/cursor_<id>.cur` or `cursors/cursor_<NAME>.cur` - reconstructed
  cursor group. `cursors/cursor_<id>_32x32.png` is the preview.
* `bitmaps/bmp_<ID-or-NAME>.bmp` - original RT_BITMAP payload with only the
  mandatory 14-byte BITMAPFILEHEADER prepended (pixels are not re-encoded).
  `bitmaps/bmp_<ID-or-NAME>.png` is a Pillow preview. Magenta (`#FF00FF`) is
  Total Commander's transparency color key in many of these bitmaps; the
  previews deliberately preserve it instead of guessing at alpha.
* `icons_16.png`, `icons_32.png`, `cursors.png`, `bitmaps.png` - labelled
  contact sheets. Icons use the highest-depth native image at that size;
  missing sizes are marked `*` and use the nearest native image scaled with
  nearest-neighbour.

## Anomalies and validation

* Broken group references / undecodable images: **0**.
* Icon-group declared dimension mismatches: **0**.
* Cursor-group declared dimension mismatches: **20** of 20 groups.
  The RT_GROUP_CURSOR records in this executable use 14-byte icon-style
  entries and their declared width/height (40x16, or 32x64 for the two
  LAZARUS splitter cursors) do not match the embedded RT_CURSOR payloads (all
  are 32x32, with the real hotspot stored in the first 4 bytes of each
  RT_CURSOR). The `.cur` files therefore use the authoritative DIB dimensions
  and payload hotspot; the raw group metadata is preserved in `manifest.json`
  and all warnings are listed under `issues`. A native `LoadCursorW` probe of
  the original RT_GROUP_CURSOR resources confirms those 32x32 dimensions and
  the hotspots used for the `.cur` files.
* ICO validation: 62/62 readable by Pillow,
  62/62 accepted by Win32 `LoadImageW`.
* CUR validation: 20/20 accepted by Win32
  `LoadCursorFromFileW`.
* All 210 RT_ICON and all 20 RT_CURSOR
  resources are referenced by a group, so no standalone image needs a
  synthetic icon/cursor container.

## Reproduce

```bat
py -3 TCClone\tools\extract_tc_exe_resources.py
```

The script deletes and rebuilds only the three asset subdirectories and the
generated files in `assets/tc_exe`; it does not touch TCClone source code.
