#include "printers.hpp"

#include <array>
#include <format>
#include <stdexcept>
#include <string>

using namespace std;

// A Rhino prints heat-shrink tube exactly as it prints tape.
static const vector<Tape> rhino_tapes = {
	{"6", 128, 42, 38}, {"9", 128, 36, 50}, {"12", 128, 27, 68}, {"19", 128, 7, 112}, {"24", 128, 0, 127},
};

static const vector<Printer> printers = {
	{"rhino6000plus", false, true, 180, rhino_tapes},
	{"rhino6000", false, false, 180, rhino_tapes},
	{"xtl300", true, false, 300, {
		{"6", 71, 9, 56}, {"9", 104, 12, 91}, {"12", 142, 26, 99}, {"19", 224, 23, 182}, {"24", 256, 8, 241},
		{"6hs", 71, 15, 45},   // 6 mm heat-shrink tube. Wider tube prints as tape
	}},
};

template<class T>
static const T& find(const vector<T>& all, string_view name, string_view what) {
	string known;
	for(const auto& a : all) {
		if(name == a.name)
			return a;
		known += format(" {}", a.name);
	}
	throw runtime_error(format("unknown {} {}. Known:{}", what, name, known));
}

const Printer& find_printer(string_view name) {
	return find(printers, name, "model");
}

const Tape& find_tape(const Printer& printer, string_view name) {
	return find(printer.tapes, name, "tape");
}

Image lay_on_tape(const Image& label, const Printer& printer, const Tape& tape) {
	Image lines(tape.line, label.width);
	const int shift = (tape.count - label.height) / 2;

	for(int y = 0; y < label.height; y++)
		for(int x = 0; x < label.width; x++) {
			// The bottom of the label is at the first position of an XTL line
			// but the last of a Rhino's. See PROTOCOL.md on orientation.
			const int across = label.height - 1 - y + shift;
			if(label.at(x, y) && across >= 0 && across < tape.count)
				lines.at(printer.xtl ? tape.first + across : tape.first + tape.count - 1 - across, x) = 1;
		}
	return lines;
}

////////////////////////////////////////////////////////////////////////////////
//
// Test pattern
//

constexpr array<array<unsigned char, 5>, 10> digits = {{
		{{7, 5, 5, 5, 7}}, {{2, 6, 2, 2, 7}}, {{7, 1, 7, 4, 7}}, {{7, 1, 7, 1, 7}}, {{5, 5, 7, 1, 1}},
		{{7, 4, 7, 1, 7}}, {{7, 4, 7, 5, 7}}, {{7, 1, 1, 1, 1}}, {{7, 5, 7, 5, 7}}, {{7, 5, 7, 1, 7}},
}};

static void draw_number(Image& label, int number, int left, int middle, int scale) {
	const string text = to_string(number);
	const int top = middle - 5 * scale / 2;
	for(size_t c = 0; c < text.size(); c++)
		for(int row = 0; row < 5 * scale; row++)
			for(int column = 0; column < 3 * scale; column++) {
				const int x = left + static_cast<int>(c) * 4 * scale + column, y = top + row;
				const bool on = digits[text[c] - '0'][row / scale] & (4 >> (column / scale));
				if(on && y >= 0 && y < label.height)
					label.at(x, y) = 1;
			}
}

Image test_pattern(const Printer& printer, int width) {
	const int scale = printer.dpi >= 300 ? 3 : 2;
	const int numbered = printer.dpi >= 300 ? 32 : 16;
	const int unit = printer.dpi / 30;   // a little under a millimetre
	const int ticks = 3 * unit, numbers = ticks + 7 * unit, length = numbers + 13 * scale + 2 * unit;

	Image label(length, width);
	for(int position = 0; position < width; position++) {
		// The row that lay_on_tape sends to this position.
		const int y = printer.xtl ? width - 1 - position : position;
		for(int x = 0; x < unit; x++)
			label.at(x, y) = label.at(length - 1 - x, y) = 1;

		if(position % 8 != 0)
			continue;
		const int reach = position % 32 == 0 ? 6 : position % 16 == 0 ? 4 : 2;
		for(int x = 0; x < reach * unit; x++)
			label.at(ticks + x, y) = 1;
		if(position % numbered == 0)
			draw_number(label, position, numbers, y, scale);
	}
	return label;
}

