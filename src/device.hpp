// Talking to the printer through the kernel's usblp driver (/dev/usb/lpN).
#pragma once

#include "printers.hpp"

#include <span>
#include <string>

// An open device, or a plain file to catch the bytes in.
class Device {
public:
	// With `two_way` the device can be read from as well, and must exist.
	Device(const std::string& path, bool two_way);
	~Device();
	Device(const Device&) = delete;
	Device& operator=(const Device&) = delete;

	void write(std::span<const unsigned char> bytes);
	// Up to `want` bytes; fewer, or none, if the printer stays quiet for two
	// seconds.
	Bytes read(size_t want);

private:
	int fd;
};

// XTL print data goes in frames.
void send_xtl(Device& device, const Bytes& job);

// Ask the printer how it is and print what it says, undigested apart from
// the few bits whose meaning DYMO's driver makes plain.
void show_status(Device& device, const Printer& printer);
