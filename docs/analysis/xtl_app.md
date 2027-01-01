# DYMO ID application side for XTL printers: XTLCommunicationLibrary and the print path

Static analysis only. Nothing here is hardware-confirmed. Labels: **FACT** = the code or data
literally says this; **INFERENCE** = interpretation; **UNKNOWN**.

Sources (DYMO ID 1.6.180):

- `XTLCommunicationLibrary.dll` (amd64, image base 0x180000000, C++/CLI mixed mode). Native part
  decompiled for this report with Ghidra 12.2 into
  `/tmp/claude-1000/s/455369131167/scratchpad/re/xtl_app/out/XTLCommunicationLibrary.dll.{c,asm}`
  (scratch; regenerate with `tools/ghidra/ExportDecomp.java`). Function addresses below are
  virtual addresses in that DLL. Managed part: `third_party/decomp/ilspy/XTLCommunicationLibrary/`.
  Native method addresses were taken from the .NET MethodDef RVAs (dnfile).
- `DYMO.DLS.Runtime.dll` (pure .NET; decompiled for this report with ilspycmd into
  `/tmp/claude-1000/s/455369131167/scratchpad/re/xtl_app/ilspy/DYMO.DLS.Runtime/`, including its
  embedded `CassetteInfo.xml`, `resources/virtualpapers.xml`, `resources/labels.xml`,
  `DYMOPrintingSupport.xml`). This assembly holds the real print loop and print-ticket code.
- `third_party/decomp/ilspy/{DYMO.Printing.Windows, DYMO.Printer.Windows.Base, DYMO.Rhino.Common,
  DYMO.Rhino.Services, DYMO.Printer.Communication.Base}`.
- Cross-checked against `reports/xtl_monitor.md` (language monitor, written by a colleague).

## 0. Headline

- **One pipe.** The library talks to the printer over the **USB printer-class interface**
  (`GUID_DEVINTERFACE_USBPRINT`, opened with `CreateFileW` + `WriteFile`/`ReadFile`), the same
  pipe the spooler uses for print data. Status, cassette EEPROM, control commands, file transfer
  and firmware update all go there. (FACT)
- **HID is used only to listen.** A background thread opens the printer's HID interface and
  blocks in `ReadFile` on an **8-byte input report, report ID 0x01**, which carries the same
  status bits as the status reply. Nothing is ever written to HID. (FACT)
- **Frame**: `C3 | BE32 total length (payload + 7) | 60 | class | payload`. Payload always starts
  `01 <opcode>`. Same frame the language monitor builds (xtl_monitor.md 2.1). No checksum. (FACT)
- **Status**: request `C3 00 00 00 09 60 10 01 80`; reply = 7-byte header + `xx 80` + 8 status
  bytes. Bit fields decoded in section 2.3. (FACT)
- **Cartridge identity** = 7 ASCII characters (DYMO SKU / part number, e.g. `1868810`) at bytes
  1..7 of a 128-byte cassette EEPROM image read with opcode `47`. Width, material, continuous vs
  pre-sized vs heat-shrink are looked up from that SKU in a table inside DYMO ID, not read from
  the printer. (FACT)
- **USB ids**: XTL 300 = `0922:0024`, XTL 500 = `0922:0025` (native table, 0x180007540). (FACT
  for the numbers and their pairing with the model strings; that they are idVendor/idProduct is
  FACT too: they are compared with `HidD_GetAttributes` VendorID/ProductID and with `VID_`/`PID_`
  parsed from the device instance id.)
- **Printing** goes through GDI and the Unidrv driver: one greyscale bitmap per label,
  `StretchBlt` 1:1 at the driver's resolution, options set through a PrintTicket. The library is
  not in the data path. Around the job the app only reads status and may send "cut" / "feed".

## 1. Transport

### 1.1 Device discovery (FACT unless marked)

Model table, built by `XTLPrinters` ctor 0x180007540:

| Name string | VID | PID list |
| --- | --- | --- |
| `DYMO XTL 300` | 0x0922 | { 0x0024 } |
| `DYMO XTL 500` | 0x0922 | { 0x0025 } |

(immediates `0x922` at 0x1800075d2 and 0x18000780d; PID values `0x24`, `0x25` pushed into a
`vector<int>` just before each.)

`Printers::GetConnectedPrinters()` (0x180018e00):

1. `SetupDiGetClassDevsW({28d78fad-5a12-11d1-ae5b-0000f803a8c2}, NULL, NULL, DIGCF_PRESENT|DIGCF_DEVICEINTERFACE)`.
   GUID bytes at 0x180040fa0 = `GUID_DEVINTERFACE_USBPRINT`.
2. `SetupDiGetClassDevsW({4d36e979-e325-11ce-bfc1-08002be10318}, ..., DIGCF_PRESENT)`. GUID at
   0x18003e078 = the Printer setup class.
3. For each USBPRINT interface: walk to the parent USB device ("ParentFilter", "GrandParentFilter",
   "UsbFilter" helpers), `CM_Get_Device_IDW`, upper-case it, find `VID_` and `PID_`
   (0x180018290, `wcsstr` + `wcstol(...,16)`), keep it if (VID,PID) is in the table. Then find the
   print queue whose device node hangs off it and get the queue name
   (`GetPrinterNameByDeviceInstanceId()`, uses `OpenPrinterW`/`GetPrinterDataExW`/`EnumPrintersW`).
4. Result per printer (0x48-byte record): two ints, the USBPRINT device interface path
   (`\\?\usb#vid_0922&pid_0024#...#{28d78fad-...}`), and the Windows printer queue name.

`NativeXTLDevice::SetPrinterName(name)` (0x1800072a0) picks the record whose queue name equals
`name` and creates an `XTLDevice<UsbPrintDevice, PrinterAccessSynchronizer, StringConverter>`
(ctor 0x180012ae0, vtable 0x18003ffd0; it overrides only the destructor and slots 0xc8, 0xd0,
0x128 of the base `PrinterDeviceBase` vtable 0x18003fd10, so every command below is the base
implementation). If no record matches it throws "Printer not found". Then, if the HID thread is
not running, it issues one folder query (opcode 0x23, see 2.5) as a liveness probe and, if that
returns an empty string, sleeps 4000 ms.

`Printers::GetConnectedHidDevices()` (0x180019740): `HidD_GetHidGuid`, enumerate HID interfaces,
open each with `CreateFileW(path, 0 access, share RW)`, `HidD_GetAttributes`, keep those whose
VendorID/ProductID are in the same table (0x1800019c0), and tie them to a print queue by walking
to the common USB parent.

So the XTL is a composite USB device with (at least) a printer-class interface and a HID
interface under the same VID/PID. (INFERENCE from the two enumerations; interface numbers and
endpoint addresses are UNKNOWN until `lsusb -v` is run on the real printer.)

### 1.2 I/O on the printer-class pipe (FACT)

Every command does, in order (see any command, e.g. 0x18000d4c0):

1. Acquire `PrinterAccessSynchronizer` (0x1800066b0): a named Win32 event
   `Global\DYMO.DeviceSync.` + a per-printer string taken from the device record (the field the
   queue name is stored in; INFERENCE: the queue name), created with a NULL-DACL security
   descriptor. Failure message: "Unable to acquire '%s' event". The language monitor holds an
   event `DYMO.DeviceSync.<printer name>` for the whole of a print job (xtl_monitor.md 5), so
   library traffic and a print job are mutually exclusive on the host. (INFERENCE that both names
   resolve to the same kernel object: the monitor runs in session 0 where unprefixed names are
   already in the Global namespace.) No lock bytes are sent to the printer.
2. Open a fresh `UsbPrintDevice` (vtable slot 0x108 -> 0x18000c2b0): two handles on the USBPRINT
   interface path,
   `CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ|WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED|FILE_FLAG_NO_BUFFERING)`
   and `CreateFileW(path, GENERIC_READ, FILE_SHARE_READ|WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED)`.
3. Write the whole frame (header and payload in one buffer) with **one** `WriteFile`
   (0x18001d360), overlapped, wait 3000 ms, else `CancelIo` and throw "timeout". A short write
   throws "could not write N bytes; only M bytes were written" (0x180014970).
4. Read with `ReadFile` (0x18001d840), overlapped, 3000 ms timeout per call. `ReadData(n)`
   (0x180014780) loops, asking each time for the bytes still missing, until n bytes have arrived.
5. Close both handles, release the event.

There is no retry and no sequence number. Linux equivalent: `write()` the frame to
`/dev/usb/lpN`, then `read()` the reply from the same node (usblp supports reading the bulk IN
endpoint). (INFERENCE)

### 1.3 HID status listener (FACT)

`NativeXTLDevice::RegisterListener` (0x1800094a0) starts one thread (entry 0x180007120 ->
`PrinterStatusThread::StatusMonitor` 0x1800096c0) when the first listener is added:

- Picks the first HID device from `GetConnectedHidDevices()` and opens it
  `CreateFileW(path, GENERIC_READ|GENERIC_WRITE, share RW, OPEN_EXISTING, FILE_FLAG_OVERLAPPED)`.
- Loop: allocate an **8-byte** buffer, zero it, set `buf[0] = 0x01` (0x180009af0), then
  `ReadFile(hid, buf, 8, overlapped)` and wait (no timeout) on {stop event, read event}.
- The number of bytes read must equal 8, else "wrong reply length!" and the thread ends.
- If `buf[5] == 0xF0` (0x180009c90): deliver a fixed status-change record to all listeners
  (constants at 0x180041cb0..0x180041cdf): power = 3, print status = **4 (Finished)**, every
  other field = its "unchanged" sentinel. INFERENCE: `F0` in report byte 5 is the printer's
  "job finished" notification.
