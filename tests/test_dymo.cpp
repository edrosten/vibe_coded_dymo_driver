// Checks on dymo.hpp. The expected streams are the worked examples from the
// analysis of DYMO's Windows driver (docs/PROTOCOL.md), each of which two
// readers derived independently from the driver's code.
#include "../src/dymo.hpp"

#include <iostream>

using namespace dymo;
using std::cerr;
using std::endl;

static int failures = 0;

#define CHECK(x) \
	do { \
		if(!(x)) { \
			cerr << __FILE__ << ":" << __LINE__ << ": failed: " << #x << endl; \
			failures++; \
		} \
	} while(0)

static void repeat(Bytes& out, int n, unsigned char b) {
	out.insert(out.end(), n, b);
}

static void feed(Bytes& out, int n) {
	append(out, {0x1b, 0x44, 0x00});
	repeat(out, n, 0x16);
}

static string hex(const Bytes& b) {
	static const char* digit = "0123456789ABCDEF";
	string s;
	for(auto c : b) {
		s += digit[c >> 4];
		s += digit[c & 15];
		s += ' ';
	}
	return s;
}

static void same(const Bytes& got, const Bytes& want, int line) {
	if(got == want)
		return;
	cerr << __FILE__ << ":" << line << ": streams differ\n got:  " << hex(got) << "\n want: " << hex(want) << endl;
	failures++;
}

// Four lines: every dot, none, the page's leftmost dot, its rightmost.
static Dots four_lines(int width) {
	Dots page(width, 4);
	for(int x = 0; x < width; x++)
		page.at(x, 0) = 1;
	page.at(0, 2) = 1;
	page.at(width - 1, 3) = 1;
	return page;
}

static void rhino_worked_example() {
	// The Windows driver's 12 mm page before DYMO ID's corrections: 68 dots
	// on head dots 32 to 99. (The tape table this driver uses has 27 to 94.)
	const Model& model = *find_model("rhino6000");
	const Tape tape = {"t", 12, false, 86, 32, 68, 32, 93};
	const Dots lines = lay_on_tape(four_lines(68), model, tape, Options{});

	Bytes want(16, 0);
	append(want, {0x1b, 0x43, 0x00});
	feed(want, 20);
	append(want, {0x1b, 0x42, 0x04, 0x1b, 0x44, 0x09, 0x16, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0f});
	feed(want, 1);
	append(want, {0x1b, 0x42, 0x0c, 0x1b, 0x44, 0x01, 0x16, 0x08});
	append(want, {0x1b, 0x42, 0x04, 0x1b, 0x44, 0x01, 0x16, 0x01});
	feed(want, 75);
	feed(want, 26);
	feed(want, 55);
	same(rhino_job({lines}, model, tape, Options{}), want, __LINE__);
}

static void rhino_pages() {
	const Tape tape = {"t", 12, false, 86, 32, 68, 32, 93};
	Dots one(128, 200);
	one.at(0, 0) = 1;
	one.at(127, 199) = 1;
	const Bytes mark = {0x1b, 0x42, 0x00, 0x1b, 0x44, 0x10, 0x16, 0, 0, 0, 0, 0x07, 0, 0, 0, 0, 0, 0, 0xe0, 0, 0, 0, 0};

	// Dot 0 is bit 0 of byte 0 and dot 127 is bit 7 of byte 15.
	Bytes label;
	append(label, {0x1b, 0x42, 0x00, 0x1b, 0x44, 0x01, 0x16, 0x01});
	feed(label, 198);
	append(label, {0x1b, 0x42, 0x0f, 0x1b, 0x44, 0x01, 0x16, 0x80});
	feed(label, 75);

	{
		// A 6000 cannot cut: labels are run together with a mark between.
		const Model& model = *find_model("rhino6000");
		Bytes want(16, 0);
		append(want, {0x1b, 0x43, 0x00});
		feed(want, 20);
		append(want, label);
		append(want, mark);
		feed(want, 75);
		append(want, label);
		feed(want, 55);
		same(rhino_job({one, one}, model, tape, Options{}), want, __LINE__);
		same(rhino_chain_mark(model, tape), mark, __LINE__);
	}
	{
		// A 6500 cuts between labels, and again at the end.
		const Model& model = *find_model("rhino6500");
		Bytes want(16, 0);
		append(want, {0x1b, 0x43, 0x05});
		feed(want, 20);
		append(want, label);
		feed(want, 55);
		append(want, {0x1b, 0x45});
		feed(want, 20);
		append(want, label);
		feed(want, 55);
		append(want, {0x1b, 0x45});
		Options options;
		options.colour = 5;
		same(rhino_job({one, one}, model, tape, options), want, __LINE__);

		// Told not to cut, it behaves as a 6000.
		options.cut = false;
		const Bytes chained = rhino_job({one, one}, model, tape, options);
		CHECK(std::search(chained.begin(), chained.end(), mark.begin(), mark.end()) != chained.end());
		CHECK(chained.back() == 0x16);
	}
	{
		// A short label is padded to the minimum before the final feed.
		const Model& model = *find_model("rhino6500");
		Bytes want(16, 0);
		append(want, {0x1b, 0x43, 0x00});
		feed(want, 20);
		feed(want, 75);
		feed(want, 10);
		feed(want, 55);
		append(want, {0x1b, 0x45});
		same(rhino_job({Dots(128, 0)}, model, tape, Options{}), want, __LINE__);
	}
}

