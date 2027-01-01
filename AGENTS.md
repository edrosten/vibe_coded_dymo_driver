# DYMO label / heat-shrink printer: Linux driver

Notes for any agent (or human) picking this project up. **Keep this file current.**
The owner's standing instruction (2027-01-01): write findings, decisions and status
here aggressively, and commit and push often, so the project can be resumed on
another machine with no other context.

## The brief

- The owner has a DYMO label printer that also prints heat-shrink tube. It is the
  lowest-end model with USB. **The exact model is not known**; it has to be worked
  out (or got close enough) from DYMO's software. Candidates so far: Rhino 6000+,
  XTL 300, XTL 500.
- It ships with Windows software and drivers. On Linux a node appears in `/dev`
  when it is plugged in, but the printer does nothing useful.
- Wanted: a Linux driver. Get DYMO's Windows driver, reverse engineer **only the
  wire protocol**, and write a driver that takes pixels in and sends pixels out.
  Do not recreate DYMO's userland tools. No interest in printer-side text or
  opcodes beyond what raster printing needs.
- Expose it as an ordinary printer. IPP (a printer application) is preferred over
  a classic CUPS filter with PPD files.
- Nice to have, not required: read back what is loaded (label/tape size).
- Greyscale is optional. If supported, do it the way the owner's reference driver
  does: https://github.com/edrosten/adafruit-thermal-printer-driver
  (`rastertoadafruitmini.cpp`). That is gamma `pow(p/255, 1/2.2)` followed by
  error diffusion with the kernel below, divisor 48 (Jarvis-Judice-Ninke):

  ```
  0 0 0 7 5
  3 5 7 5 3
  1 3 5 3 1
  ```

  That driver is the reference for greyscale handling ONLY. It is not a
  style guide (owner, 2027-01-01). Code is C++23, split into sensible files.

## Status

| Area | State |
| --- | --- |
| Printer model | Not pinned down. All candidates are covered by one DYMO package (see below) |
| DYMO software downloaded | Yes: DYMO ID 1.6.180, DYMO ID 1.5.1, Rhino Connect 1.4.0.412 |
| Driver binaries located | Yes, inside DYMO ID 1.6.180 (see "Where the protocol lives") |
| Driver binaries decompiled | Yes (Ghidra for the native DLLs, ILSpy for the .NET libraries), into `third_party/decomp/` (gitignored). Recipe below |
| Wire protocol | **Written up in `docs/PROTOCOL.md`** (2027-01-01), both families, each fact checked by a second reader. Not hardware-confirmed. Older note: Rhino 6000 family also known from public prior art. XTL: nothing public; DYMO's XTL plug-in uses `01 <opcode> ...` commands, not ESC sequences |
| Driver code | `src/`, about 500 lines of C++23: PGM in, print job on standard output, plus reading back which cartridge an XTL holds. Rhino 6000, 6000+ and XTL 300 only. Cut down twice on 2027-01-01 from a much larger first version (tag `before-simplify`) |
| Tested on hardware | No. The printer has never been attached to the dev machine |

## Candidate printers

All of these are USB printer-class devices on Windows (`USBPRINT\...` hardware
ids), so on Linux the `usblp` module should bind them and create
`/dev/usb/lpN`. That matches the owner's "something appears in /dev".

