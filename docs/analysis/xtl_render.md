# XTL 300 / XTL 500 OEM rendering plug-ins (xtl300.dll, xtl500.dll)

Static analysis only. Nothing here is hardware-confirmed.
Labels: **FACT** = the decompiled code literally does this; **INFERENCE** = interpretation;
**UNKNOWN** = not determinable from these binaries.

Sources: Ghidra C/asm for both architectures, objdump i386, capstone re-disassembly of the regions
Ghidra skipped (amd64 0x70001ec0, 0x700020f0-0x70002160, 0x70002b10-0x70002fe5; i386 0x700017ca-0x70001853,
0x7000190c-0x700019ec), pefile dumps of the data. Scripts: `/tmp/claude-1000/s/455369131167/scratchpad/re/xtl_render/`
(`dis.py`, `dump.py`, `cfg.py`, `gpd.py`, `enc.py` = a Python model of the encoder that generated section 8).

Addresses are written `i386 / amd64` and are for **xtl300.dll** (image base 0x70000000 in all four DLLs).
xtl500.dll has the same code shifted: add 0x80 (i386) or 0x90 (amd64) to every code address below
(e.g. FilterGraphics 0x70002d85/0x70003c60 in xtl300, 0x70002e05/0x70003cf0 in xtl500).

SHA-256: amd64/xtl300.dll 7e38c827..., amd64/xtl500.dll 63bf369f..., i386/xtl300.dll 6c28e561..., i386/xtl500.dll 369635ac...
PE timestamps 0x5373741f..0x53737447 (2014-05-14).

## 0. Headline

- The plug-in emits a tiny command language: every command is `01 <opcode> [fixed parameters]`. No ESC bytes,
  no checksums, no compression. 12 opcodes are used: 01 02 03 04 05 07 08 0A 0B 0C 1E 1F. (FACT)
- Raster is sent **one head line at a time**: `01 0A n` (n = number of data bytes), `01 01`, then n raw bytes.
  Leading zero bytes are removed with a "tab" command `01 0B k` (sent only when k changes); trailing zero bytes
  are simply dropped by making n smaller. Blank lines are sent as `01 0A 00` followed by one `01 01` per line,
  except blank lines at the top of a page, which are folded into the 16-bit parameter of `01 03`. (FACT for
  the bytes; the command meanings are INFERENCE.)
- The plug-in does not know the head or the cassette: no head-width constant and no per-media table is
  referenced by any code. Line length is whatever Unidrv hands to FilterGraphics, i.e. ceil(printable width
  in dots / 8) bytes from the GPD paper size. (FACT)
- xtl300.dll and xtl500.dll contain **identical code**; only a data block of feature flags differs. The one
  flag with an effect on output is "has cutter": 0 in xtl300, 1 in xtl500, which enables `01 05`. (FACT)
- Nothing emitted is a private marker for the language monitor: per `xtl_monitor.md` the monitor does not
  parse the stream, it only wraps each WritePort buffer in a 7-byte `C3 len32be 60 11` frame. So all 01-xx
  commands go to the printer. (FACT on the plug-in side; relies on the monitor report for the other side.)

## 1. COM / Unidrv structure

### 1.1 Objects

| Thing | i386 | amd64 | Notes |
| --- | --- | --- | --- |
| DllGetClassObject | 0x70002bf1 | 0x70003930 | accepts CLSID {6D6ABF26-9F38-11D1-882A-00C04FB961EC} (CLSID_OEMRENDER) at 0x70001478 / 0x70001668 |
| class factory vtable | 0x70001500 | 0x70001760 | QI, AddRef, Release, CreateInstance 0x70002e2e / 0x70003d90, LockServer |
| IPrintOemUni vtable | 0x70001488 | 0x70001680 | 26 slots, below |
| IID_IPrintOemUni {D67EBBF0-78BF-11D1-9480-00A0C90640B8} | 0x70001468 | 0x70001658 | |
| IID_IPrintOemDriverUni {D67EBBF1-...} | 0x70001458 | 0x70001648 | requested in PublishDriverInterface, stored at this+8 / this+0x10 |

IPrintOemUni slots (FACT, from the vtable dump):

| Slot | Method | i386 | amd64 | Behaviour |
| --- | --- | --- | --- | --- |
| 3 | GetInfo | 0x70001f64 | 0x70002870 | mode 1 -> signature 'MSFT' (0x4d534654), mode 3 -> version 1 |
| 4 | DevMode | 0x700020c5 | 0x70002b00 -> 0x70002240 | private devmode is a bare 16-byte header (size 0x10, 'MSFT', ver 1, 0). **No options are kept in the private devmode.** |
| 5 | EnableDriver | 0x7000200e | 0x70002990 -> 0x700024a0 | returns DRVENABLEDATA {0x10000, 29 hooks, table 0x70001040 / 0x700010e0} |
| 7 | EnablePDEV | 0x70002053 -> 0x70001ca1 | 0x70002a10 -> 0x700024d0 | allocates the PDEV (0xb8 / 0x148 bytes), saves Unidrv's original hook pointers, copies GDIINFO.ulHorzRes and ulVertRes |
| 8 | DisablePDEV | 0x70002045 | 0x700029f0 | deletes the PDEV |
| 9 | ResetPDEV | 0x7000208f -> 0x70001c5c | 0x70002aa0 -> 0x70002460 | copies page counter, total-line counter and job id old -> new |
| 10 | PublishDriverInterface | 0x70001fde | 0x70002940 | |
| 11 | GetImplementedMethod | 0x700020d5 | 0x70002b10 | S_OK only for "FilterGraphics" and "GetInfo"; E_FAIL for every other known name; S_FALSE otherwise |
| 14 | ImageProcessing | 0x700025c7 | 0x70002fd0 | stub, returns 0; reported as not implemented |
| 15 | **FilterGraphics** | 0x70002d85 | 0x70003c60 | the raster path (also a DLL export) |
| 12,13,16-25 | DriverDMS, CommandCallback, Compression, ... | stubs | 0x70002fe0 | return E_NOTIMPL |

There is **no CommandCallback**: the GPD's command strings are all empty and none are callbacks, so every byte
of the job comes from FilterGraphics and from four hooked DDI calls. (FACT)

### 1.2 DDI hooks

29 hooks are registered (table 0x70001040 / 0x700010e0, pairs of {DDI index, function}). 25 of them only forward
to the saved Unidrv function. The four that do something (FACT):

| DDI index | Hook | i386 | amd64 |
| --- | --- | --- | --- |
| 0x23 | DrvStartDoc | 0x7000190c | 0x70001ec0 |
| 0x21 | DrvStartPage | 0x700017d0 | 0x70001cc0 |
| 0x20 | DrvSendPage | 0x70001853 | 0x70001da0 |
| 0x22 | DrvEndDoc | 0x70001941 | 0x70001f00 |

(0x0c DrvRealizeBrush 0x700017ca / 0x70002440 just returns TRUE. Pass-through: 0x0d,0x0e,0x0f,0x10,0x11,0x12,0x13,
0x14,0x17,0x18,0x1a,0x1b,0x1c,0x1f,0x25,0x2f,0x35,0x39,0x3a,0x44,0x45,0x46,0x47,0x4a.)

### 1.3 PDEV fields (FACT)

