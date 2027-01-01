#include "device.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <format>
#include <iostream>
#include <ranges>
#include <stdexcept>
#include <thread>

#include <fcntl.h>
#include <unistd.h>

using namespace std;

// Nothing is ever created under /dev: a printer that is not there is an
// error, not a file to be made.
Device::Device(const string& path, bool two_way)
	: fd(open(path.c_str(), two_way ? O_RDWR | O_NONBLOCK : path.starts_with("/dev/") ? O_WRONLY : O_WRONLY | O_CREAT | O_TRUNC, 0644)) {
	if(fd < 0)
		throw runtime_error(format("cannot open {}: {}", path, strerror(errno)));
}

Device::~Device() {
	close(fd);
}

void Device::write(span<const unsigned char> bytes) {
	while(!bytes.empty()) {
		const ssize_t n = ::write(fd, bytes.data(), bytes.size());
		if(n < 0 && errno != EINTR && errno != EAGAIN)
			throw runtime_error(format("write failed: {}", strerror(errno)));
		if(n > 0)
			bytes = bytes.subspan(n);
		else
			this_thread::sleep_for(chrono::milliseconds(10));
	}
}

// usblp only fetches data when read is called, so poll() is no use: the
// descriptor is non-blocking and this keeps trying.
Bytes Device::read(size_t want) {
	Bytes got;
	for(int tries = 0; got.size() < want && tries < 200; tries++) {
		unsigned char buffer[512];
		const ssize_t n = ::read(fd, buffer, min(want - got.size(), sizeof(buffer)));
		if(n > 0)
			got.insert(got.end(), buffer, buffer + n);
		else
			this_thread::sleep_for(chrono::milliseconds(10));
	}
	return got;
}

// Frames of up to 4096 bytes. The Windows driver writes each frame's header
// and its contents separately, so so does this.
void send_xtl(Device& device, const Bytes& job) {
	for(const auto frame : job | views::chunk(4096)) {
		device.write(xtl_frame_header(0x11, frame.size()));
		device.write(frame);
	}
}

static string hex(const Bytes& bytes) {
	if(bytes.empty())
		return "no answer";
	string text;
	for(const auto b : bytes)
		text += format("{:02x} ", b);
	return text;
}

void show_status(Device& device, const Printer& printer) {
	if(!printer.xtl) {
		device.write(Bytes(16, 0));
		device.write(Bytes{0x1b, 'A'});
		const Bytes status = device.read(1);
		cout << "status (ESC A): " << hex(status);
		if(!status.empty())
			cout << (status[0] & 0x40 ? "" : " no cassette") << (status[0] & 0x04 ? " error" : "") << (status[0] & 0x10 ? " tape exit blocked" : "");
		cout << endl;

		// Only a 6000+ is expected to answer this. First byte 1 means busy.
		device.write(Bytes{0x1b, 'X'});
		cout << "extended status (ESC X): " << hex(device.read(8)) << endl;
		return;
	}

	// Replies are framed like requests. Status is 8 bytes from offset 9; the
	// cartridge's DYMO part number is 7 digits from offset 10.
	for(const unsigned char opcode : {0x80, 0x47}) {
		Bytes request = xtl_frame_header(0x10, 2);
		request.insert(request.end(), {0x01, opcode});
		device.write(request);

		Bytes reply = device.read(7);
		if(reply.size() == 7) {
			const Bytes rest = device.read(clamp(reply[3] * 256 + reply[4] - 7, 0, 1024));
			reply.insert(reply.end(), rest.begin(), rest.end());
		}
		cout << (opcode == 0x80 ? "status (01 80): " : "cartridge (01 47): ") << hex(reply) << endl;
		if(opcode == 0x47 && reply.size() >= 17)
			cout << "cartridge part number: " << string(reply.begin() + 10, reply.begin() + 17) << endl;
	}
}
