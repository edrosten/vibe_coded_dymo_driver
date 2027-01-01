// DYMO Rhino and XTL label printers: turning pictures into the bytes the
// printer wants, and making sense of what it says back.
//
// Nothing in here touches a device. Bytes go out and come back through a
// Port, which the front ends supply.
//
// docs/PROTOCOL.md says where every fact below comes from. It was all read
// out of DYMO's Windows driver. NONE OF IT HAS BEEN TRIED ON A PRINTER YET.
#ifndef DYMO_HPP
#define DYMO_HPP

#include "picture.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace dymo {

using picture::Dots;
using std::optional;
using std::string;
using std::vector;
using Bytes = vector<unsigned char>;

////////////////////////////////////////////////////////////////////////////////
//
// Printers and tapes
//

enum class Family { Rhino, Xtl };

// Positions in a line of dots are numbered as they go down the wire. On a
// Rhino that is the head dot: bit (d % 8) of byte (d / 8), counting bits from
// the least significant. On an XTL it is the pixel: bit 7 of the first byte
// is pixel 0.
struct Tape {
	const char* name;   // what the user calls it: "12", or "6hs" for heat-shrink tube
	int mm;             // nominal width, as DYMO names it
	bool heat_shrink;
	int page_dots;      // the whole width of the tape, in dots
	int first;          // first position that lands on the printable part of the tape
	int count;          // how many positions do
	int mark;           // Rhino: first dot of each of the two 3-dot ticks
	int mark2;          // of a chain mark
};

struct Model {
	const char* name;          // for the command line
	const char* description;
	Family family;
	int usb_product;           // 0 if not known. Vendor is always 0x0922
	int dpi;
	int head_dots;
	bool cut_command;          // the job itself can say "cut here"
	bool cut_mode;             // told before a job whether to cut when it ends (Rhino 6000+)
	int min_label;             // Rhino: the shortest label the driver makes, in lines
	vector<Tape> tapes;
};

constexpr int usb_vendor = 0x0922;

// Rhino, 180 dpi, 128 dots. These are the positions DYMO ID's pictures end up
// at once its per-width corrections are applied, and for 9 mm they agree
// with what was measured on a real Rhino 6000 (PROTOCOL.md, "Where each tape
// sits on the head").
inline vector<Tape> rhino_tapes() {
	return {
		{"6", 6, false, 44, 42, 38, 46, 79},
		{"9", 9, false, 64, 36, 50, 39, 84},
		{"12", 12, false, 86, 27, 68, 32, 93},
		{"19", 19, false, 136, 7, 112, 16, 109},
		{"24", 24, false, 170, 0, 127, 1, 125},   // DYMO ID's +1 correction pushes one row off the head
	};
}

// DYMO ID never drives a 6500, so all there is to go on is the older driver's
// own table for its named paper sizes. Taken without the few dots that
// driver subtracts in its default alignment: on a 6000 the same subtraction
// put 9 mm pictures partly off the tape. Unchecked on hardware.
inline vector<Tape> rhino6500_tapes() {
	return {
		{"6", 6, false, 44, 41, 38, 46, 79},
		{"9", 9, false, 64, 39, 50, 39, 84},
		{"12", 12, false, 86, 32, 68, 32, 93},
		{"19", 19, false, 136, 2, 112, 16, 109},
		{"24", 24, false, 170, 0, 128, 1, 125},
	};
}

// XTL, 300 dpi. A line is as wide as the tape (or the head if that is
// narrower) and the printer places it. first/count is where DYMO ID puts its
// picture within that line.
inline vector<Tape> xtl300_tapes() {
	return {
		{"6", 6, false, 71, 9, 56, 0, 0},
		{"9", 9, false, 104, 12, 91, 0, 0},
		{"12", 12, false, 142, 26, 99, 0, 0},
		{"19", 19, false, 224, 23, 182, 0, 0},
		{"24", 24, false, 284, 8, 241, 0, 0},
		{"6hs", 6, true, 71, 15, 45, 0, 0},
		{"12hs", 12, true, 142, 26, 99, 0, 0},
		{"24hs", 24, true, 284, 8, 241, 0, 0},
	};
}

