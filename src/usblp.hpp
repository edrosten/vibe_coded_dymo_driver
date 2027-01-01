// Finding DYMO printers on Linux and talking to one through the kernel's
// usblp driver (/dev/usb/lpN).
#ifndef DYMO_USBLP_HPP
#define DYMO_USBLP_HPP

#include "dymo.hpp"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <memory>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace dymo {

struct Found {
	string device;    // /dev/usb/lp0
	int product = 0;  // USB product id
	string id;        // the IEEE 1284 device id string, if the kernel has one
};

inline string first_line(const string& path) {
	std::ifstream in(path);
	string line;
	std::getline(in, line);
	return line;
}

// Every usblp printer with DYMO's vendor id.
inline vector<Found> find_printers() {
	vector<Found> found;
	const string base = "/sys/class/usbmisc";
	DIR* dir = opendir(base.c_str());
	if(!dir)
		return found;

	while(const dirent* entry = readdir(dir)) {
		const string name = entry->d_name;
		if(name.compare(0, 2, "lp") != 0)
			continue;
		// device is the USB interface; its parent is the USB device.
		const string interface = base + "/" + name + "/device";
		const string vendor = first_line(interface + "/../idVendor");
		if(vendor.empty() || std::stoi(vendor, nullptr, 16) != usb_vendor)
			continue;

		Found f;
		f.device = "/dev/usb/" + name;
		f.product = std::stoi("0" + first_line(interface + "/../idProduct"), nullptr, 16);
		f.id = first_line(interface + "/ieee1284_id");
		found.push_back(f);
	}
	closedir(dir);
	std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.device < b.device; });
	return found;
}

// The model a USB product id and device id string point to, if any. A Rhino
// 6000 and a 6000+ are expected to look the same here: see guess_rhino.
inline const Model* model_for(int product, const string& id) {
	if(id.find("6500") != string::npos)
		return find_model("rhino6500");
	if(id.find("6000+") != string::npos)
		return find_model("rhino6000plus");
	for(const auto& m : models())
		if(m.usb_product != 0 && m.usb_product == product)
			return &m;
	if(id.find("XTL 500") != string::npos)
		return find_model("xtl500");
	if(id.find("XTL") != string::npos)
		return find_model("xtl300");
	if(id.find("Rhino") != string::npos)
		return find_model("rhino6000plus");
	return nullptr;
}

// Only the 6000+ is known to answer a version request.
inline const Model* guess_rhino(const Port& port, const Log& log) {
	const string version = ask_rhino_version(port);
	if(version.empty()) {
		log("No answer to a version request: treating this as an original Rhino 6000.");
		return find_model("rhino6000");
	}
	log("Firmware version \"" + version + "\": treating this as a Rhino 6000+.");
	return find_model("rhino6000plus");
}

struct Descriptor {
	int fd = -1;
	explicit Descriptor(int f) : fd(f) {}
	Descriptor(const Descriptor&) = delete;
	Descriptor& operator=(const Descriptor&) = delete;
	~Descriptor() {
		if(fd >= 0)
			close(fd);
	}
};

inline void write_all(int fd, const Bytes& bytes) {
	size_t done = 0;
	while(done < bytes.size()) {
		const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
		if(n < 0 && (errno == EINTR || errno == EAGAIN))
			continue;
		if(n < 0)
			throw std::runtime_error(string("write failed: ") + strerror(errno));
		done += n;
	}
}

// usblp's read returns at once with nothing when the printer has nothing to
// say, so poll and try again until the time is up.
inline Bytes read_some(int fd, size_t want, int timeout_ms) {
	Bytes got(want);
	const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
	for(;;) {
		pollfd p = {fd, POLLIN, 0};
		poll(&p, 1, 20);
		const ssize_t n = ::read(fd, got.data(), want);
		if(n > 0) {
			got.resize(n);
			return got;
		}
		if(n < 0 && errno != EAGAIN && errno != EINTR)
			throw std::runtime_error(string("read failed: ") + strerror(errno));
		if(std::chrono::steady_clock::now() >= give_up)
			return {};
		pause_ms(10);
	}
}

// A port on a device node. With `two_way` false (a plain file, say) nothing
// is ever read.
inline Port open_port(const string& path, bool two_way) {
	const int fd = open(path.c_str(), two_way ? O_RDWR | O_NONBLOCK : O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if(fd < 0)
		throw std::runtime_error("cannot open " + path + ": " + strerror(errno));
	const auto keep = std::make_shared<Descriptor>(fd);

	Port port;
	if(two_way) {
		// Writes should block until the printer has taken everything.
		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
		port.read = [keep](size_t want, int timeout_ms) {
			const int flags = fcntl(keep->fd, F_GETFL);
			fcntl(keep->fd, F_SETFL, flags | O_NONBLOCK);
			const Bytes got = read_some(keep->fd, want, timeout_ms);
			fcntl(keep->fd, F_SETFL, flags);
			return got;
		};
	}
	port.write = [keep](const Bytes& bytes) { write_all(keep->fd, bytes); };
	return port;
}

}   // namespace dymo

#endif
