# How DYMO ID 1.6.180 identifies and drives Rhino printers

Internal working document. Static analysis only; nothing here has been tried on a printer.

Labels: **FACT** = the decompiled code or shipped data file literally says this.
**INFERENCE** = my reading of what it means. **UNKNOWN** = not determinable from this material.

Sources (all under `third_party/`):

- `RCL` = `decomp/ilspy/RhinoComLibrary/` (`-Module-.cs` holds the C++ functions compiled to IL;
  `dymo.rcl/ManagedRhinoDeviceGateway.cs` is the managed gateway). Line numbers are for those files.
  The DLL is pure IL for everything quoted here (no native bodies needed), built from
  `D:\a\DYMO.ID.RhinoComLibrary\...\net10.0\RhinoComLibrary.pdb`.
- `DLS` = `DYMO.DLS.Runtime.dll` from the app bundle. It was not in the shared ILSpy output; I decompiled
  it to `/tmp/claude-1000/s/455369131167/scratchpad/re/rhino_app/ilspy_dls/` (scratch, may vanish; re-run
  `ilspycmd -p -o <dir> DYMO.DLS.Runtime.dll`).
- `PW` = `decomp/ilspy/DYMO.Printing.Windows/`, `RC` = `.../DYMO.Rhino.Common/`, `RS` = `.../DYMO.Rhino.Services/`,
  `PWB` = `.../DYMO.Printer.Windows.Base/`.
- `MSI` = `dymo_id_1.6.180/x/attached/DYMO_ID.x64.msi` tables read with `msiinfo export`.
- `INF`/`GPD` = `.../Drivers/Rhino/Rhino.inf`, `rhino6000.gpd`, `rhino6500.gpd`.

## 0. Headline findings

1. **Pixels go through the Windows spooler and the "RHINO 6000" Unidrv driver.** The app renders a bitmap and
   `StretchBlt`s it into a GDI printer DC. RhinoComLibrary never carries raster data. (FACT)
2. **The app has exactly one Rhino model.** Driver name `RHINO 6000` is displayed and treated as
   `RHINO 6000+`. There is no code path, id, firmware check or capability switch that separates a legacy
   6000 from a 6000+. (FACT)
