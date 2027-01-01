# DYMO Rhino and XTL label printers on Linux

`dymoprint` prints a picture on a DYMO Rhino 6000, Rhino 6000+ or XTL 300
label and heat-shrink tube printer through `/dev/usb/lpN`.

**Not yet tried on a printer.** The wire protocol was worked out from DYMO's
Windows driver and is written up in [docs/PROTOCOL.md](docs/PROTOCOL.md).
[docs/TESTING.md](docs/TESTING.md) says what to try on a real one, in order.

It needs g++ 13 or newer (C++23); say `make CXX=g++-13` if `g++` is older.

```bash
make
```

```bash
./dymoprint -t 12 label.pgm
```

The picture is a raw 8-bit PGM drawn as the label is read: the left edge
comes out first and the height runs across the tape. Greys are dithered.
Running `./dymoprint` alone lists the options.

[AGENTS.md](AGENTS.md) is the project's notebook.