static void rhino_chain_marks() {
	// The five marks in DYMO's driver, by the dots they set.
	const Model& model = *find_model("rhino6000plus");
	const int dots[5][2] = {{46, 79}, {39, 84}, {32, 93}, {16, 109}, {1, 125}};
	const char* names[5] = {"6", "9", "12", "19", "24"};
	for(int i = 0; i < 5; i++) {
		const Bytes mark = rhino_chain_mark(model, *find_tape(model, names[i]));
		CHECK(mark.size() == 23);
		for(int d = 0; d < 128; d++) {
			const bool on = mark[7 + d / 8] & (1 << (d % 8));
			const bool want = (d >= dots[i][0] && d < dots[i][0] + 3) || (d >= dots[i][1] && d < dots[i][1] + 3);
			CHECK(on == want);
		}
	}
	const Bytes six = rhino_chain_mark(model, *find_tape(model, "6"));
	same(Bytes(six.begin() + 7, six.end()), {0, 0, 0, 0, 0, 0xc0, 0x01, 0, 0, 0x80, 0x03, 0, 0, 0, 0, 0}, __LINE__);
}

static void xtl_worked_example() {
	// The Windows driver's fixed 12 mm page: 99 dots, 13 bytes a line.
	const Model& model = *find_model("xtl300");
	const Tape tape = {"t", 12, false, 99, 0, 99, 0, 0};
	Options options;
	options.job_id = 5;
	const Dots lines = lay_on_tape(four_lines(99), model, tape, options);

	const Bytes want = {
		0x01, 0x1e, 0x01, 0x08, 0x05, 0x00, 0x00, 0x00, 0x01, 0x03, 0x58, 0x02, 0x00, 0x00, 0x01, 0x04, 0x98, 0x00, 0x00, 0x00,
		0x01, 0x0c, 0x0d, 0x00, 0x01, 0x0b, 0x00, 0x01, 0x0a, 0x0d, 0x01, 0x01,
		0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xe0,
		0x01, 0x0a, 0x00, 0x01, 0x01,
		0x01, 0x0a, 0x01, 0x01, 0x01, 0x80,
		0x01, 0x0b, 0x0c, 0x01, 0x0a, 0x01, 0x01, 0x01, 0x20,
		0x01, 0x02, 0x01, 0x1f};
	same(xtl_stream({lines}, model, options), want, __LINE__);

	// The 500 differs only by a cut before the end of the job.
	Bytes with_cut(want.begin(), want.end() - 2);
	append(with_cut, {0x01, 0x05, 0x01, 0x1f});
	same(xtl_stream({lines}, *find_model("xtl500"), options), with_cut, __LINE__);
}