3. **RhinoComLibrary talks on the same USB printer-class pipe as print data**, by `CreateFileW` on the
   usbprint device interface, exclusive, serialised against the language monitor with a named event
   `DYMO.SpoolerDeviceSync.<printer name>`. (FACT; the monitor's side of that event is in the monitor report)
4. **New side-band commands** not in the public LabelManager/Rhino 6000 tables: `1B 58` (8-byte extended
   status), `1B 70 n` (cutter mode), `1B 56` (version string), `1B 4C` / `1B 55` (lock/unlock),
   `1B 5A 03 FF 88` (reboot), `1B 57 lenLo lenHi ...` (flash/file command envelope). (FACT for bytes)
5. **Cut vs. chain marks is not in the raster stream from the app's point of view**: before printing, the
   app sends `1B 70 30` (auto cut) or `1B 70 31` (chain marks) through RhinoComLibrary. (FACT)
6. **No tape-width / cassette readback** is implemented in this library: `IsCassetteDetectionSupported => false`,
   `InsertedCassette => null`. Only byte 0 (busy), byte 5 and byte 6 (power/battery) of the 8-byte status are
   decoded. (FACT)
7. **Heat-shrink changes nothing on the wire** as far as the app is concerned; it is a cassette catalogue
   entry and a layout matter. (FACT for the app; see section 5)

## 1. Print path

### 1.1 Deciding code

`RS/DYMO.Rhino.Services.PrinterServiceStrategies/RhinoPrintingStrategy.cs`, `PrintLabels`:

```csharp
List<PrintJob> printJobs = Enumerable.ToList(EnumeratePrintJobs(printer, labelsToPrint, printOptionsModel, editorName));
if (_lastIsCutRequired == printOptionsModel.IsLabelCutRequired || SetCutterMode(printOptionsModel.IsLabelCutRequired, printer, none))
    PrintMultiPrintJobs(printJobs);          // -> PrintJob.Print() for each
```

`DLS/DYMO.DLS.Runtime/PrintJob.cs` `Print()` -> `Label.Print` -> `LabelPrintLoop.PrintPage`
(`DLS/.../LabelPrintLoop.cs`) which ends in

```csharp
DYMOPrinting.AddLabelToPrintJob(Printer.Name, imagePtr /*HBITMAP*/, printTicketXml, offsets.Y, offsets.X);
```

`PW/DYMO.Printing.Windows/DymoPrinterFactory.cs` `NewDevice`: driver name containing `"RHINO"` ->
`new Rhino6000(printerName)`; `Rhino6000 : XtlPrinter : DymoPrinterBase`. `DymoPrinterBase.StartPrintJob`
converts the print ticket to a DEVMODE, creates a printer DC, `StartDoc`; `XtlPrinter.AddLabelToPrintJob`
does `StartPage`, `SetMapMode(MM_ISOTROPIC)`, window/viewport extents both = LOGPIXELSX/Y, viewport origin
(0,0), `SetStretchBltMode(BLACKONWHITE)`, `StretchBlt(-OriginX, -ScaleFactor*OriginY, ScaleFactor*w,
ScaleFactor*h, memDC, 0, 0, w, h)`, `EndPage`. `EndPrintJob` -> `EndDoc`. (FACT)

So: GDI -> spooler -> Unidrv + `rhino6000.dll` -> `rhino6000mon.dll` -> USB. RhinoComLibrary is used only
for the cutter-mode command before the job, battery polling, firmware version, device id, reboot and the
file-transfer UI. (FACT)

The same class is used whether the tape is vinyl, nylon, polyester, self-laminating or heat-shrink; there
is no alternative path by label type. (FACT: `RhinoPrintingStrategy` has no branch on material.)

### 1.2 Job structure chosen by the app (`EnumeratePrintJobs`)

| IsLabelCutRequired | Collate | Jobs |
| --- | --- | --- |
| false | false | one spooler job; each label is one page, repeated `Copies` times consecutively (`LabelPrintLoop.Print` loops copies per label) |
| false | true | one job; the label list repeated `CopyCount` times, 1 copy each |
| true | false | one spooler job per printed label (label x copy) |
| true | true | one spooler job per printed label, collated order |

(FACT.) INFERENCE: "cut" is therefore "cut at end of job", which matches a printer-side auto-cut setting
rather than a per-page command.

### 1.3 Bitmap preparation (FACT, `DLS/.../LabelPrintLoop.cs` `GetImagePtr`, `DrawLabelBackground`)

- Resolution = first entry of `PrinterSettings.PrinterResolutions` for the queue; the GPD has a single
  option `180 x 180` (`rhino6000.gpd` `*Feature: Resolution`, `*MasterUnits: PAIR(180,180)`).
- Pixel size = label size in WPF units (1/96 in) x 180 / 96, rounded (`Convert.ToInt32`).
- White background, WPF render to `RenderTargetBitmap`, converted to `PixelFormats.Gray32Float`, saved as
  BMP, loaded as `System.Drawing.Bitmap`, `GetHbitmap()`.
- The grey bitmap is blitted 1:1 (`Rhino6000.GetScaleFactor() == 1`). Conversion to 1 bpp is Unidrv's
  halftoning (GPD default `Halftone = HT_PATSIZE_SUPERCELL_M`) plus the BLACKONWHITE stretch mode. The app
  does no dithering of its own.
- Orientation: `label.PaperOrientation` (cassette catalogue default is `Landscape`; GPD default
  `LANDSCAPE_CC270`). Portrait -> `PageOrientation.Portrait`, else Landscape
  (`DLS/.../TapePrintTicket.cs` `SetPaperOrientation`).
- Right-to-left flow mirrors across the printable width (`GetRightToLeftTransform`). Rhino always passes
  `FlowDirection` 0 (`CreatePrintParams`), so no mirroring.
- Portrait-only origin fudge, `LabelPrintLoop.GetLabelOffsets`, only when `DriverName == "RHINO 6000"`:
  paper "6mm Rhino Label" -> (0,-5), 9mm -> (0,-13), 12mm -> (0,-18), 19mm -> (0,-13), 24mm -> (0,0).
  The Y value is passed as `originHeight` -> `Rhino6000.SetOriginOffset(originX, ...)` which stores
  `(uint)originX` and later blits at `-1 * OriginX`. INFERENCE: the bitmap is shifted by +5/+13/+18/+13/0
  device pixels across the tape in portrait (the double->uint cast of a negative value is not well defined;
  treat the sign as uncertain). Landscape uses origin (0,0).

### 1.4 Print-ticket options actually set for a Rhino (FACT)

`DLS/.../Printers.cs`: driver category Rhino -> `TapePrinter`. `LabelPrintLoop.CreatePrintTicketPrinterVisitor
.VisitTapePrinter` -> `ContinuousLabelPrintLoop.CreateTapePrintTicket`:

```csharp
new TapePrintTicket(printQueue, TapeIDUtils.TapeNameToTapeWidth(paperName).Value, labelLength,
                    _label.PaperOrientation, printParams.TapeCutMode, printParams.TapeAlignment,
                    isContinuousPaper: false);
```

Starting from the queue's user/default ticket, `InitializeCustomTapeTicket` sets:

| PrintTicket feature (GPD feature) | Value | From |
| --- | --- | --- |
| `psk:PageOrientation` (Orientation) | Portrait or Landscape | label orientation |
| `ns0000:DocumentLabelWidth` (LabelWidth) | `Option6mm`, `Option9mm`, `Option12mm`, `Option18mm` (for 19 mm), `Option24mm` | paper name "Nmm Rhino Label" |
| `ns0000:JobCutOptions` (CutOptions) | `CutAtPageEnd` / `ChainMarksAtPageEnd`, **only if the capability exists** (`IsAutoCutSupported` XPath test). `rhino6000.gpd` has no `CutOptions` feature; `rhino6500.gpd` does (that is the only GPD difference besides names). `RhinoPrintingStrategy.CreatePrintParams` hard-codes `TapeCutMode.AutoCut` anyway | app constant |
| `ns0000:JobLabelAlignment` (LabelAlignment) | `Centered` (hard-coded `TapeAlignment.Center`) | app constant |
| `psk:PageMediaSize` | `psk:CustomMediaSize`; width = width of the driver paper `ns0000:_NmmLabel` (microns, from print capabilities); height = `round(labelLength/96*25400)` microns, then `FixLabelLength` (+1100 um if within 1 mm of a predefined size) | label length |
| `ns0000:JobContinuousPaper` (ContinuousPaper) | `OptionOFF` | app constant (`isContinuousPaper: false`) |
| `ns0000:DocumentTapeCassetteColor` (TapeCassetteColor) | **not set**. `RhinoPrintingStrategy.ToCassetteColor` computes a colour and stores it in `TapePrintParams`, but the 7-argument `TapePrintTicket` constructor used here never writes it (only the 8-argument one does, and only DZ/XTL code calls that). The queue default stays: `BlackOnWhite`, GPD `*Cmd: "<1B>C<00>"` | nothing |

`labelLength` = `TapeInfo.GetDevModePaperLength(alignment, continuousLabelLength) + 1.0` (96-dpi units);
with centred alignment that is label length + |top margin - bottom margin| of the driver paper + 1.
Die-cut style labels on a tape printer use `DieCutLabelPrintLoop.CreateTapePrintTicket` with the same
constructor and hard-coded `AutoCut`, `Center`, `isContinuousPaper: false`.

Geometry the app assumes for driver `RHINO 6000` (`DLS/resources/virtualpapers.xml`, group `RhinoMax1Inch`,
units 1/1440 in (twips), INFERENCE on unit from 24 mm = 1360): width/printable width = 6 mm 352/304,
9 mm 512/400, 12 mm 688/544, 19 mm 1088/896, 24 mm 1360/1024; leader = trailer = 600. Printable widths
in 180-dpi dots: 38, 50, 68, 112, 128, identical to the GPD `*PrintableArea` X values.
`DYMOPrintingSupport.xml`: `RHINO 6000`, `DriverType Tape`, no `AutoCut` attribute, `AlignedLeader 112`.

The MSI also writes `HKLM\SOFTWARE\DYMO\rhino6000`: `6mm offset`=4, `9mm offset`=-5, `12mm offset`=-4,
`19mm offset`=-7, `24mm offset`=1 (`Registry` table). `rhino6000.dll` contains the strings
`Software\DYMO\RHINO6000`, `6mm Offset` ... `24mm Offset`, `Leader Offset`, `Trailer Offset`, so these are
read by the rendering plug-in (see the render report for what it does with them).

## 2. Transport of RhinoComLibrary

### 2.1 Finding the device (FACT, `RCL/-Module-.cs` 78444 `GetNumberOfUsbDevices_New` and helpers 78653-79640)

1. `GetDymoPrinters(mask=4)`: enumerate subkeys of `HKLM\Software\DYMO\Printers`; keep the key names whose
   DWORD value `Category` has bit 4 set. These names are driver names. The MSI creates
   `...\Printers\RHINO 6000` (`Category`=4, `Attributes`=0) and `...\Printers\RHINO 6500` (`Category`=4,
   `Attributes`=2). Nothing else has Category 4 in this MSI.
2. `GetSystemPrinters(filter)`: enumerate `HKLM\System\CurrentControlSet\Control\Print\Printers\*`; read
   `Printer Driver` and `Port`; port number = `_wtoi(Port + 3)` when the port string is longer than 3
   characters (i.e. `USB001` -> 1). The filter lambda keeps printers whose driver name string-compares
   equal to one of the names from step 1.
3. `GetUsbPrinters(filter)`: enumerate
   `HKLM\System\CurrentControlSet\Control\DeviceClasses\{28d78fad-5a12-11d1-ae5b-0000f803a8c2}\*`
   (GUID_DEVINTERFACE_USBPRINT, bytes at 3592); per entry read `DeviceInstance`,
   `<key>\#\Device Parameters\Port Number`, `<key>\#\SymbolicLink`, and a "connected" flag: on Windows 8+
   by SetupAPI enumeration of present USBPRINT interfaces and matching the device instance id, otherwise
   `<key>\#\Control\Linked`. The filter lambda returns that flag.
4. Join: system printer port number == USB interface `Port Number` -> `TDymoPrinter{ name, L"", symbolic link, ... }`
   (32-byte struct; name at +0, device path at +16).

**No VID/PID, hardware id or IEEE-1284 string is examined anywhere in RhinoComLibrary.** Selection is by
Windows driver name only. (FACT)

### 2.2 Opening (FACT, `CUsb::{ctor}` 77778, `CCommHelper::{ctor}` 4581, gateway `Open` line 302)

- `ManagedRhinoDeviceGateway.Open(printerName, lockDevice)`: index of the `TDymoPrinter` whose name equals
  the Windows printer (queue) name.
- `CUsb` ctor: `CreateEventW(NULL, bManualReset=FALSE, bInitialState=TRUE, L"DYMO.SpoolerDeviceSync.<printer name>")`,
  `WaitForSingleObject(event, 3000)`; if signalled: `CreateFileW(devicePath, GENERIC_READ|GENERIC_WRITE
  (0xC0000000), dwShareMode=0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED (0x40000000), NULL)`.
  The dtor calls `SetEvent` on that event and closes both handles.
- `rhino6000mon.dll` contains the UTF-16 string `DYMO.SpoolerDeviceSync.` (FACT, `strings -el`).
  INFERENCE: the auto-reset named event is a cross-process token; whoever holds it owns the usbprint
  handle (which is opened non-shared), so app commands and spooler print data never interleave, but they do
  use the **same** bulk OUT / bulk IN pipes of the printer-class interface.
- After opening, `Open` immediately runs `CCommHelper::GetDeviceInfo` and `CCommHelper::GetStatus`
  (section 3.3), then optionally `Lock` (`1B 4C`).
- A process-local unnamed mutex (`CCommHelper+48`) wraps each exchange (`SyncLock`, 5000 ms).

### 2.3 I/O primitives (FACT, 78188 `WriteDeviceEx`, 78304 `ReadDeviceEx`)

- Write: overlapped `WriteFile` of the whole buffer (`WRITE_ENDPOINT_SIZE` = 0xFFFFFFFF, so no chunking),
  wait `timeout` ms (callers pass 1000), loop on partial writes. On `ERROR_ACCESS_DENIED` (5) it re-opens
  the device path once and retries. Wait timeout -> returns 1460 (`ERROR_TIMEOUT`).
- Read: overlapped `ReadFile` for the remaining byte count, loop until the full count has arrived. Wait
  time is `max(timeout, 5000)` ms (`READ_TIMEOUT` = 0x1388 at 3604; callers pass 250, so effectively
  5000). Timeout -> 1460. No `WritePrinter`/`ReadPrinter`; the WINSPOOL imports are not used for I/O in
  the code examined.
- `RhinoPrintingStrategy.SetCutterMode` retries for up to 2 minutes while the error code is 1460.

## 3. Command / response protocol of RhinoComLibrary

All multi-byte integers little-endian (x64 struct stores). Direction host->printer unless noted.

### 3.1 Two-byte ESC commands

| Bytes | Name in code | Reply | Evidence |
| --- | --- | --- | --- |
| `1B 58` | `R6K_EscCmdBase<88>`, `CCommHelper::GetStatusEx` | exactly 8 bytes (`R6K_PrinterStatusEx`, Size = 8) | RCL 4716 |
| `1B 56` | `R6K_EscCmdBase<86>`, `CCommHelper::GetVersion` | 1 length byte `n`, then `n` bytes of single-byte text (firmware version string) | RCL 4628 |
| `1B 70 m` | `R6K_CutLabel` (Size 3), `CCommHelper::SetCutterMode` | none read | RCL 4763 |
| `1B 4C` | `CUsb::LockDevice` via `SendCommandScalar(76)` | 1 byte, success iff `01` (5000 ms) | RCL 78132, 78158 |
| `1B 55` | `CUsb::UnlockDevice` via `SendCommandScalar(85)` | 1 byte, success iff `01` | RCL 78164 |
| `1B 5A 03 FF 88` | `R6K_RebootPrinterCmd` (Size 5), `CCommHelper::RebootDevice` | 1 byte `R6KBootloaderError`; gateway treats `53` ('S', 83) as success, anything else as error | RCL 4515, 4695; gateway 2563 |
| `1B 57 LL HH` + LL/HH bytes | `R6K_FlashIoCmd` (Size 4), `CUsb::WriteCommand` | depends on payload, see 3.3 | RCL 78170 |

`SetCutterMode` values (gateway line 2633): `TapeCutMode.AutoCut` -> `m = 30` ('0'); `ChainMarks` ->
`m = 31` ('1'); `null` -> `m = 32` ('2'; meaning UNKNOWN, no caller passes null in the code read).
Before sending, the gateway polls `1B 58` every 100 ms until reply byte 0 != 1.

### 3.2 Extended status reply (`1B 58` -> 8 bytes)

| Byte | Decoded by library | Meaning |
| --- | --- | --- |
| 0 | `== 1` -> wait and re-poll before `SetCutterMode` | FACT: 1 blocks the cutter command. INFERENCE: 1 = busy/printing. Other values UNKNOWN |
| 1-4 | never read | UNKNOWN (cassette, width, jam, cutter would have to be here or in 7; nothing in the app reads them) |
| 5 high nibble | `GetChargingStatus` | 0 N/A, 1 Charging, 2 Idle, 3 Error, else Unknown (FACT) |
| 5 low nibble | `GetExternalPowerStatus` | 1 external power present, 2 no external power, 0/other Unknown (FACT) |
| 6 high nibble | `GetBatteryStatus` | 0 -> NoBattery; non-zero -> battery present (FACT) |
| 6 low nibble | `GetBatteryStatus` | 1 High, 2 Low, 3 CriticallyLow, 4 Empty, 0/other Unknown (FACT) |
| 7 | never read | UNKNOWN |

Gateway stubs (FACT): `GetPrinterStatus()` and `GetFilteredPrinterErrorStatus()` return empty lists,
`GetBatteryChargedPercentage()` returns 0, `GetCassetteIdentifier()` returns the literal `"Test Cassete"`,
`CutLabel()`, `ResumePrinting()`, `ClearErrors()` are empty, `GetPrinterType()` returns `""`.
`RC/.../RhinoPrinterCommStrategy.cs`: `IsCassetteDetectionSupported => false`, `InsertedCassette => null`,
battery polled at most every 2 minutes. So jam / no-cassette / width-mismatch reporting during printing is
left to the language monitor, not to this library.

### 3.3 `1B 57` envelope ("flash I/O" commands)

`CUsb::WriteCommand(data, n)`: write `1B 57 <n as u16 LE>`, then write the `n` payload bytes as a second
write. Payload = `u16 command, u16 argLength, args...`. Then the host reads a 1-byte ack which must be `01`
(`ReadAck`: otherwise it issues a GetStatus and throws "Rhino device returned error code %d" with the u16
at status offset 2; `ReadAckNoStatus`: throws "Communication failure.").

| Command (u16) | Payload bytes after `1B 57 LL HH` | After ack | Code |
| --- | --- | --- | --- |
| 0 GetStatus | `00 00 02 00 04 00` (n=6) | 4 bytes `_SAPIStatus`; u16 at offset 2 = device error code; offset 0 u16 UNKNOWN | RCL 4783 |
| 1 GetDevInfo | `01 00 02 00 1C 00` (n=6) | 28 bytes `_SAPIDeviceInfo` | RCL 4805 |
| 3 WriteFlashAddr | `03 00 <len+6 u16> <addr u32> <len u16>` (n=10), then `len` (<= 528) raw bytes as a separate write | ack only | RCL 4851 |
| 6 ReadFlashPage | `06 00 04 00 <startPage u16> <pageCount u16>` (n=8) | `bufferSize` raw bytes, 3000 ms | RCL 4828 |
| 7 WriteFlashPage | `07 00 12 02 <page u16> <528 data bytes>` (n=534) | ack only | RCL 4880 |
| 9 VerifyFlash | `09 00 04 00 00 00 <pageCount u16>` (n=8) | ack (15 s) then 1 checksum byte (15 s) | RCL 4897 |

`_SAPIDeviceInfo` (28 bytes): offset 0..15 device name in the printer's own 16-bit character code (each
unit minus 0x200 indexes a table loaded from `RP6000.bin`; `CRPBinParsing::FromDeviceCode`, 56636);
offset 16 u32 = device id, formatted by `GetDeviceId()` as `"RHINO6000_{0}"` (decimal); offset 20 u32
UNKNOWN; offsets 24 and 26 u16 stored by `CFileHandling::SetDeviceInfo` (INFERENCE: flash geometry such as
page count / edit-cell size).

