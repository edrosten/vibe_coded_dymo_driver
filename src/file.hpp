// Plain POSIX files, unbuffered. A printer on /dev/usb/lpN needs this: each
// write() to it is a USB transfer of its own, and a reply may never come.
#pragma once

#include <chrono>
#include <span>
#include <string>
#include <vector>

// A file open for reading and writing, closed when this goes out of scope.
class File {
public:
	explicit File(const std::string& path);   // throws std::system_error
	~File();
	File(const File&) = delete;
	File& operator=(const File&) = delete;

	const int descriptor;
};

// Write every byte: in one write(), unless the kernel takes less at a time.
void write_all(int descriptor, std::span<const unsigned char> bytes);

// Read `count` bytes, or as many of them as arrive before `deadline`.
std::vector<unsigned char> read_by(int descriptor, size_t count, std::chrono::steady_clock::time_point deadline);