| i386 | amd64 | Name used here | Init | Use |
| --- | --- | --- | --- | --- |
| 0x00-0x73 | 0x00-0xe7 | saved Unidrv hooks | | |
| 0x78 | 0xf0 | `self` | COM object | holds the IPrintOemDriverUni helper |
| 0x7c | 0xf8 | `page` | 1 | incremented in SendPage |
| 0x80 | 0xfc | `blank` | 0 | pending blank-line count |
| 0x84 | 0x100 | `last_tab` | 0xffff | last value sent with 01 0B |
| 0x88-0x97 | 0x108-0x127 | byte vector | empty | written by the "buffered" path, **never read** |
| 0x98, 0x9c | 0x128, 0x12c | vector total, last line length | 0 | written only |
| 0xa0 | 0x130 | `lines` | 0 | FilterGraphics calls in this page |
| 0xa4 | 0x134 | total lines | 0 | written only |
| 0xa8 | 0x138 | GDIINFO.ulHorzRes | | used for the last-byte mask |
| 0xac | 0x13c | GDIINFO.ulVertRes | | used for the last-byte mask |
| 0xb0 | 0x140 | `empty` | | 1 = no non-blank line seen since StartDoc/StartPage |
| 0xb4 | 0x144 | `job_id` | not initialised | set in StartDoc |

### 1.4 The write path and every call site

All output goes through IPrintOemDriverUni::DrvWriteSpoolBuf (helper vtable slot 4: `[helper]+0x10` i386,
`+0x20` amd64). There is no wrapper function; return values and the written count are ignored everywhere
except in the blank-line helper (whose result is itself ignored). Options are read with
IPrintOemDriverUni::DrvGetDriverSetting (slot 3) through one helper, `opt_is(feature, option)`
(0x70001e50 / 0x700026c0): it asks for the setting by **feature keyword string**, and strcmp's the returned
string with the option keyword. (FACT)

| # | Function | i386 | amd64 | Bytes written | Length |
| --- | --- | --- | --- | --- | --- |
| 1 | send_1E | 0x700026e2 | 0x700030e0 | `01 1E` | 2 |
| 2 | send_jobid | 0x70002738 | 0x70003160 | `01 08 j0 j1 j2 j3` = PDEV.job_id as 4 bytes in memory order (little-endian u32) | 6 |
| 3 | send_leader | 0x70002793 | 0x70003200 | `01 03 lo hi 00 00`, 16-bit value little-endian, see 2.3 | 6 |
| 4 | send_04 | 0x70002821 | inlined in 0x700034f0 (twice) | `01 04 98 00 00 00` (constant) | 6 |
| 5 | send_0C | 0x7000285b | inlined in 0x700034f0 | `01 0C w 00`, w = min(line byte count, 0xFF) | 4 |
| 6 | blank_lines(n) | 0x70001d71 | 0x700025f0 | if n == 0 nothing; else `01 0A 00` (3 bytes, one call) then n separate calls of `01 01` | 3 + 2n |
| 7 | line emitter | 0x70002a19 | 0x700034f0 | `01 0B k` (only if k != last_tab) | 3 |
| 8 | line emitter | same | same | `01 0A n 01 01` in one call | 5 |
| 9 | line emitter | same | same | n raw raster bytes, `line[k .. k+n)` | n |
| 10 | empty_page | 0x70002655 | 0x70002ff0 | `01 03 98 00 00 00 01 04 98 00 00 00 01 0A 00 01 01` in one call | 17 |
| 11 | send_02 | 0x700026b7 | 0x700030a0 | `01 02` | 2 |
| 12 | send_05 | 0x7000289b | 0x700032e0 | `01 05` | 2 |
| 13 | send_07 | 0x700028c6 | 0x70003320 | `01 07`, only if ContinuousPaper == OptionON | 2 |
| 14 | send_1F | 0x7000270d | 0x70003120 | `01 1F` | 2 |

That is the complete list: there are no other DrvWriteSpoolBuf call sites in either architecture.

## 2. Command table

"Literal" columns are FACT. "Meaning" is INFERENCE unless stated. The analogy column refers to the
LabelManager / Rhino family in the prior-art file; it is only an analogy, used as weak supporting evidence.