`GetVersions` (gateway 2417): `FWVersion` = the `1B 56` string; `OverallVersion` = `"0.0.0.0"`; OS, App
and RootFS versions are not assigned. It also issues GetDevInfo but ignores the result.

File transfer (brief): `Upload()` reads the whole user flash with command 6 into memory, a FAT image
handled by `CFATJobFile`/`CFATInstance`/`CFATLibrary`/`CFATSymbol`; files are edited in memory and
`Download()` writes pages back with command 7/3 and verifies with command 9. Page size 528 bytes;
`RhinoPrinterCommStrategy.PrinterCapacity` = 4207104 bytes. `RP6000.bin` next to the DLL is parsed by
`CRPBinParsing::InitializeSettingsFromFile` for character tables, menu defaults and numeric limits; it is
used to convert label files, and I saw no code that sends it to the printer (`ApplyUpdate` only converts
its string argument and returns). None of this is needed for raster printing.

## 4. Model discrimination

Every place a Rhino model is named (FACT unless marked):

| Where | What |
| --- | --- |
| `INF` | `"RHINO 6000"` = `USBPRINT\DYMORhino_600040BE`; `"RHINO 6500"` = `USBPRINT\DYMORhino_650041AE`. DriverVer 08/29/2007 1.2.0.829. No 6000+ entry. |
| `MSI` CustomAction | `DymoPrinterManagement.exe driver-package install "[INSTALLDIR]Drivers\Rhino\Rhino.inf" --update-devices`; this INF is the only Rhino driver installed by DYMO ID 1.6.180 |
| `MSI` Registry | `SOFTWARE\DYMO\Printers\RHINO 6000` Category 4, Attributes 0; `...\RHINO 6500` Category 4, Attributes 2. INFERENCE: Attributes bit 1 = auto-cutter (matches the 6500-only `CutOptions` GPD feature); reader of `Attributes` not found in the assemblies examined |
| `GPD` | 6500 adds `*Feature: CutOptions { CutAtPageEnd (default), ChainMarksAtPageEnd }`; otherwise identical to 6000 |
| `DLS` `DYMOPrintingSupport.xml` | only `RHINO 6000` (Tape, no AutoCut attribute, AlignedLeader 112). **No `RHINO 6500` entry**; `Printers.Init` indexes the dictionary by driver name, so a 6500 queue is not supported by this app build (INFERENCE from a dictionary lookup that would throw) |
| `DLS` `PrinterInfo.DeterminePrinterCategory` | driver type Tape and name matches `RHINO` -> category Rhino (or Rhino3M if name matches `3M`) |
| `DLS` `virtualpapers.xml` | printer group with driver `RHINO 6000` -> papers 6/9/12/19/24 mm "Rhino Label" and "24mm Rhino Label Self Lam" |
| `DLS` `LabelPrintLoop.GetLabelOffsets` | `DriverName == "RHINO 6000"` portrait offsets (section 1.3) |
| `RC` `Rhino6000Printer` | `DriverName` default `"RHINO 6000"`; `IsPrinterTypeOf`: `printer.DriverName.Contains("RHINO 6000")`; `PrinterModel = "RHINO 6000+"`; dummy printer `("RHINO 6000", "RHINO 6000+")`; display name resource `Rhino6000` = `RHINO 6000+`; `MetadataValues.RHINO6000_MODELNAME = "RHINO 6000+"` |
| `RC` `RhinoPrinterDescriptor` | `printer.DriverName == "RHINO 6000"` -> refresh battery/charging icons |
| `RC` `BaseRhinoPrinter` | `CommunicationLibrary = new PrinterCommunicationAdapter("RhinoComLibrary", printerName)` for every Rhino |
| `PW` `DymoPrinterFactory` | driver name contains `RHINO` -> `Rhino6000` device class (scale factor 1) |
| `RCL` | strings `Rhino 6000`, `Rhino6000`, `RHINO6000_{0}`, `RP6000.bin`; command structs prefixed `R6K_`; no 6500 or "+" anywhere |
| `PWB` `Usb/PID.cs`, `VID.cs` | `PID.Rhino6000 = 22` (0x0016), `VID.DYMO = 2338` (0x0922) |