| Model | Tape | Windows hardware id (from DYMO's INF) | Host software | Notes |
| --- | --- | --- | --- | --- |
| Rhino 6000 (legacy) | IND, 6-24 mm | `USBPRINT\DYMORhino_600040BE` | Rhino Connect, DYMO ID | USB `0922:0016` per two independent public projects |
| Rhino 6500 | IND | `USBPRINT\DYMORhino_650041AE` | Rhino Connect | has auto-cutter |
| Rhino 6000+ | IND, 6-24 mm, heat shrink | not in any INF found yet | DYMO ID 1.5+ | one unmerged community patch says it is also `0922:0016`, and DYMO ID has a single Rhino product id, 0x0016; not confirmed on hardware |
| XTL 300 | XTL, 6-24 mm, heat shrink | `USBPRINT\DYMOXTL_3005A95` | DYMO ID | 300 dpi, 256-dot max printable width (GPD). USB `0922:0024` "DYMO XTL" per one public `lsusb -v` dump and DYMO ID's product id table |
| XTL 500 | XTL, up to 54 mm | `USBPRINT\DYMOXTL_5005B75` | DYMO ID | USB `0922:0025` per DYMO ID's own product id table (`DYMO.Printer.Windows.Base`, `Usb/PID.cs`) |

### Telling the models apart

With the printer plugged in and switched on:

```bash
lsusb -d 0922:
```

| Output | Meaning |
| --- | --- |
| `0922:0016` | Rhino 6000 or 6000+. One USB printer-class interface (bulk OUT `0x02`, bulk IN `0x82`), so only `/dev/usb/lpN` appears |
| `0922:0024` (XTL 300) or `0922:0025` (XTL 500), "DYMO XTL" | XTL. Composite: interface 0 is printer class (bulk OUT `0x01`, bulk IN `0x81`), interface 1 is HID (interrupt IN `0x82`, 8-byte packets). `/dev/usb/lpN` and a `/dev/hidrawN` appear |
| `0922:1001`, `1003`, `1005`, `1007`, `100f` and a disk appears | a LabelManager in mass-storage mode; not one of ours |

Then `cat /sys/class/usbmisc/lp*/device/ieee1284_id` gives the model string
(the original Rhino 6000 reports `MFG:DYMO;CMD: ;MDL:Rhino 6000;...`).

Without a computer: the Rhino 6000+ asks for the label width on its keypad each
time a cartridge goes in; XTL cartridges have a chip and are recognised
automatically. Sources for all of this: the public projects named under prior
art below, plus the hardware probe at
https://linux-hardware.org/?probe=304abac74b&log=lsusb for the XTL.

Best guess before seeing the hardware: Rhino 6000+ (the only Rhino with a PC
connection, and still on sale). The XTL 300 fits the description equally well
if it was bought a while ago. The driver will cover both families.

dymo.com's download page (read 2027-01-01) lists DYMO ID v1.6 as the software
for "all XTL machines" and, separately, for "Rhino 6000+ machines", and sends
legacy Rhino 6000 owners elsewhere. So DYMO ID 1.6 covers every candidate.

## DYMO packages (all from DYMO's own host)

Kept in `third_party/` (gitignored). Re-download with `curl -L -A Mozilla/5.0`.
`www.dymo.com` returns 403 to scripted clients; `download.dymo.com` does not.

| Package | URL | SHA-256 |
| --- | --- | --- |
| DYMO ID 1.6.180 (current) | `https://download.dymo.com/dymo/Software/DYMOID_1.6.180/DYMOIDSetup.1.6.180.exe` | `6cb78fa778fb586fd20c30ef42e96863985a2a0f12be3e9b9e1006859e64bc8a` |
| DYMO ID 1.5.1 | `https://download.dymo.com/dymo/Software/DYMOID_1.5.1/DYMOIDSetup.1.5.1.exe` | `a11501869fed22777106984731f78aa77fdc09b48bffaa5796989d6fbd7d60cd` |
| Rhino Connect 1.4.0.412 | `https://download.dymo.com/dymo/Software/Rhino/RHINOConnectSoftware-1.4.0.412.exe` | `149b8d82c67ac70657876cd94500e3b7e7c4bec4b9de17a48c170263d3a37158` |

### Unpacking and decompiling DYMO ID 1.6.180

`tools/redo_analysis.sh` does all of it and is the recipe of record: read it
for the details. It was run from scratch into an empty directory on
2027-01-01 and its output compared with what the analysis was done from: the
unpacked files, all Ghidra output, all objdump output and all ILSpy C# came
out identical (project files differ only in recorded paths).

One trap, which that run found: `ilspycmd` needs the `dotnet` command on
`PATH`, not just `DOTNET_ROOT`. Without it there is no error, but the C# is
much worse (every class "extends Object", compiler-generated code left in).
The script puts `$DOTNET_ROOT` on `PATH` itself.

```bash
GHIDRA=<ghidra dir> ILSPYCMD=<path to ilspycmd> DOTNET_ROOT=<sdk dir> tools/redo_analysis.sh
```

What it does, under `third_party/` (gitignored; never commit it):

1. Downloads the installer and checks its SHA-256.
2. Unpacks it. It is a WiX Burn bundle: PE stub, a small UX cabinet, then the
   cabinet holding the MSIs (second `MSCF` header, at `0x20fe48` in this
   build). `7z` takes `a4` (the x64 MSI) out of that, `msiextract` unpacks the
   MSI to `dymo_id_1.6.180/x/attached/msi/`, and
   `tools/extract_dotnet_bundle.py` unpacks `DYMOID.exe` (a .NET 10
   single-file bundle) to `dymo_id_1.6.180/x/dymoid_bundle/`.
3. Ghidra, headless, with `tools/ghidra/ExportDecomp.java`: decompiled C and a
   listing per DLL into `decomp/ghidra/{amd64,i386}/` for `rhino6000`,
   `rhino6000mon`, `rhino6500`, `rhino6500mon`, `xtl300`, `xtl300_mon`,
   `xtl500`, `xtl500_mon`, `lmui`; and into `decomp/ghidra/bundle/` for the
   native half of `XTLCommunicationLibrary.dll`.
4. `objdump -d -M intel --no-show-raw-insn` of seven 32-bit driver DLLs into `decomp/objdump/`
   (Ghidra misses some functions reached only through tables).
5. `ilspycmd -p` of thirteen .NET libraries into `decomp/ilspy/<name>/`,
   among them `RhinoComLibrary`, `XTLCommunicationLibrary`,
   `DYMO.DLS.Runtime` (print loop, and the embedded XML tables of papers and
   cartridges), `DYMO.Rhino.Services`, `DYMO.Printing.Windows`.

The i386 and amd64 builds of each DLL are the same source; reading both is a
good cross-check when the decompiler output is unclear. `rhino6500.dll` and
`xtl500.dll` decompile to the same code as their siblings and differ only in
data tables.

The analysis itself (reading the output and writing `docs/analysis/`) was
done by one agent per binary, each followed by a second agent told to
re-derive and refute the first one's claims from the other architecture.

DYMO ID 1.5.1 is an InstallShield "ISSetupStream" installer (not unpacked yet;
the format is the one handled by the open-source ISx tool). Rhino Connect
unpacks with plain `7z` to an MSI.

## Where the protocol lives

Inside `msi/PFiles64/DYMO/DYMO ID/`:

| File | What it is | Why it matters |
| --- | --- | --- |
| `Drivers/Rhino/Rhino.inf`, `rhino6000.gpd`, `rhino6500.gpd` | Unidrv minidriver, dated 2007-08-29, v1.2.0.829 | geometry per tape width; no raster command bytes in the GPD |
| `Drivers/Rhino/{amd64,i386}/rhino6000.dll`, `rhino6500.dll` (25 KB) | Unidrv OEM render plugin, exports `FilterGraphics` | generates the raster byte stream |
| `Drivers/Rhino/{amd64,i386}/rhino6000mon.dll` (16 KB) | language monitor | status polling, error strings (tape size mismatch, no cassette, jam, busy as stand-alone) |
| `Drivers/XTL/DYMO_XTL.inf`, `xtl300.gpd`, `xtl500.gpd` | Unidrv minidriver, dated 2014-01-02, v1.0.0.202 | XTL geometry: 300 dpi, page sizes for tape, pre-sized and heat-shrink (HST) cartridges |
| `Drivers/XTL/{amd64,i386}/xtl300.dll`, `xtl500.dll` (24 KB) | Unidrv OEM render plugin | XTL raster byte stream |
| `Drivers/XTL/{amd64,i386}/xtl300_mon.dll`, `xtl500_mon.dll` (18 KB) | language monitor | XTL status |
| `Drivers/DLS/...` | LabelManager / LabelWriter drivers | not our printers; useful for comparison only |

Inside the unpacked `DYMOID.exe` bundle:

| File | What it is |
| --- | --- |
| `RhinoComLibrary.dll` (950 KB) | C++/CLI mixed-mode library; imports WINSPOOL and SETUPAPI; has a FAT job-file class. Likely how DYMO ID talks to a Rhino 6000+ |
| `XTLCommunicationLibrary.dll` (420 KB) | C++/CLI mixed-mode; imports HID.DLL, SETUPAPI, WINSPOOL; types `dymo.rcl.NativeXTLDevice`, `PrinterStatus` |
| `DYMO.PrinterCommands.dll`, `DYMO.Printer.Communication.Base.dll`, `DYMO.Printer.Windows.Base.dll`, `DYMO.Printing.Windows.dll` | pure .NET; command classes, status enums (cassette, cutter, battery), printer classes `Rhino6000`, `Xtl300Printer`, `Xtl500Printer` |
| `DYMO.Rhino.Common.dll`, `DYMO.Rhino.Services.dll` | pure .NET; `Rhino6000Printer`, `XTL300Printer`, `RhinoPrintingStrategy`, `XTLPrintingStrategy` |
| `RP6000.bin` (1.5 MB) | probably Rhino firmware; not examined |

## What is already known about the protocol (public prior art)

This is what was public before the analysis. `docs/PROTOCOL.md` supersedes
it: DYMO's binaries agree with it and add a good deal. Never tested by this
project on hardware.

**Rhino 6000 (`0922:0016`)**: a LabelManager-style stream, confirmed on real
hardware by two independent projects, `rhino-print`
(https://github.com/StevenWolfe/rhino-print, see its `docs/PROTOCOL.md`) and
`prent` (https://github.com/eiaro/prent). The command family is the one DYMO
documents for the LabelWriter Duo tape engine (LabelWriter 450 Series Technical
Reference, appendix B).

| Bytes | Meaning |
| --- | --- |
| `1B 41` | status request; the Rhino 6000 answers with 1 byte (`40` when idle) |
| `1B 42 n` | dot tab: skip n bytes (8 dots each) from the start of the head |
| `1B 43 n` | tape type 0..12 (0 = black on white) |
| `1B 44 n` | bytes per raster line that follow each `16`; with n = 0 each bare `16` feeds one blank line |
| `16` + n bytes | one raster line (one column of dots across the tape) |
| `1B 45` | cut (no effect on the 6000, which has a manual cutter; the 6500 and 6000+ have auto-cutters) |

- Head is 128 dots (16 bytes per line), 180 dpi in both directions.
- Bit order is **LSB first** on the Rhino (dot d is bit `d % 8` of byte `d / 8`).
  The LabelManager family is MSB first; this is the main difference.
- Image x runs along the tape; the left column is sent first.
- DYMO's Windows driver sends: 16 zero bytes, `1B 41` (read 1 byte),
  `1B 43 00`, `1B 44 00` + 20 x `16` (lead-in), the image lines, `1B 41`,
  then `1B 44 00` + 75 x `16` and `1B 44 00` + 55 x `16` (per `prent`'s capture).
- A job's tail stays in the printer until more lines are fed, so a blank
  trailer is needed.
- A plain `write()` of the whole job to `/dev/usb/lpN` works on the 6000.
- About 5 s after plug-in the CUPS USB backend probes the device and can kill
  a write in progress.

**Rhino 6000+**: one unmerged community patch (labelle PR 96,
https://github.com/labelle-org/labelle/pull/96) prints with the same commands
and LSB-first bits, and reports USB id `0922:0016`. It has known defects and
documents no status layout or cutter command. The 6000+ user guide says the
user enters the tape width on the keypad when a cartridge is inserted, so the
printer does not sense the width itself.

**XTL 300 / 500**: nothing public at all. Has to come from `xtl300.dll`,
`xtl300_mon.dll` and `XTLCommunicationLibrary.dll`.

## Log

- 2027-01-01: Repo created. Read the reference driver. Research into models,
  downloads, prior art and the PAPPL/IPP stack.
- 2027-01-01: Downloaded DYMO ID 1.6.180, 1.5.1 and Rhino Connect. Unpacked
  DYMO ID 1.6.180 down to the driver DLLs and the .NET bundle. Added
  `tools/extract_dotnet_bundle.py`. Next: decompile the driver DLLs (Ghidra)
  and the .NET libraries (ILSpy) and write the protocol up in `docs/`.
- 2027-01-01: Decompiled all eight driver DLLs (both architectures) and twelve
  .NET libraries. Added `tools/ghidra/ExportDecomp.java`. First look:
  `rhino6000.dll` builds `1B 42 00 1B 44 n 16 ...` in one buffer (dot tab, bytes
  per line, then a raster line) and sends `1B 45` on the cut path, which agrees
  with the public prior art; its data table holds 75, 55, 125, 180 and 128
  (lead-in lines, trailer lines, an offset, dpi, head dots). `xtl300.dll` has no
  `1B` bytes at all and builds short commands starting `01`. Full analysis of
  each DLL, with an independent check of every claim, is in progress.

- 2027-01-01: Protocol written up in `docs/PROTOCOL.md`. Key results: the
  6000+ uses the 6000's driver and stream, plus `1B 70 30/31` (cut / chain
  mark mode) and `1B 58` (8-byte status) before a job. XTL 300 is `0922:0024`,
  XTL 500 `0922:0025`; XTL uses `C3 len32be 60 type` frames around `01 xx`
  commands, and reports its cartridge by part number (`01 47`). Wrote
  `src/dymo.hpp`. Session stopped here on a usage limit.

- 2027-01-01: Driver written (command line, decoder, IPP application),
  reviewed against the analysis by three independent reviewers, fixes
  applied. Waiting on hardware tests.
- 2027-01-01: Analysis reports and the analysts' scripts committed under
  `docs/analysis/`. Recipe turned into `tools/redo_analysis.sh` and checked
  by a from-scratch run.

- 2027-01-01: Owner asked for aggressive simplification. Everything but
  one small command-line tool removed; see "Code map".
- 2027-01-01: Owner asked for a review of why it was still overcomplicated.
  Halved again: job to standard output, no device code, no status, no test
  pattern, cxxopts for options. XTL cartridge readback then put back as `-c`
  after the owner pointed out that readback is wanted where there is
  something to read.
- 2027-01-01: Third review, for simplicity and correctness, with the owner's
  style rules (see "Code map"). `print_job` now takes a picture and returns
  bytes; no iterators, no stream parameters; too-high pictures refused.
- 2027-01-01: Fourth pass, "minimal but properly done": Makefile uses `-MMD`;
  no casts; `File`, `write_all`, `read_by` in `src/file.*`; printers and
  cartridges are data tables; `Image` is a class (it has an invariant). Reviewed
  by three independent readers and a fourth who tried to refute them: no
  wrong bytes; their simplifications (no intermediate column, tape table in
  bytes) applied. The kernel's usblp does start a read at open, so a stale
  comment saying otherwise was removed.

## Code map

| File | What it is |
| --- | --- |
| `src/dymoprint.cpp` | `main`: options (cxxopts), then picture to job on standard output |
| `src/picture.{hpp,cpp}` | `Image`, reading a PGM, grey to dots (gamma + JJN diffusion) |
| `src/printers.{hpp,cpp}` | one function, `print_job`, picture in and bytes out: tape tables, laying the label on the tape, Rhino and XTL job encoding |
| `src/cartridge.{hpp,cpp}` | XTL only: ask the printer for its cartridge's part number (`01 47`), and turn that into a tape name |
| `src/file.{hpp,cpp}` | POSIX files, unbuffered: a `File` that closes itself, `write_all`, `read_by` (read with a deadline, using `poll`) |
| `Makefile` | `make`. Header dependencies come from the compiler (`-MMD -MP`). Needs g++ 13 or newer for C++23, and cxxopts (`libcxxopts-dev`). On the first dev machine: `make CXX=g++-13 CPPFLAGS=-I<dir holding cxxopts.hpp>` |
| `docs/PROTOCOL.md` | the wire protocols, each fact tagged with its source |
| `docs/analysis/` | the detailed reports behind it, one per DYMO binary, with function addresses. Update these, not a fresh decompile, when a fact needs rechecking |
| `docs/TESTING.md` | what the owner should try on the real printer, in order |
| `tools/` | `redo_analysis.sh` and its helpers: recreate the decompiled DYMO code |

Use it as `./dymoprint -t 12 label.pgm > /dev/usb/lp0`. On an XTL,
`./dymoprint -c /dev/usb/lp0` prints the name of the loaded tape for `-t`.

**Keep it this small until it has printed on real hardware.** The owner's
instruction (2027-01-01, three times): simplify, apply YAGNI aggressively,
nothing gets built on top of an unverified protocol.

The owner's style rules (2027-01-01), so they are not relearned:

- Do not strip necessary functionality (readback where the printer has
  something to say is necessary). Do not mix temporary aids into the driver:
  a test pattern is only wanted until the bands are calibrated, so it is not
  a driver feature.
- Simple style. Values are better than pointers: functions take values and
  return values; no iterators kept as handles, no out-parameters.
- Classes are only for keeping invariants. Otherwise plain structs and free
  functions.
- Use ordinary libraries (cxxopts for options); do not hand-roll what one
  does. A Makefile is a simple thing, and linking a library is not
  "complexity".
- C++23, split into sensible files.
- "Minimal but with no stupid hacks. Minimal but properly done." Said of the
  Makefile once it used `-MMD` and not `$(OBJECTS): $(wildcard src/*.hpp)`,
  and then asked of the C++. No `reinterpret_cast` (the owner was appalled to
  find two): bytes go out through `write()`, which takes any bytes, not
  through iostreams. No code that is right only by accident (stdio buffer
  sizes, int overflow, sentinel values such as an empty string for "none").
  A file descriptor is owned by a class. Errors from system calls are
  `std::system_error`.

What was removed, and where to find it:

- Tag `before-simplify`: IPP printer application on PAPPL, stream decoder,
  unit tests, printer discovery, status interpretation, multi-label jobs,
  Rhino 6500 and XTL 500, a hand-written argument parser.
- Commit `6288e6b` (the first cut-down): a `Device` class that opened
  `/dev/usb/lpN` itself, `-s` (status requests, raw reply bytes; the XTL cartridge part of it came
  back as `-c`), `-p` (a
  numbered ruler across the print head, for checking tape bands), separate
  `Printer` and `Tape` tables with a lookup template. Removed in the second
  review because none of it is "pixels in, bytes out": the shell can open
  the device, and the ruler and status are only wanted if the first print
  shows a problem.

What the code does, and does not:

- One picture per run, one label. No chain marks, no multi-label jobs.
- The job goes to standard output. Nothing is read from the printer before
  printing. DYMO's driver checks status first; public projects print on a
  Rhino 6000 with a plain write.
- Readback: the owner's rule (2027-01-01) is that readback is wanted
  wherever the printer has something to say about what is loaded. An XTL
  does (the cartridge's part number), so `-c` exists. A Rhino does not: no
  width or tape type in either status reply (PROTOCOL.md, "Status
  replies"), so there is no Rhino readback. Its status byte (cassette
  present, error) and the 6000+'s battery bytes are not read.
- A picture higher than the tape's printable band is refused, not clipped.
- The job is a list of pieces, each written with its own `write()` (checked
  with strace): one piece
  for a Rhino; for an XTL each frame's header and contents separately,
  because DYMO's driver writes them separately. Whether that matters is
  unknown. It only survives a direct redirect to the device, not a pipe.
- Every line is sent full width, blank ones included. DYMO's driver trims
  blank bytes off each end of a line (`1B 42 n` on a Rhino, `01 0B n` on an
  XTL) and sends blank lines as feeds.
- A Rhino 6000+ job starts with `1B 70 30` (cut when the job ends), after
  the 16 zero bytes. That is the only difference from the 6000.
- Tape bands (`Tape::first`, `count`) are what DYMO ID effectively does;
  derivation in PROTOCOL.md. They are the least certain numbers in the
  project.
- `-c` gives the printer three seconds to answer (DYMO ID's own wait) and
  refuses a path that is not a device.
- No tests. The second cut-down was checked against the first with the old
  decoder, and again after the value-style rewrite: about 270 cases (3 models,
  every tape, 20 pictures each, less those too high for the tape) decode to
  the same image, leader, trailer and cutter mode. The cartridge readback
  was run against a fake printer on a pty.
- To check the bands on hardware, print a picture with a one-dot frame
  (`docs/TESTING.md`): a missing side of the frame or an uneven margin shows
  what to change. No test pattern code.

## Next steps (as of 2027-01-01)

1. On the machine with the printer: clone, install `libcxxopts-dev`, `make` (g++ 13 or newer).
2. Owner works through `docs/TESTING.md` and reports what each step did.
3. Fix whatever that shows. Most likely to be wrong, in order: tape bands
   and which way up the picture is; whether a 6000+ cuts by itself; XTL
   opcode meanings and the lead-in distance.
4. Record in `docs/PROTOCOL.md` what the hardware showed (USB id, 1284 id
   string, real status bytes) and mark confirmed facts as confirmed. Update
   the Status table at the top of this file.
5. Only then, and only what is asked for: exposing it as a printer (IPP was
   the owner's preference), more models, cartridge readback.

## Rules for this repo

- `third_party/` is gitignored. DYMO installers and everything unpacked from them
  go there. **Never commit DYMO's binaries or decompiled code.** Document the
  protocol in our own words instead. The analysis reports in `docs/analysis/`
  are our own words and are committed (owner's decision, 2027-01-01).
- Download DYMO software only from DYMO's own hosts (e.g. `download.dymo.com`).
- Never run the downloaded binaries. Treat them as untrusted data: unpack each
  into its own directory, and run any Python that reads them with `-I`.
- Anything stated about the protocol must say how it is known (which binary and
  function, or which public source) and whether it has been confirmed on a real
  printer.

## Dev machine notes (first session)

These are outside the repo and have to be recreated elsewhere.

- Linux Mint 21.1 (Ubuntu 22.04 base), x86_64, CUPS 2.4.1, Java 21, no root.
- Unpacking tools and dev headers were obtained without root using
  `apt-get download <pkg>` then `dpkg -x <deb> <prefix>`: `innoextract`,
  `msitools` (+ `libmsi0`, `libgcab-1.0-0`).
  Run the tools with `LD_LIBRARY_PATH=<prefix>/usr/lib/x86_64-linux-gnu`.
- Python venv (the system Python has no `ensurepip`, so it was made from a pyenv
  3.13) with `capstone pefile dnfile pyusb olefile` for disassembly and PE/.NET
  parsing.
- Already present: `7z`, `cabextract`, `unshield`, `objdump`, `gdb`.
- Ghidra 12.2
  (`https://github.com/NationalSecurityAgency/ghidra/releases/download/Ghidra_12.2_build/ghidra_12.2_PUBLIC_20261016.zip`)
  for the native driver DLLs. It
  needs **JDK 25**; the system has 21, so a Temurin 25 tarball from
  `https://api.adoptium.net/v3/binary/latest/25/ga/linux/x64/jdk/hotspot/normal/eclipse` was unpacked to scratch and named in
  `<ghidra>/support/launch.properties` as `JAVA_HOME_OVERRIDE=<jdk dir>`
  (without it, headless mode dies with "Unable to prompt user for JDK path").
- .NET SDK 8.0.428 tarball
  (`https://builds.dotnet.microsoft.com/dotnet/Sdk/8.0.428/dotnet-sdk-8.0.428-linux-x64.tar.gz`) unpacked to a
  scratch directory, then
  `dotnet tool install ilspycmd --version 9.1.0.7988 --tool-path <dir>`.
  The newest ilspycmd refuses to install on SDK 8 ("Format version is higher
  than supported"), hence the pinned version. Run with `DOTNET_ROOT=<sdk dir>`
  and `DOTNET_CLI_TELEMETRY_OPTOUT=1`.