inline vector<Tape> xtl500_tapes() {
	return {
		{"6", 6, false, 71, 9, 56, 0, 0},
		{"9", 9, false, 104, 10, 91, 0, 0},
		{"12", 12, false, 142, 24, 99, 0, 0},
		{"19", 19, false, 224, 23, 182, 0, 0},
		{"24", 24, false, 284, 26, 241, 0, 0},
		{"41", 41, false, 484, 24, 443, 0, 0},
		{"54", 54, false, 632, 20, 593, 0, 0},
		{"6hs", 6, true, 71, 15, 45, 0, 0},
		{"12hs", 12, true, 142, 24, 99, 0, 0},
		{"24hs", 24, true, 284, 26, 241, 0, 0},
		{"54hs", 54, true, 632, 24, 586, 0, 0},
	};
}

inline const vector<Model>& models() {
	static const vector<Model> all = {
		{"rhino6000plus", "DYMO Rhino 6000+", Family::Rhino, 0x0016, 180, 128, false, true, 125, rhino_tapes()},
		{"rhino6000", "DYMO Rhino 6000", Family::Rhino, 0x0016, 180, 128, false, false, 125, rhino_tapes()},
		{"rhino6500", "DYMO Rhino 6500", Family::Rhino, 0, 180, 128, true, false, 105, rhino6500_tapes()},
		{"xtl300", "DYMO XTL 300", Family::Xtl, 0x0024, 300, 256, false, false, 0, xtl300_tapes()},
		{"xtl500", "DYMO XTL 500", Family::Xtl, 0x0025, 300, 672, true, false, 0, xtl500_tapes()},
	};
	return all;
}

inline const Model* find_model(const string& name) {
	for(const auto& m : models())
		if(name == m.name)
			return &m;
	return nullptr;
}

inline const Tape* find_tape(const Model& model, const string& name) {
	for(const auto& t : model.tapes)
		if(name == t.name)
			return &t;
	return nullptr;
}

inline const Tape* find_tape(const Model& model, int mm, bool heat_shrink) {
	for(const auto& t : model.tapes)
		if(t.mm == mm && t.heat_shrink == heat_shrink)
			return &t;
	// A Rhino prints heat-shrink tube exactly as it prints tape.
	for(const auto& t : model.tapes)
		if(t.mm == mm && model.family == Family::Rhino)
			return &t;
	return nullptr;
}

// Dots in one line as sent.
inline int line_dots(const Model& model, const Tape& tape) {
	if(model.family == Family::Rhino)
		return model.head_dots;
	return std::min(tape.page_dots, model.head_dots);
}

// An XTL cartridge says what it is with a 7-digit DYMO part number. This is
// DYMO ID's table of them, boiled down.
struct Cartridge {
	int mm;
	bool heat_shrink;
	bool continuous;   // false: pre-sized labels, which this driver does not print yet
};

inline optional<Cartridge> xtl_cartridge(int part) {
	static const int poly[] = {6, 9, 12};
	static const int vinyl[] = {12, 19, 24, 41, 54};
	static const int nylon[] = {12, 19, 24};
	static const int tube[] = {6, 12, 24, 54};

	if(part >= 1868735 && part <= 1868740)
		return Cartridge{poly[(part - 1868735) % 3], false, true};
	if(part >= 1868741 && part <= 1868805)
		return Cartridge{vinyl[(part - 1868741) % 5], false, true};
	if(part >= 1868806 && part <= 1868808)
		return Cartridge{nylon[part - 1868806], false, true};
	if(part >= 1868809 && part <= 1868812)
		return Cartridge{tube[part - 1868809], true, true};
	if((part >= 1868665 && part <= 1868670) || (part >= 1868701 && part <= 1868716))
		return Cartridge{0, false, false};
	if((part >= 1868717 && part <= 1868720) || (part >= 1868731 && part <= 1868734))
		return Cartridge{0, true, false};
	return std::nullopt;
}

////////////////////////////////////////////////////////////////////////////////
//
// Laying a page across the tape
//

