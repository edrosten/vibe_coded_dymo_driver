# Printing through IPP: dymo-printer-app

`dymo-printer-app` makes a DYMO Rhino 6000, 6000+, 6500, XTL 300 or XTL 500
look like an ordinary network printer on this computer. It is built on
[PAPPL](https://www.msweet.org/pappl/) 1.4.13 and speaks IPP Everywhere, so
CUPS needs no driver and no PPD file of ours.

**Nothing here has been tried on a real printer.** The program has been run
against files and against a made-up device that answers as
`docs/PROTOCOL.md` says the printers do. What that covered, and what it did
not, is listed at the end. For the first contact with a real printer use
`dymoprint` and `docs/TESTING.md`; it has fewer moving parts.

## Build

```bash
git submodule update --init        # PAPPL, pinned, in vendor/pappl
sudo apt install libcups2-dev libcupsimage2-dev libusb-1.0-0-dev libavahi-client-dev \
                 libgnutls28-dev libjpeg-dev libpng-dev zlib1g-dev
# or, without root, for the first four: ./tools/fetch_deps.sh
make app                           # build/dymo-printer-app
```

The first `make app` builds PAPPL into `build/pappl` (a few minutes) and
links it in statically. The Makefile changes two lines of PAPPL in that copy;
`vendor/pappl` itself is left alone.

- `system.c`: PAPPL 1.4.13 as released stops listening after every connection
  it accepts, for up to 30 seconds.
- `device-usb.c`: PAPPL's USB read waits 10 seconds for a printer that has
  nothing to say, then reports an error and throws away anything that did
  arrive. The driver reads before every request, to clear out stale replies,
  and usually there are none, so every status request would take 10 seconds.
  In the copy a USB read gives up after 50 ms and returns what it got.
  (Never run against a USB device; see the end.)

If PAPPL is moved to another version and either line is no longer found,
`make app` stops and says so.

## Install

```bash
sudo make install                  # /usr/local/bin, the systemd user unit, the udev rule
sudo udevadm control --reload
sudo udevadm trigger --attr-match=idVendor=0922     # or unplug and replug
```

To keep everything but the udev rule out of the system directories:

```bash
make install PREFIX=$HOME/.local USERUNITDIR=$HOME/.config/systemd/user UDEVDIR=
sudo install -m 644 udev/70-dymo-label.rules /etc/udev/rules.d/
```

The udev rule is the one step that needs root. Without it the program cannot
open the printer, because USB printers belong to group `lp`.

## Start

```bash
systemctl --user daemon-reload
systemctl --user enable --now dymo-printer-app
journalctl --user -u dymo-printer-app -f            # the log
```

or by hand: `dymo-printer-app server -o log-file=- -o log-level=debug`.

The server listens on `localhost:8000` only, with no TLS and no password.
Nothing outside this computer can reach it. Its settings are kept in
`~/.config/dymo-printer-app.state` and jobs wait in
`~/.config/dymo-printer-app.d`.

| Option (`-o name=value` after `server`) | Default | Meaning |
| --- | --- | --- |
| `server-port` | 8000 | TCP port |
| `log-file` | a file in the temporary directory | `-` is standard error |
| `log-level` | `info` | `debug` shows every status request |
| `spool-directory` | `~/.config/dymo-printer-app.d` | where jobs wait |

Every other `dymo-printer-app` command (`add`, `modify`, `submit`, ...) talks
to the running server, and starts one if there is none.

## Add the printer

The first time the server starts (no state file yet) it looks for USB
printers and adds any DYMO Rhino or XTL it finds. A Rhino 6000 and a 6000+
look the same over USB, so either is added as a 6000+. If yours is an
original 6000, delete it and add it again with the right driver.

By hand, in the web page: open <http://localhost:8000/>, "Add Printer", pick
the device and the driver.

By hand, on the command line:

```bash
dymo-printer-app devices                             # what is plugged in
dymo-printer-app drivers                             # dymo_rhino6000plus dymo_rhino6000 dymo_rhino6500 dymo_xtl300 dymo_xtl500
dymo-printer-app add -d label -v 'usb://DYMO/...' -m dymo_rhino6000plus
```

To see what would be sent without a printer, give a directory as the device.
Each job is written to a file there, which `dymodecode` can read:

```bash
mkdir /tmp/labels
dymo-printer-app add -d test -v file:///tmp/labels -m dymo_xtl300
```

## Choose the tape

The printer is told nothing about the tape by a job. The tape is whatever is
set as the loaded media, and a job's own page size only says how long the
label is. So set the loaded media when you change cartridge:

- web page: the printer's "Media" button. Sizes are listed as "12 mm wide,
  100 mm long". Only the width matters here; pick any length.
- command line (the media type has to be given too, or PAPPL's `modify`
  fails with "Attribute groups are out of order"):

  ```bash
  dymo-printer-app options -d label                  # lists the size names
  dymo-printer-app modify -d label -o media-ready=om_tape-24mm-100mm_23.99x100mm -o media-type=labels
  ```

On an XTL, heat-shrink tube is the media type `heat-shrink-tube` and tape is
`labels`. A Rhino prints both the same way, so it has only `labels`.

An XTL reads a chip in the cartridge. When the printer is idle and a client
asks about it, the program asks the printer what is loaded and sets the
loaded media itself. It asks again at the start of each job and prints for
the cartridge that is really there. Pre-sized XTL labels are refused.

The margins reported to clients are those of the loaded tape: the strip down
each edge that cannot be printed. They change when the loaded media changes.

## Pages, and which way up

A page is as wide as the tape and as long as the label. **The top of the page
comes out of the printer first, and nothing is turned.** Text that runs along
the tape therefore has to be drawn sideways on a tall, narrow page: turn the
picture a quarter turn clockwise, so that its left end is at the top.

| Printer | Dots per inch | Page width for 12 mm tape | Printable width |
| --- | --- | --- | --- |
| Rhino | 180 | 86 dots | 68 dots |
| XTL | 300 | 142 dots | 99 dots |

Lengths run from 10 mm to 1 m. The shortest label a Rhino makes is about
18 mm, plus leader, whatever the page says.

Pictures sent as PNG or JPEG are placed by PAPPL. One that is wider than the
printable width is shrunk to fit, which ruins fine lines. Make pictures the
printable width or narrower, at the printer's resolution, or send them with
`print-scaling=none`.

## Options

| Option | Values | Meaning |
| --- | --- | --- |
| `print-color-mode` | `monochrome` (default), `bi-level` | error diffusion (gamma 1/2.2, Jarvis-Judice-Ninke), or a plain cut at mid grey. Solid black and white are the same either way |
| `finishings` | `trim`, `none` | cut after each label, or run the labels together with a mark between them. Only on printers with a cutter the computer can work: 6000+, 6500, XTL 500. Default `trim` |
| `offset` | dots, default 0, up to half the head either way | moves the picture across the tape, towards the right of the page, if the tape does not sit where DYMO's numbers say |
| `ignore-status` | `true`, `false` (default) | send the job whatever the printer says about itself, as `dymoprint --force` does. For when this driver has the meaning of a status bit wrong. On an XTL it also lets a job through to a cartridge of pre-sized labels, printed as if it were the tape set as loaded |
| `media` | a size name, or any size in range | the label's length. The width is taken from the loaded tape |

Defaults are set on the web page ("Printing Defaults") or with `modify`:

```bash
dymo-printer-app modify -d label -o offset=2
dymo-printer-app modify -d label -o ignore-status=true
```

Set the default for cutting on the web page only. `modify -o finishings=...`
runs without complaint but leaves cutting off whichever value is given (a
fault in PAPPL's command line).

A Rhino 6000+ cuts once per job, so with cutting on each label of a job is
sent as a job of its own with a pause between.

## Print

Straight to the application, no CUPS involved:

```bash
dymo-printer-app submit -d label picture.png
dymo-printer-app submit -d label -o print-color-mode=bi-level -o finishings=none label.pwg
```

### From CUPS

With the server running and at least one printer added, CUPS can use it as a
driverless printer. On Linux Mint 21 `cups-browsed` notices the server and
makes a queue named after the printer by itself, and takes it away again when
the server stops. (This was seen to happen on the development machine. No
job was sent through such a queue.) To make a permanent queue by hand instead:

```bash
lpadmin -p dymo -E -v ipp://localhost:8000/ipp/print/label -m everywhere
```

where `label` is the name the printer was given in `add`. The server must be
running when this is done. Then:

```bash
lp -d dymo -o media=Custom.12x80mm label.pdf        # a label 80 mm long
lp -d dymo -o print-color-mode=bi-level -o media=Custom.12x80mm label.pdf
```

CUPS builds its description of the printer once, when the queue is made. If
you change to another width of tape, the loaded media in the application is
what decides how the job is printed, but the page sizes and margins programs
see are still the old ones until the queue is made again (`lpadmin` as
above).

CUPS passes on only standard options. `offset` cannot be given per job from
`lp` or a print dialogue; set its default in the application.

## Status

When a client asks about the printer and no job is running, the printer is
asked how it is, at most every 5 seconds. Nothing is asked while a job is
being sent.

| Printer says | `printer-state-reasons` |
| --- | --- |
| no cassette | `media-needed` |
| door open | `cover-open` |
| tape jammed, cutter jammed | `media-jam` |
| out of tape | `media-empty` |
| tape low | `media-low` |
| battery too low, head too hot, cassette unreadable, other error, a fault this driver does not know | `other` |

A printer that does not answer is left alone for two minutes.

A job waits up to a minute, then fails, only for the conditions DYMO's own
driver holds a job for: no cassette, door open, tape jammed, battery too low,
printer error, or the printer being busy. The others are reported and the job
is sent anyway. With `ignore-status` set nothing holds a job. A printer that
does not answer at all is sent the job.

Before its first request to a Rhino the program sends 16 zero bytes, as
DYMO's driver does at the start of a job, to finish any line a job that was
cut short left half sent.

## Known limits

- Not tested on a printer. See below.
- A request the printer does not answer is waited on for 2 seconds. An
  original Rhino 6000 set up as a 6000+ would stall for about 4 seconds at the
  start of each job; use the `dymo_rhino6000` driver for it.
- The change to PAPPL's USB read (see Build) has not been run against a USB
  device. It relies on libusb handing back whatever arrived when a read times
  out, which is what its documentation says.
- PAPPL's `usb://` only works for the printer-class interface. That is what
  these printers are believed to have.
- A whole job is held in memory before anything is sent (a few megabytes for
  a metre of tape), so that a cancelled job prints nothing at all.
- There is no test page and no identify action.
- `modify -o media=...` and `modify -o finishings=...` do not work (faults in
  PAPPL's command line). Use `media-ready` with `media-type`, and the web
  page.
- Rhino tape colour is always code 0 (black on white).

## What was tested, and how

All without a printer, on 2027-01-01, with the server's state, spool and
socket in a scratch directory (`TMPDIR` and `XDG_CONFIG_HOME` set) and a
spare port.

Against `file:` devices, for `dymo_rhino6000plus` and `dymo_xtl300`:

- PWG raster jobs, sgray_8 and black_8, one page and two pages: the bytes
  written are identical to what `dymoprint --page --output` makes from the
  same pictures (for an XTL, apart from the job number).
- `print-color-mode=bi-level`, `finishings=none`, `offset`: identical to
  `dymoprint --threshold`, `--no-cut`, `--offset`.
- `dymodecode` reads every job, and the marks in the test picture land on the
  positions `docs/PROTOCOL.md` gives for 12 mm tape (Rhino head dots 27 to
  94, page left at the high end; XTL pixels 26 to 124, page left first).
- PNG jobs: a page-sized PNG with `print-scaling=none` gives the same bytes
  as the raster job.
- Loaded tape changed from the web page and with `modify`; margins follow;
  the next job is laid out for the new tape. XTL 6 mm heat-shrink is told
  apart from 6 mm tape by the media type.
- Settings survive a restart.
- `Get-Printer-Attributes` shows the media, margins, resolution and options.

Against a made-up two-way device (a test harness outside the repository):

- Status answers become the reasons in the table above.
- An XTL's cartridge answer sets the loaded media, and a job prints for it.
- A Rhino 6000+ job with two labels goes as two jobs with the status and
  cut-mode commands before them.
- A printer that never answers: the job is sent anyway.

Again on 2027-01-01 after the driver core changed (replies drained before
each request, 16 zero bytes before a Rhino's first request, a 6000+'s cut
mode sent for file output too, `ignore-status`), this time with the server
unable to reach Avahi (`DBUS_SYSTEM_BUS_ADDRESS` pointed at nothing), so that
nothing was announced and `cups-browsed` made no queues:

- `file:` devices, `dymo_rhino6000plus` and `dymo_xtl300`, 12 mm: a PNG with
  `print-scaling=none` decodes to the same picture as `dymoprint --page`
  makes, on head dots 27 to 94 and pixels 26 to 124 as before. The Rhino file
  starts `1B 70 30`.
- `ignore-status` set and cleared with `modify` and seen on the web page; a
  job's own value overrides the default.
- The made-up two-way device: a status request is `00` x16 then `1B 41`; a
  two-label 6000+ job is `00` x16, `1B 58`, `1B 70 30`, `1B 41`, then two
  jobs with `1B 58` between; with `ignore-status` a job goes to a Rhino with
  no cassette and to an XTL with its door open, without the status request; a
  printer that never answers gets its two-label job in 6 seconds.

Not tested: anything over USB, auto-add of a real printer, the udev rule, the
systemd unit actually running, a job through a CUPS queue (so also Apple
raster, which is what CUPS will send), print dialogues, cancelling a job.