static void xtl_pages() {
	// Leading blank lines become distance: 75 lines is 6.35 mm, plus 6.00.
	Dots page(16, 80);
	page.at(8, 75) = 1;
	Options options;
	options.job_id = 0x01020304;

	const Bytes label1 = {0x01, 0x03, 0xd3, 0x04, 0, 0, 0x01, 0x04, 0x98, 0, 0, 0, 0x01, 0x0c, 0x02, 0x00, 0x01, 0x0b, 0x01, 0x01, 0x0a, 0x01, 0x01, 0x01, 0x80,
	                      0x01, 0x0a, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02};
	const Bytes label2 = {0x01, 0x03, 0xd3, 0x04, 0, 0, 0x01, 0x04, 0x98, 0, 0, 0, 0x01, 0x0b, 0x01, 0x01, 0x0a, 0x01, 0x01, 0x01, 0x80,
	                      0x01, 0x0a, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02};

	Bytes want = {0x01, 0x1e, 0x01, 0x08, 0x04, 0x03, 0x02, 0x01};
	append(want, label1);
	append(want, {0x01, 0x07});
	append(want, label2);
	append(want, {0x01, 0x1f});
	same(xtl_stream({page, page}, *find_model("xtl300"), options), want, __LINE__);

	Bytes cut = {0x01, 0x1e, 0x01, 0x08, 0x04, 0x03, 0x02, 0x01};
	append(cut, label1);
	append(cut, {0x01, 0x05});
	append(cut, label2);
	append(cut, {0x01, 0x05, 0x01, 0x1f});
	same(xtl_stream({page, page}, *find_model("xtl500"), options), cut, __LINE__);
}

static void xtl_frames() {
	same(xtl_frame(xtl_request, {0x01, 0x80}), {0xc3, 0, 0, 0, 0x09, 0x60, 0x10, 0x01, 0x80}, __LINE__);
	same(xtl_frame(xtl_cancel, {0x01, 0x61, 0x04, 0x12, 0, 0, 0}), {0xc3, 0, 0, 0, 0x0e, 0x60, 0x01, 0x01, 0x61, 0x04, 0x12, 0, 0, 0}, __LINE__);
	same(xtl_frame_header(xtl_print_data, 4096), {0xc3, 0, 0, 0x10, 0x07, 0x60, 0x11}, __LINE__);
	same(xtl_frame_header(xtl_print_data, 5), {0xc3, 0, 0, 0, 0x0c, 0x60, 0x11}, __LINE__);
}

static void statuses() {
	CHECK(describe(rhino_status(0x40)) == "ready");
	CHECK(rhino_status(0x00).problems == no_cassette);
	CHECK(rhino_status(0x44).problems == printer_error);
	CHECK(rhino_status(0x50).problems == tape_jam);
	CHECK(describe(Status{}) == "no answer");

	CHECK(describe(xtl_status({0, 0, 0, 0, 0, 0, 0, 0})) == "ready");
	// The three examples worked through in the analysis of DYMO's library.
	const Status open = xtl_status({0x14, 0x00, 0x08, 0x01, 0, 0, 0, 0});
	CHECK(open.problems == (door_open | no_cassette));
	CHECK(!open.busy);
	CHECK(xtl_status({0x03, 0, 0, 0, 0, 0, 0, 0}).problems == something_odd);
	CHECK(!(something_odd & stoppers) && !(out_of_tape & stoppers) && (no_cassette & stoppers));
	const Status jam = xtl_status({0x00, 0x30, 0x07, 0x00, 0, 0, 3, 0});
	CHECK(jam.problems == (tape_jam | printer_error));
	// What the Windows language monitor tests for.
	CHECK(xtl_status({0x10, 0, 0, 0, 0, 0, 0, 0}).problems & no_cassette);
	CHECK(xtl_status({0x04, 0, 0, 0, 0, 0, 0, 0}).problems & door_open);
	CHECK(xtl_status({0x02, 0, 0, 0, 0, 0, 0, 0}).problems & no_power);
	CHECK(xtl_status({0, 0, 2, 0, 0, 0, 0, 0}).busy);
	CHECK(xtl_status({0, 0, 3, 0, 0, 0, 0, 0}).busy);
	CHECK(!xtl_status({0, 0, 4, 0, 0, 0, 0, 0}).busy);
	CHECK(xtl_status({0x20, 0, 0, 0, 0, 0, 0, 0}).problems == 0);
	// Low tape is worth a mention but does not stop a job.
	CHECK(xtl_status({0, 0x08, 0, 0, 0, 0, 0, 0}).problems == tape_low);
	CHECK(!(tape_low & stoppers));
	CHECK(!xtl_status({0, 0}).answered);
}

