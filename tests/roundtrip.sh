#!/bin/bash
# Round trip: pictures -> dymoprint --output -> dymodecode -> pictures.
#
# The two tools share no protocol code. dymodecode was written from
# docs/PROTOCOL.md alone. Where each dot should land is worked out a third
# time, here, from the tape tables and the orientation rules in PROTOCOL.md.
# Any difference, even of one dot, fails the test.
#
# Needs build/dymoprint and build/dymodecode (make builds both) and python3.
# Nothing here goes near a printer.
set -eu

top=$(cd "$(dirname "$0")/.." && pwd)
for tool in dymoprint dymodecode; do
	if [ ! -x "$top/build/$tool" ]; then
		echo "roundtrip: build/$tool is missing. Run make first." >&2
		exit 2
	fi
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

python3 - "$top/build/dymoprint" "$top/build/dymodecode" "$work" <<'EOF'
import os
import random
import re
import subprocess
import sys

dymoprint, dymodecode, work = sys.argv[1:4]
random.seed(20270101)

# ------------------------------------------------------------------------
# What PROTOCOL.md says about each printer.
#
# Tapes are name: (dots in a line as sent, first position of the printable
# band, positions in the band).
#
# Rhino 6000 and 6000+: "Where each tape sits on the head". A line is always
# the whole 128-dot head.
RHINO = {
	"6": (128, 42, 38), "9": (128, 36, 50), "12": (128, 27, 68),
	"19": (128, 7, 112), "24": (128, 0, 127),
}
# Rhino 6500: the paragraph after that table, "For the 6500".
RHINO6500 = {
	"6": (128, 41, 38), "9": (128, 39, 50), "12": (128, 32, 68),
	"19": (128, 2, 112), "24": (128, 0, 128),
}
# XTL 300: the table under "Geometry": line dots, then "picture occupies".
XTL300 = {
	"6": (71, 9, 56), "9": (104, 12, 91), "12": (142, 26, 99),
	"19": (224, 23, 182), "24": (256, 8, 241),
	"6hs": (71, 15, 45), "12hs": (142, 26, 99), "24hs": (256, 8, 241),
}
# XTL 500: the table after it, "The same for an XTL 500".
XTL500 = {
	"6": (71, 9, 56), "9": (104, 10, 91), "12": (142, 24, 99),
	"19": (224, 23, 182), "24": (284, 26, 241), "41": (484, 24, 443),
	"54": (632, 20, 593),
	"6hs": (71, 15, 45), "12hs": (142, 24, 99), "24hs": (284, 26, 241),
	"54hs": (632, 24, 586),
}
# Where the two 3-dot ticks of a Rhino chain mark start ("Chain mark ticks").
CHAIN = {"6": (46, 79), "9": (39, 84), "12": (32, 93), "19": (16, 109), "24": (1, 125)}

# name: (family, tapes, shortest label in lines, has a cut command, is told
# beforehand whether to cut when a job ends)
MODELS = {
	"rhino6000plus": ("rhino", RHINO, 125, False, True),
	"rhino6000": ("rhino", RHINO, 125, False, False),
	"rhino6500": ("rhino", RHINO6500, 105, True, False),
	"xtl300": ("xtl", XTL300, 0, False, False),
	"xtl500": ("xtl", XTL500, 0, True, False),
}

RHINO_MARGIN = 75      # blank lines at each end of a label
RHINO_TO_CUTTER = 55   # lines between the head and the blade
XTL_FEED = 600         # 1/100 mm, continuous tape
XTL_MARGIN = 152
# The feed is sent as 16 bits. This many blank lines is the most whose
# length, with the 6 mm on top, still fits; any more have to go as lines.
XTL_MOST_FOLDED = (65535 - XTL_FEED) * 300 // 2540

failures = 0
checks = 0


def fail(case, what):
	global failures
	failures += 1
	if failures <= 40:
		print("FAIL %s: %s" % (case, what), file=sys.stderr)


# ------------------------------------------------------------------------
# Test pictures. Each is a grid[line][across]: `lines` lines of `across`
# dots, in the order they are printed. How that becomes a file depends on
# whether it is sent as a label or as a page.