struct Options {
	// Moves the picture across the tape, in dots. Positive is towards the
	// right of the page, which is the top of the text on a label read with
	// the end that came out first on the left.
	int offset = 0;
	// Cut after every label if the printer has a cutter it can be told to
	// use. Otherwise labels are run together with a mark between them.
	bool cut = true;
	// Use every dot of the head, not only those over the tape. For the test
	// pattern.
	bool whole_head = false;
	int colour = 0;             // Rhino tape colour code, 0..12. 0 is black on white
	std::uint32_t job_id = 1;   // XTL
	// Send the job whatever the printer says about itself. The meanings of
	// the status bits are DYMO's and unproven, so there has to be a way past.
	bool ignore_status = false;
	// Rhino 6000+: how long to leave between the jobs of a run of cut labels.
	int job_gap_ms = 2000;
};

// A page is a picture the way the printer sees it: each row is one line of
// dots across the tape, rows are in the order they get printed, and the left
// of the picture is on the left when the tape is held with the end that came
// out first at the top.
//
// This centres a page on the printable part of the tape and gives back the
// lines with their dots at wire positions. Whatever does not fit on the tape
// is dropped; *lost says how many columns of the page lost dots that way.
inline Dots lay_on_tape(const Dots& page, const Model& model, const Tape& tape, const Options& options, int* lost = nullptr) {
	const int width = line_dots(model, tape);
	const int first = options.whole_head ? 0 : tape.first;
	const int count = options.whole_head ? width : tape.count;

	int cropped = 0;
	const Dots band = picture::centre_on_strip(page, count, &cropped);
	vector<bool> off_the_end(count, false);
	Dots lines(width, page.height);

	for(int y = 0; y < band.height; y++)
		for(int x = 0; x < count; x++) {
			if(!band.at(x, y))
				continue;
			const int across = x + std::clamp(options.offset, -4096, 4096);
			// The left of a page is the first pixel of an XTL line but the
			// highest dot of a Rhino's head. See PROTOCOL.md on orientation.
			const int position = model.family == Family::Rhino ? first + count - 1 - across : first + across;
			if(position >= 0 && position < width)
				lines.at(position, y) = 1;
			else
				off_the_end[x] = true;
		}

	if(lost)
		*lost = cropped + static_cast<int>(std::count(off_the_end.begin(), off_the_end.end(), true));
	return lines;
}

// A label the way a person reads it (left end printed first) turned into a
// page.
inline Dots label_to_page(const Dots& label) {
	return picture::rotate_clockwise(label);
}

////////////////////////////////////////////////////////////////////////////////
//
// Rhino: ESC commands and SYN-prefixed lines
//

constexpr unsigned char ESC = 0x1b;
constexpr unsigned char SYN = 0x16;

constexpr int rhino_leader = 75;           // blank lines before and after every label
constexpr int rhino_head_to_cutter = 55;   // lines of tape between the head and the blade
constexpr int rhino_preamble = 16;         // zero bytes that start every job

inline void append(Bytes& out, std::initializer_list<unsigned char> bytes) {
	out.insert(out.end(), bytes);
}

inline void append(Bytes& out, const Bytes& bytes) {
	out.insert(out.end(), bytes.begin(), bytes.end());
}

// Blank lines: zero bytes per line, then one SYN each.
inline void rhino_feed(Bytes& out, int lines) {
	if(lines <= 0)
		return;
	append(out, {ESC, 'D', 0});
	out.insert(out.end(), lines, SYN);
}

inline Bytes rhino_pack(const unsigned char* dots, int count) {
	Bytes line((count + 7) / 8, 0);
	for(int d = 0; d < count; d++)
		if(dots[d])
			line[d / 8] |= 1 << (d % 8);
	return line;
}

// Index of the first and one past the last non-zero byte. Equal if there are
// none.
inline std::pair<int, int> inked_bytes(const Bytes& line) {
	int first = 0, last = static_cast<int>(line.size());
	while(first < last && line[first] == 0)
		first++;
	while(last > first && line[last - 1] == 0)
		last--;
	return {first, last};
}