static void cartridges() {
	const auto tube = xtl_cartridge(1868810);
	CHECK(tube && tube->mm == 12 && tube->heat_shrink && tube->continuous);
	const int parts[][2] = {{1868735, 6}, {1868736, 9}, {1868737, 12}, {1868738, 6}, {1868740, 12}, {1868741, 12}, {1868745, 54},
	                        {1868753, 24}, {1868797, 19}, {1868804, 41}, {1868805, 54}, {1868806, 12}, {1868808, 24}};
	for(const auto& p : parts) {
		const auto c = xtl_cartridge(p[0]);
		CHECK(c && c->mm == p[1] && !c->heat_shrink && c->continuous);
	}
	CHECK(xtl_cartridge(1868809)->mm == 6 && xtl_cartridge(1868812)->mm == 54);
	CHECK(!xtl_cartridge(1868666)->continuous);
	CHECK(!xtl_cartridge(1868718)->continuous);
	CHECK(!xtl_cartridge(1234567));
}

static void tables() {
	for(const auto& model : models()) {
		CHECK(find_model(model.name) == &model);
		for(const auto& tape : model.tapes) {
			const int width = line_dots(model, tape);
			CHECK(tape.first >= 0 && tape.count > 0 && tape.first + tape.count <= width);
			CHECK(width % 8 == 0 || model.family == Family::Xtl);
			CHECK(find_tape(model, tape.name) == &tape);
			if(model.family == Family::Rhino)
				CHECK(tape.mark >= 0 && tape.mark < tape.mark2 && tape.mark2 + 3 <= 128);
		}
	}
	const Model& rhino = *find_model("rhino6000plus");
	CHECK(find_tape(rhino, 12, true) == find_tape(rhino, "12"));
	const Model& xtl = *find_model("xtl300");
	CHECK(find_tape(xtl, 6, true) == find_tape(xtl, "6hs"));
	CHECK(find_tape(xtl, 9, true) == nullptr);
	CHECK(line_dots(xtl, *find_tape(xtl, "24")) == 256);
	CHECK(line_dots(xtl, *find_tape(xtl, "6")) == 71);
}

static void layout() {
	const Model& rhino = *find_model("rhino6000plus");
	const Tape& nine = *find_tape(rhino, "9");
	Options options;

	// The left of a page is the highest dot of the band on a Rhino.
	Dots page(50, 1);
	page.at(0, 0) = 1;
	int lost = -1;
	Dots lines = lay_on_tape(page, rhino, nine, options, &lost);
	CHECK(lines.width == 128 && lines.at(85, 0) && lost == 0);

	// A page wider than the band is centred and cropped.
	Dots wide(64, 1);
	wide.at(0, 0) = wide.at(7, 0) = 1;
	lines = lay_on_tape(wide, rhino, nine, options, &lost);
	CHECK(lost == 1 && lines.at(85, 0));

	options.offset = 3;
	lines = lay_on_tape(page, rhino, nine, options, &lost);
	CHECK(lines.at(82, 0) && lost == 0);
	options.offset = -50;
	lines = lay_on_tape(page, rhino, nine, options, &lost);
	CHECK(lost == 1 && lines.row_is_blank(0));

	// On an XTL the left of a page is the first pixel of the band.
	const Model& xtl = *find_model("xtl300");
	const Tape& twelve = *find_tape(xtl, "12");
	Dots band(99, 1);
	band.at(0, 0) = 1;
	lines = lay_on_tape(band, xtl, twelve, Options{}, &lost);
	CHECK(lines.width == 142 && lines.at(26, 0) && lost == 0);

	// A label as read: its top row is the lowest dot on a Rhino, and the
	// last pixel on an XTL. Its left column is printed first.
	Dots label(3, 50);
	label.at(0, 0) = 1;
	lines = lay_on_tape(label_to_page(label), rhino, nine, Options{});
	CHECK(lines.height == 3 && lines.at(36, 0));
	Dots tall(3, 99);
	tall.at(0, 0) = 1;
	lines = lay_on_tape(label_to_page(tall), xtl, twelve, Options{});
	CHECK(lines.at(124, 0));
}

static void pattern() {
	for(const auto& model : models()) {
		const Tape& tape = model.tapes.back();
		Options options;
		options.whole_head = true;
		const Dots page = test_pattern(model, tape);
		int lost = -1;
		const Dots lines = lay_on_tape(page, model, tape, options, &lost);
		CHECK(lost == 0);
		CHECK(page.width == line_dots(model, tape));
		// The first line is a solid bar, and position 8 has a tick where 9
		// has none.
		for(int x = 0; x < lines.width; x++)
			CHECK(lines.at(x, 0));
		const int y = 4 * (model.dpi / 30);
		CHECK(lines.at(0, y) && lines.at(8, y) && !lines.at(9, y) && !lines.at(7, y));
	}
}

