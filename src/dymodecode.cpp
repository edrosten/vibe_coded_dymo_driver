// dymodecode: turn a DYMO Rhino or XTL print job back into pictures.
//
// Reads the bytes a host sends to the printer (as dymoprint --output writes
// them, or as captured off the wire), says what every command is, and writes
// each label as a PBM file.
//
// This is a check on the encoder in dymo.hpp, so it shares no code with it.
// Everything here was written from docs/PROTOCOL.md alone. Like that
// document, it has never been compared with a real printer.
//
// In the pictures each row is one line of dots across the tape, in the order
// the lines are printed, and each column is a position as it goes down the
// wire: head dot 0..127 on a Rhino, pixel 0.. on an XTL. Blank lines before
// the first line with a dot in it and after the last one are not in the
// picture. They are counted and reported.
#include "picture.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

using picture::Dots;
using std::cerr;
using std::endl;
using std::string;
using std::vector;
using Bytes = vector<unsigned char>;

static const char* usage = R"(usage: dymodecode --family rhino|xtl [options] [job.bin]

  --family NAME     which protocol the job is in (needed)
  --prefix NAME     labels are written to NAME-1.pbm, NAME-2.pbm ... (default: label)
  --quiet           do not list every command, only a summary of each label

Reads standard input if no file is named. Each label gets one line on
standard error:
  label 1: width 128, lines 40, leader 20, trailer 130, end of data
and a Rhino job that sets the cutter mode gets "cutter mode: cut" or
"cutter mode: chain marks" before the labels it applies to.
Stops with an error at the first byte that is not a proper job.
)";

static bool quiet = false;

////////////////////////////////////////////////////////////////////////////////
//
// Saying what is going on
//

static string hex(unsigned value, int digits = 2) {
	static const char* digit = "0123456789ABCDEF";
	string s;
	for(int i = digits - 1; i >= 0; i--)
		s += digit[(value >> (4 * i)) & 15];
	return s;
}

static string hex(const Bytes& data, size_t from, size_t count) {
	string s;
	for(size_t i = from; i < from + count && i < data.size(); i++)
		s += (s.empty() ? "" : " ") + hex(data[i]);
	return s;
}

// One line of the listing: where, the bytes, what they mean.
static void trace(size_t at, const string& bytes, const string& meaning) {
	if(quiet)
		return;
	string padded = bytes;
	if(padded.size() < 20)
		padded.resize(20, ' ');
	cerr << hex(static_cast<unsigned>(at), 6) << "  " << padded << "  " << meaning << endl;
}

[[noreturn]] static void fail(size_t at, const string& what) {
	throw std::runtime_error("at byte 0x" + hex(static_cast<unsigned>(at), 6) + ": " + what);
}

// Stop unless `count` more bytes are there.
static void need(const Bytes& data, size_t at, size_t count, const string& what) {
	if(at + count > data.size())
		fail(at, "the data stops in the middle of " + what + " (" + std::to_string(count) + " bytes wanted, " +
		             std::to_string(data.size() - at) + " left)");
}

static string mm(std::uint32_t hundredths) {
	const string cents = std::to_string(hundredths % 100);
	return std::to_string(hundredths / 100) + "." + (cents.size() < 2 ? "0" : "") + cents + " mm";
}

////////////////////////////////////////////////////////////////////////////////
//
// A label being put together
//

struct Label {
	vector<vector<unsigned char>> lines;   // from the first line with a dot in it
	int leader = 0;                        // blank lines before that one
	int blank = 0;                         // blank lines since the last line with a dot in it
	bool open = false;                     // anything at all has been sent for it
};

static void add_blank(Label& label, int count = 1) {
	label.open = true;
	if(label.lines.empty())
		label.leader += count;
	else
		label.blank += count;
}

static void add_line(Label& label, const vector<unsigned char>& dots) {
	if(std::all_of(dots.begin(), dots.end(), [](unsigned char d) { return d == 0; })) {
		add_blank(label);
		return;
	}
	label.open = true;
	// Blank lines turn out to be inside the picture once a line with dots
	// follows them.
	label.lines.insert(label.lines.end(), label.blank, vector<unsigned char>(dots.size(), 0));
	label.blank = 0;
	label.lines.push_back(dots);
}