////////////////////////////////////////////////////////////////////////////////
//
// Encoding
//

// One line packed into bytes. Empty if the line has no dots.
static Bytes pack(const Image& lines, int y, bool msb_first) {
	Bytes packed((lines.width + 7) / 8, 0);
	bool any = false;
	for(int d = 0; d < lines.width; d++)
		if(lines.at(d, y)) {
			packed[d / 8] |= msb_first ? 0x80 >> (d % 8) : 1 << (d % 8);
			any = true;
		}
	return any ? packed : Bytes{};
}

// Rhino: ESC commands, and lines that start with SYN.
constexpr unsigned char ESC = 0x1b;
constexpr unsigned char SYN = 0x16;

// Blank lines: zero bytes per line, then one SYN each.
static void rhino_feed(Bytes& out, int lines) {
	if(lines <= 0)
		return;
	out.insert(out.end(), {ESC, 'D', 0});
	out.insert(out.end(), lines, SYN);
}

// The numbers are the Windows driver's: 75 blank lines each end of a label,
// the first 55 short because that much blank tape is already past the head;
// a label of at least 125 lines; then 55 more to bring its end to the cutter.
Bytes rhino_job(const Image& lines, const Printer& printer) {
	constexpr int leader = 75, head_to_cutter = 55, shortest = 125;

	// Zero bytes finish any line a job that was cut short left half sent.
	Bytes out(16, 0);
	if(printer.cut_mode)
		out.insert(out.end(), {ESC, 'p', '0'});   // cut when the job ends
	out.insert(out.end(), {ESC, 'C', 0});         // tape colour: black on white
	out.insert(out.end(), {ESC, 'B', 0});         // line data starts at the first dot

	rhino_feed(out, leader - head_to_cutter);
	for(int y = 0; y < lines.height; y++) {
		const Bytes line = pack(lines, y, false);
		if(line.empty())
			rhino_feed(out, 1);
		else {
			out.insert(out.end(), {ESC, 'D', static_cast<unsigned char>(line.size()), SYN});
			out.insert(out.end(), line.begin(), line.end());
		}
	}
	rhino_feed(out, leader);
	rhino_feed(out, shortest - (leader - head_to_cutter + lines.height + leader));
	rhino_feed(out, head_to_cutter);
	return out;
}

// XTL: 01 xx commands. They travel inside frames; see device.cpp.
Bytes xtl_job(const Image& lines) {
	const unsigned char bytes = (lines.width + 7) / 8;
	Bytes out = {
		0x01, 0x1e,                     // start of job
		0x01, 0x08, 1, 0, 0, 0,         // job number
		0x01, 0x03, 0x58, 0x02, 0, 0,   // feed 6.00 mm before printing
		0x01, 0x04, 0x98, 0, 0, 0,
		0x01, 0x0c, bytes, 0,           // bytes in a full line
		0x01, 0x0b, 0,                  // line data starts at the first byte
	};

	for(int y = 0; y < lines.height; y++) {
		const Bytes line = pack(lines, y, true);
		out.insert(out.end(), {0x01, 0x0a, static_cast<unsigned char>(line.size()), 0x01, 0x01});
		out.insert(out.end(), line.begin(), line.end());
	}
	out.insert(out.end(), {0x01, 0x02, 0x01, 0x1f});   // end of label, end of job
	return out;
}

Bytes xtl_frame_header(unsigned char type, size_t payload) {
	const size_t total = payload + 7;
	return {0xc3, static_cast<unsigned char>(total >> 24), static_cast<unsigned char>(total >> 16), static_cast<unsigned char>(total >> 8),
	        static_cast<unsigned char>(total), 0x60, type};
}