// The lines of one label. Blank ones are saved up and sent as a feed. The
// rest are sent without their leading and trailing zero bytes: ESC B says
// where the data starts and ESC D how much there is.
inline void rhino_lines(Bytes& out, const Dots& lines) {
	int tab = -1;
	int blank = 0;

	for(int y = 0; y < lines.height; y++) {
		const Bytes line = rhino_pack(lines.row(y), lines.width);
		const auto [first, last] = inked_bytes(line);
		if(first == last) {
			blank++;
			continue;
		}

		rhino_feed(out, blank);
		blank = 0;
		if(first != tab) {
			append(out, {ESC, 'B', static_cast<unsigned char>(first)});
			tab = first;
		}
		append(out, {ESC, 'D', static_cast<unsigned char>(last - first), SYN});
		out.insert(out.end(), line.begin() + first, line.begin() + last);
	}
	rhino_feed(out, blank);
}

// One line with a small tick near each edge of the tape, to show where to
// cut by hand.
inline Bytes rhino_chain_mark(const Model& model, const Tape& tape) {
	vector<unsigned char> dots(model.head_dots, 0);
	for(int i = 0; i < 3; i++)
		dots[tape.mark + i] = dots[tape.mark2 + i] = 1;

	Bytes out = {ESC, 'B', 0, ESC, 'D', static_cast<unsigned char>(model.head_dots / 8), SYN};
	append(out, rhino_pack(dots.data(), model.head_dots));
	return out;
}

// Everything for one job, given lines already laid on the head. The order
// and the numbers are the Windows driver's: a label gets 75 blank lines each
// end, is padded to a minimum length, and is then fed 55 more lines to bring
// its end to the cutter. The first leader is 55 short because that much
// blank tape is already past the head.
inline Bytes rhino_job(const vector<Dots>& labels, const Model& model, const Tape& tape, const Options& options) {
	Bytes out(rhino_preamble, 0);
	append(out, {ESC, 'C', static_cast<unsigned char>(options.colour)});

	const bool cuts = model.cut_command && options.cut;
	int length = 0;
	const auto finish_label = [&] {
		rhino_feed(out, model.min_label - length);
		rhino_feed(out, rhino_head_to_cutter);
		if(cuts)
			append(out, {ESC, 'E'});
	};

	for(size_t i = 0; i < labels.size(); i++) {
		if(i == 0 || cuts) {
			if(i != 0)
				finish_label();
			length = rhino_leader - rhino_head_to_cutter;
		}
		else {
			append(out, rhino_chain_mark(model, tape));
			length = rhino_leader;
		}
		rhino_feed(out, length);

		rhino_lines(out, labels[i]);
		rhino_feed(out, rhino_leader);
		length += labels[i].height + rhino_leader;
	}
	finish_label();
	return out;
}

////////////////////////////////////////////////////////////////////////////////
//
// XTL: framed, with a stream of 01 xx commands inside
//

enum XtlFrame : unsigned char {
	xtl_cancel = 0x01,
	xtl_request = 0x10,
	xtl_print_data = 0x11,
};

inline Bytes xtl_frame_header(unsigned char type, size_t payload) {
	const size_t total = payload + 7;
	return {0xc3, static_cast<unsigned char>(total >> 24), static_cast<unsigned char>(total >> 16), static_cast<unsigned char>(total >> 8),
	        static_cast<unsigned char>(total), 0x60, type};
}

inline Bytes xtl_frame(unsigned char type, const Bytes& payload) {
	Bytes out = xtl_frame_header(type, payload.size());
	append(out, payload);
	return out;
}

inline Bytes xtl_pack(const unsigned char* dots, int count) {
	Bytes line((count + 7) / 8, 0);
	for(int p = 0; p < count; p++)
		if(dots[p])
			line[p / 8] |= 0x80 >> (p % 8);
	return line;
}

inline void xtl_blank_lines(Bytes& out, int lines) {
	if(lines <= 0)
		return;
	append(out, {0x01, 0x0a, 0x00});
	for(int i = 0; i < lines; i++)
		append(out, {0x01, 0x01});
}