Plain statement: **according to this code the Rhino 6000+ uses the same Windows driver ("RHINO 6000",
`rhino6000.gpd` + `rhino6000.dll` + `rhino6000mon.dll`) and therefore the same raster stream as the legacy
Rhino 6000.** Evidence: (a) the app's only Rhino printer class binds to driver name `RHINO 6000` and
labels it `RHINO 6000+`; (b) the installer ships and installs only `Rhino.inf`, whose only 6000-class
hardware id is `USBPRINT\DYMORhino_600040BE`; (c) no firmware-version, device-id or USB-id comparison
exists in the Rhino code; (d) the single USB product id constant for Rhino is 0x0016.

INFERENCE that follows: for Windows to bind a 6000+ to that INF line, the 6000+ must report the IEEE-1284
device id that hashes to `DYMORhino_600040BE`, i.e. `MFG:DYMO` and `MDL:Rhino 6000` exactly as the legacy
6000 does. That is consistent with (not proof of) the community report that the 6000+ enumerates as
`0922:0016`. So `lsusb` and the 1284 id will probably **not** distinguish the two; the reply to `1B 58`
(battery nibble in byte 6) or to `1B 56` (firmware string) might. Whether a legacy 6000 answers `1B 58`,
`1B 56` or `1B 70` at all is UNKNOWN: the app sends them unconditionally to anything on the `RHINO 6000`
driver.