// How many blank lines came straight before this point.
static int blank_run(const Label& label) {
	return label.lines.empty() ? label.leader : label.blank;
}

struct Output {
	string prefix = "label";
	int count = 0;
};

// Write the label's picture and its summary line, and start a new one.
static void finish(Label& label, int width, const string& ending, Output& output) {
	Dots dots(width, static_cast<int>(label.lines.size()));
	for(int y = 0; y < dots.height; y++)
		for(int x = 0; x < width && x < static_cast<int>(label.lines[y].size()); x++)
			dots.at(x, y) = label.lines[y][x];

	output.count++;
	const string name = output.prefix + "-" + std::to_string(output.count) + ".pbm";
	std::ofstream file(name, std::ios::binary);
	picture::write_pbm(file, dots);
	file.close();
	if(!file)
		throw std::runtime_error("cannot write " + name);

	cerr << "label " << output.count << ": width " << width << ", lines " << dots.height << ", leader " << label.leader << ", trailer "
	     << label.blank << ", " << ending << endl;
	label = Label();
}

////////////////////////////////////////////////////////////////////////////////
//
// Rhino: 16 zero bytes, then ESC commands and SYN-prefixed lines
//

constexpr unsigned char ESC = 0x1b;
constexpr unsigned char SYN = 0x16;
constexpr int rhino_dots = 128;
constexpr int rhino_bytes = rhino_dots / 8;
constexpr int rhino_preamble = 16;
constexpr int rhino_margin = 75;   // blank lines the driver leaves at each end of a label

// Dot d is bit d % 8 of byte d / 8, least significant bit first.
static vector<unsigned char> rhino_unpack(const Bytes& data, size_t at, int tab, int count) {
	vector<unsigned char> dots(rhino_dots, 0);
	for(int i = 0; i < count; i++)
		for(int bit = 0; bit < 8; bit++)
			dots[(tab + i) * 8 + bit] = (data[at + i] >> bit) & 1;
	return dots;
}

// The starts of each unbroken run of dots, with the length of each.
static vector<std::pair<int, int>> runs(const vector<unsigned char>& dots) {
	vector<std::pair<int, int>> found;
	for(int d = 0; d < static_cast<int>(dots.size()); d++) {
		if(!dots[d])
			continue;
		if(d > 0 && dots[d - 1])
			found.back().second++;
		else
			found.push_back({d, 1});
	}
	return found;
}

// A chain mark is a full line, sent whole, with a tick of three dots near
// each edge of the tape. Nothing else tells it from a line of the picture,
// so it is also required to come after a whole trailer of blank lines. A
// picture with that much blank in it and then exactly two such ticks would
// fool this, and would fool a person looking at the tape as well.
static bool is_chain_mark(const vector<unsigned char>& dots, int tab, int count, const Label& label) {
	const auto ticks = runs(dots);
	return tab == 0 && count == rhino_bytes && ticks.size() == 2 && ticks[0].second == 3 && ticks[1].second == 3 &&
	       blank_run(label) >= rhino_margin;
}

// A reply is expected from the printer after some commands. It is not in
// the data, which is only what the host sent.
static bool rhino_simple_command(unsigned char c, string& meaning) {
	switch(c) {
	case 'A': meaning = "status request (printer answers 1 byte)"; return true;
	case 'X': meaning = "extended status request (printer answers 8 bytes)"; return true;
	case 'V': meaning = "version request"; return true;
	case 'L': meaning = "lock (printer answers 1 byte)"; return true;
	case 'U': meaning = "unlock (printer answers 1 byte)"; return true;
	case 'P': meaning = "ESC P, which the language monitor knows and nothing sends"; return true;
	}
	return false;
}