- Otherwise compare with the previous report (`memcmp` of all 8 bytes). If different: take
  `buf[1..7]` (7 bytes), **insert one zero byte at index 4** (0x1800134d0 is `vector::insert`),
  giving the same 8-byte layout as the status reply (section 2.3) with d4 forced to 0, i.e.

  | HID report byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
  | --- | --- | --- | --- | --- | --- | --- | --- | --- |
  | meaning | report ID 01 | d0 | d1 | d2 | d3 | d5 (or F0 marker) | d6 | d7 |

  Decode old and new with the status decoder (0x1800055c0), send listeners a record holding the
  new value of each field that changed and a sentinel for each that did not, and evaluate the
  "print interrupt" rule (section 2.4).
- Nothing is written to the HID handle anywhere in the DLL. No feature/output reports.

Report length 8 includes the report ID byte (Windows convention). On Linux hidraw the same report
would be read as 8 bytes starting with 0x01 if the descriptor uses numbered reports. (INFERENCE)

## 2. Command / response protocol

### 2.1 Frame (FACT; serialiser 0x180005e70, length reader 0x18000c590)

```
offset 0   C3
offset 1-4 total length, 32-bit big-endian, = 7 + payload length
offset 5   60
offset 6   class
offset 7.. payload: 01, opcode, arguments
```

The host builds a 0x18-byte struct {u8 magic=C3; u64 length; u32 0x60; u32 class} and serialises
it as above (bytes 1..4 are the low 32 bits of length, most significant first).