What differs in capability, by evidence:

- Auto-cutter: the app drives it with `1B 70 30/31` out of band (not with a GPD option, since
  `rhino6000.gpd` has no `CutOptions`). INFERENCE: this is the 6000+ way of selecting cut vs chain marks;
  the legacy 6000 has a manual cutter (prior art), and the 6500 selects it in the driver.
- Battery / charging status in `1B 58`: INFERENCE 6000+ feature (rechargeable pack).
- Heat-shrink: catalogue entries only (section 5).

## 5. Heat-shrink and other IND label types

FACT: `DLS/DYMO.DLS.Runtime.Resources.CassetteInfo.xml`, block "D1 Cassettes for Rhino 6000", lists
`RhinoHSTBlkOnWht{6,9,12,19,24}mm` and `RhinoHSTBlkOnYlw{6,9,12,19,24}mm` with `LabelMaterial="HST"`,
`LabelType="HeatShrinkContinuous"` and the same `CassetteWidth` values as ordinary tapes of that width
(352/512/688/1088/1360). Other families: Vinyl (BlkOnWht, BlkOnYlw, BlkOnOrg, WhtOnBlk/Blu/Grn/Red),
FlexNylon (BlkOnWht, BlkOnYlw), Poly (BlkOnWht, BlkOnClr, BlkOnMtl), SelfLam 24 mm.

FACT: the print path has no branch on material or label type. The only per-cassette value computed for
printing is the colour (`RhinoPrintingStrategy.ToCassetteColor`: BlackOnYellow/Orange -> BlackOnYellow;
RedOnWhite/Clear -> RedOnWhite; WhiteOn* -> WhiteOnBlack; else BlackOnWhite), and for Rhino it is then
dropped (section 1.4). Paper selection is by width only ("Nmm Rhino Label"); heat-shrink uses the same
driver paper, printable width and leader/trailer as tape of the same nominal width.

So the stream sent to the printer for heat-shrink differs from ordinary tape only in the rendered pixels
and the label length. The tape-colour command `1B 43 n` (GPD `TapeCassetteColor`, n = 0..12 in the order
BlackOnWhite, BlackOnBlue, BlackOnRed, BlackOnSilver, BlackOnYellow, BlackOnGold, BlackOnGreen,
BlackOnFluorescentGreen, BlackOnFluorescentRed, WhiteOnClear, WhiteOnBlack, BlueOnWhite, RedOnWhite) is
whatever the queue default is, normally `1B 43 00`. INFERENCE: no heat/strobe adjustment is made by the
host for heat-shrink; if the printer needs one it decides itself (the 6000+ user guide says the user
selects the cartridge type/width on the keypad: prior-art file, not this code).

Cut mode: set out of band (`1B 70`), from the UI option "cut each label", independent of material.
Margins: leader = trailer = 600 (twips, app side) for every Rhino paper.

## 6. USB identification used by the app

| Constant / pattern | Maps to | Where |
| --- | --- | --- |
| VID 0x0922 (2338) | DYMO | `PWB/Usb/VID.cs`, `PrinterCfgMgr.EnumerateDymoPrinters` filters device instance paths containing `VID_0922` |
| PID 0x0016 (22) | `Rhino6000` | `PWB/Usb/PID.cs` (no reader of this constant found in the decompiled assemblies; enum constants are inlined, so absence of references proves nothing) |
| PID 0x0028..0x002D (40..45) | LabelWriter 550, 550 Turbo, 5XL, 550 TwinTurbo, 550 TwinPro, 5XL Pro | same |
| PID 0x1010 (4112) | LabelManager 640 | same |
| `USBPRINT\DYMORhino_600040BE` | driver `RHINO 6000` | `Rhino.inf` |
| `USBPRINT\DYMORhino_650041AE` | driver `RHINO 6500` | `Rhino.inf` |
| GUID `{28d78fad-5a12-11d1-ae5b-0000f803a8c2}` | any usbprint interface; joined to the queue by port number | RCL 3592 |
| driver-name substrings `RHINO`, `XTL`+`300`/`500`, `LabelWriter`, `LabelManager`, `MobileLabeler`, `DUO Tape` | device class | `PW/DymoPrinterFactory.cs` |