static void decode_rhino(const Bytes& data, Output& output) {
	Label label;
	int tab = 0;          // where a line's data starts, in bytes
	int per_line = -1;    // data bytes after each SYN. Not known until ESC D says
	size_t at = 0;

	const auto end_label = [&](const string& ending) {
		if(label.open)
			finish(label, rhino_dots, ending, output);
	};

	if(data.empty())
		fail(0, "no data");
	// A 6000+ is told its cutter mode, and any printer may be asked how it
	// is, before the preamble. Anything that prints must come after one.
	bool in_job = false;
	const auto printing = [&](size_t where) {
		if(!in_job)
			cerr << "warning: at byte 0x" << hex(static_cast<unsigned>(where), 6) << " the job starts without the " << rhino_preamble
			     << " zero bytes of a preamble" << endl;
		in_job = true;
	};

	while(at < data.size()) {
		const unsigned char b = data[at];

		if(b == 0) {
			// Only ever seen as the preamble that starts a job. A second one
			// means a second job, and on a 6000+ the end of a job is what
			// makes it cut.
			size_t zeros = 0;
			while(at + zeros < data.size() && data[at + zeros] == 0)
				zeros++;
			// A host that can hear the printer sends a preamble on its own
			// before its first request, so two can come together.
			if(zeros % rhino_preamble != 0)
				fail(at, std::to_string(zeros) + " zero bytes where a command should be (a preamble is exactly " +
				             std::to_string(rhino_preamble) + ")");
			end_label("end of job");
			trace(at, "00 x" + std::to_string(zeros), "preamble: start of a job");
			in_job = true;
			at += zeros;
			tab = 0;
			per_line = -1;
		}
		else if(b == SYN) {
			printing(at);
			if(per_line < 0)
				fail(at, "a line (SYN) before any ESC D has said how many bytes it has");
			if(per_line == 0) {
				size_t feeds = 0;
				while(at + feeds < data.size() && data[at + feeds] == SYN)
					feeds++;
				trace(at, "16 x" + std::to_string(feeds), "feed " + std::to_string(feeds) + " blank lines");
				add_blank(label, static_cast<int>(feeds));
				at += feeds;
				continue;
			}
			if(tab + per_line > rhino_bytes)
				fail(at, "a line of " + std::to_string(per_line) + " bytes at tab " + std::to_string(tab) + " runs off the end of the " +
				             std::to_string(rhino_bytes) + "-byte head");
			need(data, at + 1, per_line, "a line");

			const auto dots = rhino_unpack(data, at + 1, tab, per_line);
			const auto ticks = runs(dots);
			if(is_chain_mark(dots, tab, per_line, label)) {
				const string where = std::to_string(ticks[0].first) + " " + std::to_string(ticks[1].first);
				trace(at, "16 " + hex(data, at + 1, per_line), "chain mark: ticks of 3 dots starting at dots " + where);
				end_label("end chain mark " + where);
			}
			else {
				string meaning = "line: blank, but sent as data";
				if(!ticks.empty())
					meaning = "line: dots " + std::to_string(ticks.front().first) + ".." +
					          std::to_string(ticks.back().first + ticks.back().second - 1);
				trace(at, "16 " + hex(data, at + 1, per_line), meaning);
				add_line(label, dots);
			}
			at += 1 + per_line;
		}
		else if(b == ESC) {
			need(data, at, 2, "a command");
			const unsigned char c = data[at + 1];
			string meaning;

			if(rhino_simple_command(c, meaning)) {
				trace(at, hex(data, at, 2), meaning);
				at += 2;
			}
			else if(c == 'E') {
				printing(at);
				trace(at, hex(data, at, 2), "cut");
				end_label("end cut");
				at += 2;
			}
			else if(c == 'B' || c == 'C' || c == 'D' || c == 'p') {
				need(data, at, 3, string("ESC ") + static_cast<char>(c));
				const int n = data[at + 2];
				if(c != 'p')
					printing(at);
				if(c == 'B') {
					if(n >= rhino_bytes)
						fail(at, "dot tab " + std::to_string(n) + " is past the end of the " + std::to_string(rhino_bytes) + "-byte head");
					tab = n;
					meaning = "dot tab: lines start at byte " + std::to_string(n) + " (dot " + std::to_string(8 * n) + ")";
				}
				else if(c == 'C') {
					if(n > 12)
						fail(at, "tape colour " + std::to_string(n) + " is not one of 0..12");
					meaning = "tape colour " + std::to_string(n);
				}
				else if(c == 'D') {
					if(n > rhino_bytes)
						fail(at, std::to_string(n) + " bytes per line is more than the " + std::to_string(rhino_bytes) + "-byte head");
					per_line = n;
					meaning = n == 0 ? "bytes per line 0: each SYN is a blank line" : "bytes per line " + std::to_string(n);
				}
				else {
					if(n != '0' && n != '1')
						fail(at, "cutter mode " + hex(n) + " is neither 30 (cut) nor 31 (chain marks)");
					meaning = n == '0' ? "cutter mode: cut at the end of the job" : "cutter mode: chain marks, no cut";
					// Part of the summary: it decides what "end of job" means
					// for every label after it.
					cerr << "cutter mode: " << (n == '0' ? "cut" : "chain marks") << endl;
				}
				trace(at, hex(data, at, 3), meaning);
				at += 3;
			}
			else
				fail(at, "unknown command ESC " + hex(c));
		}
		else
			fail(at, "unknown command byte " + hex(b));
	}
	end_label("end of data");
}