Reply: `GetReplyDataLength()` reads exactly 7 bytes, requires `byte0 == C3` (else "Header
corrupted"), and returns `BE32(bytes 1..4) - 7`. Reply bytes 5 and 6 are not examined. Each
command then checks the payload length against a fixed value ("Wrong reply size") and
`payload[1] == opcode` ("Wrong reply"). `payload[0]` is never examined (UNKNOWN value;
INFERENCE 01).

Classes seen (byte 6 of the request): `04` file system, `06` device control / update, `07`
version, `10` print engine (status, cassette, print control). The monitor adds `11` = print data
and `01` = job cancel (xtl_monitor.md). Names are INFERENCE.

Relation to the rendering plug-in: a colleague reports the plug-in emits records of the form
`01 <opcode> ...`. The library's payloads have the same `01 <opcode>` shape, and the monitor wraps
the plug-in's bytes unmodified in class-0x11 frames, so plug-in records and library commands are
the same record language carried in different frame classes. Whether opcode numbers are shared
across classes (e.g. the library's `50` print control vs. anything the plug-in sends) must be
checked against the plug-in report. (INFERENCE)

### 2.2 Command table

All FACT for bytes; names are the library's own method names (from log strings / metadata).
Vtable slots are in `PrinterDeviceBase` vtable 0x18003fd10.

| Method (slot, addr) | Request bytes | Reply handling |
| --- | --- | --- |
| GetStatusInternal (0xd8, 0x18000d4c0) | `C3 00 00 00 09 60 10 01 80` | payload must be 10 bytes, `p[1]==80`; status = p[2..9] |
| GetCassetteEepromData (0xe8, 0x18000ce40) | `C3 00 00 00 09 60 10 01 47` | payload must be 0x82 (130) or 3 bytes, `p[1]==47`; data = p[2..]; if data shorter than 0x58 bytes it is discarded (empty) |
| PrintControlCommand(c) (0xf0, 0x18000c9d0) | `C3 00 00 00 0C 60 10 01 50 cc 00 00` | reads 7-byte header, then (length-7) payload bytes, ignores them; then **sleeps 5000 ms** |
| DeviceControlCommand(c) (0xf8, 0x18000c7b0) | `C3 00 00 00 0A 60 06 01 3A cc` | no reply read |
| GetUpdateStatusReport (0x50, 0x180010980) | `C3 00 00 00 09 60 06 01 3C` | header, then payload 5 bytes, `p[1]==3C` |
| GetPrinterVersion (0x48, 0x180010f40) | `C3 00 00 00 09 60 07 01 39` | header, payload `p[1]==39`, then several text fields (OS, FW, App, RootFS, Overall versions, device id); layout not decoded here |
| GetFolderDetail(n) (0x70, 0x18000fda0) | `C3 00 00 00 0A 60 04 01 23 nn` | `p[1]==23`, returns a path string |
| GetDiskSpace (0x68, 0x180010450) | `C3 00 00 00 09 60 04 01 24` | payload 0x12 bytes; reply opcode checked against `28` |
| GetFolderContent (0xb8, 0x18000d910) | class 04, `01 2A 00 00` + path | reply opcode `22` |
| GetFile (0x98, 0x18000f630) | class 04, length field 0x10A, `01 29 00 00` + path | reply opcode `21`, then data |
| PutFile (0xa0, 0x18000efb0) | class 04, `01 31 01 00 00 ...` + name + data | completion polled by WaitForCompletion (0x18000b4b0); error strings: duplicate file, wrong file name, out of disk space, wrong checksum, illegal file name, access denied |
| RenameFile (0xa8, 0x18000e9f0) | class 04, length field 0x20B, `01 33 00 00` + two names | |
| DeleteFile (0xb0, 0x18000e710) | class 04, length field 0x10A, `01 32 00 00` + path | |

Print-control codes (`cc` in `01 50 cc 00 00`), mapped through the tiny thunks
0x180011f60..0x180011fa0 and the native method stubs 0x180008550..0x180008590 (FACT):

| cc | NativeXTLDevice method | Managed caller |
| --- | --- | --- |
| 01 | ResumePrinting | `ResumePrinting()` |
| 03 | ClearError | `ClearErrors()` |
| 04 | CutLabel | `CutLabel()` |
| 0A | FeedForward | `FeedForward()` |
| 0F | ClearCutterJamError | `ClearCutterJamError()` |

Device-control codes (`cc` in `01 3A cc`): `02` = Reboot (stub 0x180008540 -> slot 0x58 ->
0x180010970). `01` (slot 0x60, 0x180010960) is called from `ApplyUpdate` after the update file
has been uploaded; INFERENCE: "start firmware update".

`ManagedXTLDeviceGateway.SetCutterMode(TapeCutMode?)` has an **empty body**: the library has no
cut-mode command. Cut behaviour is chosen per job by the driver (print ticket `JobCutOptions`).
(FACT)

### 2.3 Status bytes (FACT for bit positions and numeric values; decoder 0x1800055c0)

Status data = 8 bytes d0..d7 (reply payload bytes 2..9; wire offsets 9..16 of the reply, matching
the monitor's `buf[9..16]`). The decoder fills a 52-byte struct of 13 ints (`dymo::rcl::PrinterStatus`).
Enum type names come from the C++/CLI metadata (declaration order power, cassette_door,
cassette_presence, TPH, cutter, label, cassette_memory, print, external_power, battery, charging,
operating); value names come from the managed switch statements in
`ManagedXTLDeviceGateway` (`GetPowerStatus` .. `GetChargingStatus`).

| Struct offset | Field | Bits | Values (value -> managed name) | Default if value not listed |
| --- | --- | --- | --- | --- |
| 0 | power_status | d0[1:0] | 0 NoError, 1 CriticalError, 2 NoPowerToPrint | 3 (Unknown) |
| 4 | cassette_door_status | d0[3:2] | 0 Closed, 1 Open, 3 Error | 4 (Unknown) |
| 8 | cassette_presence | d0[5:4] | 0 Yes, 1 No, 2 New | 3 (Error) |
| 12 | TPH_status (print head) | d0[7:6] | 0 NoError, 1 Disabled, 2 Overheated | 3 (Error) |
| 16 | cutter_status | d1[2:0] | 0 Idle, 1 Moving, 2 NotPresent, 6 Jam, 7 Error | 8 (Unknown) |
| 20 | label_status | d1[5:3] | 0 NoError, 1 Low, 2 CricticalLow, 3 OutOfTape, 6 Jam, 7 Error | 8 (Unknown) |
| 24 | cassette_memory_status | d1[7:6] | 0 NoError, 1 Disabled, 3 Error | 4 (Unknown) |
| 28 | print_status | d2[2:0] | 0 Idle, 1 Cancelled, 2 Printing, 3 Paused, 4 Finished, 7 Error | 8 (Unknown) |
| 32 | external_power_status | d2[4:3] | 0 NoPower, 1 Power, 3 Error | 4 (Unknown) |
| 36 | battery_status | d2[7:5] | 0 High, 1 Medium, 2 Low, 3 CriticallyLow, 4 Empty, 5 NoBattery, 7 Error | 8 (Unknown) |
| 40 | charging_status | d3[1:0] | 0 Idle, 1 Charging, 3 Error | 4 (Unknown) |
| 44 | (12th field; INFERENCE operating_status) | d3[7] | 0 if the bit is clear; if set the code tests `(d3 & 0x80) == 1`, which is never true, so the field keeps its default 2 | 2 |
| 48 | page number | d6 + 256*d7 (little-endian u16) | passed to listeners as `pageNumber` of a print interrupt = label to resume from | 0 |

- d3 bits 6:2, d4 and d5 are not read by the decoder. (FACT) Meaning UNKNOWN.
- If the vector handed to the decoder is not exactly 8 bytes, all fields stay at their defaults.
- There is **no** cartridge type, tape width, labels-remaining count, head temperature value,
  battery percentage or numeric error code in the status. (FACT: none is decoded.)
  `GetBatteryChargedPercentage()` is synthesised from battery_status: 0 -> 100, 1 -> 66, 2 -> 33,
  3 -> 10, else 0 (managed code). The app then buckets it: 0 None, <=10 CriticallyLow, <=33 Low,
  <=66 Medium, else High (`PhysicalPrinterCommStrategy.BatteryChargedLevel`).
- Consistency with the language monitor's tests (xtl_monitor.md 3.3), now with names:
  "insert cassette" = cassette_presence is 1 or 3, or door == 1 (Open); "battery too low" =
  power_status == 2 (NoPowerToPrint); "label blocking exit" = label_status == 6 (Jam); busy loop
  = print_status 2 (Printing) or 3 (Paused); "error when printing" = print_status == 7.

`GetFilteredPrinterErrorStatus()` (managed) reduces a status to at most a few items, in this
priority: door != Closed; else cassette_presence not in {Yes, New}; else cassette_memory != 0;
else label_status != 0. Then, if power_status != 0 and external power != Power: report
power_status if it is 2, and battery_status if charging is not Idle/Charging and battery is not
High/Medium/Low. (Further clauses follow in the method; not needed for a driver.)

### 2.4 Print-interrupt rule (FACT; 0x18000a370)

Evaluated on every changed HID report; first match wins:

| Condition | Code | `EPrintInterruptIssue` |
| --- | --- | --- |
| door == 1 | 0 | LidOpen |
| cassette_presence == 1 | 1 | NoCartridge |
| cassette_memory == 3 | 2 | CartridgeUnreadable |
| label == 2 | 3 | LowOnLabels |
| label == 3 | 4 | OutOfLabels |
| battery == 3 | 5 | LowBattery |
| power == 1 | 6 | CriticallyLowBattery |
| power == 2 | 7 | LowBatteryCanNotPrint |
| cutter == 2 | 8 | NoCutter |
| cutter == 6 | 9 | CutterJam |
| label == 6 | 10 | LabelJam |
| TPH == 2 | 11 | Overheated |
| door == 3, TPH == 3, cutter == 7, label == 7, ext power == 3, battery == 7, charging == 3, or field 11 == 1 | 12 | GenericError |
| print_status == 3 (Paused) | 13 | PausedToCut |
| otherwise | 14 | (no event) |

The code is remembered in a global (0x18006547c); listeners are called (`OnPrinterInterruptEvent(code, pageNumber)`)
only when it changes and is not 14.

### 2.5 Other commands (one paragraph, not analysed in depth)

File system (class 04): folder paths by index `01 23 nn` with nn = 1..4 (slots 0x78..0x90; nn = 3
is what `GetImageLibraryPath` uses; the others are the job-file, template and update libraries,
order not pinned down), directory listing `2A`, get `29`, put `31`, delete `32`, rename `33`,
disk space `24`. Paths are UTF-8, `/`-separated, fixed-size fields (255-byte names implied by the
0x10A / 0x20B length constants). Log files are read from `/mnt/data/settings` (string in the
DLL). Firmware update: upload the package to the update library, `01 3A 01`, poll `01 3C`, then
delete; reboot `01 3A 02`. Version / device id: `01 39`. MD5 (CryptoAPI) is computed for uploads.

## 3. Cartridge identification

### 3.1 From the printer (FACT)

`GetCassetteIdentifier()` -> `PrinterDevice::GetSkuNumber()` (slot 0x18, 0x180011fb0):

1. Read status; require cassette_presence in {0 Yes, 2 New} (0x18000d430), else throw
   "'No cassette present'".
2. Send `C3 00 00 00 09 60 10 01 47`, read the EEPROM image (128 bytes when present).
3. SKU = EEPROM bytes **1..7** (7 bytes), converted as UTF-8 to a string (0x180006040,
   0x180005a30). EEPROM byte 0 and bytes 8..127 are not used by the library. (Their meaning is
   UNKNOWN; INFERENCE: label length counter, lot data etc.)

On the wire the SKU is reply offsets 10..16 (7 header + `xx 47` + EEPROM[1..7]).

A cassette change is detected by the app from the HID status events (cassette_presence / door
changes) and it then re-reads the identifier (`PhysicalPrinterCommStrategy`, `UpdateCassette`).

### 3.2 From SKU to driver options (FACT, managed code and embedded XML)

`PhysicalPrinterCommStrategy.InsertedCassette` = first `DZConsumable` whose `SKU` equals the
string. The consumable list is built in `DYMO.DLS.Runtime.Printer.InitDZConsumables()` by joining
three embedded tables:

1. `CassetteInfo.xml`: `SKU_Dymo` (plus up to four alternate SKUs) -> `LabelID`, `LabelMaterial`,
   `LabelType` (ContinuousPoly, ContinuousVinyl, ContinuousNylon, ContinuousSelfLam, DieCut,
   SelfLam, HeatShrinkContinuous, HeatShrinkPreSized, RightToKnow, Roll), `CassetteWidth` (twips),
   `LabelWidth`, colours, default orientation. 163 entries; full list in the appendix.
2. `resources/labels.xml`: `LabelID` -> `PaperName`, platform (DZ = XTL, Rhino), colours.
3. `resources/virtualpapers.xml`: (`driver name`, `PaperName`) -> geometry, in twips (1/1440 in).
   Driver `DYMO XTL 300` uses paper group `DZMax1Inch`; `DYMO XTL 500` uses `DZMax2Inch`.

XTL 300 continuous papers (`DZMax1Inch`), twips:

| PaperName | Leader | Trailer | Width | PrintableWidth |
| --- | --- | --- | --- | --- |
| 6mm DZ Label | 340 | 88 | 340 | 267 |
| 9mm DZ Label | 340 | 88 | 510 | 437 |
| 12mm DZ Label | 340 | 88 | 680 | 476 |
| 19mm DZ Label | 340 | 88 | 1077 | 873 |
| 24mm DZ Label | 340 | 88 | 1361 | 1157 |
| 6mm HST DZ Label | 737 | 88 | 340 | 215 |
| 12mm HST DZ Label | 737 | 88 | 680 | 476 |
| 24mm HST DZ Label | 737 | 88 | 1361 | 1157 |

(340 twips = 6.0 mm leader, 737 twips = 13.0 mm leader for heat-shrink tube, 88 twips = 1.55 mm
trailer.) The XTL 300 group also lists pre-sized papers `1868669 Pre-Sized 9x25mm`,
`1868665 ... 12x12mm`, `1868670 ... 12x19mm`, `1868666 ... 12x25mm`, `1868667 ... 12x38.1mm`,
`1868701 ... 19x25mm` and self-laminating `1868704/5/6 Self-Lam 21x21 / 21x40 / 21x101.6mm`
(printable origin X=45, Y=88 twips). Pre-sized heat-shrink (`18687xx HST 6/12/24/53.8 x 34.1 / 46.8mm`),
41 mm and 54 mm papers exist only in the XTL 500 group.

Mapping to the print ticket (section 4.3): paper name -> tape width by exact string
(`TapeIDUtils.TapeNameToTapeWidth`: "6mm DZ Label"/"6mm HST DZ Label" -> 6, "9mm DZ Label" -> 9,
"12mm DZ Label"/"12mm HST DZ Label" -> 12, "19mm DZ Label" -> 19, "24mm DZ Label"/"24mm HST DZ Label"
-> 24, "41.1mm DZ Label" -> 41, "53.8mm DZ Label"/"53.8mm HST DZ Label" -> 54). Heat-shrink is
therefore **not a driver option**: an HST cartridge of width w prints as tape width w with a
different leader and printable width chosen by the app. (FACT for the app; whether the plug-in
has an HST flag of its own is for the plug-in report.)

Compatibility check before printing (`XTLPrintingStrategy.CheckPrintJobCassetteCompatibility`,
`CartridgeMismatchViewModel`): the inserted cassette's SKU must be in the printer's compatible
list, its `LabelLayoutType` must be one the label design allows, and it must not be excluded by
the label type. This is purely app-side; neither the driver nor the monitor checks it.

Side note for the Rhino family (FACT, same tables): driver name `RHINO 6000`, paper group
`RhinoMax1Inch`: 6/9/12/19/24mm "Rhino Label" with Leader = Trailer = 600 twips, Width
352/512/688/1088/1360, PrintableWidth 304/400/544/896/1024 twips. Rhino heat-shrink SKUs
(18051..18058, 1805443, 1805444) map to the **same** paper names as ordinary Rhino tape, and the
Rhino has no cassette read-back in this path.

## 4. Print path from the app

### 4.1 Layers (FACT)

`XTLPrintingStrategy.PrintLabels` (DYMO.Rhino.Services) -> `DYMO.DLS.Runtime.PrintJob` /
`Label.Print` -> `ContinuousLabelPrintLoop` or `DieCutLabelPrintLoop` (`LabelPrintLoop.PrintPage`)
-> `DYMOPrinting.AddLabelToPrintJob` -> `DYMO.Printing.Windows.DymoPrinting` ->
`Xtl300Printer` / `Xtl500Printer` (chosen because the driver name contains "XTL" and "300"/"500";
`DymoPrinterFactory`) -> GDI (`CreateDCW`, `StartDoc`, `StartPage`, `StretchBlt`, `EndPage`,
`EndDoc`). It is a plain GDI raster job, not XPS (an XPS variant exists only for "print to file").

### 4.2 Bitmap (FACT)

- The label is drawn with WPF into a `RenderTargetBitmap` of
  `round(width_dip * dpiX / 96)` x `round(height_dip * dpiY / 96)` pixels, where the resolution is
  the **first custom resolution the driver reports** (`PrinterSettings.PrinterResolutions`,
  `Printer.InitResolutions`). For XTL that is the GPD's 300 dpi (see AGENTS.md; the value itself
  is not in this code).
- White background is painted first. For right-to-left or "mirrored content" a flip transform is
  applied.
- The bitmap is converted to `Gray32Float`, saved as BMP in memory, loaded as
  `System.Drawing.Bitmap`, and `GetHbitmap()` gives the HBITMAP. So the driver receives a **grey
  image**; thresholding / halftoning to 1 bit is done by Unidrv and the plug-in, not by the app.
- Blit (`XtlPrinter.AddLabelToPrintJob`): `SetMapMode(MM_ISOTROPIC)`, window ext = viewport ext =
  (LOGPIXELSX, LOGPIXELSY), viewport origin (0,0), `SetStretchBltMode(BLACKONWHITE)`,
  `StretchBlt(hdc, -OriginX, -ScaleFactor*OriginY, ScaleFactor*w, ScaleFactor*h, mem, 0, 0, w, h, SRCCOPY)`.
  `ScaleFactor` = 1 and `GetOriginOffset` = (0,0) for XTL (base class defaults), so it is a 1:1
  copy with an origin shift.
- Origin shift (`Xtl300Printer.AdjustCenteredAlignedOrigin`), in device pixels, by the ticket's
  tape width option:

  | Option | Landscape: OriginY = (bitmapHeight - N) / 2 | Portrait: OriginX = (bitmapWidth - N) / 2 |
  | --- | --- | --- |
  | 6 mm | N = 68 | N = 73 |
  | 9 mm | 94 | 106 |
  | 12 mm | 134 | 150 |
  | 18 mm (the 19 mm tape) | 220 | 224 |
  | 24 mm | 256 | 256 |

  XTL 500 (`Xtl500Printer`): landscape 68, 98, 138, 220, 276, 41 mm 477, 54 mm 631; portrait 75,
  106, 146, 224, 292, 489, 639. Pre-sized media: no adjustment.
  INFERENCE: N is the driver's printable width in dots for that tape in that orientation (24 mm
  on the 300 = 256 = the full head), and the shift centres the app's bitmap on it. The fields are
  `uint`; when the bitmap is narrower than N the subtraction is done in `int`, divided, then
  wrapped into `uint` and negated again in the StretchBlt argument, which yields a positive
  destination offset of (N - size)/2.

### 4.3 Print ticket (FACT; `DZPrintTicket` : `TapePrintTicket` : `BasePrintTicket`)

Starting point: the queue's `UserPrintTicket` or `DefaultPrintTicket`. The XML is edited and
converted to a DEVMODE with `PTConvertPrintTicketToDevMode`; `ResetDC` is called per page.
Feature / option names (namespace prefix `ns0000` = the driver's private namespace, i.e. GPD
feature names):

| Feature | Options | Set from |
| --- | --- | --- |
| `psk:PageOrientation` | Portrait / Landscape | label's `PaperOrientation` |
| `ns0000:DocumentLabelWidth` | `OptionDZ6mm`, `OptionDZ9mm`, `OptionDZ12mm`, `OptionDZ18mm` (19 mm tape), `OptionDZ24mm`, `OptionDZ41mm`, `OptionDZ54mm`; `DymoPrinting` also recognises `OptionPreSized` | tape width from the paper name |
| `psk:PageMediaSize` | continuous: `psk:CustomMediaSize` with MediaSizeWidth = the width of driver paper `ns0000:_6mmDZLabel` .. `_54mmDZLabel` (read from PrintCapabilities) and MediaSizeHeight = label length in microns; driver-defined pre-sized: the driver paper whose display name equals the paper name; other die-cut: custom width x height | see below |
| `ns0000:JobContinuousPaper` | `OptionON` / `OptionOFF` | ON for continuous labels and for "custom paper" die-cut; not touched for driver-defined pre-sized papers |
| `ns0000:JobCutOptions` | `CutAtPageEnd` / `ChainMarksAtPageEnd` | `IsLabelCutRequired` ? AutoCut -> CutAtPageEnd : ChainMarks -> ChainMarksAtPageEnd |
| `ns0000:JobLabelAlignment` | `LeftAligned` / `Centered` / `RightAligned` | always Centered from DYMO ID (`CreatePrintParams`) |
| `ns0000:JobPrePrintedHeader` | `Yes` / `No` | Yes only for paper "Pre-Sized RTK with Header"; note `ContinuousLabelPrintLoop` passes `IsContentMirrored` into this parameter slot |
| `ns0000:DocumentTapeCassetteColor` | BlackOnWhite ... | only set by a constructor DYMO ID does not use for XTL |

Label length: `height_microns = round(length_dip / 96 * 25400)`; if the resulting size is within
+-1000 microns of a driver-defined paper in both dimensions the height is replaced by that paper's
height + 1100 (`FixLabelLength`, avoids colliding with a fixed form). For continuous XTL labels
the length passed is `Tapes[width].GetPrintableLength(alignment, baseLength) + 1`, with
`baseLength` increased by (Leader - Trailer) when "leader matches trailer" (symmetric label) is
on. `DZPrinter.AdjustPaperForAlignment` uses 7.04 (DIP) as the leader for left alignment and as
the trailer for right alignment.

`IsAutoCutSupported`: from `DYMOPrintingSupport.xml`: `DYMO XTL 500` has `<AutoCut/>`,
`DYMO XTL 300` does not (and `TapePrintTicket.IsAutoCutSupported` also probes the driver for a
`CutAtPageEnd` option). Both have `AlignedLeader` 344.

### 4.4 Copies, collation, pause-to-cut (FACT)

- No copy count is put in the ticket. Copies are separate pages: non-collated = each label
  repeated N times, collated = the set repeated N times. All pages of a job go into one spooler
  document (`StartDoc` ... `EndDoc`), each page with its own ticket via `ResetDC`.
- If the printer has no auto-cutter (XTL 300) and the user wants each label cut: the app prints
  **one label per spooler job**. It waits for the HID "Finished" event; if more labels remain it
  raises `PausedToCut` with resume page 2, shows a dialog, and on confirmation starts a new job
  from the next label (`HandlePrintStatusChangedEvent`, `ResumePrinting`). Up to 5 jobs are cached
  for resume (`PrintJobCacheQueue`).

### 4.5 What the app does through the library around a job (FACT)

- No lock call: `BaseXTLPrinterWithCommLib.IsRequiredToLock` is false, and the `lockDevice`
  argument of `Open(printerName, lockDevice)` is not used by the XTL gateway. Mutual exclusion is
  only the host-side `DYMO.DeviceSync` event.
- Before starting: `GetPrinterStatus()`; if cutter_status is Jam it calls `CutLabel()`
  (`01 50 04 00 00`, followed by the library's 5 s sleep). Cassette compatibility is checked from
  the cached SKU.
- During the job: HID events. Printing -> log; Finished -> dequeue / pause-to-cut; Cancelled ->
  dequeue; Error -> dequeue if nobody handles it. A print interrupt (section 2.4) shows a dialog
  with the issue and the page to resume from. On "resume" or "cancel", if the issue needs a form
  feed, the app calls `FeedForward()` then `CutLabel()` (`01 50 0A 00 00`, `01 50 04 00 00`),
  then re-submits the remaining labels as a new job. `ResumePrinting()` (`01 50 01`) and
  `ClearErrors()` (`01 50 03`) exist in the gateway; no caller was found in XTLPrintingStrategy.
- After the job: nothing is sent.

## 5. USB identification collected from the app

| Source | Pattern / value | Model |
| --- | --- | --- |
| XTLCommunicationLibrary.dll native table 0x180007540 | VID 0x0922, PID 0x0024 | DYMO XTL 300 |
| same | VID 0x0922, PID 0x0025 | DYMO XTL 500 |
| `DYMO.Printer.Windows.Base.Vid` / `.Usb.VID` | DYMO = 2338 = 0x0922 | all |
| `DYMO.Printer.Windows.Base.Usb.PID` enum | Rhino6000 = 22 = 0x0016 | Rhino 6000 (the only Rhino entry; there is no separate 6000+ or 6500 PID in this enum) |
| same | 40..45 = 0x0028..0x002D | LabelWriter 550, 550 Turbo, 5XL, 550 Twin Turbo, 550 Twin Pro, 5XL Pro |
| same | 4112 = 0x1010 | LabelManager 640 |
| `PrinterCfgMgr.EnumerateDymoPrinters` | device instance path contains `VID_0922` | any DYMO USB printer |
| `PrinterCfgMgr.EnumerateDymoPrintersWithoutDrivers` | software devices whose instance path starts `USBPRINT\` | unbound printers |
| `UsbDeviceInterfaceNotifier` | `GUID_DEVINTERFACE_USBPRINT` arrival/removal | hot-plug |
| `DymoPrinterFactory` / `DZPrinter.IsDZPrinter` | driver name contains `XTL` + `300`/`500`; `DYMO XTL` | XTL |
| `DymoPrinterFactory`, `LabelPrintLoop.GetLabelOffsets`, virtualpapers.xml | driver name contains `RHINO`; exact `RHINO 6000` | Rhino (DYMO ID drives the Rhino family through the driver named "RHINO 6000") |

`HardwareIdParser.ExtractVidAndPidFromHardwareId` parses `VID_xxxx`, `PID_xxxx` (hex) and takes
the text after the last backslash as the serial number. The INF hardware ids
(`USBPRINT\DYMOXTL_3005A95` etc.) do not appear in the application code.

## 6. Other features (list only)

File transfer to and from the printer's internal storage (images, templates, job files, logs),
rename / delete / directory listing / free space, firmware update with status polling and
reboot, version and device-id query, cutter-jam clear, error clear, feed, cut, resume. All use
the frame of section 2.1 on the printer-class pipe.

## 7. Worked example: one status query with an XTL 300

Constructed from the code, not captured. Reply values marked `??` are not checked by the
library, so their real values are UNKNOWN.

```
host: take event  Global\DYMO.DeviceSync.<printer>
host: open \\?\usb#vid_0922&pid_0024#...#{28d78fad-5a12-11d1-ae5b-0000f803a8c2}  (write handle, read handle)

host -> printer (one WriteFile, 9 bytes, 3 s timeout):
    C3 00 00 00 09 60 10 01 80
    |  |---------|  |  |  |  +-- opcode 80 = get status
    |  length 9     |  |  +----- 01 (record lead-in)
    magic           |  +-------- class 10
                    +----------- 60

printer -> host, read 1 (ReadFile 7 bytes, 3 s timeout, repeated until 7 bytes):
    C3 00 00 00 11 ?? ??
    must be C3; length 0x11 = 17 -> payload 10 bytes (anything else: "Wrong reply size")

printer -> host, read 2 (ReadFile 10 bytes):
    ?? 80 d0 d1 d2 d3 d4 d5 d6 d7
       must be 80 (else "Wrong reply")

host: close handles, release event
```

Example A, `d0..d7 = 00 00 00 00 00 00 00 00`: power NoError, door Closed, cassette present,
head NoError, cutter Idle, label NoError, cassette memory NoError, print Idle, external power
NoPower, battery High (app shows 100 %), charging Idle, page 0.

Example B, `d0..d7 = 14 00 08 01 00 00 00 00`: d0 = 0x14 -> power 0 NoError, door = 1 Open,
cassette_presence = 1 No, head 0; d1 = 0 -> cutter Idle, label NoError, memory NoError;
d2 = 0x08 -> print Idle, external power = 1 Power, battery 0 High; d3 = 0x01 -> charging = 1
Charging. The monitor would show "Please insert a tape cassette"; the app's interrupt rule gives
LidOpen.

Example C, `d0..d7 = 00 30 07 00 00 00 03 00`: d1 = 0x30 -> label_status = 6 Jam; d2 = 0x07 ->
print_status = 7 Error; page = 3. App: LabelJam interrupt, resume from label 3.

Cassette query in the same style:

```
host -> printer:  C3 00 00 00 09 60 10 01 47
printer -> host:  C3 00 00 00 89 ?? ??            (0x89 = 7 + 130)
printer -> host:  ?? 47 e0 e1 e2 ... e127         (e1..e7 = SKU, e.g. "1868810" = 12 mm heat-shrink black on white)
   or, with no readable cassette: C3 00 00 00 0A ?? ?? then 3 payload bytes ?? 47 ??
```

## 8. Open questions

- Values of reply header bytes 5, 6 and reply payload byte 0 (never checked by any DYMO code).
- Meaning of status bits d3[6:2], d4, d5 (d5 is `F0` in the HID "finished" report), and of
  cassette EEPROM bytes 0 and 8..127.
- Whether the printer requires the frame in one USB transfer (the library sends header+payload
  in one write, the monitor in two) - both exist in DYMO's code, so either is presumably accepted.
- USB interface/endpoint layout and the HID report descriptor (needs `lsusb -v` on hardware).
- Whether the printer answers a status request while a print job is in progress. On Windows the
  DeviceSync event prevents the library from asking during a job, so DYMO's code never does it;
  during a job the app relies on the HID reports.
- Exact text fields of the version reply and the file-system reply layouts (not needed for a
  print driver).

## Appendix: cartridge SKU table (from `CassetteInfo.xml` embedded in DYMO.DLS.Runtime.dll)

Columns: LabelID | material | LabelType | CassetteWidth (twips) | default orientation | size id |
LabelWidth | colours | SKU_Dymo | first alternate SKU. Entries whose LabelID starts with `Rhino`
are Rhino-family tapes; `LW_DURABLE` / `Roll` entries are LabelWriter media. The rest are XTL.

```
PolyBlkOnClr6mm|PermPoly|ContinuousPoly|340.2|Landscape|mm6|OneQuarter|BlackOnClear|1868738|
PolyBlkOnClr9mm|PermPoly|ContinuousPoly|510.3|Landscape|mm9|ThreeEighths|BlackOnClear|1868739|
PolyBlkOnClr12mm|PermPoly|ContinuousPoly|680.4|Landscape|mm12|OneHalf|BlackOnClear|1868740|
PolyBlkOnWht6mm|PermPoly|ContinuousPoly|340.2|Landscape|mm6|OneQuarter|BlackOnWhite|1868735|
PolyBlkOnWht9mm|PermPoly|ContinuousPoly|510.3|Landscape|mm9|ThreeEighths|BlackOnWhite|1868736|
PolyBlkOnWht12mm|PermPoly|ContinuousPoly|680.4|Landscape|mm12|OneHalf|BlackOnWhite|1868737|
VinylBlkOnClr12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|BlackOnClear|1868741|
VinylBlkOnClr19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|BlackOnClear|1868742|
VinylBlkOnClr24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|BlackOnClear|1868743|
VinylBlkOnClr41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|BlackOnClear|1868744|
VinylBlkOnClr53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|BlackOnClear|1868745|
VinylBlkOnWht12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|BlackOnWhite|1868751|
VinylBlkOnWht19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|BlackOnWhite|1868752|
VinylBlkOnWht24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|BlackOnWhite|1868753|
VinylBlkOnWht41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|BlackOnWhite|1868754|
VinylBlkOnWht53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|BlackOnWhite|1868755|
VinylWhtOnBlk12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|WhiteOnBlack|1868796|
VinylWhtOnBlk19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|WhiteOnBlack|1868797|
VinylWhtOnBlk24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|WhiteOnBlack|1868798|
VinylWhtOnBlk41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|WhiteOnBlack|1868799|
VinylWhtOnBlk53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|WhiteOnBlack|1868800|
VinylBlkOnGry12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|BlackOnGray|1868801|
VinylBlkOnGry19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|BlackOnGray|1868802|
VinylBlkOnGry24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|BlackOnGray|1868803|
VinylBlkOnGry41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|BlackOnGray|1868804|
VinylBlkOnGry53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|BlackOnGray|1868805|
VinylBlkOnOrg12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|BlackOnOrange|1868766|
VinylBlkOnOrg19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|BlackOnOrange|1868767|
VinylBlkOnOrg24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|BlackOnOrange|1868768|
VinylBlkOnOrg41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|BlackOnOrange|1868769|
VinylBlkOnOrg53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|BlackOnOrange|1868770|
VinylBlkOnYlw12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|BlackOnYellow|1868771|
VinylBlkOnYlw19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|BlackOnYellow|1868772|
VinylBlkOnYlw24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|BlackOnYellow|1868773|
VinylBlkOnYlw41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|BlackOnYellow|1868774|
VinylBlkOnYlw53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|BlackOnYellow|1868775|
VinylRedOnWht12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|RedOnWhite|1868756|
VinylRedOnWht19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|RedOnWhite|1868757|
VinylRedOnWht24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|RedOnWhite|1868758|
VinylRedOnWht41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|RedOnWhite|1868759|
VinylRedOnWht53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|RedOnWhite|1868760|
VinylWhtOnRed12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|WhiteOnRed|1868761|
VinylWhtOnRed19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|WhiteOnRed|1868762|
VinylWhtOnRed24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|WhiteOnRed|1868763|
VinylWhtOnRed41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|WhiteOnRed|1868764|
VinylWhtOnRed53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|WhiteOnRed|1868765|
VinylWhtOnBlu12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|WhiteOnBlue|1868776|
VinylWhtOnBlu19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|WhiteOnBlue|1868777|
VinylWhtOnBlu24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|WhiteOnBlue|1868778|
VinylWhtOnBlu41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|WhiteOnBlue|1868779|
VinylWhtOnBlu53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|WhiteOnBlue|1868780|
VinylWhtOnBrn12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|WhiteOnBrown|1868786|
VinylWhtOnBrn19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|WhiteOnBrown|1868787|
VinylWhtOnBrn24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|WhiteOnBrown|1868788|
VinylWhtOnBrn41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|WhiteOnBrown|1868789|
VinylWhtOnBrn53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|WhiteOnBrown|1868790|
VinylWhtOnGrn12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|WhiteOnGreen|1868781|
VinylWhtOnGrn19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|WhiteOnGreen|1868782|
VinylWhtOnGrn24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|WhiteOnGreen|1868783|
VinylWhtOnGrn41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|WhiteOnGreen|1868784|
VinylWhtOnGrn53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|WhiteOnGreen|1868785|
VinylWhtOnPrp12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|WhiteOnPurple|1868791|
VinylWhtOnPrp19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|WhiteOnPurple|1868792|
VinylWhtOnPrp24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|WhiteOnPurple|1868793|
VinylWhtOnPrp41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|WhiteOnPurple|1868794|
VinylWhtOnPrp53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|WhiteOnPurple|1868795|
VinylRedOnClr12mm|Vinyl|ContinuousVinyl|680.4|Landscape|mm12|OneHalf|RedOnClear|1868746|
VinylRedOnClr19mm|Vinyl|ContinuousVinyl|1077.3|Landscape|mm19|ThreeQuarters|RedOnClear|1868747|
VinylRedOnClr24mm|Vinyl|ContinuousVinyl|1360.8|Landscape|mm24|One|RedOnClear|1868748|
VinylRedOnClr41_1mm|Vinyl|ContinuousVinyl|2330.4|Landscape|mm41|OneAndAHalf|RedOnClear|1868749|
VinylRedOnClr53_8mm|Vinyl|ContinuousVinyl|3050.5|Landscape|mm53|Two|RedOnClear|1868750|
FlexNylonBlkOnWht12mm|FlexNylon|ContinuousNylon|680.4|Landscape|mm12|OneHalf|BlackOnWhite|1868806|
FlexNylonBlkOnWht19mm|FlexNylon|ContinuousNylon|1077.3|Landscape|mm19|ThreeQuarters|BlackOnWhite|1868807|
FlexNylonBlkOnWht24mm|FlexNylon|ContinuousNylon|1360.8|Landscape|mm24|One|BlackOnWhite|1868808|
HSTBlkOnWht6mm|HST|HeatShrinkContinuous|340.2|Landscape|mm6|OneQuarter|BlackOnWhite|1868809|
HSTBlkOnWht12mm|HST|HeatShrinkContinuous|680.4|Landscape|mm12|OneHalf|BlackOnWhite|1868810|
HSTBlkOnWht24mm|HST|HeatShrinkContinuous|1360.8|Landscape|mm24|One|BlackOnWhite|1868811|
HSTBlkOnWht53_8mm|HST|HeatShrinkContinuous|3050.5|Landscape|mm53|Two|BlackOnWhite|1868812|
DieCut9x25mm|PermPoly|DieCut|1077.3|Landscape|mm9xmm25|ThreeEighths|BlackOnWhite|1868669|
DieCut12x12mm|PermPoly|DieCut|1077.3|Landscape|mm12xmm12|OneHalf|BlackOnWhite|1868665|
DieCut12x19mm|PermPoly|DieCut|1077.3|Landscape|mm12xmm19|OneHalf|BlackOnWhite|1868670|
DieCut12x25mm|PermPoly|DieCut|1077.3|Landscape|mm12xmm25|OneHalf|BlackOnWhite|1868666|
DieCut12x38_1mm|PermPoly|DieCut|1077.3|Landscape|mm12xmm38|OneHalf|BlackOnWhite|1868667|
DieCut19x25mm|PermPoly|DieCut|1360.8|Landscape|mm19xmm25|ThreeQuarters|BlackOnWhite|1868701|
DieCut25x25mm|PermPoly|DieCut|2330.4|Landscape|mm25xmm25|One|BlackOnWhite|1868668|
DieCut25x50_8mm|PermPoly|DieCut|2330.4|Landscape|mm25xmm50|One|BlackOnWhite|1868702|
DieCut50_8x76_2mm|PermPoly|DieCut|3050.5|Landscape|mm50xmm76|Two|BlackOnWhite|1868703|
SelfLam21x21mm|Vinyl|SelfLam|1360.8|Landscape|mm21xmm21|ThreeQuarters|BlackOnWhite|1868704|
SelfLam38_1x21mm|Vinyl|SelfLam|2330.4|Landscape|mm38xmm21|OneAndAHalf|BlackOnWhite|1868707|
SelfLam50_8x21mm|Vinyl|SelfLam|3050.5|Landscape|mm50xmm21|Two|BlackOnWhite|1868710|
SelfLam21x40mm|Vinyl|SelfLam|1360.8|Landscape|mm21xmm40|ThreeQuarters|BlackOnWhite|1868705|
SelfLam38_1x40mm|Vinyl|SelfLam|2330.4|Landscape|mm38xmm40|OneAndAHalf|BlackOnWhite|1868708|
SelfLam50_8x40mm|Vinyl|SelfLam|3050.5|Landscape|mm50xmm40|Two|BlackOnWhite|1868711|
SelfLam21x101_6mm|Vinyl|SelfLam|1360.8|Landscape|mm21xmm101|ThreeQuarters|BlackOnWhite|1868706|
SelfLam38_1x101_6mm|Vinyl|SelfLam|2330.4|Landscape|mm38xmm101|OneAndAHalf|BlackOnWhite|1868709|
SelfLam50_8x101_6mm|Vinyl|SelfLam|3050.5|Landscape|mm50xmm101|Two|BlackOnWhite|1868712|
RTKWarning|Vinyl|RightToKnow|3050.5|Landscape|mm50xmm101|Two|BlackOnWhite|1868713|
RTKCaution|Vinyl|RightToKnow|3050.5|Landscape|mm50xmm101|Two|BlackOnWhite|1868714|
RTKNotice|Vinyl|RightToKnow|3050.5|Landscape|mm50xmm101|Two|BlackOnWhite|1868715|
RTKDanger|Vinyl|RightToKnow|3050.5|Landscape|mm50xmm101|Two|BlackOnWhite|1868716|
HST6x34_1mm|HST|HeatShrinkPreSized|2330.4|Portrait|HST6_341_Metric|OneQuarter|BlackOnWhite|1868717|
HST12x34_1mm|HST|HeatShrinkPreSized|2330.4|Portrait|HST12_341_Metric|OneHalf|BlackOnWhite|1868718|
HST24x34_1mm|HST|HeatShrinkPreSized|2330.4|Portrait|HST24_341_Metric|One|BlackOnWhite|1868719|
HST53_8x34_1mm|HST|HeatShrinkPreSized|2330.4|Portrait|HST538_341_Metric|Two|BlackOnWhite|1868720|
HST6x46_8mm|HST|HeatShrinkPreSized|3050.5|Portrait|HST6_468_Metric|OneQuarter|BlackOnWhite|1868731|
HST12x46_8mm|HST|HeatShrinkPreSized|3050.5|Portrait|HST12_468_Metric|OneHalf|BlackOnWhite|1868732|
HST24x46_8mm|HST|HeatShrinkPreSized|3050.5|Portrait|HST24_468_Metric|One|BlackOnWhite|1868733|
HST53_8x46_8mm|HST|HeatShrinkPreSized|3050.5|Portrait|HST538_468_Metric|Two|BlackOnWhite|1868734|
LW_DURABLE_25X89mm|Vinyl|Roll|1417.322834646|Landscape|LW_DURABLE_25x89mm_Metric|One|BlackOnWhite|1933081|
LW_DURABLE_25X25mm|Vinyl|Roll|1417.322834646|Landscape|LW_DURABLE_25X25mm_Metric|One|BlackOnWhite|1933083|
LW_DURABLE_57X32mm|Vinyl|Roll|3061.417323|Portrait|LW_DURABLE_57X32mm_Metric|One|BlackOnWhite|1933084|
LW_DURABLE_19X64mm|Vinyl|Roll|1077.165354|Landscape|LW_DURABLE_19X64mm_Metric|One|BlackOnWhite|1933085|
LW_DURABLE_104X159mm|Vinyl|Roll|5896.062993|Landscape|LW_DURABLE_104X159mm_Metric|One|BlackOnWhite|1933086 |
LW_DURABLE_59X190mm|Vinyl|Roll|3344.88189|Landscape|LW_DURABLE_59X190mm_Metric|One|BlackOnWhite|1933087 |
LW_DURABLE_59X102mm|Vinyl|Roll|3344.88189|Landscape|LW_DURABLE_59X102mm_Metric|One|BlackOnWhite|1933088 |
RhinoVinylBlkOnWht9mm|Vinyl|ContinuousVinyl|512|Landscape|mm9|ThreeEighths|BlackOnWhite|18443|
RhinoVinylBlkOnWht12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|BlackOnWhite|18444|
RhinoVinylBlkOnWht19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|BlackOnWhite|18445|
RhinoVinylBlkOnWht24mm|Vinyl|ContinuousVinyl|1360|Landscape|mm24|One|BlackOnWhite|1805430|
RhinoVinylBlkOnYlw12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|BlackOnYellow|18432|
RhinoVinylBlkOnYlw19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|BlackOnYellow|18433|
RhinoVinylBlkOnYlw24mm|Vinyl|ContinuousVinyl|1360|Landscape|mm24|One|BlackOnYellow|1805431|
RhinoVinylWhtOnRed12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|WhiteOnRed|1805416|
RhinoVinylWhtOnRed19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|WhiteOnRed|1805422|
RhinoVinylWhtOnBlu12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|WhiteOnBlue|1805243|
RhinoVinylWhtOnBlu19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|WhiteOnBlue|1805417|
RhinoVinylWhtOnGrn12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|WhiteOnGreen|1805414|
RhinoVinylWhtOnGrn19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|WhiteOnGreen|1805420|
RhinoVinylBlkOnOrg12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|BlackOnOrange|18435|
RhinoVinylBlkOnOrg19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|BlackOnOrange|18436|
RhinoVinylWhtOnBlk9mm|Vinyl|ContinuousVinyl|512|Landscape|mm9|ThreeEighths|WhiteOnBlack|1805437|
RhinoVinylWhtOnBlk12mm|Vinyl|ContinuousVinyl|688|Landscape|mm12|OneHalf|WhiteOnBlack|1805435|
RhinoVinylWhtOnBlk19mm|Vinyl|ContinuousVinyl|1088|Landscape|mm19|ThreeQuarters|WhiteOnBlack|1805436|
RhinoNylonBlkOnWht12mm|FlexNylon|ContinuousNylon|688|Landscape|mm12|OneHalf|BlackOnWhite|18488|
RhinoNylonBlkOnWht19mm|FlexNylon|ContinuousNylon|1088|Landscape|mm19|ThreeQuarters|BlackOnWhite|18489|
RhinoNylonBlkOnWht24mm|FlexNylon|ContinuousNylon|1360|Landscape|mm24|One|BlackOnWhite|1734524|
RhinoNylonBlkOnYlw12mm|FlexNylon|ContinuousNylon|688|Landscape|mm12|OneHalf|BlackOnYellow|18490|
RhinoNylonBlkOnYlw19mm|FlexNylon|ContinuousNylon|1088|Landscape|mm19|ThreeQuarters|BlackOnYellow|18491|
RhinoHSTBlkOnWht6mm|HST|HeatShrinkContinuous|352|Landscape|mm6|OneQuarter|BlackOnWhite|18051|
RhinoHSTBlkOnWht9mm|HST|HeatShrinkContinuous|512|Landscape|mm9|ThreeEighths|BlackOnWhite|18053|
RhinoHSTBlkOnWht12mm|HST|HeatShrinkContinuous|688|Landscape|mm12|OneHalf|BlackOnWhite|18055|
RhinoHSTBlkOnWht19mm|HST|HeatShrinkContinuous|1088|Landscape|mm19|ThreeQuarters|BlackOnWhite|18057|
RhinoHSTBlkOnWht24mm|HST|HeatShrinkContinuous|1360|Landscape|mm24|One|BlackOnWhite|1805443|
RhinoHSTBlkOnYlw6mm|HST|HeatShrinkContinuous|352|Landscape|mm6|OneQuarter|BlackOnYellow|18052|
RhinoHSTBlkOnYlw9mm|HST|HeatShrinkContinuous|512|Landscape|mm9|ThreeEighths|BlackOnYellow|18054|
RhinoHSTBlkOnYlw12mm|HST|HeatShrinkContinuous|688|Landscape|mm12|OneHalf|BlackOnYellow|18056|
RhinoHSTBlkOnYlw19mm|HST|HeatShrinkContinuous|1088|Landscape|mm19|ThreeQuarters|BlackOnYellow|18058|
RhinoPolyBlkOnWht6mm|PermPoly|ContinuousPoly|352|Landscape|mm6|OneQuarter|BlackOnWhite|1805442|
RhinoPolyBlkOnWht9mm|PermPoly|ContinuousPoly|512|Landscape|mm9|ThreeEighths|BlackOnWhite|18482|
RhinoPolyBlkOnWht12mm|PermPoly|ContinuousPoly|688|Landscape|mm12|OneHalf|BlackOnWhite|18483|
RhinoPolyBlkOnWht19mm|PermPoly|ContinuousPoly|1088|Landscape|mm19|ThreeQuarters|BlackOnWhite|18484|
RhinoPolyBlkOnWht24mm|PermPoly|ContinuousPoly|1360|Landscape|mm24|One|BlackOnWhite|1734523|
RhinoPolyBlkOnClr9mm|PermPoly|ContinuousPoly|512|Landscape|mm9|ThreeEighths|BlackOnClear|18508DMO|
RhinoPolyBlkOnClr12mm|PermPoly|ContinuousPoly|688|Landscape|mm12|OneHalf|BlackOnClear|622289|
RhinoPolyBlkOnClr19mm|PermPoly|ContinuousPoly|1088|Landscape|mm19|ThreeQuarters|BlackOnClear|622290|
RhinoPolyBlkOnMtl6mm|PermPoly|ContinuousPoly|352|Landscape|mm6|OneQuarter|BlackOnMetallic|1805441|
RhinoPolyBlkOnMtl9mm|PermPoly|ContinuousPoly|512|Landscape|mm9|ThreeEighths|BlackOnMetallic|18485|
RhinoPolyBlkOnMtl12mm|PermPoly|ContinuousPoly|688|Landscape|mm12|OneHalf|BlackOnMetallic|18486|
RhinoPolyBlkOnMtl19mm|PermPoly|ContinuousPoly|1088|Landscape|mm19|ThreeQuarters|BlackOnMetallic|18487|
RhinoSelfLamBlkOnWht24mm|Vinyl|ContinuousSelfLam|1360|Landscape|mm24|One|BlackOnWhite|1734821|
RhinoHSTBlkOnYlw24mm|HST|HeatShrinkContinuous|1360|Landscape|mm24|One|BlackOnYellow|1805444|
RhinoNylonBlkOnYlw24mm|FlexNylon|ContinuousNylon|1360|Landscape|mm24|One|BlackOnYellow|1734525|
RhinoVinylWhtOnBlk24mm|Vinyl|ContinuousVinyl|1360|Landscape|mm24|One|WhiteOnBlack|1805432|
```

## Independent verification

Second pass by a different analyst, 2027-01-01. Static only; nothing hardware-confirmed.
`XTLCommunicationLibrary.dll` exists only as amd64 (SHA-256 `ac6cfb0d...3846e17`), so the
"other architecture" check was replaced by: Ghidra C (scratch `re/xtl_app/out/`) against my own
capstone disassembly of the raw DLL, pefile reads of tables/vtables, dnfile MethodDef RVAs, and
the ILSpy C#. Scripts: `/tmp/claude-1000/s/455369131167/scratchpad/re/xtl_app_verify/{dis.py,vt.py}`.

### Verdicts

| # | Claim | Verdict | Evidence |
| --- | --- | --- | --- |
| 1 | Frame `C3, BE32(payload+7), 60, class, payload`; no checksum | confirmed | Serialiser 0x180005e70: out[0]=s[0], out[1..4]=s[0xb],s[0xa],s[9],s[8] (u64 length at +8, low 32 bits, MSB first), out[5]=s[0x10], out[6]=s[0x14]; 7-byte vector, payload bytes pushed after it. |
| 2 | Reply length reader: 7 bytes, byte0==C3 else "Header corrupted", returns BE32-7; bytes 5,6 unchecked | confirmed | 0x18000c590 (vtable 0x18003fd10 slot 0x100, pefile). Only used by commands that call slot 0x100; see correction C3. |
| 3 | GetStatus request `C3 00 00 00 09 60 10 01 80` | confirmed | 0x18000d4c0: struct {C3; len 9; 0x60; class 0x10}; push 01; `mov byte [rdx],0x80` at 0x18000d5cd. |
| 4 | Status reply: payload exactly 10, `p[1]==80`, data = p[2..9]; p[0] unchecked | confirmed | `cmp rax,0xa` at 0x18000d605; compare with -0x80; copy from p+2 to end. On a wrong size the payload is still read (drained) before the throw. |
| 5 | Status decoder bit fields and value sets (d0..d3, page = d6 + 256*d7) | confirmed | 0x1800055c0 read line by line; defaults 3,4,3,3,8,8,4,8,4,8,4,2,0; requires vector size == 8. Managed names match `ManagedXTLDeviceGateway.GetPowerStatus..GetChargingStatus`. |
| 6 | d3 bit 7 test is buggy (`(d3&0x80)==1`) so field 11 is 0 or stays 2 | confirmed | same function. Name "operating_status" stays INFERENCE. |
| 7 | GetCassetteEepromData `... 60 10 01 47`; payload 0x82 or 3; `p[1]==47`; data < 0x58 bytes discarded | confirmed | 0x18000ce40. |
| 8 | SKU = EEPROM bytes 1..7 as UTF-8; presence check = cassette_presence in {0,2} | confirmed | 0x180006040 copies [1..4],[5..6],[7]; 0x180005a30 MultiByteToWideChar(65001); 0x18000d430; 0x180011fb0 ("'No cassette present'"). Empty EEPROM data gives SKU "". |
| 9 | PrintControl `C3 00 00 00 0C 60 10 01 50 cc 00 00`, reads header + payload, ignores, waits 5000 ms | confirmed | 0x18000c9d0; `WaitForSingleObject(new unnamed event, 5000)`. |
| 10 | cc: 01 Resume, 03 ClearError, 04 Cut, 0A Feed, 0F ClearCutterJam | confirmed | dnfile: ResumePrinting 0x8550 -> slot 0x20 -> 0x180011fa0 `mov dl,1`; ClearError 0x8560 -> 0x28 -> `mov dl,3`; ClearCutterJamError 0x8570 -> 0x30 -> `mov dl,0xf`; FeedForward 0x8580 -> 0x38 -> `mov dl,0xa`; CutLabel 0x8590 -> 0x40 -> `mov dl,4` (capstone + pefile vtable). |
| 11 | DeviceControl `C3 00 00 00 0A 60 06 01 3A cc`, no read; 02 = Reboot, 01 from ApplyUpdate | confirmed | 0x18000c7b0; Reboot 0x8540 -> slot 0x58 -> 0x180010970 `mov dl,2`; 0x180010960 `mov dl,1`. Meaning of 01 stays INFERENCE. |
| 12 | GetUpdateStatusReport (class 06, `01 3C`, payload 5), GetPrinterVersion (class 07, `01 39`), GetFolderDetail (class 04 `01 23 nn`, len 0A), GetDiskSpace (`01 24`, payload 0x12, reply opcode 28) | confirmed | constants grepped per function; 0x180010980 compares total length with 0x0C. |
| 13 | File commands 2A/29/31/32/33, lengths 0x10A / 0x20B | confirmed (constants only) | class 4 in all; reply opcodes 0x22 ('"') and 0x21 ('!') seen. Argument layouts not re-derived (not needed for printing). |
| 14 | I/O: two handles (write: GENERIC_WRITE, flags 0x60000000; read: GENERIC_READ, 0x40000000), one WriteFile per frame, 3000 ms waits, CancelIo on timeout, read loop until n bytes | confirmed | 0x18000c2b0 lines 9959/9982; 0x18001d360; 0x18001d840; 0x180014780; 0x180014970. |
| 15 | USB ids 0922:0024 = "DYMO XTL 300", 0922:0025 = "DYMO XTL 500" | confirmed | 0x180007540: 0x24 then L"DYMO XTL 300" then 0x922; 0x25, L"DYMO XTL 500", 0x922. That they are compared with `VID_`/`PID_` and HidD attributes: not re-traced. |
| 16 | GUIDs: USBPRINT interface and Printer setup class | confirmed | pefile 0x180040fa0 = 28d78fad-5a12-11d1-ae5b-0000f803a8c2; 0x18003e078 = 4d36e979-e325-11ce-bfc1-08002be10318. |
| 17 | HID listener: 8-byte overlapped ReadFile, infinite wait, length must be 8, F0 test on raw byte 5, else memcmp with previous, take bytes 1..7, insert 00 at index 4, decode | confirmed | 0x1800096c0; `cmp byte [rdx+5],0xf0` at 0x180009c90; FUN_18000a5e0(prev+1,end) + FUN_1800134d0(vec, pos = begin+4, &zero). |
| 18 | F0 record: power=3, print=4 (Finished), others unchanged sentinels | confirmed | pefile 0x180041cb0: (5,9,5,3),(3,5,4,4),(9,9,5,4); copied as cc0.. then cb0.. giving fields 3,5,4,4,9,9,5,**4**,5,9,5,3,0; sentinels from the change code are 4,5,4,4,9,9,5,9,5,9,5,3. |
| 19 | "HID report ID is 0x01" | partly-wrong | See C1. |
| 20 | Nothing is written to HID | confirmed | Imports: HID.DLL only HidD_GetHidGuid / HidD_GetAttributes; the only WriteFile call (0x18001d360) uses the UsbPrintDevice handle at +0x40; no DeviceIoControl. |
| 21 | Print-interrupt rule table (codes 0..14) | confirmed | 0x18000a370; global 0x18006547c initial value 14 (pefile). Enum mapping is a direct cast in `OnNativePrinterInterruptEvent`. (`GetPrintInterruptIssue(int)` in the gateway has a different, inconsistent mapping but is not on this path.) |
| 22 | Host lock = event `Global\DYMO.DeviceSync.` + string at record+0x28 | confirmed for the bytes; suffix = queue name stays INFERENCE | 0x1800066b0; the HID thread opens record+8 as the device path, so +0x28 is the other string of the record. |
| 23 | "During a job no library commands; DYMO's code never sends a status request to a printing printer" | partly-wrong | See C2. |
| 24 | Xtl300/Xtl500 centring constants; StretchBlt 1:1 with negative origin; uint wrap gives positive offset | confirmed | `Xtl300Printer.cs`, `Xtl500Printer.cs`, `XtlPrinter.cs` (`(int)(-1 * OriginX)` is long arithmetic truncated to int). Meaning of N stays INFERENCE. |
| 25 | virtualpapers / DYMOPrintingSupport / CassetteInfo values (DZMax1Inch rows, HST leader 737, Rhino 600/600, AlignedLeader 344 / 112, AutoCut only on XTL 500, 163 SKUs) | confirmed (sampled) | XML read directly; DZMax2Inch 9 mm has Trailer 85, not 88 (irrelevant to the 300). |
| 26 | PrintTicket names (OptionDZ6mm..54mm, 19 mm tape -> OptionDZ18mm, `_NmmDZLabel`, CutAtPageEnd / ChainMarksAtPageEnd, +1100, /96*25400) | confirmed | `DZPrintTicket.cs`, `TapePrintTicket.cs`, `BasePrintTicket.cs`. |
| 27 | "Heat-shrink is not a driver option" | partly-wrong | See C4. |
| 28 | "XTL 300 has no auto-cutter" | partly-wrong (wording) | See C5. |
| 29 | App calls: CutLabel when cutter Jam before start; FeedForward + CutLabel on interrupt resume/cancel; one label per job + PausedToCut(…, 2) | confirmed | `XTLPrintingStrategy.cs` lines 185-195, 496-527, 565-575. |
| 30 | PID enum: Rhino6000 = 22 only Rhino entry | confirmed | `DYMO.Printer.Windows.Base.Usb/PID.cs`. |
| 31 | Discovery walk details (ParentFilter etc.), `Open(…, lockDevice)` unused, PutFile/WaitForCompletion behaviour, version reply layout | unverifiable here | Not re-traced; none is needed for the wire protocol of a print driver. |

### Corrections

- **C1. Report ID.** The code writes `buf[0] = 1` *before* `ReadFile` (0x180009af0) and never
  looks at byte 0 afterwards (only `buf[5]` and a whole-buffer memcmp). Windows overwrites byte 0
  with the actual report ID (0 when the device has no numbered reports). So "report ID 0x01" is
  INFERENCE (the programmer's expectation), not FACT. What is FACT: Windows delivers 8 bytes, i.e.
  1 ID byte + **7 data bytes**, and the 7 data bytes map to d0,d1,d2,d3,d5,d6,d7. On Linux hidraw
  the read is 8 bytes if the descriptor uses report IDs and **7 bytes** if it does not; a driver
  must accept both (take the last 7 bytes).
- **C2. Status during printing.** The DeviceSync event is held by the monitor only from
  StartDocPort to EndDocPort (xtl_monitor.md section 5: SetEvent in EndDocPort, and "no wait for
  job completion"), i.e. while the spooler is sending, not while the printer is still printing.
  After that the library is free to query. More importantly the monitor itself polls `01 80`
  every 500 ms while `d2[2:0]` is 2 or 3 (xtl_monitor.md 3.3 test 6), so DYMO's code does expect
  a printer that is busy printing (a previous job) to answer status requests. The open question
  "whether the printer answers status while printing" is therefore: expected yes between jobs'
  data; UNKNOWN only for a request interleaved inside one job's data stream.
- **C3. Header check is not universal.** PrintControl (0x18000c9d0), GetUpdateStatusReport
  (0x180010980) and GetPrinterVersion (0x180010f40) read the 7-byte header themselves with
  ReadData and do not test byte 0 == C3; PrintControl also does not test the echoed opcode.
  "Reply payload[1] echoes the opcode" is only checked for status, EEPROM, 3C, 39, 23 (and 24 ->
  28, 2A -> 22, 29 -> 21, which are *different* reply opcodes).
- **C4. Heat-shrink and the driver.** `xtl300.gpd` does define PaperSize options `6mmHSTDZLabel`,
  `12mmHSTDZLabel`, `24mmHSTDZLabel` (PrintableOrigin Y = 154 dots = 13.0 mm versus 75 dots =
  6.35 mm for plain tape; 6 mm HST printable width 45 versus 56 dots). What is true is narrower:
  DYMO ID's continuous path (`BasePrintTicket.SetPaperSize`) always writes `psk:CustomMediaSize`
  with the width of `_NmmDZLabel`, and `LabelWidth` has no HST option, so *the app* never selects
  the HST papers and no HST flag reaches the plug-in from DYMO ID. The GPD HST sizes are the
  driver's own statement of the heat-shrink margins and agree with the app's 737-twip leader.
- **C5. Cutter on the 300.** "No auto-cutter" comes only from `DYMOPrintingSupport.xml` (no
  `<AutoCut/>`), used by `Printer.IsAutoCutSupported`. `xtl300.gpd` nevertheless has
  `*Feature: CutOptions` with `CutAtPageEnd` (default) and `ChainMarksAtPageEnd`, so
  `TapePrintTicket.IsAutoCutSupported` is true for the 300 driver and the ticket's
  `JobCutOptions` is set for it too. What the plug-in emits for each option on a 300 is for the
  render report. "Finished" can also reach the app as an ordinary changed report with
  `d2[2:0] == 4`, not only through the `F0` marker.
- Minor: section 1.2 omits that acquiring the event waits at most **10000 ms**
  (`WaitForSingleObject(h, 10000)` in 0x1800066b0; event is auto-reset, initially signalled;
  released with SetEvent). The monitor's wait on the same name is 60000 ms.

### Behaviour the report missed

- HID thread state: the "previous report" buffer starts as 8 zero bytes, so the first report is
  diffed against an all-zero status; an `F0` report neither updates that buffer nor runs the
  interrupt rule. HID handle is opened GENERIC_READ|GENERIC_WRITE, share RW, OVERLAPPED.
- Reply read pattern differs between DYMO components: library = read 7 then read N (two reads,
  each looped); monitor = one read of 17. Both are satisfied by a device that returns the whole
  17-byte reply in one bulk IN transfer; nothing more can be said statically.
- After every PrintControl the library blocks 5 s *while still holding the device event and the
  open handles*.
- `SetPrinterName` probe: one `01 23 nn` folder query; if it returns "" a 4000 ms wait follows.
- GPD (xtl300.gpd): CUSTOMSIZE MinSize 52x25, MaxSize 284x93000 dots, MaxPrintableWidth 256,
  CenterPrintable TRUE; PaperSize constraints tie each tape paper to its LabelWidth option and to
  ContinuousPaper ON/OFF.

### Worked example (derived independently)

```
W  C3 00 00 00 09 60 10 01 80                 one write, 9 bytes
R  C3 00 00 00 11 h5 h6                        read 7 (h5,h6 never checked; INFERENCE 60 10)
R  p0 80 d0 d1 d2 d3 d4 d5 d6 d7               read 10 (p0 never checked; INFERENCE 01)
```

Identical byte for byte to the author's section 7. Their decodes A, B, C re-derived and agree
(B: 0x14 -> door 1, presence 1; 0x08 -> ext power 1; C: 0x30 -> label 6; 0x07 -> print 7; page 3).
One more, status bytes `20 02 02 00 00 00 05 00`: d0=0x20 -> power 0 NoError, door 0 Closed,
cassette_presence 2 New, head 0; d1=0x02 -> cutter 2 NotPresent, label 0, memory 0; d2=0x02 ->
print 2 Printing, ext power 0 NoPower, battery 0 High; d3=0 -> charging Idle, field 11 = 0;
page = 5. Interrupt rule on the equivalent HID report (`xx 20 02 02 00 00 05 00`): code 8 NoCutter.

### Overall

Safe to implement the status query, EEPROM/SKU read and print-control frames from this report;
every byte of those was reproduced from the binary. Before coding: treat the HID report ID as
unknown (C1), do not rely on "no status while printing" (C2), and do not assume header/opcode
validation on print-control replies (C3). C4/C5 affect only how media and cut options are
described, not wire bytes.
