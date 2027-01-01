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
| Printer model | Not identified yet |
| DYMO software downloaded | No |
| Wire protocol | Nothing reverse engineered yet |
| Driver code | None yet |
| Tested on hardware | No. The printer has never been attached to the dev machine |

## Log

- 2027-01-01: Repo created. Read the reference driver. Started research into
  candidate models and USB ids, official download URLs, existing open-source
  protocol knowledge (labelle, dymo-cups-drivers, LPrint) and the PAPPL/IPP stack.
  No results recorded here yet.

## Rules for this repo

- `third_party/` is gitignored. DYMO installers and everything unpacked from them
  go there. **Never commit DYMO's binaries or decompiled code.** Document the
  protocol in our own words instead.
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

## Next steps

1. Pick the most likely model(s) and record USB vendor:product ids and interface
   class here.
2. Download the matching DYMO Windows (and macOS, if any) packages into
   `third_party/` and unpack them.
3. Find the code that builds the print job byte stream; document the protocol in
   `docs/`.
4. Write the driver, plus a way to test its output without a printer.
5. Write down the steps for the owner to test on the real printer.
