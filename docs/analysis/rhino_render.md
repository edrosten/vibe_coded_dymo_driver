# Rhino OEM rendering plug-ins: rhino6000.dll / rhino6500.dll (+ GPDs)

Internal working document. Static analysis only; nothing here has been tried on a printer.
Labels: **FACT** = the decompiled code / file literally says this. **INFERENCE** = interpretation. **UNKNOWN** = not determinable from these files.

Sources: Ghidra C + objdump of the i386 builds (addresses below are i386 unless marked `amd64:`), cross-checked against the amd64 Ghidra C; tables read with pefile from the raw DLLs (script: `/tmp/claude-1000/s/455369131167/scratchpad/re/rhino_render/dump.py`, `amd.py`). An independent re-implementation of the encoder used to produce the hex examples is `/tmp/claude-1000/s/455369131167/scratchpad/re/rhino_render/sim.py` (scratch, may be cleaned up; the pseudo-code in section 8 is the same logic).

SHA-256: i386 rhino6000.dll `f0e36f6b...5245`, i386 rhino6500.dll `cb755047...82a2`, amd64 rhino6000.dll `e7a86996...b7b5`, amd64 rhino6500.dll `9c66787f...49dc`. PE timestamps 0x46d5d7d0..eb (2007-08-29).

## 0. Headline findings

