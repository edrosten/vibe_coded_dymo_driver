#include "cartridge.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <format>
#include <stdexcept>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

using namespace std;

// See docs/PROTOCOL.md, "Which cartridge is loaded". NOT YET TRIED ON A
// PRINTER.
int xtl_cartridge(const string& device) {
	const int fd = open(device.c_str(), O_RDWR | O_NONBLOCK);
	if(fd < 0)
		throw runtime_error(format("cannot open {}: {}", device, strerror(errno)));

	// A request frame holding the command 01 47.
	const vector<unsigned char> request = {0xc3, 0, 0, 0, 9, 0x60, 0x10, 0x01, 0x47};

	// The reply is a frame too: a 7-byte header, whose bytes 3 and 4 give the
	// whole length, then two bytes, then a copy of the cartridge's chip. The
	// reads do not block: they are tried again for up to two seconds.
	vector<unsigned char> reply;
	size_t length = 7;
	if(write(fd, request.data(), request.size()) == static_cast<ssize_t>(request.size()))
		for(int tries = 0; reply.size() < length && tries < 200; tries++) {
			unsigned char buffer[512];
			const ssize_t n = read(fd, buffer, sizeof(buffer));
			if(n > 0)
				reply.insert(reply.end(), buffer, buffer + n);
			else
				this_thread::sleep_for(chrono::milliseconds(10));
			if(reply.size() >= 7)
				length = reply[3] * 256 + reply[4];
		}
	close(fd);

	if(reply.empty())
		throw runtime_error(format("no answer from {}", device));
	if(reply.size() < 17 || reply[0] != 0xc3 || reply[8] != 0x47)
		throw runtime_error("the printer answered, but not with a cartridge: is one loaded?");

	// The part number is bytes 1 to 7 of the chip, as digits.
	int part = 0;
	for(int i = 10; i < 17; i++) {
		if(reply[i] < '0' || reply[i] > '9')
			throw runtime_error("the cartridge has no part number");
		part = part * 10 + (reply[i] - '0');
	}
	return part;
}

// DYMO ID's table of XTL cartridges, boiled down: the part numbers of each
// material run in order of colour, then width. An empty name is a width that
// needs an XTL 500.
string xtl_tape(int part) {
	const vector<string> poly = {"6", "9", "12"};
	const vector<string> vinyl = {"12", "19", "24", "", ""};
	const vector<string> nylon = {"12", "19", "24"};
	const vector<string> heat_shrink = {"6hs", "12", "24", ""};

	string tape;
	if(part >= 1868735 && part <= 1868740)
		tape = poly[(part - 1868735) % 3];
	else if(part >= 1868741 && part <= 1868805)
		tape = vinyl[(part - 1868741) % 5];
	else if(part >= 1868806 && part <= 1868808)
		tape = nylon[part - 1868806];
	else if(part >= 1868809 && part <= 1868812)
		tape = heat_shrink[part - 1868809];

	if(tape.empty())
		throw runtime_error(format("cartridge {} is not one this driver prints on", part));
	return tape;
}