////////////////////////////////////////////////////////////////////////////////
//
// XTL: frames, and inside the print-data frames a stream of 01 xx commands
//

static std::uint32_t big_endian(const Bytes& data, size_t at) {
	return (static_cast<std::uint32_t>(data[at]) << 24) | (data[at + 1] << 16) | (data[at + 2] << 8) | data[at + 3];
}

static std::uint32_t little_endian(const Bytes& data, size_t at) {
	return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | (static_cast<std::uint32_t>(data[at + 3]) << 24);
}

// What a frame that is not print data asks for. Stops at one that is not in
// PROTOCOL.md.
static string xtl_request(const Bytes& data, size_t header, size_t payload, size_t size) {
	const unsigned char type = data[header + 6];
	const Bytes p(data.begin() + payload, data.begin() + payload + size);

	if(type == 0x10 && p == Bytes{0x01, 0x80})
		return "status request";
	if(type == 0x10 && p == Bytes{0x01, 0x47})
		return "cartridge request";
	if(type == 0x10 && p.size() == 5 && p[0] == 0x01 && p[1] == 0x50 && p[3] == 0 && p[4] == 0) {
		switch(p[2]) {
		case 0x04: return "print control: cut";
		case 0x0a: return "print control: feed";
		case 0x01: return "print control: resume";
		case 0x03: return "print control: clear error";
		case 0x0f: return "print control: clear cutter jam";
		}
		fail(payload, "unknown print control code " + hex(p[2]));
	}
	if(type == 0x07 && p == Bytes{0x01, 0x39})
		return "version request";
	if(type == 0x01 && p.size() == 7 && p[0] == 0x01 && p[1] == 0x61 && p[2] == 0x04)
		return "cancel job " + std::to_string(little_endian(p, 3));

	if(type != 0x10 && type != 0x07 && type != 0x01)
		fail(header, "unknown frame type " + hex(type));
	fail(payload, "unknown contents for a frame of type " + hex(type) + ": " + hex(p, 0, p.size()));
}

// Take the frames apart and give back the print stream that was inside
// them, joined up. A command may be split between two frames.
static Bytes xtl_deframe(const Bytes& data) {
	constexpr size_t header = 7;
	Bytes stream;
	size_t at = 0;

	if(data.empty())
		fail(0, "no data");
	while(at < data.size()) {
		if(data[at] != 0xc3)
			fail(at, "a frame must start with C3, not " + hex(data[at]));
		need(data, at, header, "a frame header");
		const std::uint32_t length = big_endian(data, at + 1);
		if(length < header)
			fail(at, "frame length " + std::to_string(length) + " is less than the header's own " + std::to_string(header) + " bytes");
		if(data[at + 5] != 0x60)
			fail(at, "the sixth byte of a frame header must be 60, not " + hex(data[at + 5]));
		if(length > data.size() - at)
			fail(at, "frame length " + std::to_string(length) + " is more than the " + std::to_string(data.size() - at) + " bytes left");

		const size_t size = length - header;
		const unsigned char type = data[at + 6];
		const string what = type == 0x11 ? "print data, stream bytes 0x" + hex(static_cast<unsigned>(stream.size()), 6) + " onwards"
		                                 : xtl_request(data, at, at + header, size);
		trace(at, hex(data, at, header), "frame type " + hex(type) + ", length " + std::to_string(length) + " (" + std::to_string(size) +
		                                     " of contents): " + what);
		if(type == 0x11)
			stream.insert(stream.end(), data.begin() + at + header, data.begin() + at + length);
		at += length;
	}
	return stream;
}

