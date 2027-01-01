# Trying the driver on a real printer

Nothing here has been run on a printer yet. The protocol was read out of
DYMO's Windows driver (see `PROTOCOL.md`), so the bytes are probably right,
but where the picture lands on the tape and which way up it is are educated
guesses. The steps below settle those, cheapest first. Please write down
what each one does.

Build with g++ 13 or newer (`make CXX=g++-13` if `g++` is older):

```bash
make
```

## 1. Which printer is it?

Plug it in, switch it on, wait ten seconds (CUPS may probe it), and run:

```bash
lsusb -d 0922:
```

```bash
cat /sys/class/usbmisc/lp*/device/ieee1284_id
```

| `lsusb` shows | It is | Use |
| --- | --- | --- |
| `0922:0016` | a Rhino 6000 or 6000+ | `-m rhino6000plus` (the default) or `-m rhino6000` |
| `0922:0024` | an XTL 300 | `-m xtl300` |
| `0922:0025` | an XTL 500 | not covered yet |
| `0922:1001` or similar, and a disk appears | a LabelManager | not covered |

Please keep the `ieee1284_id` line. Nobody has published one for a 6000+ or
an XTL.

The commands below assume the printer is `/dev/usb/lp0` (`-d` says
otherwise). If it cannot be opened, you are not in the `lp` group: use `sudo`.

## 2. Does it answer?

```bash
./dymoprint -s
```

This sends only status requests and prints the reply bytes. Expected:

- Rhino: a status byte of `40` with a cassette in. A 6000+ should also give
  eight bytes of extended status; an original 6000 probably will not, which
  is how to tell them apart.
- XTL (`-m xtl300`): a 17-byte status reply, and the part number printed on
  the cartridge.

Try it with the cassette out and with the lid open too. If there is no
answer at all, note that and carry on: printing does not depend on it.

## 3. The ruler

```bash
./dymoprint -t 12 -p
```

Give the width of the tape that is loaded: `6`, `9`, `12`, `19` or `24`. A
Rhino 6000+ should cut the label off by itself; on the others press the
cutter.

It prints about 1.5 cm: a solid bar, a ruler of ticks across the whole print
head with numbers, and another bar. Ticks are every 8 dots, longer every 16
and 32. The numbers are positions in the line of dots.

What to look at:

1. **Anything at all?** If nothing moves, run `./dymoprint -s` again and note
   what it says.
2. **Can you read the numbers?** Hold the label with the end that came out
   first on the left. The digits should be upright and not mirrored.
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
   | 6 mm heat-shrink (`-t 6hs`) | as 6 mm | 15 to 59 of 71 |

4. **Blank tape at each end.** Roughly how many millimetres before the first
   bar and after the last.

## 4. A real picture

The picture's height should be the tape's printable dots (68 for 12 mm on a
Rhino, 99 on an XTL). With ImageMagick:

```bash
convert -size 300x68 -gravity center label:Hello -depth 8 hello.pgm
```

```bash
./dymoprint -t 12 hello.pgm
```

A photograph shows the greyscale handling:

```bash
convert photo.jpg -resize x68 -colorspace Gray -depth 8 photo.pgm
```

## If something goes wrong

- To see the bytes without a printer, name a file as the device:
  `./dymoprint -t 12 -p -d job.bin`, then `xxd job.bin`.
- The printer is stuck or printing rubbish: switch it off and on.