| Bytes | Literal behaviour | Meaning (INFERENCE) | Evidence for the meaning |
| --- | --- | --- | --- |
| `01 1E` | first thing in the job: sent in StartPage when page < 2 (first page only) | start of job | position; pairs with 01 1F |
| `01 08 j0 j1 j2 j3` | right after 01 1E; the u32 is DrvStartDoc's dwJobId argument (spooler job id), little-endian | job identifier (so the printer/status channel can refer to the job) | source of the value is FACT; what the printer does with it is UNKNOWN |
| `01 03 lo hi 00 00` | sent before the first non-blank line of every page. value = trunc(leading_blank_lines * 25.4 / 3.0) + (600 unless LabelWidth == OptionPreSized), low 16 bits, LE; bytes 4-5 always 0 | leading margin / feed before print, in units of 0.01 mm, probably a u32 LE | lines * 25.4 / 3 is exactly (lines / 300 dpi) in 1/100 mm; the constant 0x98 = 152 used in the empty-page case equals 18 dots = 1.524 mm, which is the pre-sized labels' PrintableOrigin Y (18) in the GPD; +600 = 6.00 mm for continuous tape (GPD DZ top margin is 75 dots = 6.35 mm) |
| `01 04 98 00 00 00` | constant; always directly after 01 03 | trailing margin (or second margin) = 1.52 mm, same units, u32 LE | same layout as 01 03; same constant as the pre-sized margin. Which margin it is: UNKNOWN |
| `01 0C w 00` | only on the first page, after 01 03 / 01 04; w = bytes per raster line as received (after the PrePrintedHeader cut), clamped to 255 | declares the raster width in bytes (so the printer can place/centre the image on the tape). Possibly a u16 LE | value source is FACT; nothing else in the stream tells the printer the full line width, and the plug-in itself does no positioning |
| `01 0B k` | k = index of the first non-zero byte of the line; sent only when it differs from the previous value (reset to "unknown" at every page start after the first) | "dot tab": skip k bytes (8k dots) from the start of the line for the following lines | analogue of ESC B n |
| `01 0A n` | n = number of data bytes that follow each subsequent 01 01; sent before every non-blank line (even if unchanged) and once (with 0) before a run of blank lines | set bytes per line | analogue of ESC D n; it is sent as a separate 3-byte write in blank_lines, so it is its own command; no escaping of data bytes exists, so the printer must take the length from it |
| `01 01` + n bytes | one per raster line, followed by exactly n data bytes (n from the last 01 0A); with n = 0 it is a blank line | print one line and advance one dot row | analogue of SYN |
| `01 02` | end of every page (SendPage), always | end of label / form feed | position |
| `01 05` | only if the model flag "cutter" is 1 (xtl500): between pages when CutOptions == CutAtPageEnd, and always at end of document | cut | option name; flag is 0 on the model with a manual cutter (that the XTL 300's cutter is manual is outside knowledge, not from the binary) |
| `01 07` | between pages (at the start of page 2, 3, ...) when 01 05 was not sent and ContinuousPaper == OptionON | separator without cut ("chain mark") | CutOptions' other option is named ChainMarksAtPageEnd |
| `01 1F` | last thing in the job (EndDoc) | end of job | position |

Not seen anywhere in the plug-in: opcodes 06, 09, 0D-1D, and anything above 1F. (FACT)

## 3. The job stream

### 3.1 How each option is read (FACT)

All via `opt_is()` = DrvGetDriverSetting by feature keyword, at the moment of use (not cached):

| Feature | Options tested | Where | Effect |
| --- | --- | --- | --- |
| LabelWidth | == OptionPreSized only | send_leader | PreSized: no +600 in 01 03. The individual DZ widths (OptionDZ6mm ... OptionDZ54mm) are **never tested**; they exist only as strings |
| ContinuousPaper | OptionON / OptionOFF | SendPage, EndDoc, send_07 | see below |
| CutOptions | == CutAtPageEnd | StartPage (page >= 2), EndDoc | 01 05 vs 01 07, only matters if the cutter flag is 1 |
| LabelAlignment | LeftAligned, RightAligned | FilterGraphics | selects the emitting path or the dead "buffered" path, see 3.3 |
| PrePrintedHeader | == Yes | line emitter | a 75-byte line is truncated to its first 54 bytes |
| PaperSize | never read | | affects output only through the scan-line length Unidrv produces. The strings "PaperSize", "AddressLabel", "NNmmDZLabel", "1_5FileFolder", "SmallPendaplex"... are in a pointer table (0x70004004.. / 0x70005108..) but only the entries listed above are referenced |
| Orientation | DEVMODE.dmOrientation == 1 | FilterGraphics mask | portrait: mask from ulHorzRes, else from ulVertRes |
| Copies | not handled | | no copies command exists; the GPD has no copies feature. Multiple copies, if Unidrv produces them, arrive as more pages |

GPD constraints tie these together: every DZ (continuous tape) paper size excludes ContinuousPaper.OptionOFF and
LabelWidth.OptionPreSized; every pre-sized paper excludes ContinuousPaper.OptionON and all LabelWidth.OptionDZ*.
So in practice: continuous tape <=> ContinuousPaper ON and LabelWidth != PreSized; pre-sized label <=>
ContinuousPaper OFF and LabelWidth PreSized. (The GPD's own defaults, PaperSize 12mmDZLabel + LabelWidth
OptionPreSized + ContinuousPaper OptionOFF, violate this; how Unidrv resolves it is UNKNOWN. DYMO ID presumably
sets them explicitly.)

Model flags (section 5): `F_CUT`, `F_ALIGN`, `F_TRAIL`, `F_CUTOPT`. xtl300: 0,1,1,0. xtl500: 1,1,1,0.

### 3.2 Order of events (FACT)

```
DrvStartDoc(pso, docname, job):        # emits nothing
    empty = 1
    if job != 0: job_id = job
    lines = 0
    call Unidrv

DrvStartPage:
    empty = 1
    if page < 2:                       # first page of the job only
        write 01 1E
        write 01 08 job_id(u32 LE)
    call Unidrv
    if page >= 2:
        if F_CUT and CutOptions == CutAtPageEnd:  write 01 05
        elif ContinuousPaper == OptionON:         write 01 07
        last_tab = 0xffff

FilterGraphics(line, len):             # one call per raster block Unidrv produces; see section 4
    ...

DrvSendPage:
    call Unidrv
    if ContinuousPaper != OptionOFF:               # i.e. ON
        if F_TRAIL: blank_lines(blank)             # trailing blank lines are printed
        else:       total_lines -= blank
    elif empty == 1:                               # pre-sized and nothing printable on the page
        write 01 03 98 00 00 00 01 04 98 00 00 00 01 0A 00 01 01
    # pre-sized with content: trailing blank lines are silently dropped
    write 01 02
    page += 1 ; lines = 0 ; blank = 0

DrvEndDoc:
    if F_TRAIL or ContinuousPaper == OptionOFF: blank_lines(blank)   # blank is always 0 here
    if F_CUT and (not F_CUTOPT or CutOptions == CutAtPageEnd): write 01 05
    write 01 1F
    call Unidrv
```

Notes:
- `last_tab` is not reset at the start of page 1, but it is 0xffff from EnablePDEV. After a ResetPDEV the new
  PDEV also starts with 0xffff.
- A continuous page that is entirely blank produces only `01 0A 00` + N x `01 01` + `01 02`, with no
  01 03 / 01 04 / 01 0C.
- Between pages on the XTL 300 the stream is `... 01 02` then (continuous only) `01 07`; on the XTL 500
  `... 01 02 01 05` with CutAtPageEnd, else `... 01 02` [`01 07`].

### 3.3 FilterGraphics (0x70002d85 / 0x70003c60) (FACT)

```
FilterGraphics(pdev, buf, len):
    lines += 1 ; total_lines += 1
    res = (DEVMODE.dmOrientation == 1) ? ulHorzRes : ulVertRes
    pad = (8 - (res & 7)) & 7
    buf[len-1] &= 0xFF << pad                      # clear the low `pad` bits of the last byte, in place
    if F_ALIGN == 0:  buffered = (LabelAlignment != RightAligned)
    else:             buffered = (LabelAlignment == LeftAligned)
    if buffered:
        append buf[0..len) to the PDEV byte vector ; return TRUE      # nothing is ever emitted from it
    return emit_line(buf, len)
```

The buffered branch is dead weight: the vector is only ever appended to (no reader, no flush in SendPage or
EndDoc in either architecture). So with the shipped flags (F_ALIGN = 1 on both models), **LabelAlignment =
LeftAligned makes the driver emit no raster at all** (just the page skeleton), while Centered (default) and
RightAligned produce identical streams. INFERENCE: leftover from the LabelManager driver this was derived from
(the GPD still says "LM400 Custom Features"); alignment is not a wire-protocol concept. A re-implementation
should ignore it.

The mask treats the whole buffer as a single line (`buf[len-1]`), so the plug-in assumes one scan line per call.

### 3.4 Line emitter (0x70002a19 / 0x700034f0) (FACT)

```
emit_line(buf, len):
    size = len
    if PrePrintedHeader == "Yes" and len == 0x4B: size = 0x36
    line = copy of buf[0..size)
    if every byte of line is 0:
        blank += 1 ; return
    empty = 0
    if lines - 1 == blank:                 # every earlier line of this page was blank: first content line
        v = (blank == 0) ? 0 : trunc(blank * 25.4 / 3.0)       # i386: blank * 8.4666..., truncating ftol
        if LabelWidth != OptionPreSized: v += 600
        write 01 03 (v & 0xFF) ((v >> 8) & 0xFF) 00 00
        write 01 04 98 00 00 00
        if page < 2: write 01 0C min(size, 255) 00
    else:
        blank_lines(blank)                 # 01 0A 00, then blank x (01 01)
    blank = 0
    k = index of first non-zero byte
    t = number of trailing zero bytes
    if k != last_tab:
        last_tab = k
        write 01 0B (k & 0xFF)
    n = (size - t - k) & 0xFF
    write 01 0A n 01 01
    write line[k .. k+n)
```

Constants: 25.4 and 3.0 as doubles at 0x70001758 / 0x70001750 (amd64, MULSD then DIVSD, CVTTSD2SI);
8.4666... at 0x700014f0 (i386, FMUL then truncating helper 0x70002ff0). 600 = 0x258 immediate at
0x700027f4 / 0x70003281. The two builds can differ by one unit for some blank counts (one multiplies by a
pre-rounded constant); irrelevant in practice.

## 4. Raster data format

- **Line by line**, no blocks, no compression, no run-length coding. The only data reduction is trimming whole
  zero bytes at both ends of each line (leading ones via the sticky tab 01 0B, trailing ones via a smaller n)
  and counting blank lines. (FACT)
- Per line header: `[01 0B k]` `01 0A n` `01 01`, then n bytes. n and k are single bytes. (FACT)
- Blank lines inside the label: `01 0A 00` once, then `01 01` per blank line. Blank lines before the first
  content line of a page: not sent; converted to 0.01 mm and added to 01 03. Blank lines after the last
  content line: sent (as above) for continuous tape, dropped for pre-sized labels. (FACT)
- **Bit order: MSB first.** FACT part: the plug-in clears the *low* bits of the last byte as padding, so the
  first pixel of a line is bit 7 of byte 0 (this is also Unidrv's standard 1-bpp scan-line format). The plug-in
  never reverses or shifts bits.
- **Polarity:** 1 = print. INFERENCE from the plug-in treating zero bytes as blank and trimming them.
- **Line length:** len = bytes Unidrv passes = ceil(W / 8) where W = printable width across the tape in dots
  for the selected paper size (GPD PrintableArea X; in landscape this is GDIINFO.ulVertRes, which is exactly
  what the mask uses). See the table in section 5. The full width is announced once with 01 0C.
- **Orientation.** The GPD has `RotateRaster?: FALSE` and default `LANDSCAPE_CC270`, so Unidrv rotates the
  landscape page itself and hands over device ("portrait") scan lines: each FilterGraphics line is one row
  **across the tape** (one head line); successive lines go **along the tape** in feed order (FACT that the
  plug-in sends them in the order received, one `01 01` each). With CC270 the landscape page's left edge is the
  portrait top, so the label's left-hand column is sent first, and the landscape top row is the **last** pixel
  of each line (low-order end of the last byte), the bottom row is bit 7 of byte 0. This mapping is INFERENCE
  from the GPD keyword definition, not visible in the DLL.
- **Which end of the physical head byte 0 / bit 7 is, and where a line narrower than the head is placed:
  UNKNOWN.** The plug-in sends no offset or centring information other than 01 0C (width) and 01 0B (skip
  inside the announced width). Positioning must happen in the printer, presumably from the cassette it detects.
- Maximum n: 255 by construction; the largest GPD media give 32 bytes (xtl300 custom, 256 dots) and 74-84
  bytes (xtl500, up to 672 dots).
- Resolution: 300 x 300 dpi (GPD; also the first word of the model data block, and implied by the 25.4/3
  conversion). One `01 01` = one 1/300 inch step (INFERENCE).

## 5. Constant tables

### 5.1 Model data block (FACT for the bytes)

Located right after the "PrePrintedHeader"/"Yes" strings. Dumped with pefile from all four DLLs; i386 and amd64
contents are identical per model.

| Field | xtl300 (i386 0x7000152c / amd64 0x700017a4) | xtl500 (i386 0x7000159c / amd64 0x70001824) | Referenced by code? |
| --- | --- | --- | --- |
| int32 | 300 | 300 | no |
| int32 | 256 | 672 | no |
| int32 | 7 | 7 | no |
| int32[N] | 2, 5, 0, -6, 0 (N = 5) | -2, 0, -14, -15, -13, -8, 0 (N = 7) | no |
| int32[N] | 2, 5, 0, -6, 0 | -2, 0, -14, -15, -13, -8, 0 | no |
| int32 | 0 | 0 | no |
| byte F_CUT | 00 (0x70001560 / 0x700017d8) | 01 (0x700015e0 / 0x70001868) | yes |
| byte F_ALIGN | 01 (..61 / ..d9) | 01 (..e1 / ..69) | yes |
| byte F_TRAIL | 01 (..62 / ..da) | 01 (..e2 / ..6a) | yes |
| bytes +3..+6 | 00 00 00 00 | 00 00 00 00 | no |
| byte F_CUTOPT | 00 (..67 / ..df) | 00 (..e7 / ..6f) | yes |
| bytes | 01 02 03 04 05 00 00 00 | 01 02 03 04 05 00 00 00 | no |
| wchar[] | "Software\DYMO\XTL300" | "Software\DYMO\XTL500" | no |

INFERENCE: 300 = dpi, 256 / 672 = head width in dots (matches the GPDs' MaxPrintableWidth), and the two arrays
are per-tape-width dot offsets (normal and a second mode) that pair with the unreferenced registry value names
"6mm Offset", "9mm Offset", "12mm Offset", "19mm Offset", "24mm Offset" (+ "41_1mm Offset", "53_8mm Offset" on
the 500) under HKLM or HKCU\Software\DYMO\XTLn00. **None of this is read by any code in the plug-in** (no
references in either architecture, and the DLL imports no registry API at all: only msvcrt, and from KERNEL32/ntdll only process, time and exception helpers plus SetLastError), so these numbers do
not affect the stream. They may still hint at the mechanical head-to-tape offsets; order of the array vs the
width names is UNKNOWN.

Other constants: doubles 25.4 and 3.0 (amd64 0x70001758, 0x70001750), 8.4666 and 2^32 (i386 0x700014f0,
0x700014f8); immediates 600, 0x98, 0x4B, 0x36, 0xFF.

### 5.2 Per-media geometry (from the GPDs; units = dots at 300 dpi)

Columns: page = PageDimensions (across tape x along tape), printable = PrintableArea, origin = PrintableOrigin
(unprintable margin: across, along). bytes/line = ceil(printable across / 8) = `len` seen by FilterGraphics and
the `w` of 01 0C (INFERENCE that Unidrv pads to whole bytes, not DWORDs; the 75 -> 54 special case and the
mask code are consistent with byte granularity).

| Paper size option | page | printable | origin | bytes/line | Models |
| --- | --- | --- | --- | --- | --- |
| 6mmDZLabel | 71x1050 | 56x900 | 7,75 | 7 | both |
| 9mmDZLabel | 104x1050 | 90x900 | 7,75 | 12 | both |
| 12mmDZLabel (GPD default) | 142x1050 | 99x900 | 22,75 | 13 | both |
| 18mmDZLabel | 224x1050 | 182x900 | 21,75 | 23 | both |
| 24mmDZLabel | 284x1050 | 241x900 | 22,75 | 31 | both |
| 41mmDZLabel | 484x1050 | 442x900 | 21,75 | 56 | 500 |
| 54mmDZLabel | 632x1050 | 590x900 | 21,75 | 74 | 500 |
| 6mmHSTDZLabel (heat shrink) | 71x1050 | 45x900 | 13,154 | 6 | both |
| 12mmHSTDZLabel | 142x1050 | 99x900 | 21,154 | 13 | both |
| 24mmHSTDZLabel | 284x1050 | 241x900 | 21,154 | 31 | both |
| 54mmHSTDZLabel | 635x1050 | 571x900 | 32,154 | 72 | 500 |
| 1868669 Pre-Sized 9x25mm | 106x295 | 88x259 | 9,18 | 11 | both |
| 1868665/70/66/67 Pre-Sized 12 x 12/19/25/38.1mm | 142 x 142/224/295/450 | 123 x 105/188/259/414 | 9,18 | 16 | both |
| 1868701 Pre-Sized 19x25mm | 224x295 | 206x259 | 9,18 | 26 | both |
| 1868668/02 Pre-Sized 25 x 25/50.8mm | 295 x 295/600 | 276 x 259/564 | 9,18 | 35 | 500 |
| 1868703 Pre-Sized 50.8x76.2mm | 600x900 | 581x864 | 9,18 | 73 | 500 |
| 1868704/05/06 Self-Lam 21 x 21/40/101.6mm | 248 x 248/473/1200 | 229 x 70/141/259 | 9,9 | 29 | both |
| 1868707/08/09 Self-Lam 38.1 x ... | 450 x ... | 431 x 70/141/259 | 9,9 | 54 | 500 |
| 1868710/11/12 Self-Lam 50.8 x ... | 600 x ... | 581 x 70/141/259 | 9,9 | 73 | 500 |
| Pre-SizedRTKwithHeader / withoutHeader | 600x1200 | 416x1164 / 581x1164 | 9,18 | 52 / 73 | 500 |
| 1868717-20 HST 6/12/24/53.8 x 34.1mm | 403 x 71/142/284/635 | 300 x 45/114/255/590 | 51, 11/12/12/15 | 38 | 500 |
| 1868731-34 HST ... x 46.8mm | 553 x ... | 450 x ... | 51, ... | 57 | 500 |
| CUSTOMSIZE | 52..284 x 25..93000 (300) / 52..632 x 25..93000 (500) | MaxPrintableWidth 256 / 672, margins 0, CenterPrintable TRUE | | up to 32 / 84 | both |

Observations (INFERENCE): the pre-cut HST (heat-shrink) sizes on the 500 have the long side across the head
(403/553 dots wide page), i.e. they are defined rotated relative to the DZ tapes. The continuous "HSTDZ" sizes
have a 154-dot (13.0 mm) lead margin instead of 75 dots (6.35 mm), but the plug-in does not test for them, so
the stream still says 6.00 mm (+600) in 01 03; the extra margin exists only as blank lines/printable origin on
the Windows side. The fixed DZ page length (1050, printable 900) means a short design on a fixed DZ size would
be followed by blank lines; DYMO ID presumably uses CUSTOMSIZE for the real length (UNKNOWN, not in this
component).

The PrePrintedHeader rule (75 bytes -> 54 bytes) matches no fixed paper size (max is 74); it can only trigger
for a custom size 593..600 dots wide (50.8 mm stock), where it keeps the first 432 dots. Compare the fixed
"Pre-SizedRTKwithHeader" size, 416 dots = 52 bytes.

## 6. Private markers for the language monitor

None found. Every write is a `01 xx` command or raw raster. The plug-in has no marker-like constants, and
`reports/xtl_monitor.md` states (as decompiled fact for xtl300_mon/xtl500_mon) that the monitor does not parse
or strip anything and only adds its own transport frame `C3 <u32 BE total length> 60 11` around each WritePort
buffer, plus one status request before the first data. Consequences:

- `01 08 <job id>` and `01 1E` / `01 1F` are for the printer, not the monitor (INFERENCE from the above).
- The plug-in's write boundaries (section 1.4) are not guaranteed to survive the spooler, so the frame
  boundaries on the wire are not defined by this component.

## 7. Differences between xtl300.dll and xtl500.dll

- Code: identical after address normalisation, both architectures (diff of the Ghidra output: only export
  ordinal comments and one re-ordered empty function differ). (FACT)
- Data: the model block in 5.1. Effective difference: **F_CUT = 0 (300) vs 1 (500)** -> the 500 sends `01 05`
  between pages when CutOptions == CutAtPageEnd and always before `01 1F`; the 300 never sends `01 05` and the
  CutOptions setting has no effect on it. (FACT)
- Unreferenced data: 256 vs 672, offset arrays, two more LabelWidth/paper strings (OptionDZ41mm, OptionDZ54mm,
  41mmDZLabel, 54mmDZLabel), registry key name. No effect on output. (FACT)
- GPD: the 500 adds the 41 / 54 mm tapes, 25 / 38.1 / 50.8 mm pre-sized and self-laminating sizes, RTK sizes,
  pre-cut HST sizes, 54mmHSTDZ, and custom width up to 632 (MaxPrintableWidth 672). Everything else is the same.

## 8. Encoder pseudo-code and worked example

### 8.1 Encoder for a re-implementation (derived; follows DYMO's stream)

```
# rows: list of byte strings, one per head line, each ceil(W/8) bytes, MSB first, padding bits 0, 1 = print
encode_job(pages, model, continuous, job_id, cut_at_page_end=True):
    out = 01 1E
    out += 01 08 + u32le(job_id)
    for p, rows in enumerate(pages):
        if p > 0:
            if model == XTL500 and cut_at_page_end: out += 01 05
            elif continuous:                        out += 01 07
        last_tab = none ; blank = 0 ; seen = false
        for row in rows:
            if row is all zero: blank += 1 ; continue
            if not seen:
                v = trunc(blank * 25.4 / 3) + (600 if continuous else 0)
                out += 01 03 + u16le(v) + 00 00
                out += 01 04 98 00 00 00
                if p == 0: out += 01 0C min(len(row), 255) 00
                seen = true
            elif blank > 0:
                out += 01 0A 00 ; out += (01 01) * blank
            blank = 0
            k = first non-zero index ; e = last non-zero index
            if k != last_tab: out += 01 0B k ; last_tab = k
            out += 01 0A (e - k + 1) 01 01 + row[k .. e]
        if continuous:
            if blank > 0: out += 01 0A 00 ; out += (01 01) * blank
        elif not seen:
            out += 01 03 98 00 00 00 01 04 98 00 00 00 01 0A 00 01 01
        out += 01 02
    if model == XTL500: out += 01 05
    out += 01 1F
```

("continuous" stands for ContinuousPaper = ON together with LabelWidth != PreSized, which is what the GPD
constraints enforce. On the wire each chunk must still be wrapped by the monitor's framing, see xtl_monitor.md.)

### 8.2 Worked example

Assumptions (stated because the request leaves them open):
- XTL 300; paper width 12 mm DZ: W = 99 printable dots -> 13 bytes per line, last byte mask 0xE0.
- ContinuousPaper = ON and LabelWidth = OptionDZ12mm (forced by the GPD constraints for a DZ size); CutOptions
  = CutAtPageEnd, LabelAlignment = Centered, PrePrintedHeader = No (defaults). One page, one copy.
- The page is exactly 4 lines long (a custom-length page). On the fixed 12mmDZLabel size (900 printable lines)
  the only change would be `01 0A 00` + 896 x `01 01` inserted before `01 02`.
- Spooler job id = 5 (any value; it is whatever Windows assigns).
- Orientation mapping per section 4 (INFERENCE): "top" dot of the landscape image = device pixel 98 (byte 12,
  mask 0x20); "last/bottom" dot = device pixel 0 (byte 0, mask 0x80).

```
01 1E                                            start of job
01 08 05 00 00 00                                job id 5
01 03 58 02 00 00                                0 leading blank lines -> 0 + 600 = 0x0258
01 04 98 00 00 00
01 0C 0D 00                                      13 bytes per line
01 0B 00                                         tab 0 (first tab of the page is always sent)
01 0A 0D 01 01                                   13 data bytes follow
FF FF FF FF FF FF FF FF FF FF FF FF E0           column 1: all 99 dots
01 0A 00                                         column 2: blank ...
01 01                                            ... one blank line
01 0B 0C                                         tab 12 bytes
01 0A 01 01 01                                   1 data byte
20                                               column 3: device pixel 98 (top dot)
01 0B 00                                         tab back to 0
01 0A 01 01 01                                   1 data byte (12 trailing zero bytes trimmed)
80                                               column 4: device pixel 0 (bottom dot)
01 02                                            end of page
01 1F                                            end of job
```

Flat (74 bytes):
`01 1E 01 08 05 00 00 00 01 03 58 02 00 00 01 04 98 00 00 00 01 0C 0D 00 01 0B 00 01 0A 0D 01 01 FF FF FF FF FF FF FF FF FF FF FF FF E0 01 0A 00 01 01 01 0B 0C 01 0A 01 01 01 20 01 0B 00 01 0A 01 01 01 80 01 02 01 1F`

If the orientation inference is the other way round (top = device pixel 0), columns 3 and 4 become
`01 0A 01 01 01 80` (no tab, it is still 0) then `01 0B 0C 01 0A 01 01 01 20`.

The same job on an XTL 500 differs only by `01 05` inserted before the final `01 1F`.

## 9. Open questions

1. Physical meaning of every opcode (all meanings are inferred from position, option names and arithmetic).
   In particular 01 04 (which margin), 01 0C (width? u8 or u16), 01 07, and whether 01 03 / 01 04 are u32.
2. Which end of the head is byte 0 / bit 7, and how the printer positions a line narrower than the head
   (centred? offset by cassette?). Decides whether the image comes out mirrored or shifted.
3. Whether the printer accepts 01 0A only once per run of equal-length lines (DYMO resends it every line).
4. Whether 01 08 (job id) and 01 0C are required, and whether status replies refer to the job id.
5. Heat-shrink: the plug-in has no HST-specific command; any difference must come from the cassette itself.
6. What page sizes DYMO ID really selects (fixed vs custom) and what Unidrv passes for leading/trailing blank
   lines; only affects how closely a re-implementation mirrors DYMO's margins.
7. Interaction with the transport framing and status protocol: see xtl_monitor.md.

## Independent verification

Second-pass check by a different analyst, 2027-01-01. Static only; nothing is hardware-confirmed.
Method: each claim was re-derived from the i386 objdump listing (`objdump/xtl300.i386.asm`) and the amd64
Ghidra C / capstone, not from the text above; data was re-read from all four raw DLLs with pefile; both GPDs
were re-parsed. Scripts: `/tmp/claude-1000/s/455369131167/scratchpad/re/xtl_render_verify/` (`d.py` data
dumps, `s.py` GPD table, `c.py` capstone, `enc.py` independent encoder model).

### V1. Verdicts

| # | Claim | Verdict | Evidence |
| --- | --- | --- | --- |
| 1 | Every write is `01 <op>`..., opcodes 01 02 03 04 05 07 08 0A 0B 0C 1E 1F only | confirmed | Every `call [reg+0x10]` (i386) / `call [reg+0x20]` (amd64) on the helper object enumerated: i386 0x70001da9, 1dcb, 26b0, 26db, 2706, 2731, 278b, 2818, 2854, 2894, 28bf, 2907, 2b72, 2b93, 2bab; amd64 0x70002649, 267f, 3079, 30d2, 3112, 3152, 31e6, 32b3, 3312, 337c, 36e5, 372d, 379d, 3835, 3861, 3884. Buffers read at each site. (i386 0x70001634 / amd64 0x70001945 are `call [saved hook table+...]` pass-throughs, not writes.) |
| 2 | "14 DrvWriteSpoolBuf call sites" | partly-wrong (nit) | 14 is the number of distinct logical writes. There are 15 call instructions on i386 and 16 on amd64 (blank helper has 2, line emitter 3; amd64 inlines 01 04 twice and 01 0C once). Nothing is missing from the table. |
| 3 | `01 1E` then `01 08 <u32 LE job id>` in StartPage when page < 2 | confirmed | i386 0x700017dd `cmp [esi+0x7c],1 ; ja` skip; calls 0x700026e2, 0x70002738 before the Unidrv hook `[esi+0x40]`. 0x70002738 stores PDEV bytes +0xb4..+0xb7 in ascending order after `01 08`, length 6. amd64 0x70001cc0 / 0x70003160 same (+0x144..+0x147). |
| 4 | job id = DrvStartDoc's 3rd argument, stored only if non-zero | confirmed | i386 0x7000190c: `mov edx,[esp+0xc] ; test edx,edx ; je ; mov [eax+0xb4],edx`. amd64 0x70001ec0: `test r8d,r8d ; je ; mov [r9+0x144],r8d`. |
| 5 | ResetPDEV copies page counter, total lines **and job id** | **refuted** | i386 0x70001c5c copies only +0x7c and +0xa4; amd64 0x70002460 only +0xf8 and +0x134. The job id (+0xb4 / +0x144) is NOT copied, and EnablePDEV (0x70001ca1 / 0x700024d0) does not initialise it. See V2.1. |
| 6 | `01 03 lo hi 00 00`, v = trunc(blank*25.4/3) (+600 unless LabelWidth == OptionPreSized), 16 bits LE | confirmed | i386 0x70002793: `fild` (unsigned fix-up with 2^32 at 0x700014f8), `fmul` 0x700014f0 = 8.466666666666665, `_ftol2` (0x70002ff0, truncating); `add ebx,0x258` when opt_is(LabelWidth [0x70004004], OptionPreSized [0x70004008]) == 0; `[ebp-0xa]=bl`, `[ebp-0x9]=ebx>>8`, length 6. amd64 0x70003200 uses (double)blank * 25.4 / 3.0 (0x70001758, 0x70001750), cvtt. Skipped (v = 0) when blank == 0. |
| 7 | i386 and amd64 "can differ by one unit for some blank counts; irrelevant" | partly-wrong | They differ at **every multiple of 15 blank lines** (where the exact value is an integer): amd64 gives the exact value, the i386 constant gives one less. This includes 75 lines, the DZ top margin: amd64 635, i386 634. 6577 of the first 100000 counts differ. Not important for a re-implementation but not rare. |
| 8 | `01 04 98 00 00 00` constant, directly after `01 03` | confirmed | i386 0x70002821 (called at both leader sites in 0x70002a19); amd64 constant 0x00980401 + two zero bytes, length 6, twice in 0x700034f0. |
| 9 | `01 0C w 00`, first page only, w = min(size,255), size after the PrePrintedHeader cut | confirmed | i386 0x7000285b (`cmp 0xff`, 4 bytes, 4th byte zero from the zero-extended dword); called only on the `page < 2 && lines-1 == blank` path with the already-reduced param_3. amd64 same (CONCAT12(w,0x0c01), zero-extended, length 4). |
| 10 | First-content-line test is `lines - 1 == blank`; otherwise blank_lines(blank) | confirmed | i386 0x70002a19 (C lines 1229-1247), amd64 0x700034f0. Three-way logic identical in both. |
| 11 | `01 0B k` only when k != last_tab; last_tab = 0xffff at EnablePDEV and at StartPage of page >= 2 | confirmed | i386 0x70002b50-0x70002b72 (3 bytes, k low byte), compare is on the full 32-bit k vs PDEV+0x84; init `piVar1[0x21]=0xffff`; 0x70001841 `mov [esi+0x84],0xffff` only on the page > 1 path. amd64 +0x100 same. |
| 12 | `01 0A n 01 01` as one 5-byte write, then n bytes from buf[k] | confirmed | i386 0x70002b75-0x70002bab: n = (u8)(size - t - k), data length `movzx` of the same byte, pointer = copy + k. amd64 0x70003835-0x70003884 same. |
| 13 | k = first non-zero index, t = count of trailing zero bytes | confirmed | i386 0x70001e07; amd64 inlined. No off-by-one: t = size - 1 - last_nonzero_index. |
| 14 | blank_lines(n): nothing if n == 0, else `01 0A 00` (3-byte write) + n x `01 01` (2-byte writes) | confirmed | i386 0x70001d71, amd64 0x700025f0. |
| 15 | Empty pre-sized page: 17-byte `01 03 98 00 00 00 01 04 98 00 00 00 01 0A 00 01 01` | confirmed | i386 0x70002655, amd64 0x70002ff0 (length 0x11). Condition: opt_is(ContinuousPaper, OptionOFF) != 0 and PDEV.empty == 1 (i386 0x70001853, amd64 0x70001da0). |
| 16 | `01 02` at the end of every page, unconditional | confirmed | i386 0x700026b7 from 0x70001853; amd64 0x700030a0. |
| 17 | `01 05` only if F_CUT; StartPage page >= 2 needs CutOptions == CutAtPageEnd; EndDoc needs (!F_CUTOPT or CutAtPageEnd) | confirmed | i386 0x7000180b-0x70001836 and 0x70001985-0x700019b4; flag bytes 0x70001560 / 0x70001567. amd64 0x70001cc0, 0x70001f00 (0x700017d8 / 0x700017df). |
| 18 | `01 07` at StartPage page >= 2 when 01 05 not sent and ContinuousPaper == OptionON | confirmed | i386 0x700028c6, amd64 0x70003320. |
| 19 | `01 1F` last, in EndDoc before the Unidrv hook | confirmed | i386 0x700019b9-0x700019ca. |
| 20 | Flags xtl300 = F_CUT 0, F_ALIGN 1, F_TRAIL 1, F_CUTOPT 0; xtl500 = 1,1,1,0 | confirmed | pefile: xtl300 i386 0x70001560 = `00 01 01 00 00 00 00 00`, amd64 0x700017d8 same; xtl500 i386 0x700015e0 = `01 01 01 00 00 00 00 00`, amd64 0x70001868 same. |
| 21 | Model data block contents (300; 256/672; 7; offset arrays; registry key name) and that it is unreferenced | confirmed (bytes); "unreferenced" confirmed for the Ghidra output (only the four flag bytes appear as DAT_ references) | pefile dumps match the table in 5.1 exactly. Import tables have no registry API (i386: msvcrt + Sleep, InterlockedIncrement/Decrement, SetLastError). |
| 22 | xtl300 and xtl500 code identical | confirmed | Ghidra C with all 0x7000xxxx tokens normalised: only export-ordinal comments and one moved 3-byte empty function differ, both architectures. The xtl500 string-pointer table is two entries longer (OptionDZ41mm/54mm) and the code uses the shifted slots correctly (e.g. LabelAlignment at 0x70004028, ContinuousPaper 0x70004038). |
| 23 | Mask: `buf[len-1] &= 0xFF << ((8 - res%8) % 8)`, res = ulHorzRes if dmOrientation == 1 else ulVertRes | confirmed | i386 0x700025cc / 0x700025fa (`lea edx,[buf+len-1]`, `or bl,0xff ; shl bl,cl ; and [edx],bl`); only the low byte of the resolution is read. amd64 inline in 0x70003c60. Applied in place, before the alignment test and before the PrePrintedHeader cut. |
| 24 | Bit order MSB first | confirmed as far as the plug-in goes; printer side unverifiable | The mask clears low-order bits of the last byte, so the plug-in's authors treat bit 7 as the first pixel; no bit reversal anywhere; GPD has no MirrorRasterByte. That the print head takes bit 7 of byte 0 as its first dot is INFERENCE. |
| 25 | 1 = print | unverifiable (reasonable inference) | Only evidence: zero bytes are treated as blank. |
| 26 | LabelAlignment == LeftAligned emits no raster (buffer never read) | confirmed | i386 0x70002d85: with DAT_70001561 = 1 only the LeftAligned test runs; match -> append to vector at PDEV+0x88 and return. No other reference to +0x88/+0x8c/+0x90 in i386 or +0x108..+0x118 in amd64; DisablePDEV just deletes the PDEV. If DrvGetDriverSetting fails, opt_is returns 0 and the line is emitted. |
| 27 | PrePrintedHeader == "Yes" and len == 0x4B -> 0x36 | confirmed | i386 0x70002a19 (string "PrePrintedHeader" 0x70001514, "Yes" 0x70001528); amd64 compares 4 bytes "Yes\0". |
| 28 | Only FilterGraphics and GetInfo are reported implemented | confirmed | i386 0x700020d5: the only path to `xor eax,eax` (0x70002189) is from the 'F' case string 0x700013bc "FilterGraphics" and the 'G' case 0x700013cc "GetInfo"; "ImageProcessing" (0x700013e4) etc. go to E_FAIL. |
| 29 | DDI hook table: 0x21 StartPage, 0x20 SendPage, 0x23 StartDoc, 0x22 EndDoc | confirmed | pefile dump of 0x70001040 / 0x700010e0, all four DLLs; entries 16, 17, 19, 20. Indices match winddi.h (SENDPAGE 32, STARTPAGE 33, ENDDOC 34, STARTDOC 35). |
| 30 | SendPage: continuous -> blank_lines(blank) (F_TRAIL); pre-sized with content -> trailing blanks dropped | confirmed | i386 0x70001853, amd64 0x70001da0. |
| 31 | Per-media geometry table (5.2) | confirmed | Re-parsed both GPDs; every page / printable / origin value and ceil(printable/8) matches. |
| 32 | GPD: RotateRaster FALSE, default LANDSCAPE_CC270, all command strings empty, OutputDataFormat H_BYTE, OptimizeLeftBound FALSE | confirmed | GPD text. Also: no `*StripBlanks`, no `*SendMultipleRows?`, all Y-move keywords commented out. |
| 33 | "Top row of the landscape image = last pixel of each line; left column sent first" | unverifiable (plausible) | Depends on Unidrv's CC270 rotation, not on anything in the DLL. I reach the same mapping from the keyword's documented meaning, but it must be settled on hardware. |
| 34 | Line length = ceil(printable width / 8) bytes | unverifiable (plausible) | Depends on Unidrv. The plug-in's own mask (`buf[len-1]`, pad from res%8) only makes sense if len == ceil(res/8), so DYMO's code assumes it. |
| 35 | Meanings: 01 03 = lead margin in 0.01 mm, 01 04 = second margin, 01 0C = width in bytes, 01 0B = tab, 01 0A = byte count, 01 01 = line, 01 02 = end of page, 01 05 = cut, 01 07 = chain mark, 01 1E / 01 1F = job start / end | unverifiable | Arithmetic and positions are as stated; physical meaning needs hardware. The report labels these INFERENCE correctly. |
| 36 | "On the fixed 12mmDZLabel page, `01 0A 00` + 896 x `01 01` would precede `01 02`" | unverifiable | True only if Unidrv delivers trailing blank scan lines to FilterGraphics. Unidrv normally skips blank scan lines and positions with Y moves; this GPD has no Y-move command, and what Unidrv then does (null raster vs nothing) is not in these binaries. The same caveat applies to leading blank lines feeding `01 03`. |
| 37 | Plug-in does no reads, status, chunking or retries; write results ignored | confirmed | No call through any other helper slot except +0xc/+0x18 (DrvGetDriverSetting) and +0x10/+0x20 (DrvWriteSpoolBuf). |
| 38 | Monitor only wraps buffers in `C3 len32be 60 11`, strips nothing | unverifiable here | Not re-checked in this pass; belongs to xtl_monitor.md and its own verification. |
| 39 | Worked example stream | confirmed, except the length | My independent model gives the identical bytes. The stream is **72 bytes, not 74** as stated in 8.2. |

### V2. Corrections

1. **ResetPDEV does not carry the job id** (claim 5). Only `page` and the total-line counter are copied. A new
   PDEV has an uninitialised `job_id` (heap contents) until the next DrvStartDoc. If an application calls
   ResetDC between StartDoc and the first StartPage, the `01 08` parameter is garbage. .NET's
   System.Drawing print controller does call ResetDC before each page, so if DYMO ID prints that way the job
   id on the wire may not be the spooler id at all (INFERENCE about the application; the PDEV behaviour is
   FACT). Consequence for us: do not assume the printer needs a meaningful or unique value in `01 08`, but do
   keep the value we send, because xtl_monitor.md describes a cancel frame that carries a 4-byte job id.
2. **Call-site count** (claim 2): 15 (i386) / 16 (amd64) call instructions, 14 logical writes.
3. **i386/amd64 rounding** (claim 7): differs at every multiple of 15 leading blank lines (i386 one lower).
   A re-implementation should use the exact form trunc(lines * 25.4 / 3).
4. **Worked example length** (claim 39): 72 bytes.
5. The 16-bit parameter of `01 03` wraps silently: v is computed as a 32-bit integer and only bits 0-15 are
   sent, so more than about 7669 leading blank lines (649 mm) on continuous tape overflows. Irrelevant for us,
   but it means the value cannot be a true u32 as sent by this driver.

### V3. Behaviour the report missed

- **`page` is never reset at StartDoc or EndDoc** (only initialised to 1 in EnablePDEV and copied by
  ResetPDEV). A second StartDoc on the same device context would produce a job with no `01 1E`, no `01 08`,
  no `01 0C`, starting instead with `01 07` (continuous) or `01 05` (500 with CutAtPageEnd). So DYMO's own
  driver can emit streams without the job header; whether the printer accepts that is UNKNOWN.
- `empty` (PDEV +0xb0 / +0x140) and `job_id` are not initialised by EnablePDEV.
- Because `01 0C` is sent only on page 1 and only on a first-content line, a job whose first page is entirely
  blank never sends `01 0C` at all (page 2's first content line takes the `page >= 2` branch). With claim
  above, this suggests `01 0C` is not strictly required per page (INFERENCE).
- `01 0C` carries the length of the first non-blank line as received. If Unidrv ever delivered a shorter
  buffer (it should not with this GPD: no StripBlanks), w would be wrong; the plug-in does not compute the
  width from the paper size.
- The last-byte mask uses only the low byte of ulHorzRes/ulVertRes and is applied even to lines routed to the
  dead LeftAligned buffer.
- If DrvGetDriverSetting fails, every option test is false: the page is treated as continuous
  (`ContinuousPaper != OptionOFF`), +600 is added to `01 03`, no `01 07` is sent, and lines are emitted.
- GPD `*EjectPageWithFF?` switches on ContinuousPaper but CmdFF is empty, so it has no effect on the bytes.
- Cross-reference (from xtl_monitor.md, not re-verified here): the monitor's cancel frame payload is
  `01 61 04 j0 j1 j2 j3`. That is the one known consumer of a job id and is the likely reason `01 08` exists.

### V4. Independent worked example

Case: XTL 300 (F_CUT = 0), PaperSize 12 mm DZ: 99 printable dots -> 13 bytes per line, pad = (8 - 99 % 8) % 8
= 5, last-byte mask 0xE0. ContinuousPaper = OptionON and LabelWidth != OptionPreSized (what the GPD constraints
force for a DZ size). LabelAlignment Centered, PrePrintedHeader No, CutOptions CutAtPageEnd (no effect on the
300). One page of exactly 4 scan lines, job id 5. Image columns: all on, all off, top dot only, bottom dot only.
Orientation assumption A (same as the report's, unverified): image top = device pixel 98 = byte 12 mask 0x20;
image bottom = device pixel 0 = byte 0 mask 0x80.

Trace: StartPage (page = 1): `01 1E`, `01 08 05 00 00 00`.
Line 1 (lines = 1, blank = 0, first content): v = 0 + 600 = 0x0258 -> `01 03 58 02 00 00`; `01 04 98 00 00 00`;
page < 2 -> `01 0C 0D 00`; k = 0 != 0xffff -> `01 0B 00`; t = 0, n = 13 -> `01 0A 0D 01 01` + 13 bytes.
Line 2: all zero -> blank = 1.
Line 3 (lines - 1 = 2 != blank = 1): `01 0A 00`, `01 01`; k = 12 -> `01 0B 0C`; n = 13 - 0 - 12 = 1 ->
`01 0A 01 01 01`, `20`.
Line 4: k = 0 -> `01 0B 00`; t = 12, n = 1 -> `01 0A 01 01 01`, `80`.
SendPage: continuous, blank = 0 -> nothing; `01 02`. EndDoc: blank = 0, F_CUT = 0; `01 1F`.

Result (72 bytes), identical to the report's stream byte for byte:

`01 1E 01 08 05 00 00 00 01 03 58 02 00 00 01 04 98 00 00 00 01 0C 0D 00 01 0B 00 01 0A 0D 01 01 FF FF FF FF FF FF FF FF FF FF FF FF E0 01 0A 00 01 01 01 0B 0C 01 0A 01 01 01 20 01 0B 00 01 0A 01 01 01 80 01 02 01 1F`

Variants:
- Orientation B (image top = device pixel 0), 69 bytes: after the blank line, `01 0A 01 01 01 80` (no tab,
  still 0), `01 0B 0C`, `01 0A 01 01 01 20`, then `01 02 01 1F`. Matches the report.
- If the GPD's literal (mutually inconsistent) defaults were in force, LabelWidth = OptionPreSized and
  ContinuousPaper = OptionOFF, the only change is `01 03 00 00 00 00` instead of `01 03 58 02 00 00`.
- XTL 500: `01 05` before the final `01 1F` (74 bytes).
- On the wire the monitor adds its own framing (xtl_monitor.md); not included here.

### V5. Overall

The report is accurate on every byte the plug-in emits; I found no wrong opcode, length, endianness, loop
bound or inverted condition. Errors found are peripheral: the ResetPDEV/job-id statement, two counts, and an
understated rounding difference. It is safe to implement the encoder in section 8.1 from it. What it cannot
give, and what must be settled on hardware before trusting output: the physical meaning of each opcode, which
end of the head bit 7 of byte 0 is, how a line narrower than the head is positioned, whether the CC270 mapping
is as assumed, and whether `01 08` / `01 0C` are required. Treat anything about what Unidrv delivers (line
length, leading and trailing blank lines) as an assumption about Windows, not about the printer.