// One label on continuous tape. Blank lines at the top are not sent as lines:
// they are added to the feed-before-printing distance, which is in 1/100 mm.
inline void xtl_label(Bytes& out, const Dots& lines, bool& width_sent) {
	constexpr int lead_in = 600;   // 6.00 mm, what the Windows driver asks for on continuous tape
	// The distance is sent as 16 bits. Blank lines beyond what fits go as
	// lines.
	constexpr int most_folded = 7669;
	int tab = -1;
	int blank = 0;
	bool started = false;

	for(int y = 0; y < lines.height; y++) {
		const Bytes line = xtl_pack(lines.row(y), lines.width);
		const auto [first, last] = inked_bytes(line);
		if(first == last) {
			blank++;
			continue;
		}

		if(!started) {
			// 300 lines to the inch, so 127 / 15 hundredths of a mm each.
			const int folded = std::min(blank, most_folded);
			const int feed = folded * 127 / 15 + lead_in;
			append(out, {0x01, 0x03, static_cast<unsigned char>(feed), static_cast<unsigned char>(feed >> 8), 0, 0});
			append(out, {0x01, 0x04, 0x98, 0, 0, 0});
			// The Windows driver says how wide its lines are once a job,
			// with the first line that has dots in it.
			if(!width_sent)
				append(out, {0x01, 0x0c, static_cast<unsigned char>(std::min<size_t>(line.size(), 255)), 0});
			width_sent = true;
			xtl_blank_lines(out, blank - folded);
			started = true;
		}
		else
			xtl_blank_lines(out, blank);
		blank = 0;

		if(first != tab) {
			append(out, {0x01, 0x0b, static_cast<unsigned char>(first)});
			tab = first;
		}
		append(out, {0x01, 0x0a, static_cast<unsigned char>(last - first), 0x01, 0x01});
		out.insert(out.end(), line.begin() + first, line.begin() + last);
	}
	xtl_blank_lines(out, blank);
	append(out, {0x01, 0x02});
}

// The whole print stream for a job, before it is cut up into frames.
inline Bytes xtl_stream(const vector<Dots>& labels, const Model& model, const Options& options) {
	Bytes out = {0x01, 0x1e, 0x01, 0x08};
	for(int i = 0; i < 4; i++)
		out.push_back(static_cast<unsigned char>(options.job_id >> (8 * i)));

	bool width_sent = false;
	for(size_t i = 0; i < labels.size(); i++) {
		if(i != 0) {
			if(model.cut_command && options.cut)
				append(out, {0x01, 0x05});
			else
				append(out, {0x01, 0x07});
		}
		xtl_label(out, labels[i], width_sent);
	}

	// The Windows driver always ends an XTL 500 job with a cut.
	if(model.cut_command)
		append(out, {0x01, 0x05});
	append(out, {0x01, 0x1f});
	return out;
}

////////////////////////////////////////////////////////////////////////////////
//
// What the printer says back
//

enum Problem : unsigned {
	no_cassette = 1 << 0,
	door_open = 1 << 1,
	tape_jam = 1 << 2,
	out_of_tape = 1 << 3,
	tape_low = 1 << 4,
	no_power = 1 << 5,
	head_hot = 1 << 6,
	cutter_jam = 1 << 7,
	cassette_unreadable = 1 << 8,
	printer_error = 1 << 9,
	something_odd = 1 << 10,
};

struct Status {
	bool answered = false;
	unsigned problems = 0;   // Problem bits
	bool busy = false;
	Bytes raw;
};

// Things that stop a job, as opposed to things worth a mention. These are
// the ones DYMO's own driver holds a job for. The rest are reported and the
// job goes ahead, because the meanings of those bits are less certain.
constexpr unsigned stoppers = no_cassette | door_open | tape_jam | no_power | printer_error;

inline string describe(const Status& status) {
	static const std::pair<unsigned, const char*> names[] = {
		{no_cassette, "no tape cassette"}, {door_open, "cassette door open"}, {tape_jam, "tape jammed or blocking the exit"},
		{out_of_tape, "out of tape"}, {tape_low, "tape running low"}, {no_power, "battery too low to print"},
		{head_hot, "print head too hot"}, {cutter_jam, "cutter jammed"}, {cassette_unreadable, "cannot read the cassette"},
		{printer_error, "printer reports an error"}, {something_odd, "printer reports a fault this driver does not know"},
	};

	if(!status.answered)
		return "no answer";
	string text;
	for(const auto& [bit, name] : names)
		if(status.problems & bit)
			text += (text.empty() ? "" : ", ") + string(name);
	if(status.busy)
		text += (text.empty() ? "" : ", ") + string("busy");
	return text.empty() ? "ready" : text;
}