// A pretend printer: records what is written. Each write releases the next
// reply in its script, as a real printer only answers when asked.
struct Pretend {
	vector<Bytes> written;
	vector<Bytes> script;
	Bytes waiting;

	Port port() {
		Port p;
		p.write = [this](const Bytes& b) {
			if(written.size() < script.size())
				append(waiting, script[written.size()]);
			written.push_back(b);
		};
		p.read = [this](size_t want, int) {
			const size_t n = std::min(want, waiting.size());
			Bytes out(waiting.begin(), waiting.begin() + n);
			waiting.erase(waiting.begin(), waiting.begin() + n);
			return out;
		};
		return p;
	}
};

static Bytes join(const vector<Bytes>& pieces, size_t from) {
	Bytes all;
	for(size_t i = from; i < pieces.size(); i++)
		append(all, pieces[i]);
	return all;
}

static void conversations() {
	const auto quiet = [](const string&) {};
	Dots page(40, 10);
	page.at(5, 5) = 1;
	const Bytes xtl_ready = {0xc3, 0, 0, 0, 0x11, 0x60, 0x10, 0x01, 0x80, 0, 0, 0, 0, 0, 0, 0, 0};
	const Bytes rhino_idle = {0, 0, 0, 0, 0, 0x11, 0x11, 0};
	Options options;
	options.job_gap_ms = 0;

	{
		// XTL: status, then header and data written separately.
		Pretend printer;
		printer.script = {xtl_ready};
		const Model& model = *find_model("xtl300");
		const Tape& tape = *find_tape(model, "12");
		print(printer.port(), model, tape, {page}, options, quiet);
		CHECK(printer.written.size() == 3);
		same(printer.written[0], {0xc3, 0, 0, 0, 0x09, 0x60, 0x10, 0x01, 0x80}, __LINE__);
		same(printer.written[1], xtl_frame_header(xtl_print_data, printer.written[2].size()), __LINE__);
		same(printer.written[2], xtl_stream({lay_on_tape(page, model, tape, options)}, model, options), __LINE__);
	}
	{
		// A long XTL job goes in frames of 4096, which join back up.
		Pretend printer;
		printer.script = {xtl_ready};
		const Model& model = *find_model("xtl300");
		const Tape& tape = *find_tape(model, "24");
		Dots big(241, 400);
		std::fill(big.dots.begin(), big.dots.end(), 1);
		print(printer.port(), model, tape, {big}, options, quiet);
		const Bytes stream = xtl_stream({lay_on_tape(big, model, tape, options)}, model, options);
		CHECK(stream.size() > 8192 && printer.written.size() == 1 + 2 * ((stream.size() + 4095) / 4096));
		Bytes joined;
		for(size_t i = 1; i + 1 < printer.written.size(); i += 2) {
			same(printer.written[i], xtl_frame_header(xtl_print_data, printer.written[i + 1].size()), __LINE__);
			CHECK(printer.written[i + 1].size() <= 4096);
			append(joined, printer.written[i + 1]);
		}
		same(joined, stream, __LINE__);
	}
	{
		// XTL cartridge number, and the short reply when there is none.
		Pretend printer;
		Bytes reply = {0xc3, 0, 0, 0, 0x89, 0x60, 0x10, 0x01, 0x47, 0x00, '1', '8', '6', '8', '8', '1', '0'};
		reply.resize(7 + 130, 0);
		printer.script = {reply};
		CHECK(ask_xtl_cartridge(printer.port()) == 1868810);
		Pretend empty;
		empty.script = {{0xc3, 0, 0, 0, 0x0a, 0x60, 0x10, 0x01, 0x47, 0x00}};
		CHECK(ask_xtl_cartridge(empty.port()) == 0);
	}
	{
		// A stale reply left over from before is not taken for the answer.
		Pretend printer;
		printer.waiting = {0xc3, 0, 0, 0, 0x11, 0x60, 0x10, 0x01, 0x80, 0x10, 0, 0, 0, 0, 0, 0, 0};
		printer.script = {xtl_ready};
		CHECK(ask_xtl_status(printer.port()).problems == 0);
		Pretend rhino;
		rhino.waiting = {0x00, 0x00};
		rhino.script = {{0x40}};
		CHECK(ask_rhino(rhino.port()).problems == 0);
	}
	{
		// No reply, a short one, and one for the wrong request.
		Pretend silent;
		CHECK(!ask_xtl_status(silent.port()).answered);
		CHECK(!ask_rhino(silent.port()).answered);
		CHECK(!ask_rhino_version(silent.port()));
		CHECK(ask_rhino_extended(silent.port()).empty());
		Pretend brief;
		brief.script = {{0xc3, 0, 0, 0, 0x11, 0x60, 0x10, 0x01, 0x80, 0, 0}};
		CHECK(!ask_xtl_status(brief.port()).answered);
		Pretend wrong;
		wrong.script = {{0xc3, 0, 0, 0, 0x11, 0x60, 0x10, 0x01, 0x47, 0, 0, 0, 0, 0, 0, 0, 0}};
		CHECK(!ask_xtl_status(wrong.port()).answered);
		// A version of no characters is still an answer.
		Pretend terse;
		terse.script = {{0x00}};
		const auto version = ask_rhino_version(terse.port());
		CHECK(version && version->empty());
	}
	{
		// Rhino 6000+, two labels with cutting: zeros first, then the cut
		// mode, then one job each.
		Pretend printer;
		printer.script = {{}, rhino_idle, {}, {0x40}, {}, rhino_idle};
		const Model& model = *find_model("rhino6000plus");
		const Tape& tape = *find_tape(model, "12");
		print(printer.port(), model, tape, {page, page}, options, quiet);
		CHECK(printer.written.size() == 7);
		same(printer.written[0], Bytes(16, 0), __LINE__);
		same(printer.written[1], {0x1b, 0x58}, __LINE__);
		same(printer.written[2], {0x1b, 0x70, 0x30}, __LINE__);
		same(printer.written[3], {0x1b, 0x41}, __LINE__);
		const Bytes job = rhino_job({lay_on_tape(page, model, tape, options)}, model, tape, options);
		same(printer.written[4], job, __LINE__);
		same(printer.written[5], {0x1b, 0x58}, __LINE__);
		same(printer.written[6], job, __LINE__);
	}
	{
		// The same without cutting: chain mark mode, a single job.
		Pretend printer;
		printer.script = {{}, rhino_idle, {}, {0x40}};
		const Model& model = *find_model("rhino6000plus");
		const Tape& tape = *find_tape(model, "12");
		Options chained = options;
		chained.cut = false;
		print(printer.port(), model, tape, {page, page}, chained, quiet);
		CHECK(printer.written.size() == 5);
		same(printer.written[2], {0x1b, 0x70, 0x31}, __LINE__);
		const Dots lines = lay_on_tape(page, model, tape, chained);
		same(printer.written[4], rhino_job({lines, lines}, model, tape, chained), __LINE__);
	}
	{
		// To a file: nothing is asked, but the cut mode is still set and
		// each label is still its own job.
		Pretend printer;
		Port port = printer.port();
		port.read = nullptr;
		const Model& model = *find_model("rhino6000plus");
		const Tape& tape = *find_tape(model, "12");
		print(port, model, tape, {page, page}, options, quiet);
		const Bytes job = rhino_job({lay_on_tape(page, model, tape, options)}, model, tape, options);
		Bytes want = {0x1b, 0x70, 0x30};
		append(want, job);
		append(want, job);
		same(join(printer.written, 0), want, __LINE__);

		// An original 6000 gets the job and nothing else.
		Pretend old;
		Port old_port = old.port();
		old_port.read = nullptr;
		const Model& plain = *find_model("rhino6000");
		print(old_port, plain, tape, {page}, options, quiet);
		same(join(old.written, 0), rhino_job({lay_on_tape(page, plain, tape, options)}, plain, tape, options), __LINE__);
	}
	{
		// A printer with no cassette is waited for, then given up on; unless
		// told to print regardless.
		Pretend printer;
		printer.script = vector<Bytes>(1000, Bytes{0x00});
		const Model& model = *find_model("rhino6000");
		bool threw = false;
		try {
			wait_until_ready(printer.port(), model, quiet, 300);
		}
		catch(const std::runtime_error&) {
			threw = true;
		}
		CHECK(threw);

		Pretend forced;
		Options regardless = options;
		regardless.ignore_status = true;
		print(forced.port(), model, *find_tape(model, "12"), {page}, regardless, quiet);
		CHECK(forced.written.size() == 2 && forced.written[1].size() > 100);

		// A 6000+ that stays busy is not printed on as if it were idle.
		Pretend busy;
		busy.script = vector<Bytes>(1000, Bytes{1, 0, 0, 0, 0, 0, 0, 0});
		threw = false;
		try {
			wait_while_rhino_busy(busy.port(), 200);
		}
		catch(const std::runtime_error&) {
			threw = true;
		}
		CHECK(threw);
	}
}

