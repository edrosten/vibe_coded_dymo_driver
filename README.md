# DYMO Rhino and XTL label printers on Linux

`dymoprint` turns a picture into a print job for a DYMO Rhino 6000, Rhino
6000+ or XTL 300 label and heat-shrink tube printer. The job goes to standard
output; send it to the printer's `/dev/usb/lpN`.

**Not yet tried on a printer.** The wire protocol was worked out from DYMO's
Windows driver and is written up in [docs/PROTOCOL.md](docs/PROTOCOL.md).
[docs/TESTING.md](docs/TESTING.md) says what to try on a real one, in order.

It needs g++ 13 or newer (C++23; say `make CXX=g++-13` if `g++` is older)
and cxxopts (`apt install libcxxopts-dev`).

```bash
make
```

```bash
./dymoprint -t 12 label.pgm > /dev/usb/lp0
```

The picture is a raw 8-bit PGM drawn as the label is read: the left edge
comes out first and the height runs across the tape. Greys are dithered.
`./dymoprint -h` lists the options.

An XTL can say which cartridge it holds (a Rhino cannot):

```bash
./dymoprint -c /dev/usb/lp0
```

prints the name to give `-t`.

[AGENTS.md](AGENTS.md) is the project's notebook.