// Pixel p is bit 7 - p % 8 of byte p / 8, most significant bit first.
static vector<unsigned char> xtl_unpack(const Bytes& data, size_t at, int tab, int count, int width_bytes) {
	vector<unsigned char> dots(width_bytes * 8, 0);
	for(int i = 0; i < count; i++)
		for(int bit = 0; bit < 8; bit++)
			dots[(tab + i) * 8 + bit] = (data[at + i] >> (7 - bit)) & 1;
	return dots;
}

static void decode_xtl_stream(const Bytes& data, Output& output) {
	Label label;
	bool in_job = false;
	bool ended = false;      // 01 02 seen; waiting to see if a cut or a separator follows
	int width = -1;          // bytes in a full line. Not known until 01 0C says
	int tab = 0;
	int per_line = -1;
	long feed = -1, margin = -1;
	size_t at = 0;

	const auto number = [](long value) { return value < 0 ? string("none") : std::to_string(value); };
	const auto end_label = [&](const string& ending) {
		if(!ended)
			return;
		finish(label, std::max(width, 0) * 8, ending + ", feed " + number(feed) + ", margin " + number(margin), output);
		ended = false;
		feed = margin = -1;
	};

	if(!quiet)
		cerr << "print stream, " << data.size() << " bytes:" << endl;

	while(at < data.size()) {
		if(data[at] != 0x01)
			fail(at, "in the print stream: a command must start with 01, not " + hex(data[at]));
		need(data, at, 2, "a print stream command");
		const unsigned char c = data[at + 1];

		if(!in_job && c != 0x1e)
			fail(at, "in the print stream: command 01 " + hex(c) + " outside a job (no 01 1E before it)");
		// A label is over at 01 02, but how it is parted from the next one
		// is only known from the command after.
		if(c != 0x05 && c != 0x07)
			end_label("end plain");

		const auto argument = [&](size_t count, const string& name) {
			need(data, at, 2 + count, "print stream command " + name);
		};

		switch(c) {
		case 0x1e:
			if(in_job)
				fail(at, "in the print stream: start of job inside a job");
			in_job = true;
			width = per_line = -1;
			tab = 0;
			trace(at, hex(data, at, 2), "start of job");
			at += 2;
			break;

		case 0x08:
			argument(4, "job id");
			trace(at, hex(data, at, 6), "job id " + std::to_string(little_endian(data, at + 2)));
			at += 6;
			break;

		case 0x03:
			argument(4, "feed before printing");
			feed = little_endian(data, at + 2);
			trace(at, hex(data, at, 6), "feed before printing: " + mm(static_cast<std::uint32_t>(feed)));
			at += 6;
			break;

		case 0x04:
			argument(4, "margin");
			margin = little_endian(data, at + 2);
			trace(at, hex(data, at, 6), "margin: " + mm(static_cast<std::uint32_t>(margin)));
			at += 6;
			break;

		case 0x0c:
			argument(2, "line width");
			if(data[at + 3] != 0)
				fail(at, "in the print stream: line width command must end in 00, not " + hex(data[at + 3]));
			if(data[at + 2] == 0)
				fail(at, "in the print stream: line width of no bytes");
			if(label.open && data[at + 2] != width)
				fail(at, "in the print stream: line width changed in the middle of a label");
			width = data[at + 2];
			trace(at, hex(data, at, 4), "line width: " + std::to_string(width) + " bytes (" + std::to_string(width * 8) + " pixels)");
			at += 4;
			break;

		case 0x0b:
			argument(1, "tab");
			tab = data[at + 2];
			trace(at, hex(data, at, 3), "tab: lines start at byte " + std::to_string(tab) + " (pixel " + std::to_string(tab * 8) + ")");
			at += 3;
			break;

		case 0x0a:
			argument(1, "bytes per line");
			per_line = data[at + 2];
			trace(at, hex(data, at, 3), per_line == 0 ? "bytes per line 0: blank lines follow" : "bytes per line " + std::to_string(per_line));
			at += 3;
			break;

		case 0x01:
			if(per_line < 0)
				fail(at, "in the print stream: a line before any 01 0A has said how many bytes it has");
			if(per_line == 0) {
				// Count the run, to keep the listing short.
				size_t lines = 0;
				while(at + 2 * lines + 1 < data.size() && data[at + 2 * lines] == 0x01 && data[at + 2 * lines + 1] == 0x01)
					lines++;
				trace(at, "01 01 x" + std::to_string(lines), std::to_string(lines) + " blank lines");
				add_blank(label, static_cast<int>(lines));
				at += 2 * lines;
				break;
			}
			if(width < 0)
				fail(at, "in the print stream: a line with data before any 01 0C has said how wide a line is");
			if(tab + per_line > width)
				fail(at, "in the print stream: a line of " + std::to_string(per_line) + " bytes at tab " + std::to_string(tab) +
				             " is wider than the " + std::to_string(width) + "-byte line");
			argument(per_line, "line");
			{
				const auto dots = xtl_unpack(data, at + 2, tab, per_line, width);
				const auto inked = runs(dots);
				string meaning = "line: blank, but sent as data";
				if(!inked.empty())
					meaning = "line: pixels " + std::to_string(inked.front().first) + ".." +
					          std::to_string(inked.back().first + inked.back().second - 1);
				trace(at, "01 01 " + hex(data, at + 2, per_line), meaning);
				add_line(label, dots);
			}
			at += 2 + per_line;
			break;

		case 0x02:
			trace(at, hex(data, at, 2), "end of label");
			ended = true;
			at += 2;
			break;

		case 0x07:
			trace(at, hex(data, at, 2), "separator, no cut");
			end_label("end separator");
			at += 2;
			break;

		case 0x05:
			trace(at, hex(data, at, 2), "cut");
			end_label("end cut");
			at += 2;
			break;

		case 0x1f:
			if(label.open)
				fail(at, "in the print stream: end of job with a label not ended (no 01 02)");
			trace(at, hex(data, at, 2), "end of job");
			in_job = false;
			at += 2;
			break;

		default:
			fail(at, "in the print stream: unknown command 01 " + hex(c));
		}
	}

	if(in_job)
		fail(at, "in the print stream: the data stops inside a job (no 01 1F)");
	end_label("end plain");
}

