// The printers: where each tape sits, and the bytes that make a print job.
//
// docs/PROTOCOL.md says where every number and byte comes from. It was all
// read out of DYMO's Windows driver. NONE OF IT HAS BEEN TRIED ON A PRINTER
// YET.
#pragma once

#include "picture.hpp"

#include <string_view>
#include <vector>

using Bytes = std::vector<unsigned char>;

// Where a tape sits in a line of dots. Positions are numbered as they go down
// the wire: on a Rhino bit (d % 8) of byte (d / 8), least significant bit
// first; on an XTL the other way, bit 7 of the first byte is position 0.
// These are the least certain numbers here: the test pattern is for checking
// them.
struct Tape {
	std::string_view name;
	int line;    // dots in a line as sent
	int first;   // first position that lands on the printable part of the tape
	int count;   // how many positions do
};

struct Printer {
	std::string_view name;
	bool xtl;
	bool cut_mode;   // Rhino 6000+: told before a job whether to cut after it
	int dpi;
	std::vector<Tape> tapes;
};

// Throw, naming the choices, if there is none called that.
const Printer& find_printer(std::string_view name);
const Tape& find_tape(const Printer& printer, std::string_view name);

// Turn a label as read (left edge printed first, height across the tape)
// into lines as printed, centred on the printable part of the tape. Whatever
// does not fit is dropped.
Image lay_on_tape(const Image& label, const Printer& printer, const Tape& tape);

// A ruler across every position of a line of `width` dots, as a label to be
// laid on a tape {first 0, count width}. Every eighth position gets a tick,
// longer at multiples of 16 and 32, with numbers beside some. Where the
// ticks stop is where the tape stops, and the numbers show at once if the
// picture is upside down or mirrored.
Image test_pattern(const Printer& printer, int width);

// Everything to send for one label.
Bytes rhino_job(const Image& lines, const Printer& printer);
Bytes xtl_job(const Image& lines);

// The seven bytes that go before each piece of an XTL conversation. Type
// 0x10 is a request, 0x11 print data.
Bytes xtl_frame_header(unsigned char type, size_t payload);