// Where each tape's printable band is, as docs/PROTOCOL.md gives it.
static void bands() {
	struct Band { const char* model; const char* tape; int first, last; };
	const Band want[] = {
		{"rhino6000plus", "6", 42, 79}, {"rhino6000plus", "9", 36, 85}, {"rhino6000plus", "12", 27, 94}, {"rhino6000plus", "19", 7, 118},
		{"rhino6000plus", "24", 0, 126}, {"rhino6000", "9", 36, 85},
		{"rhino6500", "6", 41, 78}, {"rhino6500", "9", 39, 88}, {"rhino6500", "12", 32, 99}, {"rhino6500", "19", 2, 113}, {"rhino6500", "24", 0, 127},
		{"xtl300", "6", 9, 64}, {"xtl300", "9", 12, 102}, {"xtl300", "12", 26, 124}, {"xtl300", "19", 23, 204}, {"xtl300", "24", 8, 248},
		{"xtl300", "6hs", 15, 59}, {"xtl300", "12hs", 26, 124}, {"xtl300", "24hs", 8, 248},
		{"xtl500", "6", 9, 64}, {"xtl500", "9", 10, 100}, {"xtl500", "12", 24, 122}, {"xtl500", "19", 23, 204}, {"xtl500", "24", 26, 266},
		{"xtl500", "41", 24, 466}, {"xtl500", "54", 20, 612}, {"xtl500", "6hs", 15, 59}, {"xtl500", "12hs", 24, 122}, {"xtl500", "24hs", 26, 266},
		{"xtl500", "54hs", 24, 609},
	};
	for(const auto& b : want) {
		const Tape* tape = find_tape(*find_model(b.model), b.tape);
		CHECK(tape && tape->first == b.first && tape->first + tape->count - 1 == b.last);
	}
}

