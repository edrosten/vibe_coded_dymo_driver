# DYMO Rhino and XTL wire protocols

What a host has to send to a DYMO Rhino 6000 / 6000+ / 6500 or XTL 300 / 500 to
print a picture, and what it can read back.

**Nothing in this document has been tried on a printer by this project.** Every
statement says where it comes from:

- **[code]** read out of DYMO's Windows software (DYMO ID 1.6.180) by static
  analysis. The binary and function are named so it can be rechecked. Each of
  these was derived by one reader and then checked by a second, independent
  one: for the driver DLLs from the other CPU architecture's build, for the
  .NET libraries from the raw CIL, and for data files by reading them again.
  The XTL application library exists for one architecture only, so it was
  checked against a separate disassembly of the same file.
- **[public]** reported by someone else who tested on hardware (original
  Rhino 6000 only). Sources are listed at the end.
- **[inferred]** our interpretation. The bytes are known; the meaning is a guess.
- **[unknown]** not known.

Addresses are for the 32-bit builds (image base `0x70000000`) unless marked.

Contents: [transport](#transport) · [Rhino](#rhino-6000-6000-6500) ·
[XTL](#xtl-300--xtl-500) · [what to check first on hardware](#what-to-check-first-on-hardware) ·
[sources](#sources)

## Transport

Both families are USB printer-class devices (Windows binds them as `USBPRINT\...`),
so on Linux the `usblp` module gives a `/dev/usb/lpN` that can be written and
read. The host writes to the bulk OUT endpoint and reads replies from the bulk
IN endpoint of the same interface. DYMO's own tools for status and settings use
that same pair of pipes, not a side channel [code: `RhinoComLibrary.dll`,
`CUsb` opens the usbprint device interface with `CreateFileW`].

| | USB id | Interfaces |
| --- | --- | --- |
| Rhino 6000 | `0922:0016` [public] | printer 07/01/02, bulk OUT `0x02`, bulk IN `0x82` [public] |
| Rhino 6000+ | `0922:0016` [public, one unconfirmed report]; DYMO ID has a single Rhino product id constant, 0x0016 [code: `DYMO.Printer.Windows.Base`, `Usb/PID.cs`] | expected as above |
| Rhino 6500 | [unknown] | expected as above |
| XTL 300 | `0922:0024` [code: `XTLCommunicationLibrary.dll`, model table built at `0x180007540`] [public: one `lsusb -v` dump] | printer 07/01/02 (bulk OUT `0x01`, IN `0x81`) plus a HID interface (interrupt IN `0x82`, 8 bytes) [public]. The HID interface only reports status changes; nothing is ever written to it [code] |
| XTL 500 | `0922:0025` [code: same table] | expected as the 300 |

The Rhino 6000+ has no driver of its own. DYMO ID drives it through the
"RHINO 6000" Windows driver, whose INF lists only the hardware id
`USBPRINT\DYMORhino_600040BE` [code: `Rhino.inf`; `DYMO.Rhino.Common`,
`Rhino6000Printer` maps driver name "RHINO 6000" to model name "RHINO 6000+"].
So a 6000+ presumably identifies itself exactly as an original 6000 does
[inferred]: expect `lsusb` and the IEEE-1284 id to be the same for both.

---

## Rhino 6000, 6000+, 6500

### Summary

- 180 dpi in both directions. Head of 128 dots = 16 bytes per line
  [code: `rhino6000.dll` table at `0x70001554`, `0x70001558`; `rhino6000.gpd`].
- A job is: 16 zero bytes, then a stream of two-byte `ESC x` commands and
  `SYN`-prefixed raster lines. There is no framing, checksum or end marker.
- Dot `d` of a line is bit `d % 8` (least significant = 0) of data byte `d / 8`,
  counting from the first byte of a full 16-byte line [code, and public].
- Dot 0 is at the top of the text when the label is read with the end that
  came out first on the left [public, original 6000].
- The 6000 and 6500 use the same code with different constants. The 6000+
  uses the 6000's.

### Commands, host to printer

| Bytes | Name | Meaning | Source |
| --- | --- | --- | --- |
| `1B 41` | status | printer replies with 1 byte (DYMO reads up to 8 and uses the first) | [code: `rhino6000mon.dll` `0x700015f7`] [public] |
| `1B 42 n` | dot tab | the data bytes of following lines start at byte `n` of the line (skip `8n` dots) | [code: `rhino6000.dll` `0x70003193`] [public] |
| `1B 43 n` | tape colour | `n` = 0..12, 0 = black on white. Sent once at job start. The only command that comes from the GPD file and not from code. What the printer does with it is [unknown] (heat setting, presumably) | [code: `rhino6000.gpd`, `TapeCassetteColor`] |
| `1B 44 n` | bytes per line | each following `16` is followed by `n` data bytes. With `n` = 0 every bare `16` feeds one blank line | [code: `rhino6000.dll` `0x700021a6`, `0x70003193`] [public] |
| `16` + n bytes | line | print one line and advance one dot row (1/180 inch) | [code] [public] |
| `1B 45` | cut | sent only by the 6500 build. Has no effect on an original 6000 [public] | [code: `rhino6000.dll` `0x70001980`, `0x70001d0d`; flag at `0x7000158c`] |
| `1B 70 m` | cutter mode | `m` = `30` "auto cut", `31` "chain marks" [code]; auto cut is taken to mean a cut when the job ends [inferred]. `32` is sent for an unset mode, meaning [unknown]. 6000+ only [inferred]. No reply | [code: `RhinoComLibrary.dll`, `CCommHelper::SetCutterMode`] |
| `1B 58` | extended status | printer replies with 8 bytes, see below. 6000+ only [inferred] | [code: `RhinoComLibrary.dll`, `CCommHelper::GetStatusEx`] |
| `1B 56` | version | printer replies with a length byte `n` then `n` bytes of text | [code: `RhinoComLibrary.dll`, `CCommHelper::GetVersion`] |
| `1B 4C`, `1B 55` | lock, unlock | printer replies with 1 byte, `01` = success. Used by DYMO's file-transfer code, not for printing | [code: `RhinoComLibrary.dll`, `CUsb::LockDevice`] |

The language monitor's stream scanner also knows `1B 50` as a command with no
parameter [code: `rhino6000mon.dll` `0x700017d1`]; nothing in the package
sends it and its meaning is [unknown].

Other things `RhinoComLibrary.dll` can send (`1B 57 ...` for reading and
writing the printer's flash file system, `1B 5A 03 FF 88` to reboot) are not
needed to print and are not described here.

Whether an original Rhino 6000 answers, ignores or misreads `1B 58`, `1B 56`
and `1B 70` is [unknown]. DYMO ID sends them to anything on the "RHINO 6000"
driver without checking.

### Status replies

`1B 41` reply, one byte. Only three bits are looked at by DYMO's monitor
[code: `rhino6000mon.dll` `0x700019e8`, `0x700019ae`]:

| Bit | Tested as | What DYMO then tells the user |
| --- | --- | --- |
| `0x40` | must be set, else wait and ask again every 100 ms | "Please insert a tape cassette in the printer." |
| `0x04` | must be clear | "There was an error when printing." |
| `0x10` | must be clear | "There is a label blocking the tape exit slot." |

An idle original 6000 answers `40` [public]. One was also seen to answer
`40` with no cassette in, and `C2` once just after the tape ran out [public],
so on that model `0x40` may not tell whether a cassette is present. The other five bits are
[unknown]. The monitor contains texts for "tape size does not match" and
"printer is being used stand-alone" but no code that shows them, so **the
Windows driver never reads the tape width from the printer**. A missing reply
(2 s) is not treated as an error; the job is sent anyway.

`1B 58` reply, eight bytes [code: `RhinoComLibrary.dll`, `ManagedRhinoDeviceGateway`]:

| Byte | Meaning |
| --- | --- |
| 0 | `01` = busy [inferred]: DYMO waits, asking again every 100 ms, until it is not `01` before sending `1B 70` |
| 5, high nibble | charging: 1 charging, 2 idle, 3 error |
| 5, low nibble | 1 external power present, 2 not present |
| 6, high nibble | non-zero = battery fitted |
| 6, low nibble | battery: 1 high, 2 low, 3 critically low, 4 empty |
| 1 to 4, 7 | never read by DYMO's code: [unknown] |

No tape width or cassette type readback exists in DYMO's code for the Rhino
family (`IsCassetteDetectionSupported` is false). On the 6000+ the user types
the width in on the printer's own keypad.

### What DYMO's driver sends for a job

Three layers produce the bytes. The rendering plug-in (`rhino6000.dll`) writes
the stream. Unidrv inserts the one GPD command. The language monitor
(`rhino6000mon.dll`) removes the plug-in's first byte (a private tape-width
code 01..05 that is stored and never used), puts 16 zero bytes in front, and
inserts status polls. On the wire, in order [code]:

```
00 x16                          preamble
1B 41   -> read 1 byte          status (again before each later spooler buffer
                                that starts on a command boundary)
1B 43 00                        tape colour (its place in the stream is from a
                                public capture; not visible in DYMO's code)
1B 44 00, 16 x20                leader: 20 blank lines

for each line of the picture:
    blank line:                 counted, and sent later as 1B 44 00 + one 16 each
    otherwise:
        1B 42 first             only if `first` differs from the last one sent
        1B 44 n  16  data[n]    first = index of first non-zero byte,
                                n = bytes up to and including the last non-zero one

1B 44 00, 16 x75                trailer: 75 blank lines
1B 44 00, 16 xk                 only if the label so far is shorter than the
                                minimum (125 lines on the 6000, 105 on the 6500)
1B 44 00, 16 x55                feed the end of the label to the cutter
1B 45                           6500 only, and only in "cut at page end" mode
```

The 16 zero bytes are presumably there to complete any raster line a previous,
interrupted job left half sent [inferred].

Constants [code: `rhino6000.dll` / `rhino6500.dll` table at `0x7000153c`]:

| | 6000 (and 6000+) | 6500 |
| --- | --- | --- |
| leader base | 75 lines | 75 |
| head to cutter | 55 lines (7.8 mm) | 55 |
| first leader sent | 75 - 55 = 20 lines | 20 |
| trailer | 75 lines | 75 |
| minimum label | 125 lines | 105 |
| sends `1B 45` | never | yes, in cut mode |

The leader is short by 55 lines because, after a cut, 55 lines of blank tape
are already between the head and the cutter. The result is a 75-line
(10.6 mm) blank margin at each end of every label.

Between pages of one job [code: `rhino6000.dll` `0x70001980`]:

- 6000 and 6000+: a chain mark, then a 75-line leader for the next page. The
  chain mark is one full-width line, `1B 42 00 1B 44 10 16` + 16 bytes, with
  three dots set near each edge of the tape (for 12 mm: dots 32-34 and 93-95).
- 6500 in cut mode: pad to the minimum length, feed 55, `1B 45`, then a
  20-line leader.

How the 6000+ cuts: DYMO ID sets the mode beforehand with `1B 70 30` and then
sends **one job per label**; in chain-mark mode (`1B 70 31`) it sends all
labels as pages of one job [code: `DYMO.Rhino.Services`,
`RhinoPrintingStrategy.EnumeratePrintJobs`]. Nothing in the stream marks the
end of a job, so what makes the 6000+ cut is [unknown]; most likely it cuts
when it has printed everything it was sent and goes idle [inferred].

This driver sends `1B 70 30` as part of the job: after the 16 zero bytes, so
that a line left half sent cannot swallow it, and before anything else. DYMO
sends it on its own before the job, which then starts with the 16 zero bytes.

### Where each tape sits on the head

The plug-in shifts each line so that the picture lands on the tape. The shift
comes from per-width tables in the DLL plus per-width corrections that DYMO
ID's installer writes to the registry (`HKLM\Software\DYMO\rhino6000`:
6 mm +4, 9 mm -5, 12 mm -4, 19 mm -7, 24 mm +1) [code: `rhino6000.dll`
`0x70002f53`, tables at `0x70001564` and `0x70001578`; installer `Registry`
table].

Working DYMO ID's page set-up through those tables gives these head dots for
the printable band of each tape:

| Tape | Printable dots (GPD) | Head dots [inferred] | Hardware evidence [public, original 6000] |
| --- | --- | --- | --- |
| 6 mm | 38 | 42..79 | none |
| 9 mm | 50 | 36..85 | tape physically covers about dots 30..91; a picture at 36..85 printed whole, one at 44..93 was clipped |
| 12 mm | 68 | 27..94 | none |
| 19 mm | 112 | 7..118 | 126 usable dots, 2..127 |
| 24 mm | 128 | 0..126 (the +1 correction pushes one row off the head) | none |

"Inferred" because it depends on two things not visible in the driver: that
DYMO ID draws a bitmap exactly as tall as the printable band at the page
origin, and the direction in which Windows rotates a landscape page. The 9 mm
and 19 mm rows agree with what others measured, which is some comfort. **Treat
the offsets as starting values to be checked with a test print.**

The driver's own tables, without the registry corrections, put the default
("centred") picture at 6 mm 46..83, 9 mm 44..93, 12 mm 32..99, 19 mm 0..111,
24 mm 0..127 on the 6000 [code]. In that default alignment the driver
subtracts a few padding dots from the shift (2, 6, 4 for 6, 9, 12 mm), which
looks like a leftover from another alignment mode.

For the 6500, which DYMO ID does not drive (and the driver does not cover),
that model's table without the subtraction gives: 6 mm 41..78, 9 mm 39..88, 12 mm 32..99,
19 mm 2..113, 24 mm 0..127 [inferred].

Chain mark ticks, three dots each, start at dots 46 and 79 (6 mm), 39 and 84
(9 mm), 32 and 93 (12 mm), 16 and 109 (19 mm), 1 and 125 (24 mm) [code].

Every request to the printer (`1B 41`, `1B 58`, `1B 70`) is made between
jobs, never inside one [code: both sides hold a lock for the whole job].

---

## XTL 300 / XTL 500

Nothing about this protocol was public. Everything below is [code] for the
bytes and their order, and [inferred] for what each command means to the
printer, unless marked otherwise.

### Summary

- 300 dpi [code: `xtl300.gpd`; data block in `xtl300.dll`].
- Everything the host sends is wrapped in frames with a 7-byte header.
- Inside the print-data frames is a stream of `01 xx` commands. Raster goes
  one head line at a time, uncompressed, most significant bit first, 1 = dot.
- The driver does not position lines on the tape. It says how many bytes
  wide they are and the printer does the rest [inferred].
- The printer reports which cartridge is loaded, by part number.
- The XTL 300 and 500 run the same code. The 500 additionally gets a cut
  command.

### Frames

[code: `xtl300_mon.dll` `0x7000170b`]

```
C3  L3 L2 L1 L0  60  type  payload...
```

`L` is the payload length plus 7, big-endian. No checksum, no trailer.

| Type | Payload | Use |
| --- | --- | --- |
| `10` | `01 80` | status request |
| `11` | any slice of the print stream | print data |
| `01` | `01 61 04 j0 j1 j2 j3` | cancel the job with that id, little-endian [code]; presumably the id the stream carried in `01 08` [inferred] |

DYMO sends the header and the payload as two separate writes. Whether the
printer minds them arriving in one USB transfer is [unknown]. The print stream
is cut into frames wherever the Windows spooler's buffers happen to end, so a
command can straddle two frames and the printer must cope with that
[inferred].

### Status

Request: `C3 00 00 00 09 60 10 01 80`. Reply, 17 bytes:

```
C3 00 00 00 11 ?? ??   ?? 80   d0 d1 d2 d3 d4 d5 d6 d7
```

DYMO's application reads the 7-byte header first, requires `C3`, takes the
length from it, then requires the second payload byte to be `80`
[code: `XTLCommunicationLibrary.dll` `0x18000d4c0`, `0x18000c590`]. The bytes
shown as `??` are never checked.

Fields, with the names DYMO's own code gives the values
[code: decoder at `0x1800055c0`; names from `ManagedXTLDeviceGateway`]:

| Field | Bits | Values |
| --- | --- | --- |
| power | d0 bits 1:0 | 0 ok, 1 critical error, 2 not enough power to print |
| cassette door | d0 bits 3:2 | 0 closed, 1 open, 3 error |
| cassette | d0 bits 5:4 | 0 present, 1 absent, 2 new, 3 error |
| print head | d0 bits 7:6 | 0 ok, 1 disabled, 2 overheated, 3 error |
| cutter | d1 bits 2:0 | 0 idle, 1 moving, 2 not fitted, 6 jam, 7 error |
| label | d1 bits 5:3 | 0 ok, 1 low, 2 critically low, 3 out of tape, 6 jam, 7 error |
| cassette memory | d1 bits 7:6 | 0 ok, 1 disabled, 3 error |
| printing | d2 bits 2:0 | 0 idle, 1 cancelled, 2 printing, 3 paused, 4 finished, 7 error |
| external power | d2 bits 4:3 | 0 none, 1 present, 3 error |
| battery | d2 bits 7:5 | 0 high, 1 medium, 2 low, 3 critically low, 4 empty, 5 no battery, 7 error |
| charging | d3 bits 1:0 | 0 idle, 1 charging, 3 error |
| label number | d6 + 256 x d7 | label to resume from after an interruption |

d3 bits 6:2, d4 and d5 are [unknown].

Before a job the Windows language monitor sends this request and waits
[code: `xtl300_mon.dll` `0x70001b0c`] while the cassette is absent or in
error, or the door is open (asking again every 100 ms), and while printing is
2 or 3 (every 500 ms). It refuses the job on power = 2, label = 6 or
printing = 7. No reply within 2 s counts as "go ahead". It reads nothing
afterwards and sends nothing at the end of a normal job.

DYMO's monitor asks every 500 ms while the printer reports printing, so a
busy printer is expected to answer between jobs. Whether it answers a
request sent in the middle of one job's data is [unknown]; DYMO never does
that.

### Which cartridge is loaded

Request: `C3 00 00 00 09 60 10 01 47`. Reply: the 7-byte header, then `?? 47`,
then a 128-byte copy of the cartridge's memory chip (or a 3-byte payload when
there is nothing to read) [code: `XTLCommunicationLibrary.dll` `0x18000ce40`].

Bytes 1 to 7 of those 128 are the cartridge's DYMO part number as seven ASCII
digits, for example `1868810` [code: `0x180011fb0`]. The other 121 bytes are
[unknown]. DYMO ID looks the part number up in a table of its own to get the
width and the kind of material (tape, heat-shrink tube, pre-sized labels); the
printer does not report a width as such. `dymoprint -c`
asks this and turns the part number into a tape width, with that table boiled
down to arithmetic (`src/cartridge.cpp`).

### Other commands on the same pipe

| Frame | Meaning | Source |
| --- | --- | --- |
| `C3 00 00 00 0C 60 10 01 50 cc 00 00` | print control: `cc` = `04` cut, `0A` feed, `01` resume, `03` clear error, `0F` clear cutter jam. The printer sends a reply frame, which DYMO reads and ignores; DYMO then waits 5 s | [code: `0x18000c9d0`] |
| `C3 00 00 00 09 60 07 01 39` | version query | [code: `0x180010f40`] |

File transfer, firmware update and reboot also exist (frame types `04` and
`06`) and are not described here.

### The HID interface

The printer pushes a report when its status changes: seven data bytes,
d0 d1 d2 d3 d5 d6 d7 of the status above (d4 is left out). Windows hands them
over after one report-id byte, which DYMO's code expects to be `01` but never
checks [inferred]. A report whose fifth data byte is `F0` means "job
finished" [inferred] [code: `XTLCommunicationLibrary.dll` `0x1800096c0`]. A
driver does not need this interface.

### Print stream

[code: `xtl300.dll`, line emitter `0x70002a19`, page hooks `0x700017d0`,
`0x70001853`, `0x70001941`]

| Bytes | When | Meaning [inferred] |
| --- | --- | --- |
| `01 1E` | first thing in the job | start of job |
| `01 08 j0 j1 j2 j3` | next | job id, little-endian (Windows means to send its spooler job number; the cancel frame refers to it) |
| `01 03 lo hi 00 00` | before the first non-blank line of each page | feed before printing, in 1/100 mm: the blank lines at the top of the page converted to 1/100 mm, plus 600 for continuous tape |
| `01 04 98 00 00 00` | straight after `01 03` | constant 152 = 1.52 mm; which margin it sets is [unknown] |
| `01 0C w 00` | after `01 04`, first page only | `w` = bytes in a full-width line |
| `01 0B k` | when `k` changes | tab: the data of following lines starts at byte `k` |
| `01 0A n` | before every non-blank line, and once before a run of blank ones | bytes of data per line |
| `01 01` + n bytes | each line | print one line, advance one dot row (1/300 inch) |
| `01 02` | end of every page | end of label |
| `01 07` | before page 2, 3, ... on continuous tape, when no cut was sent | separator without a cut |
| `01 05` | XTL 500 only: between pages in "cut at page end" mode, and always before `01 1F` | cut |
| `01 1F` | last thing in the job | end of job |

Blank lines inside a page are sent as `01 0A 00` followed by one `01 01` each.
Leading zero bytes of a line are skipped with the tab, trailing ones by a
smaller `n`.

A one-page job on continuous tape is therefore:

```
01 1E
01 08 <job id>
01 03 58 02 00 00          6.00 mm, no blank lines at the top
01 04 98 00 00 00
01 0C w 00
[01 0B k] 01 0A n 01 01 <n bytes>       for each line
01 02
01 1F
```

all of it carried in `C3 ... 60 11` frames, after one status request.

### Geometry

- Lines run across the tape, in the order they are printed. The first pixel
  of a line is bit 7 of its first byte.
- With the label read so that the end printed first is on the left, the first
  pixel of each line is at the **bottom** of the text [inferred from how
  Windows rotates landscape pages; the same reasoning gives the right answer
  for the Rhino, where the orientation is known from hardware].
- The plug-in has no table of tape widths; a line is as wide as the page the
  application asked for. How the printer places a line of `w` bytes on the
  tape is [unknown]. The fixed paper sizes in `xtl300.gpd` all have their
  printable width centred on the tape, and the driver sends only the
  printable part, so the printer most likely centres the line [inferred].

What DYMO ID does on an XTL 300 [code: `DYMO.DLS.Runtime` `DZPrintTicket`,
`virtualpapers.xml`; `DYMO.Printing.Windows` `Xtl300Printer`]: it asks for a
custom page as wide as the whole tape (so lines should be the tape width,
limited to the 256-dot head; that depends on Windows and is [inferred]), draws a picture as tall as the tape's printable width, and
shifts the picture so that its centre is N/2 dots from the top of the line,
where N is a per-tape constant.

| Tape | Line, dots (bytes) | Picture height | N | Picture occupies line pixels |
| --- | --- | --- | --- | --- |
| 6 mm | 71 (9) | 56 | 68 | 9..64 |
| 9 mm | 104 (13) | 91 | 94 | 12..102 |
| 12 mm | 142 (18) | 99 | 134 | 26..124 |
| 19 mm | 224 (28) | 182 | 220 | 23..204 |
| 24 mm | 256 (32) | 241 | 256 | 8..248 |
| 6 mm heat shrink | 71 (9) | 45 | 68 | 15..59 |
| 12 mm heat shrink | 142 (18) | 99 | 134 | 26..124 |
| 24 mm heat shrink | 256 (32) | 241 | 256 | 8..248 |

The last column is our arithmetic [inferred], counting pixel 0 as bit 7 of
the first byte.

The same for an XTL 500, whose head is 672 dots:

| Tape | Line, dots | Picture height | N | Picture occupies line pixels |
| --- | --- | --- | --- | --- |
| 6 mm | 71 | 56 | 68 | 9..64 |
| 9 mm | 104 | 91 | 98 | 10..100 |
| 12 mm | 142 | 99 | 138 | 24..122 |
| 19 mm | 224 | 182 | 220 | 23..204 |
| 24 mm | 284 | 241 | 276 | 26..266 |
| 41 mm | 484 | 443 | 477 | 24..466 |
| 54 mm | 632 | 593 | 631 | 20..612 |
| 6 / 12 / 24 / 54 mm heat shrink | 71 / 142 / 284 / 632 | 45 / 99 / 241 / 586 | as tape | 15..59, 24..122, 26..266, 24..609 |

DYMO ID's page for continuous tape has a 6.0 mm leader, which matches the
`01 03` value of 600. Its trailer is 1.55 mm, close to the `01 04` value of
152, so `01 04` is probably the trailing margin [inferred]. For heat-shrink
tube DYMO ID's leader is 13.0 mm, but the driver still sends 600; where the
other 7 mm comes from is [unknown].

The `01 03` value is sent as 16 bits, so it cannot say more than 655 mm.
This driver always sends 6.00 mm and sends leading blank lines as lines.

---

## What to check first on hardware

In rough order of how much rests on each:

1. Which model it is: `lsusb -d 0922:` and
   `cat /sys/class/usbmisc/lp*/device/ieee1284_id`.
2. Rhino: that a picture comes out the right way up and not mirrored, and
   which head dots fall on the tape.
3. Rhino 6000+: that `1B 58` is answered, and that the printer cuts after a
   job once `1B 70 30` has been sent.
4. XTL: that anything prints at all; then orientation, and where a line
   narrower than the tape lands.
5. Status replies: what the bytes are with and without a cassette.
6. XTL: that the cartridge query returns the part number printed on the
   cartridge.

## Sources

DYMO's software, all from `download.dymo.com` (see `AGENTS.md` for URLs and
hashes): DYMO ID 1.6.180, containing `Drivers/Rhino/` (`Rhino.inf`,
`rhino6000.gpd`, `rhino6000.dll`, `rhino6000mon.dll`, and the 6500
equivalents), `Drivers/XTL/` (`DYMO_XTL.inf`, `xtl300.gpd`, `xtl300.dll`,
`xtl300_mon.dll`, and the 500 equivalents), and the application libraries
`RhinoComLibrary.dll`, `XTLCommunicationLibrary.dll`, `DYMO.Rhino.Services.dll`,
`DYMO.Rhino.Common.dll`, `DYMO.DLS.Runtime.dll`, `DYMO.Printing.Windows.dll`.

Public work on the original Rhino 6000, tested on hardware by its authors:

- rhino-print, https://github.com/StevenWolfe/rhino-print (`docs/PROTOCOL.md`)
- prent, https://github.com/eiaro/prent (issue 61, pull request 65)
- labelle pull request 96 (Rhino 6000+, unmerged),
  https://github.com/labelle-org/labelle/pull/96
- XTL USB descriptors: https://linux-hardware.org/?probe=304abac74b&log=lsusb
