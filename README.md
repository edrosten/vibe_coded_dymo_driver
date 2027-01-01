# DYMO Rhino and XTL label printers on Linux

A driver for the DYMO Rhino 6000 / 6000+ / 6500 and XTL 300 / 500 label and
heat-shrink tube printers. Pictures in, dots on tape out.

**Not yet tried on a printer.** The wire protocol was worked out from DYMO's
Windows driver and is written up in [docs/PROTOCOL.md](docs/PROTOCOL.md). If
you have one of these printers, [docs/TESTING.md](docs/TESTING.md) says what
to try, in order.

## Build

```bash
make
```

```bash
make check
```

That needs only a C++17 compiler (and python3 for one of the tests).

## Print a picture

Each PGM or PBM file is one label, drawn as it is read: the left edge comes
out first and the height runs across the tape.

```bash
build/dymoprint --list
```

```bash
build/dymoprint --status
```

```bash
build/dymoprint --tape 12 label.pgm
```

Grey pictures are dithered (gamma, then Jarvis-Judice-Ninke error diffusion).
`build/dymoprint --help` lists the rest.

## Use it as an ordinary printer

`make app` builds an IPP printer application, so the printer shows up to CUPS
and everything else as a driverless printer. See [docs/IPP.md](docs/IPP.md).

## What is where

See the "Code map" in [AGENTS.md](AGENTS.md), which is also the project's
running notebook.
