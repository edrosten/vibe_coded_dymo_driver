#include "printers.hpp"

#include <algorithm>
#include <format>
#include <iostream>
#include <ranges>
#include <span>
#include <stdexcept>
#include <vector>

using namespace std;

using Bytes = vector<unsigned char>;

// Where a tape sits in a line of dots. Positions are numbered as they go down
// the wire: on a Rhino bit (d % 8) of byte (d / 8), least significant bit
// first; on an XTL the other way, bit 7 of the first byte is position 0.
// These are the least certain numbers here.
struct Tape {
	string name;
	int line;    // dots in a line as sent
	int first;   // first position that lands on the printable part of the tape
	int count;   // how many positions do
};

// A Rhino prints heat-shrink tube exactly as it prints tape.
static const vector<Tape> rhino_tapes = {
	{"6", 128, 42, 38}, {"9", 128, 36, 50}, {"12", 128, 27, 68}, {"19", 128, 7, 112}, {"24", 128, 0, 127},
};
static const vector<Tape> xtl_tapes = {
	{"6", 71, 9, 56}, {"9", 104, 12, 91}, {"12", 142, 26, 99}, {"19", 224, 23, 182}, {"24", 256, 8, 241},
	{"6hs", 71, 15, 45},   // 6 mm heat-shrink tube. Wider tube prints as tape
};

// Rhino: ESC commands, and lines that start with SYN. The numbers are the
// Windows driver's: 75 blank lines each end of a label, the first 55 short
// because that much blank tape is already past the head; a label of at least
// 125 lines; then 55 more to bring its end to the cutter.
static void rhino_job(ostream& out, const vector<Bytes>& lines, bool plus) {
	constexpr unsigned char ESC = 0x1b, SYN = 0x16;
	constexpr int leader = 75, head_to_cutter = 55, shortest = 125;
	const int lines_so_far = leader - head_to_cutter + static_cast<int>(lines.size());

	// Zero bytes finish any line a job that was cut short left half sent.
	Bytes job(16, 0);
	if(plus)
		job.insert(job.end(), {ESC, 'p', '0'});   // 6000+ only: cut when the job ends
	job.insert(job.end(), {ESC, 'C', 0});         // tape colour: black on white
	job.insert(job.end(), {ESC, 'B', 0});         // line data starts at the first dot

	// With no bytes in a line, each SYN is one blank line.
	job.insert(job.end(), {ESC, 'D', 0});
	job.insert(job.end(), leader - head_to_cutter, SYN);
	for(const Bytes& line : lines) {
		job.insert(job.end(), {ESC, 'D', static_cast<unsigned char>(line.size()), SYN});
		job.insert(job.end(), line.begin(), line.end());
	}
	job.insert(job.end(), {ESC, 'D', 0});
	job.insert(job.end(), max(leader, shortest - lines_so_far), SYN);
	job.insert(job.end(), {ESC, 'D', 0});
	job.insert(job.end(), head_to_cutter, SYN);

	out.write(reinterpret_cast<const char*>(job.data()), job.size());
}

// XTL: 01 xx commands, sent in frames of up to 4096 bytes.
static void xtl_job(ostream& out, const vector<Bytes>& lines, unsigned char bytes_per_line) {
	Bytes job = {
		0x01, 0x1e,                       // start of job
		0x01, 0x08, 1, 0, 0, 0,           // job number
		0x01, 0x03, 0x58, 0x02, 0, 0,     // feed 6.00 mm before printing
		0x01, 0x04, 0x98, 0, 0, 0,
		0x01, 0x0c, bytes_per_line, 0,    // bytes in a full line
		0x01, 0x0b, 0,                    // line data starts at the first byte
	};
	for(const Bytes& line : lines) {
		job.insert(job.end(), {0x01, 0x0a, bytes_per_line, 0x01, 0x01});
		job.insert(job.end(), line.begin(), line.end());
	}
	job.insert(job.end(), {0x01, 0x02, 0x01, 0x1f});   // end of label, end of job

	// A frame's header holds its whole length, 32 bits, high byte first.
	// The Windows driver writes the header and the contents separately, so
	// so does this: hence the flushes.
	for(const auto frame : job | views::chunk(4096)) {
		const size_t length = frame.size() + 7;
		const unsigned char header[7] = {0xc3, 0, 0, static_cast<unsigned char>(length >> 8), static_cast<unsigned char>(length), 0x60, 0x11};
		out.write(reinterpret_cast<const char*>(header), sizeof(header)).flush();
		out.write(reinterpret_cast<const char*>(frame.data()), frame.size()).flush();
	}
}

void print_label(ostream& out, const Image& dots, const string& model, const string& width) {
	const bool xtl = model == "xtl300";
	if(!xtl && model != "rhino6000" && model != "rhino6000plus")
		throw runtime_error(format("unknown model {}", model));

	const auto& tapes = xtl ? xtl_tapes : rhino_tapes;
	const auto tape = ranges::find(tapes, width, &Tape::name);
	if(tape == tapes.end())
		throw runtime_error(format("no {} tape for a {}", width, model));
	if(dots.height > tape->count)
		cerr << format("The picture is {} dots high and the tape takes {}: the edges will be lost.\n", dots.height, tape->count);

	// One line of dots across the tape for each column of the label.
	vector<Bytes> lines(dots.width, Bytes((tape->line + 7) / 8, 0));
	const int shift = (tape->count - dots.height) / 2;
	for(int y = 0; y < dots.height; y++)
		for(int x = 0; x < dots.width; x++) {
			const int across = dots.height - 1 - y + shift;
			if(!dots.at(x, y) || across < 0 || across >= tape->count)
				continue;
			// The bottom of the label is at the first position of an XTL line
			// but the last of a Rhino's. See PROTOCOL.md on orientation.
			const int d = xtl ? tape->first + across : tape->first + tape->count - 1 - across;
			lines[x][d / 8] |= xtl ? 0x80 >> (d % 8) : 1 << (d % 8);
		}

	if(xtl)
		xtl_job(out, lines, (tape->line + 7) / 8);
	else
		rhino_job(out, lines, model == "rhino6000plus");
}