XTL ids are in the XTL reports (`XTLCommunicationLibrary.dll` has its own `PID_` string handling).
No `PID_0016`/`VID_0922` literal string exists in any bundle assembly (byte search, ASCII and UTF-16).

## 7. Worked example: one extended status query

As implemented by `ManagedRhinoDeviceGateway.GetStatusEx` -> `CCommHelper::GetStatusEx` (RCL 4716).
Precondition: device opened as in 2.2 (which itself has already exchanged GetDevInfo and GetStatus).

```
host  -> printer (bulk OUT, one WriteFile, 1000 ms):   1B 58
printer -> host  (bulk IN, ReadFile until 8 bytes, 5000 ms): b0 b1 b2 b3 b4 b5 b6 b7
```

The reply bytes are not known from the binaries (they come from the printer). A constructed reply
`00 00 00 00 00 11 11 00`, decoded with the library's own rules, would mean:

- b0 = 00: not 1, so `SetCutterMode` would proceed (INFERENCE: idle)
- b1..b4 = not interpreted (UNKNOWN)
- b5 = 11: high nibble 1 = Charging; low nibble 1 = external power present
- b6 = 11: high nibble non-zero = battery fitted; low nibble 1 = battery High
- b7 = not interpreted (UNKNOWN)

`00 00 00 00 00 02 00 00` would decode as: charging N/A, no external power, no battery.

The status exchange done at `Open` (the `1B 57` form), byte exact on the host side:

```
host -> printer:  1B 57 06 00          (R6K_FlashIoCmd, payload length 6)
host -> printer:  00 00 02 00 04 00    (command 0 = GetStatus, arg length 2, arg 0x0004 = reply size)
printer -> host:  01                   (ack; anything else -> "Communication failure.")
printer -> host:  s0 s1 e0 e1          (_SAPIStatus; e1:e0 = u16 error code, s1:s0 UNKNOWN)
```

and the cutter-mode sequence the app performs before a print run when the cut option changed
(`RhinoPrintingStrategy.SetCutterMode`): wait for the Windows queue to empty, wait 2 s more, then

```
loop: 1B 58 -> 8 bytes; while byte0 == 01: sleep 100 ms, repeat
1B 70 30        (cut each job)      or      1B 70 31   (chain marks, no cut)
```

with no reply read. The setting is remembered by the app (`_lastIsCutRequired`) and re-sent only when the
user's choice changes, so INFERENCE: the printer keeps the mode until changed (persistence across power
cycles UNKNOWN).

## 8. Consequences for a Linux pixel driver (INFERENCE)

- Raster stream: follow the `rhino6000.dll` / `rhino6000mon.dll` reports; the app adds nothing to it.
- To get a cut on a 6000+, send `1B 70 30` on `/dev/usb/lpN` before the job (same pipe), ideally after
  polling `1B 58` until byte 0 != 1. To suppress cutting between labels, `1B 70 31`.
- `1B 58` gives busy + power/battery only, as far as DYMO's own code decodes. Tape width readback is not
  available from this library; check the monitor report for what `1B 41` returns.
- `1B 56` (length-prefixed firmware string) is a cheap probe for "is this a 6000+ style firmware", but how
  a legacy 6000 reacts to it is untested; a driver should time out gracefully.

## 9. Open questions

1. Do legacy Rhino 6000 units answer `1B 58` / `1B 56` / `1B 70`, or swallow them (risk: a non-answering
   printer leaves the host blocked on read; bytes might be taken as raster if a line is pending)?
2. Meaning of extended-status bytes 1-4 and 7, and of byte 0 values other than 1.
3. Meaning of `1B 70 32` (the `null` cutter mode).
4. Whether the cutter mode persists across power cycles.
5. Who reads `HKLM\SOFTWARE\DYMO\Printers\<driver>\Attributes` (0 for 6000, 2 for 6500).
6. Exact 1284 device id of a 6000+ (needed to confirm it hashes to `DYMORhino_600040BE`).
7. The PE timestamps of the Rhino driver DLLs all read 2007-08-29 although `rhino6000mon.dll` (file
   version 2.0.1.0) knows the `DYMO.SpoolerDeviceSync.` event used by the 2020s app; the binaries were
   probably rebuilt with the old date, so "2007 driver" should not be assumed to mean "unchanged since 2007".

## Independent verification

Second pass by a different reader, 2027-01-01. Static only; nothing hardware-tested. Method: re-read the
cited IL-level C# in `decomp/ilspy/RhinoComLibrary/-Module-.cs` and `dymo.rcl/ManagedRhinoDeviceGateway.cs`,
then re-read the **raw CIL bytes** of the key methods out of `dymoid_bundle/RhinoComLibrary.dll` with dnfile
(script: `/tmp/claude-1000/s/455369131167/scratchpad/re/verify_rhino_app/il.py`), since this DLL exists in one
architecture only and has no second build to cross-check against. Shipped data (GPD, INF, MSI Registry
table, DLS XML) was re-read directly. I enumerated every call site of `CUsb::WriteDevice(Ex)`,
`ReadDevice(Ex)`, `WriteCommand` and `SendCommandScalar` in `-Module-.cs` (lines 4641-4979 and 78142-78301
only); all are inside the functions the report lists, so **the command set in section 3 is complete for this
library**.

### Verdicts