def make(kind, across, lines=None):
	def noise(n, m):
		return [[random.randint(0, 1) for _ in range(m)] for _ in range(n)]

	if kind == "random":
		return noise(lines or 40, across)
	if kind == "black":
		return [[1] * across for _ in range(lines or 9)]
	if kind == "one":
		return [[1] * across]
	if kind == "blank":
		return [[0] * across for _ in range(lines or 15)]
	if kind == "corners":
		# More blank lines in the middle than a Rhino's trailer, so a decoder
		# that takes any long gap for the end of a label is caught.
		grid = [[0] * across for _ in range(lines or 90)]
		for l in (0, -1):
			for a in (0, -1):
				grid[l][a] = 1
		return grid
	if kind == "gaps":
		# Blank lines at the start, inside and at the end, and a blank band
		# along the tape as well.
		grid = noise(60, across)
		for l in list(range(0, 5)) + list(range(20, 31)) + list(range(55, 60)):
			grid[l] = [0] * across
		for l in range(60):
			for a in range(across // 3, across // 3 + 9):
				if a < across:
					grid[l][a] = 0
		grid[5][0] = grid[54][across - 1] = 1
		return grid
	if kind.startswith("late"):
		# A long blank run before the first dot: "late7670" has 7670 lines
		# of it.
		return [[0] * across for _ in range(int(kind[4:]))] + noise(6, across)
	if kind == "narrow":
		# An odd number of dots narrower than the band: tests the centring.
		grid = noise(25, max(1, across - 7))
		grid[3] = [1] * len(grid[3])
		return grid
	if kind == "wide":
		# Wider than the band: the overhang must be dropped, not wrapped.
		grid = noise(25, across + 9)
		grid[3] = [1] * len(grid[3])
		return grid
	raise ValueError(kind)


def to_file_rows(grid, mode):
	# A page is the grid as it stands. A label is read with the end that came
	# out first on the left, so its columns are the lines. Which way up is
	# settled in expected(), not here.
	if mode == "page":
		return grid
	return [[grid[l][a] for l in range(len(grid))] for a in range(len(grid[0]))]


def write_pnm(path, rows, flavour):
	h, w = len(rows), len(rows[0])
	with open(path, "wb") as f:
		if flavour == "P4":
			f.write(b"P4\n%d %d\n" % (w, h))
			for row in rows:
				line = bytearray((w + 7) // 8)
				for x, v in enumerate(row):
					if v:
						line[x // 8] |= 0x80 >> (x % 8)
				f.write(line)
		elif flavour == "P5":
			f.write(b"P5\n# a comment\n%d %d\n255\n" % (w, h))
			for row in rows:
				f.write(bytes(0 if v else 255 for v in row))
		else:
			f.write(b"P1\n%d %d\n" % (w, h))
			for row in rows:
				f.write((" ".join(str(v) for v in row) + "\n").encode())


def read_pbm(path):
	with open(path, "rb") as f:
		data = f.read()
	m = re.match(rb"P4\s+(\d+)\s+(\d+)\s", data)
	if not m:
		raise ValueError("not a raw PBM: " + path)
	w, h = int(m.group(1)), int(m.group(2))
	stride = (w + 7) // 8
	body = data[m.end():]
	if len(body) != stride * h:
		raise ValueError("PBM has the wrong amount of data: " + path)
	return [[(body[y * stride + x // 8] >> (7 - x % 8)) & 1 for x in range(w)] for y in range(h)]


# ------------------------------------------------------------------------
# Where the dots should land.

def expected(rows, mode, family, tape, offset):
	"""The lines the printer should get, each a list of wire positions."""
	line_dots, first, count = tape
	# An XTL line is sent in whole bytes.
	width = line_dots if family == "rhino" else 8 * ((line_dots + 7) // 8)
	h, w = len(rows), len(rows[0])
	lines, size = (w, h) if mode == "label" else (h, w)
	# The picture is centred on the band. PROTOCOL.md does not say which side
	# gets the odd dot; this is the driver's choice (spare dot towards the
	# top of the text, division rounding towards zero).
	shift = int((count - size) / 2)

	out = [[0] * width for _ in range(lines)]
	for y in range(h):
		for x in range(w):
			if not rows[y][x]:
				continue
			# `up` counts dots from the bottom of the text. On a label that is
			# from the bottom row. A page is the label turned clockwise, so
			# there it is from the left.
			line, up = (x, h - 1 - y) if mode == "label" else (y, x)
			up += shift
			if not 0 <= up < count:
				continue   # off the band: dropped
			up += offset   # --offset moves towards the top of the text
			# Rhino: dot 0 is at the top of the text. XTL: pixel 0 is at the
			# bottom. (Both with the end that came out first on the left.)
			position = first + count - 1 - up if family == "rhino" else first + up
			if 0 <= position < line_dots:
				out[line][position] = 1
	return out


def crop(lines):
	"""Blank lines off both ends. Gives (top, inked lines, bottom)."""
	inked = [i for i, l in enumerate(lines) if any(l)]
	if not inked:
		return len(lines), [], 0
	return inked[0], lines[inked[0]:inked[-1] + 1], len(lines) - 1 - inked[-1]


def expect_job(model, tape_name, grids, mode, cut, offset):
	"""For each label: (inked lines, leader, trailer, ending as a regex)."""
	family, tapes, shortest, cutter, cut_mode = MODELS[model]
	tape = tapes[tape_name]
	# A printer that cuts when a job ends gets each label as a job of its own.
	job_each = cut_mode and cut
	want = []
	for i, grid in enumerate(grids):
		lines = expected(to_file_rows(grid, mode), mode, family, tape, offset)
		top, inked, bottom = crop(lines)
		last = i == len(grids) - 1

		if family == "rhino":
			cuts = cutter and cut
			# After a cut 55 lines of blank tape are already past the head, so
			# the leader is that much shorter. After a chain mark it is whole.
			leader = RHINO_MARGIN - RHINO_TO_CUTTER if i == 0 or cuts or job_each else RHINO_MARGIN
			trailer = RHINO_MARGIN
			if last or cuts or job_each:
				trailer += max(0, shortest - (leader + len(lines) + RHINO_MARGIN)) + RHINO_TO_CUTTER
				ending = "end cut" if cuts else "end of data" if last else "end of job"
			else:
				ending = "end chain mark %d %d" % CHAIN[tape_name]
			leader, trailer = leader + top, trailer + bottom
			if not inked:
				leader, trailer = leader + trailer, 0
			ending = re.escape(ending)
		else:
			if cutter and (cut or last):
				ending = "end cut"
			elif last:
				ending = "end plain"
			else:
				ending = "end separator"
			if inked:
				# Blank lines at the top go into the feed, in 1/100 mm at 300
				# lines to the inch, as far as it will hold them. Rounding
				# either way is accepted, but not past 16 bits.
				folded = min(top, XTL_MOST_FOLDED)
				feed = XTL_FEED + folded * 2540 / 300
				ending += ", feed (%d|%d), margin %d" % (int(feed), min(int(feed) + 1, 65535), XTL_MARGIN)
				leader, trailer = top - folded, bottom
			else:
				ending += ", feed none, margin none"
				leader, trailer = top, 0
		want.append((inked, leader, trailer, ending))
	return want


# ------------------------------------------------------------------------
# Running the tools.

serial = 0


def encode(case, model, tape_name, grids, mode, cut, offset):
	global serial
	flavours = ["P4", "P5", "P1"]
	names = []
	for grid in grids:
		serial += 1
		name = os.path.join(work, "in-%d.pnm" % serial)
		write_pnm(name, to_file_rows(grid, mode), flavours[serial % 3])
		names.append(name)

	job = os.path.join(work, "job.bin")
	command = [dymoprint, "--output", job, "--model", model, "--tape", tape_name]
	if mode == "page":
		command.append("--page")
	if not cut:
		command.append("--no-cut")
	if offset:
		command += ["--offset", str(offset)]
	# Pure black and white comes through both conversions unchanged.
	if serial % 2:
		command.append("--threshold")
	done = subprocess.run(command + names, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
	for name in names:
		os.remove(name)
	if done.returncode != 0:
		fail(case, "dymoprint failed: " + done.stderr.decode(errors="replace").strip())
		return None
	with open(job, "rb") as f:
		return f.read()


def refused(case, arguments):
	"""dymoprint must turn these arguments down, say why, and write nothing."""
	global checks
	checks += 1
	job = os.path.join(work, "refused.bin")
	done = subprocess.run([dymoprint, "--output", job] + arguments, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
	if done.returncode == 0:
		fail(case, "dymoprint accepted it")
	elif b"dymoprint:" not in done.stderr:
		fail(case, "dymoprint stopped without saying why")
	if os.path.exists(job):
		if os.path.getsize(job):
			fail(case, "dymoprint wrote %d bytes of a job it refused" % os.path.getsize(job))
		os.remove(job)


SUMMARY = re.compile(r"^label (\d+): width (\d+), lines (\d+), leader (\d+), trailer (\d+), (.*)$", re.M)


def decode(family, job, quiet=True):
	"""Gives (exit status, stderr, [(summary fields, picture)])."""
	for name in os.listdir(work):
		if name.startswith("out-"):
			os.remove(os.path.join(work, name))
	command = [dymodecode, "--family", family, "--prefix", os.path.join(work, "out")]
	if quiet:
		command.append("--quiet")
	done = subprocess.run(command, input=job, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
	text = done.stderr.decode(errors="replace")
	labels = []
	if done.returncode == 0:
		for m in SUMMARY.finditer(text):
			labels.append((m.groups(), read_pbm(os.path.join(work, "out-%s.pbm" % m.group(1)))))
	return done.returncode, text, labels


def compare(case, family, tape, want, status, text, labels):
	global checks
	checks += 1
	if status != 0:
		fail(case, "dymodecode refused the job: " + text.strip().splitlines()[-1])
		return
	if len(labels) != len(want):
		fail(case, "%d labels decoded, %d sent" % (len(labels), len(want)))
		return

	line_dots = tape[0]
	width = line_dots if family == "rhino" else 8 * ((line_dots + 7) // 8)
	stated = False
	for n, ((fields, got), (inked, leader, trailer, ending)) in enumerate(zip(labels, want), 1):
		where = "%s, label %d" % (case, n)
		# An XTL job states its width with its first line that has dots in
		# it, so wholly blank labels before that have no width to report.
		stated = stated or bool(inked)
		if int(fields[1]) != (width if family == "rhino" or stated else 0):
			fail(where, "width %s, expected %d" % (fields[1], width))
		if int(fields[2]) != len(got):
			fail(where, "summary says %s lines, picture has %d" % (fields[2], len(got)))
		if int(fields[3]) != leader:
			fail(where, "leader %s lines, expected %d" % (fields[3], leader))
		if int(fields[4]) != trailer:
			fail(where, "trailer %s lines, expected %d" % (fields[4], trailer))
		if not re.fullmatch(ending, fields[5]):
			fail(where, "ending '%s', expected '%s'" % (fields[5], ending))

		if len(got) != len(inked):
			fail(where, "%d lines with the blank ends off, expected %d" % (len(got), len(inked)))
			continue
		for y, (g, e) in enumerate(zip(got, inked)):
			if g != e:
				wrong = [x for x in range(min(len(g), len(e))) if g[x] != e[x]]
				fail(where, "line %d differs at positions %s (%d dots got, %d expected)" % (y, wrong[:8], sum(g), sum(e)))
				break


def check_cut_mode(case, model, cut, job, text):
	"""A 6000+ job file starts by setting the cutter mode, once. No other does."""
	global checks
	checks += 1
	cut_mode = MODELS[model][4]
	start = (b"\x1bp" + (b"0" if cut else b"1") if cut_mode else b"") + bytes(16) + b"\x1b"
	if not job.startswith(start):
		fail(case, "job starts %s, expected %s" % (job[:len(start)].hex(), start.hex()))
	modes = re.findall(r"^cutter mode: (.*)$", text, re.M)
	expect = [] if not cut_mode else ["cut"] if cut else ["chain marks"]
	if modes != expect:
		fail(case, "cutter modes set: %s, expected %s" % (modes, expect))


def round_trip(model, tape_name, kinds, mode, cut=True, offset=0):
	family, tapes = MODELS[model][:2]
	tape = tapes[tape_name]
	case = "%s tape %s %s %s%s%s" % (model, tape_name, "+".join(kinds), mode, "" if cut else " no-cut", " offset %d" % offset if offset else "")
	grids = [make(kind, tape[2]) for kind in kinds]
	job = encode(case, model, tape_name, grids, mode, cut, offset)
	if job is None:
		return None
	want = expect_job(model, tape_name, grids, mode, cut, offset)
	status, text, labels = decode(family, job)
	compare(case, family, tape, want, status, text, labels)
	if family == "rhino" and status == 0:
		check_cut_mode(case, model, cut, job, text)
	return job, want, case


# ------------------------------------------------------------------------
# The decoder must refuse a job that is not a proper one.

def must_refuse(case, family, job):
	global checks
	checks += 1
	status, text, _ = decode(family, job)
	if status == 0:
		fail(case, "dymodecode accepted a damaged job")
	elif "dymodecode:" not in text:
		fail(case, "dymodecode stopped without saying why")


def frames(payloads, frame_type=0x11):
	out = b""
	for p in payloads:
		out += b"\xc3" + (len(p) + 7).to_bytes(4, "big") + b"\x60" + bytes([frame_type]) + p
	return out


def deframe(job):
	"""The print stream from a job of nothing but print-data frames."""
	stream, at = b"", 0
	while at < len(job):
		length = int.from_bytes(job[at + 1:at + 5], "big")
		stream += job[at + 7:at + length]
		at += length
	return stream


def damage_rhino(job):
	first_line = job.index(b"\x1b\x44", job.index(b"\x1b\x42"))   # ESC D n, SYN, data
	must_refuse("rhino, cut short inside a line", "rhino", job[:first_line + 5])
	must_refuse("rhino, cut short inside a command", "rhino", job[:first_line + 2])
	must_refuse("rhino, cut short after ESC", "rhino", job[:first_line + 1])
	must_refuse("rhino, unknown command ESC Q", "rhino", job[:16] + b"\x1bQ" + job[16:])
	must_refuse("rhino, stray byte where a command should be", "rhino", job[:16] + b"\x55" + job[16:])
	must_refuse("rhino, 17 bytes per line", "rhino", job[:16] + b"\x1b\x44\x11" + job[16:])
	must_refuse("rhino, dot tab off the head", "rhino", job[:16] + b"\x1b\x42\x10" + job[16:])
	must_refuse("rhino, line runs off the head", "rhino", job[:16] + b"\x1b\x42\x0f\x1b\x44\x02\x16\x01\x01" + job[16:])
	must_refuse("rhino, line before ESC D", "rhino", job[:16] + b"\x16" + job[16:])
	must_refuse("rhino, preamble one byte short", "rhino", job[1:])
	must_refuse("rhino, bad cutter mode", "rhino", job[:16] + b"\x1bp\x32" + job[16:])
	must_refuse("rhino, nothing at all", "rhino", b"")


def damage_xtl(job):
	stream = deframe(job)
	line = stream.index(b"\x01\x0a")   # 01 0A n 01 01 data
	must_refuse("xtl, frame length too long", "xtl", job[:1] + (len(job) + 1).to_bytes(4, "big") + job[5:])
	must_refuse("xtl, frame length less than a header", "xtl", job[:1] + (3).to_bytes(4, "big") + job[5:])
	must_refuse("xtl, frame cut short", "xtl", job[:-1])
	must_refuse("xtl, header cut short", "xtl", job + b"\xc3\x00\x00")
	must_refuse("xtl, no C3", "xtl", b"\x00" + job)
	must_refuse("xtl, header byte not 60", "xtl", job[:5] + b"\x61" + job[6:])
	must_refuse("xtl, unknown frame type", "xtl", job[:6] + b"\x12" + job[7:])
	must_refuse("xtl, unknown request", "xtl", frames([b"\x01\x81"], 0x10) + job)
	must_refuse("xtl, unknown command", "xtl", frames([stream[:2] + b"\x01\x55" + stream[2:]]))
	must_refuse("xtl, command not starting 01", "xtl", frames([stream[:2] + b"\x02\x02" + stream[2:]]))
	must_refuse("xtl, stream cut short inside a line", "xtl", frames([stream[:line + 6]]))
	must_refuse("xtl, stream cut short inside a command", "xtl", frames([stream[:5]]))
	must_refuse("xtl, no end of job", "xtl", frames([stream[:-2]]))
	must_refuse("xtl, no start of job", "xtl", frames([stream[2:]]))
	must_refuse("xtl, line wider than the line width", "xtl", frames([stream[:line] + b"\x01\x0b\xf0" + stream[line:]]))
	must_refuse("xtl, line before the width is known", "xtl", frames([b"\x01\x1e\x01\x0a\x01\x01\x01\xff\x01\x02\x01\x1f"]))
	must_refuse("xtl, nothing at all", "xtl", b"")


# ------------------------------------------------------------------------

SINGLES = ["random", "black", "one", "corners", "gaps", "narrow", "wide", "blank"]

for model, (family, tapes, _, _, _) in MODELS.items():
	for tape_name in tapes:
		for kind in SINGLES:
			round_trip(model, tape_name, [kind], "label")
			round_trip(model, tape_name, [kind], "page")
		round_trip(model, tape_name, ["random"], "label", offset=-4)
		round_trip(model, tape_name, ["random"], "page", offset=5)
		round_trip(model, tape_name, ["wide"], "label", cut=False, offset=3)
		for cut in (True, False):
			round_trip(model, tape_name, ["random", "black", "gaps", "corners"], "label", cut=cut)
			round_trip(model, tape_name, ["narrow", "wide", "one", "black"], "page", cut=cut, offset=2)
			round_trip(model, tape_name, ["random", "blank", "black"], "label", cut=cut)
			round_trip(model, tape_name, ["blank", "random"], "page", cut=cut)

# The same jobs again, with things a capture off the wire would have and a
# file from dymoprint does not.
sent = round_trip("rhino6000", "12", ["random", "gaps", "black"], "label", cut=False)
if sent:
	job, want, case = sent
	tape = RHINO["12"]
	status_request = b"\x1b\x41"
	# Status requests, and the 6000+'s cutter mode, in between commands.
	at = job.index(b"\x1b\x42")
	spliced = b"\x1b\x58\x1b\x70\x31" + job[:16] + status_request + job[16:at] + status_request + job[at:] + b"\x1b\x56"
	compare(case + ", with status requests", "rhino", tape, want, *decode("rhino", spliced, quiet=False))
	# A host that can hear the printer sends a preamble on its own before
	# its first request, and that may be followed at once by the job's.
	compare(case + ", with a preamble before it", "rhino", tape, want, *decode("rhino", bytes(16) + job))
	must_refuse("rhino, a preamble and a half", "rhino", bytes(8) + job)
	# DYMO's software sets a 6000+'s cutter mode before every job, not only
	# the first.
	single = round_trip("rhino6000plus", "12", ["random"], "label")
	if single:
		# The first job ends where the next one's preamble starts.
		inked, leader, trailer, _ = single[1][0]
		both = [(inked, leader, trailer, "end of job"), single[1][0]]
		status, text, labels = decode("rhino", single[0] * 2)
		compare("rhino6000plus, two jobs each with its cutter mode", "rhino", tape, both, status, text, labels)
		if re.findall(r"^cutter mode: (.*)$", text, re.M) != ["cut", "cut"]:
			fail("rhino6000plus, two jobs each with its cutter mode", "the decoder did not report both modes")
	damage_rhino(job)

# More blank lines before the first dot than an XTL's feed command can hold,
# and just as many as it can.
for kind in ("late%d" % XTL_MOST_FOLDED, "late%d" % (XTL_MOST_FOLDED + 1), "late9000"):
	round_trip("xtl300", "12", [kind], "page")
	round_trip("xtl500", "54", ["blank", kind, "random"], "page", cut=False)
round_trip("xtl300", "6hs", ["late9000"], "label")
round_trip("rhino6000plus", "9", ["random", "late9000"], "label")

# The test pattern covers the whole line, not only the part over the tape:
# its first line is solid from one end to the other.
for model, tape_name in (("rhino6000plus", "6"), ("rhino6500", "12"), ("xtl300", "24"), ("xtl500", "9")):
	case = "%s tape %s test pattern" % (model, tape_name)
	family, tapes = MODELS[model][:2]
	checks += 1
	done = subprocess.run([dymoprint, "--output", os.path.join(work, "job.bin"), "--model", model, "--tape", tape_name, "--test-pattern"],
	                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
	if done.returncode != 0:
		fail(case, "dymoprint failed: " + done.stderr.decode(errors="replace").strip())
		continue
	with open(os.path.join(work, "job.bin"), "rb") as f:
		status, text, labels = decode(family, f.read())
	if status != 0 or len(labels) != 1:
		fail(case, "dymodecode made %d labels of it: %s" % (len(labels), text.strip().splitlines()[-1]))
	elif [x for x, v in enumerate(labels[0][1][0]) if v] != list(range(tapes[tape_name][0])):
		fail(case, "the first line is not solid across all %d dots" % tapes[tape_name][0])

# What dymoprint must turn down. Each has a neighbour that is accepted, so
# that a refusal is known to be for the reason meant.
picture_file = os.path.join(work, "one.pbm")
write_pnm(picture_file, [[1]], "P4")
basic = ["--model", "xtl300", "--tape", "12"]
for offset in ("-1024", "1024", "0"):
	checks += 1
	done = subprocess.run([dymoprint, "--output", os.path.join(work, "job.bin")] + basic + ["--offset", offset, picture_file],
	                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
	if done.returncode != 0:
		fail("dymoprint --offset " + offset, "refused: " + done.stderr.decode(errors="replace").strip())
for offset in ("-1025", "1025", "3x", "", "1e2", "99999999999999999999"):
	refused("dymoprint --offset '%s'" % offset, basic + ["--offset", offset, picture_file])
refused("dymoprint --offset with no value", basic + [picture_file, "--offset"])
refused("dymoprint --test-pattern with a picture", basic + ["--test-pattern", picture_file])
refused("dymoprint --test-pattern with --offset", basic + ["--test-pattern", "--offset", "3"])
refused("dymoprint -x", basic + ["-x", picture_file])
refused("dymoprint -no-cut", basic + ["-no-cut", picture_file])
refused("dymoprint --nonsense", basic + ["--nonsense", picture_file])
refused("dymoprint --colour 13", ["--model", "rhino6000", "--colour", "13", picture_file])
refused("dymoprint --status with --output", basic + ["--status"])
refused("dymoprint with an unknown model", ["--model", "rhino9000", picture_file])
refused("dymoprint with a tape the model does not take", ["--model", "xtl300", "--tape", "54", picture_file])
refused("dymoprint with no model", [picture_file])
refused("dymoprint with a picture that is not there", basic + [os.path.join(work, "missing.pbm")])
os.remove(picture_file)

sent = round_trip("xtl500", "54", ["random", "gaps", "black"], "label", cut=False)
if sent:
	job, want, case = sent
	tape = XTL500["54"]
	stream = deframe(job)
	if len(job) - len(stream) < 14:
		fail(case, "expected a job long enough to need more than one frame")
	# Cut the stream into frames too small to hold a whole command, with
	# requests in between.
	for size in (1, 3, 7, 1000):
		pieces = [stream[i:i + size] for i in range(0, len(stream), size)]
		status_frame = frames([b"\x01\x80"], 0x10)
		reframed = status_frame + frames(pieces[:5]) + frames([b"\x01\x47"], 0x10) + frames(pieces[5:]) + frames([b"\x01\x39"], 0x07)
		compare("%s, in frames of %d" % (case, size), "xtl", tape, want, *decode("xtl", reframed, quiet=size != 1000))
	# An empty frame is odd but not wrong.
	compare(case + ", with an empty frame", "xtl", tape, want, *decode("xtl", frames([b"", stream])))
	damage_xtl(frames([stream]))

if failures:
	print("roundtrip: %d failures in %d checks" % (failures, checks), file=sys.stderr)
	sys.exit(1)
print("roundtrip: all %d checks passed" % checks)
EOF