static void xtl_corner_cases() {
	const Model& model = *find_model("xtl300");
	Options options;

	// A blank first label: the line width still gets sent, with the first
	// line that has dots.
	Dots blank(16, 3), inked(16, 1);
	inked.at(0, 0) = 1;
	const Bytes want = {0x01, 0x1e, 0x01, 0x08, 1, 0, 0, 0,
	                    0x01, 0x0a, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02,
	                    0x01, 0x07,
	                    0x01, 0x03, 0x58, 0x02, 0, 0, 0x01, 0x04, 0x98, 0, 0, 0, 0x01, 0x0c, 0x02, 0x00,
	                    0x01, 0x0b, 0x00, 0x01, 0x0a, 0x01, 0x01, 0x01, 0x80, 0x01, 0x02, 0x01, 0x1f};
	same(xtl_stream({blank, inked}, model, options), want, __LINE__);

	// More blank lines at the top than the 16-bit distance can hold: the
	// rest go as lines.
	Dots deep(8, 7672);
	deep.at(0, 7671) = 1;
	const Bytes stream = xtl_stream({deep}, model, options);
	const Bytes head = {0x01, 0x03, 0xfa, 0xff, 0, 0, 0x01, 0x04, 0x98, 0, 0, 0, 0x01, 0x0c, 0x01, 0x00,
	                    0x01, 0x0a, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x0b, 0x00, 0x01, 0x0a, 0x01, 0x01, 0x01, 0x80, 0x01, 0x02, 0x01, 0x1f};
	same(Bytes(stream.begin() + 8, stream.end()), head, __LINE__);

	// A silly offset loses the picture and nothing worse.
	options.offset = 2000000000;
	int lost = 0;
	Dots dot(8, 1);
	dot.at(0, 0) = 1;
	CHECK(lay_on_tape(dot, model, model.tapes[0], options, &lost).row_is_blank(0) && lost == 1);
}

int main() {
	rhino_worked_example();
	rhino_pages();
	rhino_chain_marks();
	xtl_worked_example();
	xtl_pages();
	xtl_frames();
	statuses();
	cartridges();
	tables();
	layout();
	pattern();
	conversations();
	bands();
	xtl_corner_cases();

	if(failures) {
		cerr << "test_dymo: " << failures << " failed" << endl;
		return 1;
	}
	cerr << "test_dymo: all passed" << endl;
	return 0;
}
