# Trying the driver on a real printer

Nothing here has been run on a printer yet. The protocol was read out of
DYMO's Windows driver (see `PROTOCOL.md`), so the bytes are probably right,
but where the picture lands on the tape and which way up it is are educated
guesses. The steps below settle those in order, cheapest first. Please write
down what each one does: that is what turns the guesses into facts.

Build first:

```bash
make
```

## 1. Which printer is it?

Plug it in, switch it on, and run:

```bash
lsusb -d 0922:
```

```bash
cat /sys/class/usbmisc/lp*/device/ieee1284_id
```

```bash
build/dymoprint --list
```

| `lsusb` shows | It is |
| --- | --- |
| `0922:0016` | a Rhino 6000 or 6000+ |
| `0922:0024` | an XTL 300 |
| `0922:0025` | an XTL 500 |
| `0922:1001` or similar, and a disk appears | a LabelManager; not covered |

Please keep the `ieee1284_id` line. Nobody has published one for a 6000+ or
an XTL.

If `dymoprint` says it cannot open `/dev/usb/lp0`, you are not in the `lp`
group. Either install the udev rule (`sudo make install`, then replug) or run
the commands below with `sudo` for now.

## 2. Does it answer?

```bash
build/dymoprint --status
```

This sends only status requests. Expected:

- Rhino: `ready` and a status byte of `40` with a cassette in, and
  `no tape cassette` without. On a 6000+ also eight bytes of extended status
  and a firmware version. An original 6000 should answer the first and stay
  silent for the other two.
- XTL: `ready`, eight status bytes, and the part number printed on the
  cartridge.

Try it with the cassette out and with the lid open too. If there is no
answer at all, stop and note that; printing may still work (step 3), since
DYMO's own driver prints without an answer.

## 3. The ruler

```bash
build/dymoprint --tape 12 --test-pattern
```

Use the width of the tape that is loaded (`6`, `9`, `12`, `19`, `24`; on an
XTL leave `--tape` out and it will ask the cartridge). On a Rhino 6000+ the
printer should cut the label off by itself. On an XTL 300 or an original
Rhino 6000, press the cutter.

It prints about 1.5 cm: a solid bar, a ruler of ticks across the whole print
head with numbers, and another bar. Ticks are every 8 dots, longer every 16
and 32. The numbers are head positions.

What to look at:

1. **Anything at all?** If nothing moves, note what `--status` says
   afterwards.
2. **Can you read the numbers?** Hold the label with the end that came out
   first on the left. The digits should be upright and not mirrored. If they
   are upside down or mirrored, say which.
3. **Which numbers are on the tape?** The lowest and highest tick you can
   see, as near as you can count. This is the most useful measurement of all.
   The driver expects these to be printable:

   | Tape | Rhino | XTL 300 |
   | --- | --- | --- |
   | 6 mm | 42 to 79 | 9 to 64 of 71 |
   | 9 mm | 36 to 85 | 12 to 102 of 104 |
   | 12 mm | 27 to 94 | 26 to 124 of 142 |
   | 19 mm | 7 to 118 | 23 to 204 of 224 |
   | 24 mm | 0 to 126 | 8 to 248 of 256 |

   On an XTL, also note whether the ruler is centred on the tape.
4. **Blank tape at each end.** Roughly how many millimetres before the first
   bar and after the last.

## 4. A real picture

Any PGM or PBM will do; the height should be the tape's printable dots (68
for 12 mm on a Rhino, 99 on an XTL). With ImageMagick:

```bash
convert -size 300x68 -gravity center label:Hello -depth 8 hello.pgm
```

```bash
build/dymoprint --tape 12 hello.pgm
```

If the picture sits too near one edge, `--offset N` moves it N dots towards
the top of the text (negative for the other way). Once you know the right
number, tell me and it goes into the table.

A photograph shows the greyscale handling:

```bash
convert photo.jpg -resize x68 -colorspace Gray -depth 8 photo.pgm
```

```bash
build/dymoprint --tape 12 photo.pgm
```

## 5. Cutting and several labels

```bash
build/dymoprint --tape 12 hello.pgm hello.pgm
```

```bash
build/dymoprint --tape 12 --no-cut hello.pgm hello.pgm
```

- Rhino 6000+: the first should give two separately cut labels, the second
  one strip with a small mark between them. How the 6000+ decides a job is
  over is not known, so the driver pauses two seconds between labels; if the
  two come out as one strip, that pause is the thing to look at.
- Rhino 6000 and XTL 300 have no cutter the computer can use; both commands
  give one strip.
- XTL 500 should cut in the first case.

## 6. As a normal printer

See `IPP.md`.

## If something goes wrong

- The driver refuses to print because of what the printer reports, and you
  think the printer is fine: add `--force`, and send me the `--status`
  output. The meanings of the status bits are DYMO's and unproven.

- Nothing prints, Rhino: save a job to a file and look at it:

  ```bash
  build/dymoprint --model rhino6000plus --tape 12 --output job.bin --test-pattern
  ```

  ```bash
  build/dymodecode --family rhino < job.bin
  ```

  Then try sending it raw, which is known to work on an original 6000:
  `cat job.bin > /dev/usb/lp0`.
- About five seconds after plugging in, CUPS may probe the printer and
  disturb a job that is in progress. Wait ten seconds after plugging in.
- The printer is stuck or printing rubbish: switch it off and on. Every job
  starts with bytes that flush a half-finished line from the one before.