// The single byte a Rhino sends in answer to ESC A.
inline Status rhino_status(unsigned char byte) {
	Status status;
	status.answered = true;
	status.raw = {byte};
	if(!(byte & 0x40))
		status.problems |= no_cassette;
	if(byte & 0x04)
		status.problems |= printer_error;
	if(byte & 0x10)
		status.problems |= tape_jam;
	return status;
}

// The eight status bytes of an XTL, d0 to d7.
inline Status xtl_status(const Bytes& d) {
	Status status;
	if(d.size() != 8)
		return status;
	status.answered = true;
	status.raw = d;

	const int power = d[0] & 3, door = (d[0] >> 2) & 3, cassette = (d[0] >> 4) & 3, head = (d[0] >> 6) & 3;
	const int cutter = d[1] & 7, label = (d[1] >> 3) & 7, memory = (d[1] >> 6) & 3;
	const int printing = d[2] & 7;

	if(power == 2)
		status.problems |= no_power;
	if(power == 1 || power == 3)
		status.problems |= something_odd;
	if(door == 1)
		status.problems |= door_open;
	if(door >= 2)
		status.problems |= something_odd;
	if(cassette == 1 || cassette == 3)
		status.problems |= no_cassette;
	if(head == 2)
		status.problems |= head_hot;
	if(head == 1 || head == 3)
		status.problems |= something_odd;
	if(cutter == 6)
		status.problems |= cutter_jam;
	if(cutter == 7)
		status.problems |= something_odd;
	if(label == 1 || label == 2)
		status.problems |= tape_low;
	if(label == 3)
		status.problems |= out_of_tape;
	if(label == 6)
		status.problems |= tape_jam;
	if(label == 7)
		status.problems |= something_odd;
	if(memory == 3)
		status.problems |= cassette_unreadable;
	if(printing == 7)
		status.problems |= printer_error;
	status.busy = printing == 2 || printing == 3;
	return status;
}

////////////////////////////////////////////////////////////////////////////////
//
// Talking to a printer
//

// How bytes get to and from the printer. read may be left empty, and then
// nothing is ever asked of the printer: that is how a job is written to a
// file.
struct Port {
	std::function<void(const Bytes&)> write;
	// Up to `want` bytes. Fewer, or none, if the printer stays quiet for
	// `timeout_ms`.
	std::function<Bytes(size_t want, int timeout_ms)> read;
};

using Log = std::function<void(const string&)>;