static void decode_xtl(const Bytes& data, Output& output) {
	const Bytes stream = xtl_deframe(data);
	if(stream.empty())
		cerr << "no print data in any frame" << endl;
	decode_xtl_stream(stream, output);
}

////////////////////////////////////////////////////////////////////////////////

static int run(int argc, char** argv) {
	string family, path;
	Output output;

	for(int i = 1; i < argc; i++) {
		const string arg = argv[i];
		const auto value = [&]() -> string {
			if(i + 1 >= argc)
				throw std::runtime_error(arg + " needs a value");
			return argv[++i];
		};

		if(arg == "--family")
			family = value();
		else if(arg == "--prefix")
			output.prefix = value();
		else if(arg == "--quiet")
			quiet = true;
		else if(arg == "--help" || arg == "-h") {
			std::cout << usage;
			return 0;
		}
		else if(arg.compare(0, 2, "--") == 0)
			throw std::runtime_error("unknown option " + arg);
		else
			path = arg;
	}
	if(family != "rhino" && family != "xtl") {
		cerr << usage;
		return 2;
	}

	std::ifstream file;
	if(!path.empty()) {
		file.open(path, std::ios::binary);
		if(!file)
			throw std::runtime_error("cannot open " + path);
	}
	std::istream& in = path.empty() ? std::cin : file;
	const Bytes data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};

	if(family == "rhino")
		decode_rhino(data, output);
	else
		decode_xtl(data, output);
	return 0;
}

int main(int argc, char** argv) {
	try {
		return run(argc, argv);
	}
	catch(const std::exception& e) {
		cerr << "dymodecode: " << e.what() << endl;
		return 1;
	}
}