| # | Claim | Verdict | Evidence |
| --- | --- | --- | --- |
| 1 | `1B 58`, one 2-byte write, 1000 ms; reply read of exactly 8 bytes | confirmed | CIL of `CCommHelper.GetStatusEx` (RVA 0x16ec): `1f 1b 52` / `1f 58 52`, length `18` (2), timeout `20 e8 03 00 00`; read length `1e` (8), timeout `20 fa 00 00 00` (250) |
| 2 | Read wait is max(requested, 5000) ms | confirmed | `ReadDeviceEx` line 78349: `timeout < 5000 ? READ_TIMEOUT : timeout`; `READ_TIMEOUT` data `88 13 00 00` (line 3604). The wait is **per ReadFile**, not for the whole read |
| 3 | Status byte 5/6 nibble decoding | confirmed | CIL of `GetBatteryStatus` (0x74bc), `GetChargingStatus` (0x7508), `GetExternalPowerStatus` (0x7540), return constants matched against the enum declarations (`EBatteryStatus` High=0, Low=2, CriticallyLow=3, Empty=4, NoBattery=5, Unknown=7; `EChargingStatus` Idle=0, Charging=1, Error=2, Unknown=3, NA=4; `EExternalPowerSupplyStatus` NoPower=0, Power=1, Unknown=3) |
| 4 | Byte 0 == 01 holds off the cutter command, polled every 100 ms; bytes 1-4, 7 never read | confirmed | gateway 2641-2648; grep for every `R6K_PrinterStatusEx` access finds offsets 0, 5, 6 only. "Busy" remains an inference |
| 5 | `1B 70 mm`, mm = 30 / 31 / 32(null), 3-byte write, no reply read | confirmed | CIL `CCommHelper.SetCutterMode` (0x17cc): `1f 1b`, `1f 70`, arg, length `19` (3); gateway 2660-2670 (48, 49, 50) |
| 6 | `1B 56` -> length byte n, then n bytes | confirmed | `-Module-.cs` 4628-4680. Text is converted with the `CStringT<wchar_t>(const char*, int)` constructor, i.e. the Windows ANSI code page |
| 7 | `1B 4C` / `1B 55` -> 1 byte, OK iff 01, 5000 ms | confirmed | CIL `CUsb.LockDevice` `1f 4c`, `UnlockDevice` `1f 55`, `SendCommandScalar` read timeout `20 88 13 00 00` |
| 8 | `1B 5A 03 FF 88` -> 1 byte, 0x53 = success | confirmed | CIL `R6K_RebootPrinterCmd.{ctor}` (0x15c8): 1b, 5a, 03, ff, 88; gateway 2577 compares with 83 |
| 9 | `1B 57 LL HH` then payload as a second write | confirmed | CIL `CUsb.WriteCommand` (0x57088): `1f 1b`, `1f 57`, `conv.u2` stored at +2, write 4, then write payload |
| 10 | GetStatus = `1B 57 06 00` + `00 00 02 00 04 00`, ack, 4 bytes; error code = u16 at +2 | confirmed | CIL `CCommHelper.GetStatus` (0x1afc): `16 53`, `18 53` at +2, `1a 53` at +4, length `1c` (6); `ThrowStatus` line 4943 reads u16 at +2 |
| 11 | GetDevInfo = `1B 57 06 00` + `01 00 02 00 1C 00`, ack, 28 bytes; u32 at +16 = id | confirmed | CIL (0x2244); gateway 2360 |
| 12 | Device name is "bytes 0-15" | partly-wrong | see correction A |
| 13 | Flash commands 3, 6, 7, 9 byte layouts | confirmed | lines 4828-4915; 530 = `12 02`; page data 528 bytes; n = 534 |
| 14 | "ReadFlashPage reply, 3000 ms" (table 3.3) | partly-wrong | the 3000 is raised to 5000 by the max() in row 2 |
| 15 | Writes: no chunking, 1000 ms, partial-write loop, one reopen on error 5, timeout -> 1460 | confirmed | lines 78188-78297; `WRITE_ENDPOINT_SIZE` = FF FF FF FF |
| 16 | Event `CreateEventW(NULL, FALSE, TRUE, "DYMO.SpoolerDeviceSync.<queue>")`, 3000 ms wait, exclusive overlapped CreateFileW | confirmed | lines 77843-77862; format string data at 3516 |
| 17 | The event is only an inference as a cross-process token | confirmed and strengthened | amd64 `rhino6000mon.dll` FUN_700016d0 (StartDocPort) builds the same name from prefix + printer name, `CreateEventW(NULL,0,1,...)`, waits **60000 ms**, fails with ERROR_BUSY (0xAA) on timeout; FUN_70001b80 (EndDocPort) does `SetEvent`. So this is decompiled fact on both sides |
| 18 | "Category bit 4" | partly-wrong (wording) | the test is `(Category & 4) != 0` (line 78993), i.e. mask 0x04 = bit index 2 |
| 19 | App sends the cutter mode "only when the choice changed" | partly-wrong | see correction B |
| 20 | "at open: GetDevInfo then GetStatus" as part of every cutter-mode exchange | partly-wrong | see correction C |
| 21 | Retry on 1460 for up to 2 minutes; other codes abort the print | confirmed | `RhinoPrintingStrategy.SetCutterMode` lines 475-510. Also a 10-minute limit on the wait for the queue to empty. The 1460 retry also covers the `1B 58` polls, because they run inside the gateway call |
| 22 | Job structure table (1.2), hard-coded AutoCut / Center / FlowDirection 0 | confirmed | `RhinoPrintingStrategy` lines 520-640 |
| 23 | TapeCassetteColor never written for Rhino | confirmed | both `new TapePrintTicket(` call sites in DLS use the 7-argument constructor; only the 8-argument one assigns `TapeCasetteColor`. That `1B 43 00` then reaches the wire depends on Unidrv and the monitor (render/monitor reports), not on this code |
| 24 | GPD geometry, colour command table `1B 43 00..0C`, 6500-only `CutOptions` | confirmed | `rhino6000.gpd` re-read; `diff` of the two GPDs shows only names and the `CutOptions` feature. Not mentioned: GPD default PaperSize is `AddressLabel` (170x630, printable 128x480) and default LabelWidth is `Option24mm` |
| 25 | virtualpapers.xml values, DYMOPrintingSupport entry | confirmed | scratch DLS decompile, `resources/virtualpapers.xml` 408-443, 977-986; twips arithmetic reproduces 44/64/86/136/170 and 38/50/68/112/128 dots |
| 26 | MSI registry values (offsets 4, -5, -4, -7, 1; Category 4; Attributes 0 / 2) | confirmed | `msiinfo export ... Registry` |
| 27 | INF hardware ids, DriverVer | confirmed | `Rhino.inf` |
| 28 | VID 0x0922, PID 0x0016 = Rhino6000; no PID/VID literal in the bundle | confirmed | `PID.cs`, `VID.cs`; byte search of the bundle (ASCII and UTF-16) finds nothing; `PrinterCfgMgr` formats `VID_{2338:x4}` at run time |
| 29 | Blit path (MM_ISOTROPIC, extents = LOGPIXELS, BLACKONWHITE, StretchBlt at -OriginX) and scale factor 1 | confirmed | `XtlPrinter.AddLabelToPrintJob`, `Rhino6000.cs`. Base `GetOriginOffset` returns (0,0) for this class |
| 30 | Portrait offsets 5/13/18/13/0, "sign uncertain" | partly-wrong | see correction D |
| 31 | One Rhino class, driver `RHINO 6000` shown as `RHINO 6000+`, no model discrimination | confirmed | `Rhino6000Printer.cs`, `MetadataValues.cs`, `DymoPrinterFactory.cs` |
| 32 | 6000+ reports the same 1284 id as the 6000 | unverifiable | inference from the INF; nothing in code can confirm it |
| 33 | `RP6000.bin` is never sent to the printer; `ApplyUpdate` does nothing | unverifiable | not re-traced |
| 34 | No DYMOPrintingSupport entry for RHINO 6500 means 6500 queues are unsupported | unverifiable | the missing XML entry is confirmed; the consequence was not traced |

