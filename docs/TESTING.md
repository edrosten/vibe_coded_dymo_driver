# Trying the driver on a real printer

Nothing here has been run on a printer yet. The protocol was read out of
DYMO's Windows driver (see `PROTOCOL.md`), so the bytes are probably right,
but where the picture lands on the tape and which way up it is are educated
guesses. Please write down what each step does.

Build with g++ 13 or newer (`make CXX=g++-13` if `g++` is older) and cxxopts
(`apt install libcxxopts-dev`):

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

## 2. Print something

Give `-t` the width of the tape that is loaded: `6`, `9`, `12`, `19` or `24`
(`6hs` for 6 mm heat-shrink tube on an XTL). The picture's height should be
the tape's printable dots, from the table below. With ImageMagick, for 12 mm
tape on a Rhino:

```bash
convert -size 300x68 -gravity center label:Hello -depth 8 hello.pgm
```

```bash
./dymoprint -t 12 hello.pgm > /dev/usb/lp0
```

If the device cannot be opened, you are not in the `lp` group: run the shell
as root, or `./dymoprint -t 12 hello.pgm | sudo tee /dev/usb/lp0 > /dev/null`.

A Rhino 6000+ should cut the label off by itself; on the others press the
cutter.

What to note:

1. **Anything at all?**
2. **Which way up?** Hold the label with the end that came out first on the
   left. The text should be upright and not mirrored.
3. **Is it centred, and is any of it cut off?** The driver expects this many
   dots across each tape:

   | Tape | Rhino | XTL 300 |
   | --- | --- | --- |
   | 6 mm | 38 | 56 |
   | 9 mm | 50 | 91 |
   | 12 mm | 68 | 99 |
   | 19 mm | 112 | 182 |
   | 24 mm | 127 | 241 |
   | 6 mm heat-shrink | as 6 mm | 45 |

4. **Blank tape at each end.** Roughly how many millimetres.

A photograph shows the greyscale handling:

```bash
convert photo.jpg -resize x68 -colorspace Gray -depth 8 photo.pgm
```

## If something goes wrong

- To see the bytes without a printer: `./dymoprint -t 12 hello.pgm | xxd`.
- The printer is stuck or printing rubbish: switch it off and on.
