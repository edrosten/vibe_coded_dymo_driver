#include "cartridge.hpp"

#include "file.hpp"

#include <chrono>
#include <format>
#include <stdexcept>
#include <vector>

using namespace std;

// See docs/PROTOCOL.md, "Which cartridge is loaded". NOT YET TRIED ON A
// PRINTER.
int xtl_cartridge(const string& device) {
	const File printer(device);

	// A request frame holding the command 01 47.
	const vector<unsigned char> request = {0xc3, 0, 0, 0, 9, 0x60, 0x10, 0x01, 0x47};
	write_all(printer.descriptor, request);

	// The reply is a frame too: a 7-byte header, which holds the length of
	// the whole frame as 32 bits, high byte first.
	const auto deadline = chrono::steady_clock::now() + chrono::seconds(2);
	const vector<unsigned char> header = read_by(printer.descriptor, 7, deadline);
	if(header.empty())
		throw runtime_error(format("no answer from {}", device));
	if(header.size() < 7 || header[0] != 0xc3)
		throw runtime_error(format("{} answered, but not as an XTL does", device));
	size_t length = 0;
	for(const int i : {1, 2, 3, 4})
		length = length << 8 | header[i];

	// Then one byte, the command again, and a copy of the cartridge's chip.
	// Bytes 1 to 7 of the chip are the part number, as digits.
	const vector<unsigned char> answer = read_by(printer.descriptor, length < 7 ? 0 : length - 7, deadline);
	if(answer.size() < 10 || answer[1] != 0x47)
		throw runtime_error("the printer cannot read a cartridge: is one loaded?");

	int part = 0;
	for(int i = 3; i < 10; i++) {
		if(answer[i] < '0' || answer[i] > '9')
			throw runtime_error("the cartridge has no part number");
		part = part * 10 + (answer[i] - '0');
	}
	return part;
}

// DYMO ID's table of XTL cartridges, boiled down. Part numbers come in
// blocks, one for each material. Within a block every colour comes in the
// same widths, narrowest first, and the colours follow one another.
struct Block {
	int first, last;        // part numbers
	int widths;             // how many widths each colour comes in
	vector<string> tapes;   // the narrowest of those, which are the ones an
	                        // XTL 300 takes, as print_job names them
};

static const vector<Block> blocks = {
	{1868735, 1868740, 3, {"6", "9", "12"}},      // polyester: 6, 9, 12 mm
	{1868741, 1868805, 5, {"12", "19", "24"}},    // vinyl: 12, 19, 24, 41, 54 mm
	{1868806, 1868808, 3, {"12", "19", "24"}},    // nylon: 12, 19, 24 mm
	{1868809, 1868812, 4, {"6hs", "12", "24"}},   // heat-shrink tube: 6, 12, 24, 54 mm
};

string xtl_tape(int part) {
	for(const Block& block : blocks)
		if(part >= block.first && part <= block.last) {
			const size_t width = (part - block.first) % block.widths;
			if(width < block.tapes.size())
				return block.tapes[width];
		}
	throw runtime_error(format("cartridge {} is not one this driver prints on", part));
}