### Corrections

**A. Device-name field width.** `GetDeviceInfo` calls `FromDeviceCode(info, info, 16)` (CIL `1f 10`). In
`FromDeviceCode` (56636) the third parameter is a count of **16-bit units**, and the name is scanned for a
0x0000 terminator starting at offset 0; 16 units would be 32 bytes, more than the 28-byte struct. The code
therefore does not define the field as 16 bytes. That the name occupies bytes 0-15 (8 code units at most,
terminator included or not) is an INFERENCE from the id living at offset 16. The conversion is in place, each
unit minus 0x200 indexing a u16 table, with a signed compare against the table's count.

**B. When the cutter mode is sent.** `_lastIsCutRequired` is a `bool?` that starts as null, so the first
print of every app session always sends `1B 70` regardless of the option; after that only on change. The
value is stored only after a successful send.

**C. What precedes `1B 58`.** `RhinoPrinterCommStrategy.OpenCommLib` calls `Open(name, lockDevice: false)`
before every gateway call, and `Open` returns immediately when the gateway is already open. GetDevInfo and
GetStatus are therefore exchanged only on the first use after a (re)open; later status polls and cutter
commands are a bare `1B 58` / `1B 70`. Both orders occur in DYMO's own traffic.
Related, and unresolved: in the assemblies decompiled, nothing calls `Close()` after those non-locking
uses (only the file-manager `Connect` error path and `Disconnect` do). While the gateway is open it holds
the sync event unsignalled and the exclusive handle, and the monitor's StartDocPort fails with ERROR_BUSY
after 60 s if it cannot get the event. So either a close happens in an assembly that was not decompiled
(a caller of `IPrinterCommunicationAdapter.Disconnect`), or there is behaviour here I could not trace.
This is Windows-side only and does not change any byte on the wire, but the report's section 7 description
"open ... then send" should not be read as a proven per-print open/close cycle.

**D. Portrait offset.** The value passed is negative (`Point(0, -5)` etc., `LabelPrintLoop` 396-440) and
goes through `(uint)originX` in `Rhino6000.SetOriginOffset`, then `(int)(-1 * OriginX)`. The app targets
.NET 10, where double-to-unsigned conversion saturates (documented runtime change in .NET 9), so a negative
value becomes 0 and the blit is at x = 0: INFERENCE, the fudge is probably dead in this build. On older
runtimes on x64 the same IL would have yielded +5/+13/+18/+13. Either way it is a Windows GDI placement
detail and not something a Linux raster driver should copy.

**E. Minor.** The per-process mutex wait (5000 ms) throws "Failed to sync lock device." on timeout
(line 8590). `SendCommandScalar` returns failure without any I/O when the handle is NULL. `GetStatus` uses
`ReadAckNoStatus` ("Communication failure."), the other `1B 57` commands use `ReadAck`, which on a bad ack
issues a GetStatus and reports its error code.

### Behaviour the report missed

1. On a read or write timeout the library returns 1460 **without cancelling** the overlapped request
   (no `CancelIo` anywhere in `ReadDeviceEx` / `WriteDeviceEx`). A late reply is then consumed by the
   abandoned read, so DYMO's own retry after a 1460 can be one reply out of step. Do not treat DYMO's
   retry behaviour as evidence that re-sending `1B 58` after a timeout is harmless.
2. The byte-0 poll loop in the gateway has no timeout of its own: it repeats `1B 58` every 100 ms for as
   long as byte 0 is 01.
3. If the 3000 ms wait for the sync event fails, `CreateFileW` is skipped, the handle stays NULL, and the
   first exchange fails; the destructor still calls `SetEvent`, which can signal an event this instance
   never acquired.
4. The sync event is real on the monitor side (verdict 17): 60 s wait in StartDocPort, released in
   EndDocPort. The app additionally waits for an empty queue plus 2 s before touching the device. Side-band
   commands are therefore only ever sent **between** jobs, never inside the raster stream. A Linux driver
   should keep to that: `1B 58` / `1B 70` before the first raster byte of a job, never mid-job.
5. The version query and every status read use a 250 ms nominal timeout that is raised to 5 s; nothing in
   this library copes with a printer that does not answer other than by that timeout.

### Worked example (derived independently from the CIL)

One extended status query, gateway already open:

```
host -> printer   1B 58                        one WriteFile of 2 bytes, 1000 ms wait
printer -> host   b0 b1 b2 b3 b4 b5 b6 b7      ReadFile loop until 8 bytes, 5000 ms wait per ReadFile
```

Decoding as DYMO's code does it:

- b0: 01 = hold off the cutter command and poll again in 100 ms; anything else = proceed.
- b1-b4, b7: not read by any code.
- b5 >> 4: 0 NA, 1 Charging, 2 Idle, 3 Error, other Unknown.
- b5 & 0F: 1 external power, 2 no external power, other (including 0) Unknown.
- b6 >> 4: 0 NoBattery (low nibble then ignored); non-zero = battery present.
- b6 & 0F: 1 High, 2 Low, 3 CriticallyLow, 4 Empty, other (including 0) Unknown.

Sample reply `00 00 00 00 00 11 11 00`: proceed; charging; external power; battery present, High.
Sample reply `01 00 00 00 00 22 12 00`: wait; charger idle; no external power; battery present, Low.

First use after opening, which precedes the above:

```
host -> printer   1B 57 06 00
host -> printer   01 00 02 00 1C 00
printer -> host   01                 (else: GetStatus is issued and its error code thrown)
printer -> host   28 bytes
host -> printer   1B 57 06 00
host -> printer   00 00 02 00 04 00
printer -> host   01                 (else "Communication failure.")
printer -> host   s0 s1 e0 e1
```

This matches the report's section 7 byte for byte. The reply contents are not derivable from the binaries.

### Overall

The byte-level content of sections 2.3, 3 and 7 is correct and can be implemented from. No command byte,
length, endianness or nibble assignment was found wrong. What must be kept in mind: everything here is
side-band (status, cutter mode, firmware string); whether a legacy 6000 answers any of it is unknown, so a
driver must make `1B 58` / `1B 56` optional with a timeout and must not send them mid-job. Corrections A-D
affect wording and Windows-side behaviour, not the wire bytes.
