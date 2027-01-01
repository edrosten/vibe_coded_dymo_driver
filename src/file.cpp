#include "file.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <system_error>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

using namespace std;

File::File(const string& path) : descriptor(open(path.c_str(), O_RDWR)) {
	if(descriptor < 0)
		throw system_error(errno, generic_category(), path);
}

File::~File() {
	close(descriptor);
}

void write_all(int descriptor, span<const unsigned char> bytes) {
	while(!bytes.empty()) {
		const ssize_t written = write(descriptor, bytes.data(), bytes.size());
		if(written >= 0)
			bytes = bytes.subspan(written);
		else if(errno != EINTR)
			throw system_error(errno, generic_category(), "cannot write");
	}
}

vector<unsigned char> read_by(int descriptor, size_t count, chrono::steady_clock::time_point deadline) {
	vector<unsigned char> bytes;
	while(bytes.size() < count) {
		const auto left = chrono::ceil<chrono::milliseconds>(deadline - chrono::steady_clock::now());
		if(left <= 0ms)
			break;

		// Wait for something to read, so that read() never blocks. No more
		// than a second at a time, which is sure to fit poll's int.
		pollfd waiting = {descriptor, POLLIN, 0};
		const int ready = poll(&waiting, 1, min(left, 1000ms).count());
		if(ready < 0 && errno != EINTR)
			throw system_error(errno, generic_category(), "cannot wait to read");
		if(ready <= 0)
			continue;

		// Reading nothing is not the end of anything: /dev/usb/lpN does that
		// when the printer sends an empty packet. Keep waiting.

		array<unsigned char, 4096> buffer;
		const ssize_t got = read(descriptor, buffer.data(), min(buffer.size(), count - bytes.size()));
		if(got > 0)
			bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + got);
		else if(got < 0 && errno != EINTR)
			throw system_error(errno, generic_category(), "cannot read");
	}
	return bytes;
}