- FACT: the plug-in emits only `1B 42 n` (ESC B), `1B 44 n` (ESC D), `16` (SYN, with or without data), `1B 45` (ESC E), plus one **private non-printer byte** (width code 01..05) as the very first byte of the job. `1B 43 n` (ESC C, tape colour) is not in the DLL; it is the GPD `TapeCassetteColor` CmdSelect string and is emitted by Unidrv itself. No `1B 41` (status) is emitted by the plug-in (that is the language monitor's business).
- FACT: the 6000 and 6500 DLLs have byte-identical code. They differ only in a constants table (section 4), the registry key string, and resource/version bytes.
- FACT: the wire bit order is produced by reversing the order of the 16 line bytes without reversing the bits in each byte. Net effect: scanline pixel at MSB-first position `q` (after the shift) becomes head dot `d = 127 - q`, stored at byte `d / 8`, bit `d % 8` (LSB first). This confirms the prior-art "LSB-first" claim from the code.
- FACT: every non-blank line is sent as `[1B 42 first]` (only when `first` changed) + `1B 44 n 16` + n data bytes, with leading and trailing zero bytes trimmed. Blank lines are counted and flushed as `1B 44 00` + k x `16`.

## 1. COM / Unidrv structure

### 1.1 Exports and class factory
- FACT: exports `FilterGraphics` (0x700034e8, ordinal 1), `DllCanUnloadNow` (0x70002ec8), `DllGetClassObject` (0x70003335). The exported `FilterGraphics` is the same function that sits in IPrintOemUni vtable slot 15.
- FACT: `DllGetClassObject` accepts CLSID at 0x700014ac = `{6D6ABF26-9F38-11D1-882A-00C04FB961EC}` (INFERENCE: the DDK sample CLSID_OEMRENDER). Class factory vtable at 0x70001528.
- FACT: object vtable at 0x700014c0; QueryInterface (0x70002354) accepts IID_IUnknown (0x700015dc) and 0x7000149c = `{D67EBBF0-78BF-11D1-9480-00A0C90640B8}` (INFERENCE: IID_IPrintOemUni). PublishDriverInterface (0x70002418) queries the helper for 0x7000148c = `{D67EBBF1-...}` (INFERENCE: IID_IPrintOemDriverUni) and stores it at `this+8`.

### 1.2 IPrintOemUni vtable (0x700014c0, 26 slots; slot names are the standard interface order, INFERENCE; addresses FACT)
| Slot | Method | Address | Behaviour (FACT) |
| --- | --- | --- | --- |
| 0-2 | QueryInterface / AddRef / Release | 70002354 / 70002e98 / 70002f22 | |
| 3 | GetInfo | 7000239e | mode 1 -> 'TFSM' signature 0x4d534654, mode 3 -> version 1 |
| 4 | DevMode | 700024e7 -> 70001ff4 | 16-byte private devmode {size 0x10, sig, ver 1, 0}; no settings in it |
| 5 | EnableDriver | 70002448 -> 700020b8 | returns hook table: version 0x10000, 29 entries at 0x70001090 |
| 6 | DisableDriver | 7000245e | releases helper |
| 7 | EnablePDEV | 7000248d -> 700020d6 | allocates the 0xb0-byte OEM PDEV (1.4) |
| 8 | DisablePDEV | 7000247f -> 70002081 | frees it |
| 9 | ResetPDEV | 700024c9 -> 70002091 | copies page number (+0x7c) and label length (+0xa4) old -> new |
| 10 | PublishDriverInterface | 70002418 | |
| 11 | GetImplementedMethod | 700024f7 | see 1.3 |
| 12 | DriverDMS | 70002e3e | E_NOTIMPL |
| 13 | CommandCallback | 700029e9 | E_NOTIMPL |
| 14 | ImageProcessing | 700029f1 | returns S_OK, does nothing |
| 15 | **FilterGraphics** | **700034e8** | the raster path |
| 16-25 | Compression, HalftonePattern, MemoryUsage, TTYGetInfo, DownloadFontHeader, DownloadCharGlyph, TTDownloadMethod, OutputCharStr, SendFontCmd, TextOutAsBitmap | 70002e1e, 70002e26, 70002e2e, 700029e9, 70002e36, 700029e9, 70002e36, 700029e9, 70002e36, 70002e46 | all E_NOTIMPL (0x80004001) |

### 1.3 GetImplementedMethod (0x700024f7) string table
FACT (capstone walk of the function, `gim.py`): returns **S_OK (0) only for "GetInfo" (0x70001400) and "FilterGraphics" (0x700013f0)**. Returns 0x80004005 for: HalftonePattern, EnableDriver, EnablePDEV, "DiableDriver" (sic, 0x70001384), DisablePDEV, DriverDMS, DevMode, DownloadFontHeader, DownloadCharGlyph, CommandCallback, Compression, ImageProcessing, TextOutAsBitmap, TTDownloadMethod, TTYGetInfo, SendFontCmd, ResetPDEV, OutputCharStr, MemoryUsage. Anything else: S_FALSE (1).
INFERENCE: Unidrv therefore uses only FilterGraphics as an optional rendering callback (no CommandCallback, no ImageProcessing, no Compression); EnableDriver/EnablePDEV are called by Unidrv regardless of this answer, which is how the DDI hooks get installed.

### 1.4 DDI hooks (table at 0x70001090, 29 x {index, function}); FACT for index/address, INFERENCE for the winddi.h names
Only four do anything; all others forward to the saved Unidrv function pointer (saved in the PDEV at offset 4*i in table order) or are stubs.
| DDI index | Name | Hook | What it adds |
| --- | --- | --- | --- |
| 35 | DrvStartDoc | 70001ce0 | zero lines-in-page; write the private width-code byte (FUN_70002c3f); then call Unidrv's StartDoc |
| 33 | DrvStartPage | 70001980 (amd64: 70001f00) | call Unidrv's StartPage first; then inter-page cut or chain mark; then leader |
| 32 | DrvSendPage | 70001afe (amd64: 70002170) | call Unidrv's SendPage first (INFERENCE: the FilterGraphics calls for the page happen inside it); then flush buffered lines (LeftAligned), trailer; page++ |
| 34 | DrvEndDoc | 70001d0d (amd64: 700024d0) | min-length padding, feed to cutter, optional ESC E; then Unidrv's EndDoc |
| 12,13,19,18,20,69,70,74,71,68,23,14,15,16,17,31,24,58,57,26,27,28,53,47,37 | RealizeBrush (stub returning 1), DitherColor, CopyBits, BitBlt, StretchBlt, StretchBltROP, PlgBlt, TransparentBlt, AlphaBlend, GradientFill, TextOut, StrokePath, FillPath, StrokeAndFillPath, Paint, LineTo, Escape, NextBand, StartBanding, QueryFont, QueryFontTree, QueryFontData, QueryAdvanceWidths, FontManagement, GetGlyphMode | 700017f6, 70001ee3, 7000169f, 70001603, 70001635, 70001667, 700016c2, 70001f49, 700016f4, 7000171a, 70001749, 70001778, 700017a1, 700017c7, 70001efd, 70001f1d, 70001cbd, 70001eb9, 70001ece, 70001e07, 70001e21, 70001e3e, 70001e61, 70001e81, 70001ea7 | pure pass-through |

### 1.5 OEM PDEV (0xb0 bytes, built in FUN_700020d6) - FACT
| Offset | Init | Meaning |
| --- | --- | --- |
| 0x00..0x73 | | 29 saved Unidrv DDI pointers (table order) |
| 0x78 | | pointer to the plug-in COM object (helper interface at object+8) |
| 0x7c | 1 | page number (1-based) |
| 0x80 | 0 | pending blank-line count |
| 0x84 | 0xffff | last dot-tab value sent with ESC B |
| 0x88..0x97 | 0 | byte vector (begin +0x8c, end +0x90, cap +0x94) used to buffer a whole page in LeftAligned mode |
| 0x98 | 0 | bytes buffered |
| 0x9c | 0 | bytes per band line (dwLen of last FilterGraphics call) |
| 0xa0 | 0 | raster lines received in this page |
| 0xa4 | 0 | "label length": lines fed since the last cut (leader + raster lines + trailer + fillers) |
| 0xa8 | GDIINFO.ulHorzRes | |
| 0xac | GDIINFO.ulVertRes | |

### 1.6 The write primitive and EVERY call site
All output goes through helper vtable slot 4 (`call [ecx+0x10]` on the interface at object+8) = `DrvWriteSpoolBuf(pdevobj, buf, cb, &written)` (FACT for the slot; name INFERENCE from the standard interface order; slot 3, `+0xc`, is used as DrvGetDriverSetting in FUN_7000228a).

| # | Function (i386 / amd64) | Call site | Bytes written (FACT) |
| --- | --- | --- | --- |
| 1 | FUN_70002c3f / amd64 70003850 (width code) | 70002e15 | 1 byte: width code 01..05 (or 00 if no option matched) |
| 2 | FUN_700021a6 / amd64 70002c60 (feed n blank lines) | 700021de | 3 bytes `1B 44 00` (only if n > 0) |
| 3 | same | 70002205 | 1 byte `16`, one call per blank line, n times |
| 4 | FUN_70003193 / amd64 70003fa0 (encode line) | 700032b5 | 3 bytes `1B 42 first` (only if first != PDEV+0x84) |
| 5 | same | 700032d6 | 4 bytes `1B 44 n 16` |
| 6 | same | 700032f1 | n data bytes |
| 7 | FUN_700017fc / amd64 70001d10 (chain mark) | 70001967 | 23 bytes `1B 42 00 1B 44 10 16` + 16 data bytes, one call |
| 8 | FUN_70001980 (StartPage hook) | 70001a07 | 2 bytes `1B 45` |
| 9 | FUN_70001d0d (EndDoc hook) | 70001df5 | 2 bytes `1B 45` |

FUN_700015ec(pdevobj, n) is a thin wrapper around #2/#3. amd64 inlines #2/#3 into the encoder as well.
There are no other DrvWriteSpoolBuf call sites: the nine addresses above are all the `call [reg+0x10]` instructions in the i386 objdump that go through the helper interface (the tenth such instruction, 0x70001660, is a DDI forwarder through the saved Unidrv pointer table).

## 2. Options and registry values read

Options are read with FUN_7000228a(feature, option) = DrvGetDriverSetting(feature) and an exact string compare (FACT). Strings (pointers at 0x70004004..0x70004084):
`LabelWidth`: Option6mm/Option9mm/Option12mm/Option18mm/Option24mm. `LabelAlignment`: Centered/LeftAligned/RightAligned. `ContinuousPaper`: OptionON/OptionOFF. `CutOptions`: CutAtPageEnd (the string `ChainMarksAtPageEnd` is present at 0x70001288 but never compared; anything that is not CutAtPageEnd is treated as chain marks). `PaperSize`: 6mmLabel, 9mmLabel, 12mmLabel, 18mmLabel, 24mmLabel, AddressLabel, LargePendaplex, SmallPendaplex, 1_3FileFolder, 1_5FileFolder.

GPD facts: defaults are Orientation LANDSCAPE_CC270, PaperSize AddressLabel, LabelWidth **Option24mm**, ContinuousPaper OptionOFF, TapeCassetteColor BlackOnWhite, LabelAlignment **Centered**, and (6500 only) CutOptions CutAtPageEnd. The 6000 GPD has **no CutOptions feature** (so that lookup never matches on a 6000; harmless because the auto-cut flag is 0). The GPD spells one option `SmallPendaflex`, the DLL compares `SmallPendaplex`: that option never matches in the DLL (FACT), so for it the width code falls through to the LabelWidth test.
Tape colour is NOT read by the DLL. The GPD sends `1B 43 nn` as `TapeCassetteColor` CmdSelect, Order DOC_SETUP.9, nn = 00 BlackOnWhite, 01 BlackOnBlue, 02 BlackOnRed, 03 BlackOnSilver, 04 BlackOnYellow, 05 BlackOnGold, 06 BlackOnGreen, 07 BlackOnFluorescentGreen, 08 BlackOnFluorescentRed, 09 WhiteOnClear, 0A WhiteOnBlack, 0B BlueOnWhite, 0C RedOnWhite (FACT, both GPDs). All other GPD command strings are empty.

Registry (FUN_700029f6, amd64 70003600): `HKLM\Software\DYMO\RHINO6000` (6500 build: `...\RHINO6500`), REG DWORD read with size 4, value 0 if key or value is missing (FACT). Values: `Leader Offset` (added to the leader line count), `Trailer Offset` (added to the trailer line count), `6mm Offset`, `9mm Offset`, `12mm Offset`, `19mm Offset` (used for Option18mm), `24mm Offset` (added to the per-width shift, in dots). INFERENCE: factory/field tuning knobs; absent on a normal install, so 0. They are signed in effect (added as 32-bit ints).

## 3. Constant tables (pefile dump; i386 VA 0x7000153c, amd64 VA 0x700017d8; both architectures identical per model)

| i386 VA | Name used here | 6000 | 6500 | Use (FACT unless noted) |
| --- | --- | --- | --- | --- |
| 153c | NORMAL_LEADER | 75 | 75 | leader/trailer base, lines |
| 1540 | MIN_LEADER | 55 | 55 | feed before cut / at end of job (INFERENCE: head-to-cutter distance, 55/180 in = 7.8 mm) |
| 1544 | ALIGNED_TRAILER | 7 | 14 | trailer when LabelAlignment is not Centered |
| 1548 | MIN_LINES_CENTERED | 0 | 0 | only reachable when flag 158d = 0; dead here |
| 154c | MIN_LINES_ALIGNED | 0 | 0 | minimum raster lines per page for Left/Right; 0 = no effect |
| 1550 | MIN_LABEL_LEN | 125 | 105 | minimum lines between cuts; short labels are padded with blank lines |
| 1554 | DPI | 180 | 180 | not referenced by output code |
| 1558 | HEAD_DOTS | 128 | 128 | bytes per full line = 128 >> 3 = 16 |
| 155c | (unused) | 7 | 7 | UNKNOWN, no reference found |
| 1560 | CONTINUOUS_GAP | 6 | 6 | blank lines before and after each page when ContinuousPaper = ON |
| 1564..1574 | SHIFT_CUSTOM[6,9,12,18,24 mm] | 42,33,21,0,0 | 42,32,21,0,0 | shift when DEVMODE.dmPaperSize == 256 (DMPAPER_USER) |
| 1578..1588 | SHIFT_STD[6,9,12,18,24 mm] | 46,40,32,16,0 | 49,39,28,14,0 | shift for the named paper sizes |
| 158c | F_AUTOCUT | 0 | 1 | ESC E is only ever sent when 1 |
| 158d | F_DIRECT_CENTER | 1 | 1 | 1: only LeftAligned is page-buffered; 0 would buffer everything except RightAligned |
| 158e | F_FLUSH_BLANKS | 1 | 1 | flush pending blank lines at page end in continuous mode |
| 158f | F_CHAIN_FIRST_PAGE | 0 | 0 | chain mark before page 1 in continuous mode |
| 1590 | F_CHAIN_AT_END_SHORT | 1 | 0 | chain mark at EndDoc in continuous mode if label shorter than MIN_LABEL_LEN |
| 1591 | F_CHAIN_STYLE | 1 | 1 | 1: two short tick marks per width (section 5); 0: a full line of 0x99 |
| 1592 | F_REVERSE_BYTES | 1 | 1 | reverse the 16 line bytes before sending |
| 1593 | F_CUT_OPTION_AT_END | 0 | 1 | at EndDoc, send ESC E only if CutOptions == CutAtPageEnd |
| 1594..1598 | WIDTH_CODE[6,9,12,18,24 mm] | 01 02 03 04 05 | 01 02 03 04 05 | private first byte |

How the index-to-width mapping is known (FACT): each table entry is selected by an explicit chain of LabelWidth string compares in FUN_70002f53 (amd64 70003c30): Option6mm -> 1564/1578, Option9mm -> 1568/157c, Option12mm -> 156c/1580, Option18mm -> 1570/1584, Option24mm -> 1574/1588; same pattern for the width codes in FUN_70002c3f.
The "names" are mine; the layout strongly resembles DYMO's GPL CUPS LabelManager driver constants (NormalLeader 75 / MinLeader 55 / head 128) quoted in the prior-art file (INFERENCE, secondary).

Full list of differing bytes between the 6000 and 6500 i386 files (cmp): PE timestamp/checksum, table entries 1544, 1550, 1568, 1578, 157c, 1580, 1584, flags 158c, 1590, 1593, the digit in the registry key string (6000 -> 6500) and resource strings. The Ghidra C of the two builds differs in exactly one line (the registry key symbol), on both architectures.

## 4. Raster line handling

### 4.1 What FilterGraphics receives
FACT: `FilterGraphics(this, pdevobj, pBuf, dwLen)` is called once per raster line (it counts one line per call: PDEV+0xa0++ and +0xa4++). GPD: `*OutputDataFormat: H_BYTE`, `RotateRaster?: FALSE`, 180x180 dpi, `*PrinterType: SERIAL`.
FACT: "line width in pixels" W is taken as GDIINFO.ulHorzRes if DEVMODE.dmOrientation == 1 (portrait) else GDIINFO.ulVertRes (FUN_70002a62). INFERENCE: so a band line always runs across the tape (the portrait X axis of the GPD page: PrintableArea X = 38 / 50 / 68 / 112 / 128 dots for 6 / 9 / 12 / 18 / 24 mm; 68 for the Pendaflex/FileFolder sizes, 128 for AddressLabel), and successive lines advance along the tape; in the default landscape orientation Unidrv does the 90-degree rotation before the plug-in sees the data. dwLen is expected to be ceil(W/8) (INFERENCE; the code just uses dwLen as given).
FACT: `pad = (8 - W % 8) % 8`; the last byte of each band line is ANDed with `0xFF << pad` (FUN_70002a90): the unused low bits of the last byte are cleared. So the band is MSB-first: pixel p is bit `7 - p%8` of byte `p/8`.
UNKNOWN from this DLL: which physical tape edge pixel 0 is, and whether the first line delivered is the left or right end of the label as read (depends on Unidrv's landscape rotation; DDK docs say LANDSCAPE_CC270 rotates 270 degrees counter-clockwise).

### 4.2 Direct path vs buffered path
FACT (FilterGraphics 0x700034e8, with F_DIRECT_CENTER = 1 in both builds):
- LabelAlignment == LeftAligned: the line is appended to the page buffer; nothing is sent until SendPage. At SendPage (FUN_700035eb, amd64 70004800) the lines are replayed **last line first**, each with its bytes in reverse order and each byte bit-reversed (FUN_70002c11), i.e. the page is rotated 180 degrees, then each goes through the encoder.
- Centered or RightAligned: the line goes straight to the encoder (FUN_70003193).
INFERENCE: "LeftAligned" makes the end of the label come out first so that the short trailer (7/14 lines) ends up at the other end; the names refer to where the text sits relative to the fixed leader.

### 4.3 Encoder FUN_70003193 (amd64 70003fa0) - FACT
1. `N = HEAD_DOTS >> 3 = 16`. Allocate a 16-byte zeroed line.
2. `shift = (dmPaperSize == 0x100 ? SHIFT_CUSTOM : SHIFT_STD)[width] + registry("<w>mm Offset")`; if LabelAlignment != RightAligned, `shift -= pad` (FUN_70002f53).
3. Copy the band line into the 16-byte line shifted by `shift` bit positions in MSB-first order: source bit position q goes to position q + shift (FUN_70002bb9 -> FUN_70002ab3 for shift >= 0, FUN_70002b3a for a negative shift). Bits past position 127 are dropped.
4. If all 16 bytes are zero: `pending++`, done (blank lines are coalesced).
5. Otherwise flush pending blank lines: `1B 44 00` then `16` x pending; pending = 0.
6. F_REVERSE_BYTES: swap byte i with byte 15 - i (bits inside bytes untouched; the middle-byte bit reversal only applies to odd N, never here).
   Net mapping: band pixel p -> position q = p + shift -> head dot `d = 127 - q`, at wire byte `d/8`, bit `d%8` (**LSB = lowest dot number**).
7. `first` = index of first non-zero byte, `trail` = number of trailing zero bytes (FUN_70002241).
8. If `first != PDEV+0x84`: send `1B 42 first` and remember it. (+0x84 starts at 0xffff and is reset to 0xffff in StartPage for pages >= 2, so the first non-blank line of every page carries an ESC B.)
9. Send `1B 44 n 16` with `n = 16 - trail - first`, then the n bytes `line[first .. first+n-1]`. ESC D is re-sent for **every** non-blank line.

Resulting dot ranges for a full-width line with the named paper sizes (computed with sim.py from the tables; INFERENCE only in that W is assumed equal to the GPD PrintableArea width):

| Model | Tape | W | pad | Centered: shift, dots, ESC B, ESC D | RightAligned: shift, dots | LeftAligned: dots |
| --- | --- | --- | --- | --- | --- | --- |
| 6000 | 6 mm | 38 | 2 | 44, 46..83, 5, 6 | 46, 44..81 | 44..81 |
| 6000 | 9 mm | 50 | 6 | 34, 44..93, 5, 7 | 40, 38..87 | 38..87 |
| 6000 | 12 mm | 68 | 4 | 28, 32..99, 4, 9 | 32, 28..95 | 28..95 |
| 6000 | 18 mm | 112 | 0 | 16, 0..111, 0, 14 | 16, 0..111 | 0..111 |
| 6000 | 24 mm | 128 | 0 | 0, 0..127, 0, 16 | 0, 0..127 | 0..127 |
| 6500 | 6 mm | 38 | 2 | 47, 43..80, 5, 6 | 49, 41..78 | 41..78 |
| 6500 | 9 mm | 50 | 6 | 33, 45..94, 5, 7 | 39, 39..88 | 39..88 |
| 6500 | 12 mm | 68 | 4 | 24, 36..103, 4, 9 | 28, 32..99 | 32..99 |
| 6500 | 18 mm | 112 | 0 | 14, 2..113, 0, 15 | 14, 2..113 | 2..113 |
| 6500 | 24 mm | 128 | 0 | 0, 0..127, 0, 16 | 0, 0..127 | 0..127 |

Observation (FACT about the arithmetic, INFERENCE about intent): in Centered mode the `- pad` is applied although no 180-degree reversal happens, so the Centered image lands `pad` dots higher than in the Left/Right modes (6 dots on 9 mm tape, 4 on 12 mm, 2 on 6 mm). The subtraction makes sense only for the reversed (buffered) path, where the pad bits move to the front of the line. This looks like a leftover from the shared LabelManager code base (where F_DIRECT_CENTER = 0 would buffer Centered pages too). For our own driver the Right/Left ranges (which agree with each other and with the chain-mark tick positions) are the better guide to the physically usable dots; the Centered numbers are what DYMO's driver literally sends by default.
For custom paper sizes (dmPaperSize 256; INFERENCE: what DYMO ID most likely uses, since the GPD CUSTOMSIZE allows widths 31..170 and lengths 152..32000 with 75-line top/bottom margins and MaxPrintableWidth 128) the SHIFT_CUSTOM table is used; 42/33(32)/21/0/0 equals (128 - page width)/2 for page widths 44/64/86 dots, i.e. it centres a page whose printable width is the whole tape width on the head. W for custom sizes is UNKNOWN from this DLL (it is whatever Unidrv computes).

## 5. Job stream

`feed(n)` below = nothing if n == 0, else `1B 44 00` followed by n single bytes `16`.

### 5.1 Start of document (StartDoc hook 0x70001ce0)
1. FACT: write 1 byte, the **width code** (section 6). This happens before Unidrv's own DrvStartDoc is called, so it is the first byte of the spool stream.
2. Unidrv's job setup: the only non-empty GPD command is `1B 43 nn` (tape colour, DOC_SETUP.9). INFERENCE: it appears after the width code and before the first leader (the prior-art capture shows `1B 43 00` before the 20-line leader); exact moment Unidrv flushes it is not visible in this DLL.

### 5.2 Start of each page (StartPage hook 0x70001980), after Unidrv's StartPage - FACT
```
if page >= 2:
    if !F_AUTOCUT or CutOptions != CutAtPageEnd:      # always on the 6000
        chain_mark()                                   # section 5.6
    else:                                              # 6500, cut mode
        if label_len < MIN_LABEL_LEN: feed(MIN_LABEL_LEN - label_len)
        feed(MIN_LEADER)                               # 55
        write 1B 45
        label_len = 0
    last_tab = 0xffff
(page 1: chain_mark() only if F_CHAIN_FIRST_PAGE && ContinuousPaper==ON; flag is 0 in both builds)

if ContinuousPaper != OptionOFF:
    feed(CONTINUOUS_GAP); label_len += 6               # 6 lines
else:
    n = (page == 1 or (F_AUTOCUT and CutOptions == CutAtPageEnd))
            ? NORMAL_LEADER - MIN_LEADER               # 20
            : NORMAL_LEADER                            # 75
    n += registry("Leader Offset")
    feed(n); label_len += n
```
Note: the chain-mark line and the min-length filler are not added to label_len. In chain-mark mode label_len is never reset, so it keeps growing over the whole job.

### 5.3 Raster lines
Section 4. Each FilterGraphics call does `lines_in_page++`, `label_len++`.

### 5.4 End of each page (SendPage hook 0x70001afe), after Unidrv's SendPage - FACT
```
if LabelAlignment == LeftAligned:
    if lines_in_page < MIN_LINES_ALIGNED: feed(diff)   # never, constant is 0
    replay page buffer reversed through the encoder    # 4.2
if ContinuousPaper != OptionOFF:
    feed(pending); pending = 0                         # F_FLUSH_BLANKS = 1
    label_len += 6; feed(CONTINUOUS_GAP)
else:
    feed(pending); pending = 0
    n = (LabelAlignment == Centered) ? NORMAL_LEADER (75) : ALIGNED_TRAILER (7 / 14)
    if RightAligned and lines_in_page < MIN_LINES_ALIGNED: n += diff   # never
    n += registry("Trailer Offset")
    feed(n); label_len += n
page++; lines_in_page = 0; pending = 0
```
Trailing blank lines of a page and the trailer are sent as two separate `1B 44 00` + SYN runs.

### 5.5 End of document (EndDoc hook 0x70001d0d), before Unidrv's EndDoc - FACT
```
feed(pending); pending = 0          (condition: F_FLUSH_BLANKS || ContinuousPaper==OFF; always true here)
if label_len < MIN_LABEL_LEN:       # 125 (6000) / 105 (6500)
    if F_CHAIN_AT_END_SHORT and ContinuousPaper == ON: chain_mark()      # 6000 only
    feed(MIN_LABEL_LEN - label_len)
feed(MIN_LEADER)                    # 55
if F_AUTOCUT:                       # 6500 only
    if !F_CUT_OPTION_AT_END or CutOptions == CutAtPageEnd: write 1B 45
```
So: the 6000 build never emits ESC E. The 6500 build emits ESC E at end of job only in CutAtPageEnd mode; in chain-mark mode it sends no cut at all (FACT; INFERENCE: the user cuts with the cutter button, or the monitor/firmware handles it).

### 5.6 Chain mark (FUN_700017fc, amd64 70001d10) - FACT
One 23-byte write: `1B 42 00 1B 44 10 16` + 16 data bytes, already in wire order (not passed through the encoder). With F_CHAIN_STYLE = 1 (both builds) the data is zero except:

| LabelWidth | Non-zero data bytes (index: value) | 16 data bytes | Dots set (LSB-first numbering) |
| --- | --- | --- | --- |
| Option6mm | 5:C0 6:01 9:80 10:03 | `00 00 00 00 00 C0 01 00 00 80 03 00 00 00 00 00` | 46,47,48 and 79,80,81 |
| Option9mm | 4:80 5:03 10:70 | `00 00 00 00 80 03 00 00 00 00 70 00 00 00 00 00` | 39,40,41 and 84,85,86 |
| Option12mm | 4:07 11:E0 | `00 00 00 00 07 00 00 00 00 00 00 E0 00 00 00 00` | 32,33,34 and 93,94,95 |
| Option18mm | 2:07 13:E0 | `00 00 07 00 00 00 00 00 00 00 00 00 00 E0 00 00` | 16,17,18 and 109,110,111 |
| Option24mm | 0:0E 15:E0 | `0E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 E0` | 1,2,3 and 125,126,127 |
| none matched | (all zero) | 16 x `00` | |

(With F_CHAIN_STYLE = 0 the data would be 16 x `99`, the LabelManager style; not used by either build.) The 9 mm dots match the prior-art observation "dots 39-41 and 84-86". INFERENCE: the ticks are 3 dots at each edge of the printable zone, so they also tell us DYMO's idea of the usable dot range per tape: 6 mm 46..81, 9 mm 39..86, 12 mm 32..95, 18 mm 16..111, 24 mm 1..127. The same values are used by both models.
When it is sent: before every page >= 2 unless (6500 and CutAtPageEnd); plus the F_CHAIN_AT_END_SHORT case in 5.5. The chain mark leaves the printer with dot tab 0 / 16 bytes per line; every following feed or line re-sends ESC D, and StartPage forces the next ESC B.

### 5.7 When ESC E (`1B 45`) is sent - FACT
Only by the 6500 build (F_AUTOCUT), only with CutOptions == CutAtPageEnd: (a) between pages, after padding the label to 105 lines and feeding 55 lines; (b) at end of document after the same padding and 55-line feed.

## 6. Private (non-printer) bytes
FACT: exactly one: the first byte written in the StartDoc hook (FUN_70002c3f, amd64 70003850), value from WIDTH_CODE:
- 01: PaperSize 6mmLabel, else LabelWidth Option6mm
- 02: PaperSize 9mmLabel, else Option9mm
- 03: PaperSize 12mmLabel, LargePendaplex, SmallPendaplex (never matches the GPD's "SmallPendaflex"), 1_3FileFolder, 1_5FileFolder, else Option12mm
- 04: PaperSize 18mmLabel, else Option18mm
- 05: PaperSize 24mmLabel, AddressLabel, else Option24mm
- PaperSize is tested first (order: 6mmLabel, 9mmLabel, 12mmLabel, LargePendaplex, SmallPendaplex, 1_3FileFolder, 1_5FileFolder, 18mmLabel, 24mmLabel, AddressLabel); only if none matches (e.g. CUSTOMSIZE) is LabelWidth consulted.
- If nothing matches, the byte written is the top byte of an uninitialised-looking local that the prologue sets to 00 (i386 `uStack_8 = this & 0xffffff`): 00 (FACT for i386; treat as "undefined" in principle).
INFERENCE: it is not a printer command (a lone 01..05 has no meaning in the ESC/SYN grammar); it is there for the language monitor to compare against the cassette width reported by the printer and strip. The prior-art file says the same about the monitor. It must NOT be sent to the printer by our driver; the monitor report should confirm stripping.
Note the width code and the shift table can disagree: the code follows PaperSize first, the shift follows LabelWidth only. The GPD constraints keep them consistent for the named sizes, except the Pendaflex/FileFolder sizes, which the constraints pair with LabelWidth 12 mm.

## 7. Differences 6000 vs 6500
- Code: identical (Ghidra C differs only in the registry key symbol; same function addresses and sizes).
- Registry key: `Software\DYMO\RHINO6000` vs `Software\DYMO\RHINO6500`.
- ALIGNED_TRAILER 7 vs 14; MIN_LABEL_LEN 125 vs 105.
- SHIFT_CUSTOM 9 mm: 33 vs 32. SHIFT_STD: 46,40,32,16,0 vs 49,39,28,14,0 (INFERENCE: different mechanical position of the tape relative to the head: 6500 is +3 / -1 / -4 / -2 / 0 dots).
- F_AUTOCUT 0 vs 1 (ESC E), F_CHAIN_AT_END_SHORT 1 vs 0, F_CUT_OPTION_AT_END 0 vs 1.
- GPD: 6500 adds Feature CutOptions {CutAtPageEnd (default), ChainMarksAtPageEnd}; otherwise identical apart from names.
- Consequences: 6000 always chain-marks between pages with a 75-line leader on later pages and never cuts; 6500 in cut mode pads/feeds/cuts between pages and uses the 20-line leader on every page; 6500 in chain mode behaves like the 6000 between pages and sends no ESC E at all.

## 8. Pseudo-code of the whole encoder

```
state: page=1, pending=0, last_tab=0xffff, lines=0, label_len=0, buf=[]
N = 16

feed(n):        if n: out(1B 44 00); repeat n: out(16)
chain_mark():   out(1B 42 00 1B 44 10 16, CHAIN[width])        # 16 bytes, section 5.6
pad():          r = W & 7; return r ? 8 - r : 0
shift():        s = (custom_paper ? SHIFT_CUSTOM : SHIFT_STD)[width] + reg_offset[width]
                if align != Right: s -= pad()
                return s
encode(src):    line = 128-bit zero; place src (MSB-first bit string) at bit offset shift(), clip to 128
                if line == 0: pending++; return
                feed(pending); pending = 0
                line = reverse_bytes(line)                      # => dot d = 127 - (p + shift), LSB-first
                first = index of first non-zero byte; trail = count of trailing zero bytes
                if first != last_tab: out(1B 42 first); last_tab = first
                n = 16 - trail - first
                out(1B 44 n 16); out(line[first : first+n])

StartDoc:       lines = 0; out(WIDTH_CODE)                      # private; not for the wire
                (Unidrv: 1B 43 colour)
StartPage:      section 5.2
FilterGraphics(src): lines++; label_len++; src[last] &= FF << pad()
                if align == Left: buf.append(src) else encode(src)
SendPage:       if align == Left: for l in reversed(buf): encode(bitreverse_each(reverse_bytes(l))); buf=[]
                section 5.4
EndDoc:         section 5.5
```

## 9. Worked example (computed with sim.py; NOT hardware-verified)

Assumptions: Rhino 6000; PaperSize 12mmLabel with LabelWidth Option12mm (standard size, so SHIFT_STD = 32, W = 68, pad = 4, effective shift 28 in the default Centered mode); ContinuousPaper OFF; BlackOnWhite; no registry offsets; one page of 4 raster lines, each 9 bytes, "first printable dot" = pixel 0 = MSB of band byte 0. (A real 12mmLabel page is 480 lines; a 4-line page is only reachable as a custom size, see the variant below. The example shows the encoder's behaviour.)

Band lines given to FilterGraphics: `FF FF FF FF FF FF FF FF F0`, `00 x9`, `80 00 00 00 00 00 00 00 00`, `00 00 00 00 00 00 00 00 10`.

Plug-in output (what goes into the spool file, before the language monitor):
```
03                                   private width code (12 mm)            <- not a printer byte
1B 43 00                             Unidrv, GPD tape colour (position INFERENCE)
1B 44 00  16 x20                     leader = 75 - 55
1B 42 04                             dot tab 4                              line 1: dots 32..99
1B 44 09 16  FF FF FF FF FF FF FF FF 0F
                                     line 2 blank: counted
1B 44 00  16                         flush 1 blank line
1B 42 0C                             dot tab 12                             line 3: pixel 0 -> dot 99
1B 44 01 16  08
1B 42 04                             dot tab 4                              line 4: pixel 67 -> dot 32
1B 44 01 16  01
1B 44 00  16 x75                     trailer (Centered)
1B 44 00  16 x26                     pad: label_len 20+4+75 = 99 < 125
1B 44 00  16 x55                     feed to cutter
```
Total 228 bytes including the width code. No ESC E (6000). As one hex string (16 x20 etc. expanded in sim.py):
`03 | 1B 43 00 | 1B 44 00 | 16*20 | 1B 42 04 | 1B 44 09 16 FF FF FF FF FF FF FF FF 0F | 1B 44 00 16 | 1B 42 0C | 1B 44 01 16 08 | 1B 42 04 | 1B 44 01 16 01 | 1B 44 00 | 16*75 | 1B 44 00 | 16*26 | 1B 44 00 | 16*55`

Variants (same image):
- RightAligned: `1B 42 03`, `1B 44 09 16 F0 FF FF FF FF FF FF FF FF` (dots 28..95); line 3 `1B 42 0B 1B 44 01 16 80` (dot 95); line 4 `1B 42 03 1B 44 01 16 10` (dot 28); trailer 7, pad 94, feed 55.
- LeftAligned: lines come out in reverse order and mirrored: `1B 42 0B 1B 44 01 16 80`, `1B 42 03 1B 44 01 16 10`, `1B 44 00 16`, `1B 44 09 16 F0 FF FF FF FF FF FF FF FF`; trailer 7, pad 94, feed 55.
- Custom paper size, IF Unidrv gives W = 86 (assumption): shift 21 - 2 = 19: `1B 42 02`, `1B 44 0C 16 80 FF FF FF FF FF FF FF FF FF FF 1F` (dots 23..108).
- Rhino 6500, same options (CutAtPageEnd): shift 28 - 4 = 24: `1B 42 04 1B 44 09 16 F0 FF FF FF FF FF FF FF FF` (dots 36..103), line 3 `1B 42 0C 1B 44 01 16 80`, line 4 `1B 42 04 1B 44 01 16 10`; trailer 75, pad 6 (105 - 99), feed 55, then `1B 45`.
- Two pages on the 6000 (one full line each): `... 1B 44 00 16*75 | 1B 42 00 1B 44 10 16 00 00 00 00 07 00 00 00 00 00 00 E0 00 00 00 00 | 1B 44 00 16*75 | 1B 42 04 | 1B 44 09 16 ... | 1B 44 00 16*75 | 1B 44 00 16*55`.
- Two pages on the 6500, cut mode: after page 1 trailer: `1B 44 00 16*9 | 1B 44 00 16*55 | 1B 45 | 1B 44 00 16*20 | 1B 42 04 ...`.

## 10. Agreement with prior art
- Confirmed from code: command set ESC B / ESC D / SYN / ESC E; LSB-first dot order; 128-dot head; leader 20, trailer 75, final feed 55; ESC D before every inked line; ESC B only on change; blank lines as `1B 44 00` + bare SYNs; ESC E only in 6500 cut mode; chain mark dots 39-41 / 84-86 on 9 mm; private width code byte at the start.
- Not in this DLL (so must come from the monitor): the 16 zero bytes preamble and `1B 41` polls.
- New relative to prior art: min label length 125/105 padding; ALIGNED_TRAILER 7/14; continuous mode 6-line gaps; per-width shift tables and the `- pad` quirk; chain-mark bytes for all widths; registry offsets; LeftAligned 180-degree page reversal.

## 11. Open questions / UNKNOWN
1. Physical orientation: which tape edge is dot 0, and whether Unidrv's first line is the leading end of the label as read. Not decidable here; needs Unidrv rotation semantics or hardware.
2. Exact W and dmPaperSize that DYMO ID uses (named size vs custom size) - decides SHIFT_STD vs SHIFT_CUSTOM. Look in DYMO.Printing.Windows for how the DEVMODE is built.
3. Exact position of Unidrv's `1B 43 nn` relative to the first leader (assumed before).
4. Whether the Centered `- pad` offset is intended; for our driver the tick-mark ranges (section 5.6) are a safer definition of the printable dots.
5. Table entry 0x7000155c (= 7) is unreferenced.
6. Rhino 6000+: no plug-in for it exists in this package; whether it uses these tables is UNKNOWN.

## Independent verification

Second-pass check by a different analyst, 2027-01-01. Static only; nothing hardware-tested. Method: re-read the i386 Ghidra C for every function cited, checked the points the decompiler hides against the i386 objdump listing, cross-read the amd64 Ghidra C for the encoder / shifter / FilterGraphics / StartDoc hook, re-dumped every table, string pointer, the hook table and the vtable from the four raw DLLs with pefile, re-read both GPDs, and re-implemented the encoder from the decompiled C without looking at the author's sim.py. Scripts: `/tmp/claude-1000/s/455369131167/scratchpad/re/verify_rhino_render/dump.py`, `str.py`, `sim2.py`.

Overall: I found **no wrong byte, table value, bit order or sequence step**. The corrections below are about one imprecise description (negative shift), inferences that are weaker than stated, and behaviour the report does not mention.

### Verdicts

| # | Claim | Verdict | Evidence |
| --- | --- | --- | --- |
| 1 | Nine DrvWriteSpoolBuf call sites, no others; no reads | confirmed | grep of every `call [reg+0x10]` in objdump i386: 70001967, 1a07, 1df5, 21de, 2205, 2e15, 32b5, 32d6, 32f1, plus 70001660 which is a DDI forwarder. Imports are only msvcrt/KERNEL32 (Sleep, Interlocked*, SetLastError)/ADVAPI32 registry: no port or file I/O |
| 2 | Hook table 29 entries; functional hooks 35/33/32/34 at 70001ce0/1980/1afe/1d0d | confirmed | pefile dump of 0x70001090 in both i386 builds; saved-pointer offsets used by the hooks (+0x4c, +0x40, +0x44, +0x50) equal 4 x table position (19, 16, 17, 20). Index names 32..35 = SendPage/StartPage/EndDoc/StartDoc agree with winddi.h as I remember it (not re-checked against a header) |
| 3 | Width code is the first spool byte, written before Unidrv's StartDoc | confirmed | objdump 70001ce0: `and [pdev+0xa0],0`, `call 70002c3f`, then `call [pdev+0x4c]`. amd64 FUN_70002460 same order. StartDoc hook is missing from the Ghidra C (not found as a function); only the asm shows it |
| 4 | Width code values and PaperSize-first selection | confirmed | FUN_70002c3f nesting re-traced; WIDTH_CODE 01..05 at 0x70001594 (i386) / amd64 table, both models. DLL string is `SmallPendaplex`, GPD option is `SmallPendaflex` (confirmed mismatch) |
| 5 | ESC C only from the GPD, 00..0C | confirmed | GPD re-read: `<1B>C<00>`..`<1B>C<0C>`, DOC_SETUP.9; every other GPD command is `""` |
| 6 | feed(n) = `1B 44 00` + n x `16`, nothing for n = 0, 3-byte write then 1-byte writes | confirmed | FUN_700021a6; amd64 inlined copy in FUN_70003fa0 identical |
| 7 | ESC B `1B 42 first`, only on change; state 0xffff at PDEV creation and reset for pages >= 2 | confirmed | FUN_70003193, FUN_700020d6 (`piVar1[0x21] = 0xffff`), FUN_70001980 |
| 8 | `1B 44 n 16` + n bytes for every inked line, n = 16 - trail - first | confirmed | template 0x1600441b, byte 2 patched; FUN_70002241 re-derived; amd64 same |
| 9 | Band is MSB-first; last byte masked with `0xFF << pad`; pad from low 3 bits of W | confirmed | objdump 70002a90: `edx = buf + len - 1` (Ghidra shows only `extraout_EDX`), `or bl,0xff; shl bl,cl; and [edx],bl`. amd64 FilterGraphics inlines the same |
| 10 | W = ulHorzRes if dmOrientation == 1 else ulVertRes | confirmed | DEVOBJ+0x14 = pPublicDM, +0x4c = dmOrientation; PDEV+0xa8/+0xac filled from arg 6 of EnablePDEV (+0x10, +0x14 = GDIINFO.ulHorzRes/ulVertRes); arg order checked in objdump 7000248d. Only the low byte of W is read, which is enough for W & 7 |
| 11 | Shift = table[LabelWidth] + registry, minus pad unless RightAligned; SHIFT_CUSTOM iff dmPaperSize == 0x100 | confirmed | FUN_70002f53 and amd64 FUN_70003c30 tail |
| 12 | Byte reversal without bit reversal, hence dot d = 127 - q, byte d/8, bit d%8 | confirmed | swap loop in FUN_70003193 and amd64; flag 0x70001592 = 1 in all four DLLs; N = 16 is even so the middle-byte bit reversal never runs |
| 13 | "source bit q goes to q + shift ... FUN_70002b3a for a negative shift" | partly-wrong | true for shift >= 0 and for -7..-1. For shift <= -8 FUN_70002b3a applies only the bit part (`-shift & 7`); the byte part only reduces the loop limit. See corrections |
| 14 | All table values, both models, both architectures | confirmed | pefile: i386 0x7000153c and amd64 0x700017d8 give 75,55,7/14,0,0,125/105,180,128,7,6, custom 42,33/32,21,0,0, std 46,40,32,16,0 / 49,39,28,14,0, flags `00 01 01 00 01 01 01 00` / `01 01 01 00 00 01 01 01` |
| 15 | Dot-range table in 4.3 | confirmed | reproduced all 20 Centered/RightAligned rows with sim2.py (assumes W = GPD PrintableArea X, as the report says) |
| 16 | Chain mark: one 23-byte write, bytes per width | confirmed | FUN_700017fc buffer indexes minus 7; all five byte strings and dot numbers re-derived by hand |
| 17 | StartPage / SendPage / EndDoc pseudo-code, leader 20 or 75, trailer 75 or 7/14, min length, 55 feed, 6-line continuous gap | confirmed | FUN_70001980, 70001afe, 70001d0d re-read line by line. ESC E byte order `1B 45` confirmed at both sites |
| 18 | 6000 never sends `1B 45`; 6500 only with CutAtPageEnd | confirmed | both sites gated by 0x7000158c (6000 = 0) |
| 19 | LeftAligned buffers the page and replays it rotated 180 degrees | confirmed | FUN_700035eb index arithmetic; FUN_70002c11 is a correct 8-bit reversal (checked 0x01 -> 0x80, 0x80 -> 0x01) |
| 20 | 6000 vs 6500 differ only in data | confirmed | `diff` of Ghidra C: one line (registry key) on each architecture; table differences as listed |
| 21 | Registry offsets, key names, "19mm Offset" for 18 mm | confirmed | string pointer table 0x70004070..84 dumped |
| 22 | "FilterGraphics is called once per raster line" | unverifiable | the DLL counts one line per call; that Unidrv really delivers one scanline per call (and whether it delivers blank scanlines at all) is Unidrv behaviour, not visible here |
| 23 | `1B 43 nn` sits between the width code and the first leader | unverifiable (likely) | hook order is fact: width code, Unidrv StartDoc, Unidrv StartPage, leader. That Unidrv emits DOC_SETUP commands in one of those two calls is an assumption; agrees with the prior-art capture |
| 24 | GetImplementedMethod: S_OK only for GetInfo and FilterGraphics | unverifiable (not fully re-traced) | vtable slot 11 = 0x700024f7 and the strings are right; I followed only the GetInfo branch. Not protocol-relevant |
| 25 | "Tick-mark ranges are the safer definition of usable dots" | unverifiable, and weaker than stated | the tick bytes are identical in both models while SHIFT_STD differs between them by up to 4 dots, so the ticks cannot be a calibrated per-model edge. Treat as a rough guide only |
| 26 | Worked example, 228 bytes | confirmed | identical byte for byte to my independent derivation below |

### Corrections

1. Negative shift (4.3 step 3). FUN_70002b3a / amd64 FUN_700036c0 negative branch: `s = (-shift) & 7`, `dst[i] = src[i] << s | src[i+1] >> (8 - s)` for i < len-1, `dst[len-1] = src[len-1] << s`. The whole-byte part of a negative shift is **not** applied to the position. So a shift of -1..-7 drops the first |shift| pixels of the line, and a shift of -8 or less is not a true shift at all. Reachable without registry values when the table entry is 0 and pad != 0 and alignment is not RightAligned: LabelWidth 18 mm or 24 mm with a custom size whose W is not a multiple of 8 (and named 24 mm never, since W = 128). In the mirrored LeftAligned path the dropped bits are the pad bits, so nothing is lost; in the direct Centered path they are real pixels. This supports the report's reading that `- pad` was written for the mirrored path.
2. Claim 22 and 23 above should be labelled INFERENCE in sections 4.1 and 5.1, not FACT.
3. Section 11 item 4 / open question 4: see verdict 25. Additional evidence for the "leftover" reading: SHIFT_CUSTOM is exactly (128 - page width) / 2 for 44 and 86 dots, so RightAligned with W = page width is exactly centred on the head, and Centered is then off-centre by pad dots.
4. Nothing else needs changing.

### Behaviour the report missed

- rhino_app.md (same directory) says DYMO ID prints with `psk:CustomMediaSize` and LabelAlignment Centered. If that reaches the plug-in as dmPaperSize 256, the stream DYMO ID really produces uses **SHIFT_CUSTOM**, not the SHIFT_STD of the worked example. With the GPD's CUSTOMSIZE rules (MaxPrintableWidth 128, MinLeftMargin 0) W would be min(page width, 128): 44 / 64 / 86 / 128 / 128, pad 4 / 0 / 2 / 0 / 0, Centered shift 38 / 33 / 19 / 0 / 0 on the 6000. W and the dmPaperSize value are INFERENCE; neither is visible in this DLL. Whether a custom size always arrives as exactly 256 (rather than a form index) is not established either, and it decides the table.
- DrvStartDoc can be called again after a ResetDC (ResetPDEV copies page and label length, which shows the authors expected it). The hook would then write a second width-code byte in mid-stream. Whether the monitor copes is outside this DLL. Irrelevant for our own driver, relevant when reading captures.
- FUN_700035eb divides by the stored line length (PDEV+0x9c) without a zero check: a LeftAligned page with no FilterGraphics call would fault. Not wire-relevant.
- The trim / mask uses whatever dwLen Unidrv passes. If Unidrv ever passed a shortened line, the pad mask would hit data bits. Not decidable here.
- Whether Unidrv delivers leading and trailing blank scanlines of a page is unknown, so the number of lines per page in a real DYMO job (and therefore whether the min-length padding triggers) cannot be predicted from the page size alone. Our driver decides this itself.
- The 6000 Centered / RightAligned positions for the named sizes straddle the geometric centre (12 mm: q = 28..95 and 32..99 around 30..97), so neither named-size mode is "the" centred one; only hardware can say which is right.

### Independent worked example

Same assumptions as section 9 (stated, because "12 mm, default options" does not fix them): Rhino 6000; PaperSize 12mmLabel and LabelWidth Option12mm, so SHIFT_STD = 32; W = 68, pad 4; LabelAlignment Centered, so shift 28; ContinuousPaper OFF; BlackOnWhite; no registry values; exactly four FilterGraphics calls with 9-byte lines `FF FF FF FF FF FF FF FF F0`, `00 x9`, `80 00 x8`, `00 x8 10`.

Derivation: line 1 occupies q = 28..95, dots 32..99, wire bytes 4..12 = `FF x8 0F`. Line 2 is blank, pending = 1. Line 3: pixel 0 at q = 28, dot 99, byte 12 = `08`. Line 4: pixel 67 at q = 95, dot 32, byte 4 = `01`. label_len = 20 + 4 + 75 = 99, so 26 filler lines, then 55.

Plug-in output, 228 bytes (identical to the report's):
```
03
1B 43 00
1B 44 00 16 x20
1B 42 04  1B 44 09 16 FF FF FF FF FF FF FF FF 0F
1B 44 00 16
1B 42 0C  1B 44 01 16 08
1B 42 04  1B 44 01 16 01
1B 44 00 16 x75
1B 44 00 16 x26
1B 44 00 16 x55
```
On the wire, per rhino_monitor.md (not re-verified by me), the leading `03` is removed and 16 x `00` plus `1B 41` polls are added.

The case DYMO ID more probably produces (custom size, W = 86 assumed, pad 2, shift 21 - 2 = 19), same four columns, 231 bytes: `03 | 1B 43 00 | 1B 44 00 16 x20 | 1B 42 02 | 1B 44 0C 16 80 FF FF FF FF FF FF FF FF FF FF 1F | 1B 44 00 16 | 1B 42 0D | 1B 44 01 16 10 | 1B 42 02 | 1B 44 01 16 80 | 1B 44 00 16 x75 | 1B 44 00 16 x26 | 1B 44 00 16 x55` (dots 23..108; pixel 0 at dot 108, pixel 85 at dot 23).

### Is the report safe to implement from?

Yes for the command grammar, bit order, byte order, line trimming, leader / trailer / feed counts and the 6000 / 6500 differences. Before the driver fixes a dot position per tape width, settle (a) which shift table and W apply to the job DYMO ID actually sends, and (b) on hardware, which of the candidate ranges is centred on the tape. Physical orientation (which edge is dot 0, which end prints first) is still open.
