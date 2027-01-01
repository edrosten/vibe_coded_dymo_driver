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

  The same file is the style reference: one C++17 source file, iostream, small
  free functions, CUPS `STATE:`/`INFO:`/`DEBUG:` messages on stderr.

## Status

| Area | State |
| --- | --- |
| Printer model | Not pinned down. All candidates are covered by one DYMO package (see below) |
| DYMO software downloaded | Yes: DYMO ID 1.6.180, DYMO ID 1.5.1, Rhino Connect 1.4.0.412 |
| Driver binaries located | Yes, inside DYMO ID 1.6.180 (see "Where the protocol lives") |
| Driver binaries decompiled | Yes (Ghidra for the native DLLs, ILSpy for the .NET libraries), into `third_party/decomp/` (gitignored). Recipe below |
| Wire protocol | **Written up in `docs/PROTOCOL.md`** (2027-01-01), both families, each fact checked by a second reader. Not hardware-confirmed. Older note: Rhino 6000 family also known from public prior art. XTL: nothing public; DYMO's XTL plug-in uses `01 <opcode> ...` commands, not ESC sequences |
| Driver code | Written and tested against DYMO's worked examples and by an independent decoder: `src/dymo.hpp` (core), `src/dymoprint.cpp` (command line), `src/dymodecode.cpp` (stream back to pictures), `src/dymo-printer-app.cpp` (IPP, on PAPPL). See "Code map" |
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

## Code map

| File | What it is |
| --- | --- |
| `docs/PROTOCOL.md` | the wire protocols, each fact tagged with its source |
| `docs/analysis/` | the detailed reports behind it, one per DYMO binary, with function addresses. Update these, not a fresh decompile, when a fact needs rechecking |
| `docs/TESTING.md` | what the owner should try on the real printer, in order |
| `docs/IPP.md` | building, installing and using the IPP printer application |
| `src/picture.hpp` | grey to dots (reference driver's gamma + JJN diffusion), rotation, PNM |
| `src/dymo.hpp` | models, tape tables, Rhino and XTL encoders, status decoding, the print sequence, test pattern. Pure: I/O goes through a `Port` of two functions |
| `src/usblp.hpp` | finding printers in sysfs, a `Port` on `/dev/usb/lpN` |
| `src/dymoprint.cpp` | command-line tool: PNM in, device or file out; `--status`, `--test-pattern` |
| `src/dymodecode.cpp` | job stream back to PBM plus a command trace. Written from PROTOCOL.md alone as an independent check |
| `src/dymo-printer-app.cpp` | PAPPL printer application (IPP Everywhere). `make app` |
| `tests/test_picture.cpp`, `tests/test_dymo.cpp` | unit tests; the latter pins DYMO's worked examples byte for byte |
| `tests/roundtrip.sh` | dymoprint to dymodecode for every model and tape, pixel-exact |
| `udev/`, `systemd/` | device permissions; user service for the printer application |

Build: `make`, `make check`, `make app` (needs `git submodule update --init`
and either the dev packages or `tools/fetch_deps.sh`).

Design decisions worth knowing:

- A "page" in `dymo.hpp` is in the printer's orientation (row = one line
  across the tape). A label as read is turned with `label_to_page`.
- Tape bands (`Tape::first`, `count`) are what DYMO ID effectively does, not
  the older driver's named sizes; derivation in PROTOCOL.md. They are the
  least certain numbers in the project. `--test-pattern` exists to check them.
- Rhino 6000+ with cutting: `1B 70 30` once, then one job per label with a
  2 s gap, because nothing in the stream marks a job's end. Unproven.
- Only the conditions DYMO's own monitor blocks on stop a job; `--force`
  skips even those.
- PAPPL 1.4.13 has a bug that makes the server deaf for up to 30 s after
  each connection; the Makefile patches the build copy (see `PAPPL_FIX`).
- XTL pre-sized (die-cut) cartridges are recognised and refused; only
  continuous tape and tube are supported.

## Next steps (as of 2027-01-01)

Everything that can be done without the printer is done. The software side
is blocked on hardware.

1. On the machine with the printer: clone with `--recurse-submodules`,
   `make && make check`, install `udev/70-dymo-label.rules` (or run as root
   for a first try).
2. Owner works through `docs/TESTING.md` in order and reports what each step
   printed or said. The command-line tool first; the IPP application last.
3. Fix whatever that shows. In rough order of how likely each is to be wrong:
   - tape bands (which dots land on the tape) and which way up the picture
     comes out: step 3's ruler pattern is there to measure this;
   - Rhino 6000+ cutting: nothing in the stream marks a job's end, so the
     driver leaves a 2 s gap between labels (`Options::job_gap_ms`). A guess;
   - telling a 6000 from a 6000+ (same USB id; the driver asks `1B 56`);
   - which status bits really mean "stop": only DYMO's own blocking
     conditions stop a job at present, and `--force` skips those;
   - XTL only: meaning of several opcodes and the lead-in distance.
4. Record in `docs/PROTOCOL.md` what the hardware showed: USB id, 1284 id
   string, real status bytes, and mark the confirmed facts as confirmed.
   Update the Status table at the top of this file.
5. IPP application over real USB. It has only been run against files and a
   fake device. The build patches PAPPL's USB read timeout
   (`PAPPL_USB_FIX` in the Makefile), and that patch has never met a real
   device. Then `systemd/dymo-printer-app.service` and a CUPS queue.

Known loose ends, none blocking:

- `rhino_wake` followed by a job's preamble sends 32 zero bytes, not 16.
  Thought harmless.
- A wholly blank first XTL label sends its lines before `01 0C`.
- Read errors on the device are treated as silence (except unplugging).
- `out_of_tape` and `cutter_jam` are reported but do not stop a job.

Possible later work: XTL pre-sized (die-cut) labels, XTL 500 wide tapes on
hardware, reporting the two PAPPL bugs upstream, DYMO ID 1.5.1 (not
unpacked; nothing suggests it holds anything new).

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
  `msitools` (+ `libmsi0`, `libgcab-1.0-0`), `libcups2-dev`, `libcupsimage2-dev`,
  `libusb-1.0-0-dev`, `libpappl-dev` and `libpappl1` (1.0.3 on this release).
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