inline void pause_ms(int ms) {
	std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

inline Bytes read_exactly(const Port& port, size_t want, int timeout_ms) {
	Bytes got;
	const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
	while(got.size() < want) {
		const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(give_up - std::chrono::steady_clock::now()).count();
		if(left <= 0)
			break;
		append(got, port.read(want - got.size(), static_cast<int>(left)));
	}
	return got;
}

constexpr int reply_timeout_ms = 2000;

// Throw away anything the printer has already sent. A reply that came late,
// or was longer than expected, would otherwise be taken for the answer to
// the next question.
inline void drain(const Port& port) {
	for(int i = 0; i < 64 && !port.read(512, 30).empty(); i++)
		;
}

// A Rhino may have been left part way through a line by a job that was cut
// short. Sixteen zero bytes finish any such line; DYMO's driver sends them
// before anything else.
inline void rhino_wake(const Port& port) {
	port.write(Bytes(rhino_preamble, 0));
}

inline Status ask_rhino(const Port& port) {
	drain(port);
	port.write({ESC, 'A'});
	const Bytes reply = read_exactly(port, 1, reply_timeout_ms);
	return reply.empty() ? Status{} : rhino_status(reply[0]);
}

// Rhino 6000+ only: eight bytes, the first of which is 1 while the printer
// is busy. Empty if the printer does not answer, as an original 6000 may not.
inline Bytes ask_rhino_extended(const Port& port) {
	drain(port);
	port.write({ESC, 'X'});
	const Bytes reply = read_exactly(port, 8, reply_timeout_ms);
	return reply.size() == 8 ? reply : Bytes{};
}

// Rhino 6000+ firmware version text. Nothing if the printer does not answer.
inline optional<string> ask_rhino_version(const Port& port) {
	drain(port);
	port.write({ESC, 'V'});
	const Bytes length = read_exactly(port, 1, reply_timeout_ms);
	if(length.empty())
		return std::nullopt;
	const Bytes text = read_exactly(port, length[0], reply_timeout_ms);
	if(text.size() != length[0])
		return std::nullopt;
	return string(text.begin(), text.end());
}

// Send an XTL request and give back the reply's payload after its two-byte
// prefix. Empty if there was no proper reply.
inline Bytes ask_xtl(const Port& port, unsigned char opcode) {
	drain(port);
	port.write(xtl_frame(xtl_request, {0x01, opcode}));

	const Bytes header = read_exactly(port, 7, reply_timeout_ms);
	if(header.size() != 7 || header[0] != 0xc3)
		return {};
	const size_t total = (static_cast<size_t>(header[1]) << 24) | (header[2] << 16) | (header[3] << 8) | header[4];
	if(total < 9 || total > 4096)
		return {};

	const Bytes payload = read_exactly(port, total - 7, reply_timeout_ms);
	if(payload.size() != total - 7 || payload[1] != opcode)
		return {};
	return Bytes(payload.begin() + 2, payload.end());
}

inline Status ask_xtl_status(const Port& port) {
	return xtl_status(ask_xtl(port, 0x80));
}

// The part number of the cartridge in an XTL, or 0 if it cannot be read.
inline int ask_xtl_cartridge(const Port& port) {
	const Bytes chip = ask_xtl(port, 0x47);
	if(chip.size() < 8)
		return 0;
	int part = 0;
	for(int i = 1; i <= 7; i++) {
		if(chip[i] < '0' || chip[i] > '9')
			return 0;
		part = part * 10 + (chip[i] - '0');
	}
	return part;
}

inline Status ask_status(const Port& port, const Model& model) {
	return model.family == Family::Rhino ? ask_rhino(port) : ask_xtl_status(port);
}

// Wait until the printer can take a job. A printer that says nothing at all
// is taken to be ready, which is what DYMO's own driver does. One with a
// problem is given `patience_ms` for someone to sort it out.
inline void wait_until_ready(const Port& port, const Model& model, const Log& log, int patience_ms = 60000) {
	const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(patience_ms);
	string last;

	for(;;) {
		const Status status = ask_status(port, model);
		if(!status.answered) {
			log("The printer did not answer a status request. Carrying on.");
			return;
		}
		if(!(status.problems & stoppers) && !status.busy)
			return;

		const string now = describe(status);
		if(now != last)
			log("Waiting for the printer: " + now);
		last = now;
		if(std::chrono::steady_clock::now() > give_up)
			throw std::runtime_error("printer not ready: " + now);
		pause_ms(status.busy ? 500 : 250);
	}
}

// Rhino 6000+: wait while its extended status says busy. False if it never
// answered, so the caller knows not to rely on it.
inline bool wait_while_rhino_busy(const Port& port, int patience_ms = 60000) {
	const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(patience_ms);
	for(;;) {
		const Bytes status = ask_rhino_extended(port);
		if(status.empty())
			return false;
		if(status[0] != 1)
			return true;
		if(std::chrono::steady_clock::now() > give_up)
			throw std::runtime_error("printer still busy");
		pause_ms(100);
	}
}

// XTL print data goes in frames. The Windows driver writes each frame's
// header and its contents separately, so that is done here too.
inline void send_xtl_stream(const Port& port, const Bytes& stream) {
	constexpr size_t frame = 4096;
	for(size_t at = 0; at < stream.size(); at += frame) {
		const size_t size = std::min(frame, stream.size() - at);
		port.write(xtl_frame_header(xtl_print_data, size));
		port.write(Bytes(stream.begin() + at, stream.begin() + at + size));
	}
}

// Print pages (see lay_on_tape for what a page is), one label each.
inline void print(const Port& port, const Model& model, const Tape& tape, const vector<Dots>& pages, const Options& options, const Log& log) {
	vector<Dots> labels;
	for(const auto& page : pages) {
		int lost = 0;
		labels.push_back(lay_on_tape(page, model, tape, options, &lost));
		if(lost)
			log("Part of the picture is off the printable part of the tape: " + std::to_string(lost) + " columns of dots cut short.");
	}

	if(model.family == Family::Xtl) {
		if(port.read && !options.ignore_status)
			wait_until_ready(port, model, log);
		send_xtl_stream(port, xtl_stream(labels, model, options));
		return;
	}

	// A 6000+ is told beforehand whether to cut when a job ends, and cuts
	// once per job. So with cutting on, every label is a job of its own.
	// The mode is set before any raster, never in the middle of a job.
	const bool job_each = model.cut_mode && options.cut;
	bool extended = false;
	if(port.read)
		rhino_wake(port);
	if(model.cut_mode) {
		if(port.read && !options.ignore_status) {
			extended = wait_while_rhino_busy(port);
			if(!extended)
				log("No answer to the extended status request. Is this an original Rhino 6000?");
		}
		port.write({ESC, 'p', static_cast<unsigned char>(options.cut ? '0' : '1')});
	}
	if(port.read && !options.ignore_status)
		wait_until_ready(port, model, log);

	if(!job_each) {
		port.write(rhino_job(labels, model, tape, options));
		return;
	}
	for(size_t i = 0; i < labels.size(); i++) {
		port.write(rhino_job({labels[i]}, model, tape, options));
		if(i + 1 == labels.size() || !port.read)
			continue;
		// Nothing in the stream marks the end of a job, so give the printer
		// time to notice it has run dry and cut before more arrives.
		pause_ms(options.job_gap_ms);
		if(extended)
			wait_while_rhino_busy(port);
	}
}

////////////////////////////////////////////////////////////////////////////////
//
// A test pattern: a ruler across the whole head
//
// Every eighth position gets a tick, longer at multiples of 16 and 32, with
// numbers beside some. Where the ticks stop is where the tape stops, and the
// numbers show at once if the picture is upside down or mirrored.
//

constexpr std::array<std::array<unsigned char, 5>, 10> digits = {{
		{{7, 5, 5, 5, 7}}, {{2, 6, 2, 2, 7}}, {{7, 1, 7, 4, 7}}, {{7, 1, 7, 1, 7}}, {{5, 5, 7, 1, 1}},
		{{7, 4, 7, 1, 7}}, {{7, 4, 7, 5, 7}}, {{7, 1, 1, 1, 1}}, {{7, 5, 7, 5, 7}}, {{7, 5, 7, 1, 7}},
}};

inline void draw_number(Dots& label, int number, int left, int middle, int scale) {
	const string text = std::to_string(number);
	const int top = middle - 5 * scale / 2;
	for(size_t c = 0; c < text.size(); c++)
		for(int row = 0; row < 5 * scale; row++)
			for(int column = 0; column < 3 * scale; column++) {
				const int x = left + static_cast<int>(c) * 4 * scale + column, y = top + row;
				const bool on = digits[text[c] - '0'][row / scale] & (4 >> (column / scale));
				if(on && x >= 0 && x < label.width && y >= 0 && y < label.height)
					label.at(x, y) = 1;
			}
}

// The pattern as a page, to be printed with Options::whole_head set.
inline Dots test_pattern(const Model& model, const Tape& tape) {
	const int width = line_dots(model, tape);
	const int scale = model.dpi >= 300 ? 3 : 2;
	const int numbered = model.dpi >= 300 ? 32 : 16;
	const int unit = model.dpi / 30;   // a little under a millimetre
	const int ticks = 3 * unit, numbers = ticks + 7 * unit, length = numbers + 13 * scale + 2 * unit;

	// Drawn as a label someone would read, then turned. Which row a position
	// is on follows from lay_on_tape.
	Dots label(length, width);
	for(int position = 0; position < width; position++) {
		const int y = model.family == Family::Rhino ? position : width - 1 - position;
		for(int x = 0; x < unit; x++)
			label.at(x, y) = label.at(length - 1 - x, y) = 1;

		if(position % 8 != 0)
			continue;
		const int reach = position % 32 == 0 ? 6 : position % 16 == 0 ? 4 : 2;
		for(int x = 0; x < reach * unit; x++)
			label.at(ticks + x, y) = 1;
		if(position % numbered == 0)
			draw_number(label, position, numbers, y, scale);
	}
	return label_to_page(label);
}

}   // namespace dymo

#endif
