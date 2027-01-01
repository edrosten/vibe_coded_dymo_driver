#include "printers.hpp"

#include <algorithm>
#include <format>
#include <ranges>
#include <stdexcept>

using namespace std;

// Where a tape sits in a line of dots. Positions are numbered as they go down
// the wire: on a Rhino bit (d % 8) of byte (d / 8), least significant bit
// first; on an XTL the other way, bit 7 of the first byte is position 0.
// These are the least certain numbers here.
struct Tape {
	string name;
	unsigned char bytes;   // bytes in a line as sent
	int first;             // first position that lands on the printable part of the tape
	int count;             // how many positions do
};

// A Rhino prints heat-shrink tube exactly as it prints tape.
static const vector<Tape> rhino_tapes = {
	{"6", 16, 42, 38}, {"9", 16, 36, 50}, {"12", 16, 27, 68}, {"19", 16, 7, 112}, {"24", 16, 0, 127},
};

struct Printer {
	string name;
	bool xtl;    // speaks the XTL protocol, not the Rhino one
	bool cuts;   // a Rhino 6000+, which is told in each job to cut after it
	vector<Tape> tapes;
};

static const vector<Printer> printers = {
	{.name = "rhino6000", .xtl = false, .cuts = false, .tapes = rhino_tapes},
	{.name = "rhino6000plus", .xtl = false, .cuts = true, .tapes = rhino_tapes},
	{.name = "xtl300", .xtl = true, .cuts = false, .tapes = {
		{"6", 9, 9, 56}, {"9", 13, 12, 91}, {"12", 18, 26, 99}, {"19", 28, 23, 182}, {"24", 32, 8, 241},
		{"6hs", 9, 15, 45},   // 6 mm heat-shrink tube. Wider tube prints as tape
	}},
};

// The printer or tape called `name`.
template<class Named>
static Named find(const vector<Named>& all, const string& name, const string& what) {
	string names;
	for(const Named& one : all) {
		if(one.name == name)
			return one;
		names += " " + one.name;
	}
	throw runtime_error(format("unknown {} {}. There are:{}", what, name, names));
}

// Rhino: ESC commands, and lines that start with SYN. The numbers are the
// Windows driver's: 75 blank lines each end of a label, the first 55 short
// because that much blank tape is already past the head; a label of at least
// 125 lines; then 55 more to bring its end to the cutter.
static Bytes rhino_job(const Image& dots, const Tape& tape, bool cuts) {
	constexpr unsigned char ESC = 0x1b, SYN = 0x16;
	constexpr int leader = 75, head_to_cutter = 55, shortest = 125;

	// Zero bytes finish any line a job that was cut short left half sent.
	Bytes job(16, 0);
	if(cuts)
		job.insert(job.end(), {ESC, 'p', '0'});   // 6000+ only: cut when the job ends
	job.insert(job.end(), {ESC, 'C', 0});         // tape colour: black on white
	job.insert(job.end(), {ESC, 'B', 0});         // line data starts at the first dot

	// With no bytes in a line, each SYN is one blank line.
	job.insert(job.end(), {ESC, 'D', 0});
	job.insert(job.end(), leader - head_to_cutter, SYN);

	// The label is centred on the printable band, its top towards the band's
	// first position. See PROTOCOL.md on orientation. An odd spare position goes
	// above the label, as it does on an XTL.
	const int top = tape.first + (tape.count - dots.height + 1) / 2;
	for(int x = 0; x < dots.width; x++) {
		Bytes line(tape.bytes, 0);
		for(int y = 0; y < dots.height; y++) {
			const int d = top + y;
			if(dots.at(x, y))
				line[d / 8] |= 1 << (d % 8);
		}
		job.insert(job.end(), {ESC, 'D', tape.bytes, SYN});
		job.insert(job.end(), line.begin(), line.end());
	}

	const int so_far = leader - head_to_cutter + dots.width;
	job.insert(job.end(), {ESC, 'D', 0});
	job.insert(job.end(), max(leader, shortest - so_far), SYN);
	job.insert(job.end(), {ESC, 'D', 0});
	job.insert(job.end(), head_to_cutter, SYN);
	return job;
}

// XTL: a stream of 01 xx commands, sent in frames.
static vector<Bytes> xtl_job(const Image& dots, const Tape& tape) {
	Bytes stream = {
		0x01, 0x1e,                     // start of job
		0x01, 0x08, 1, 0, 0, 0,         // job number
		0x01, 0x03, 0x58, 0x02, 0, 0,   // feed 6.00 mm before printing
		0x01, 0x04, 0x98, 0, 0, 0,      // 1.52 mm of something: DYMO always sends this
		0x01, 0x0c, tape.bytes, 0,      // bytes in a full line
		0x01, 0x0b, 0,                  // line data starts at the first byte
	};

	// The label is centred on the printable band, its bottom towards the
	// band's first position: the other way up from a Rhino.
	const int bottom = tape.first + (tape.count - dots.height) / 2;
	for(int x = 0; x < dots.width; x++) {
		Bytes line(tape.bytes, 0);
		for(int y = 0; y < dots.height; y++) {
			const int d = bottom + dots.height - 1 - y;
			if(dots.at(x, y))
				line[d / 8] |= 0x80 >> (d % 8);
		}
		stream.insert(stream.end(), {0x01, 0x0a, tape.bytes, 0x01, 0x01});
		stream.insert(stream.end(), line.begin(), line.end());
	}
	stream.insert(stream.end(), {0x01, 0x02, 0x01, 0x1f});   // end of label, end of job

	// A frame is a 7-byte header, holding the length of the whole frame as
	// 32 bits high byte first, and then a slice of the stream. DYMO's driver
	// writes the two separately, so they are separate pieces here. The slice
	// size is this driver's choice: DYMO's are whatever Windows hands it.
	vector<Bytes> pieces;
	for(const auto slice : stream | views::chunk(4096)) {
		const size_t length = slice.size() + 7;
		Bytes header = {0xc3};
		for(const int shift : {24, 16, 8, 0})
			header.push_back(length >> shift & 0xff);
		header.insert(header.end(), {0x60, 0x11});
		pieces.push_back(header);
		pieces.push_back(Bytes(slice.begin(), slice.end()));
	}
	return pieces;
}

vector<Bytes> print_job(const Image& dots, const string& model, const string& tape_name) {
	const Printer printer = find(printers, model, "model");
	const Tape tape = find(printer.tapes, tape_name, "tape");
	if(dots.height > tape.count)
		throw runtime_error(format("the picture is {} dots high and {} tape takes {}", dots.height, tape_name, tape.count));

	if(printer.xtl)
		return xtl_job(dots, tape);
	return {rhino_job(dots, tape, printer.cuts)};
}
