// dymoprint: print pictures on a DYMO Rhino or XTL label printer.
//
// Each picture (PBM or PGM) is one label, drawn the way it is read: the left
// edge comes out of the printer first and the height runs across the tape.
// See docs/TESTING.md for what to try first on a new printer.
#include "dymo.hpp"
#include "usblp.hpp"

#include <fstream>
#include <iostream>

using namespace dymo;
using std::cerr;
using std::cout;
using std::endl;

static const char* usage = R"(usage: dymoprint [options] picture.pgm ...

  --list            list the DYMO printers plugged in, and stop
  --status          ask the printer how it is, and stop
  --test-pattern    print a ruler across the whole print head
  --device PATH     printer device (default: the first DYMO printer found)
  --output FILE     write the job to FILE; no printer is asked anything
  --model NAME      rhino6000plus rhino6000 rhino6500 xtl300 xtl500
                    (default: worked out from the device)
  --tape NAME       6 9 12 19 24, and 6hs 12hs 24hs for XTL heat-shrink tube
                    (default: 12, or whatever an XTL says is loaded)
  --offset N        move the picture N dots towards its top edge
  --no-cut          do not cut between labels; mark the joins instead
  --threshold       black or white at mid grey (default: error diffusion)
  --page            pictures are already turned: each row is one line across
                    the tape, top row printed first
  --colour N        Rhino tape colour code 0..12 (default 0, black on white)
)";

struct Arguments {
	bool list = false, status = false, pattern = false, threshold = false, page = false;
	string device, output, model, tape;
	Options options;
	vector<string> pictures;
};

static Arguments parse(int argc, char** argv) {
	Arguments a;
	for(int i = 1; i < argc; i++) {
		const string arg = argv[i];
		const auto value = [&]() -> string {
			if(i + 1 >= argc)
				throw std::runtime_error(arg + " needs a value");
			return argv[++i];
		};

		if(arg == "--list")
			a.list = true;
		else if(arg == "--status")
			a.status = true;
		else if(arg == "--test-pattern")
			a.pattern = true;
		else if(arg == "--threshold")
			a.threshold = true;
		else if(arg == "--page")
			a.page = true;
		else if(arg == "--no-cut")
			a.options.cut = false;
		else if(arg == "--device")
			a.device = value();
		else if(arg == "--output")
			a.output = value();
		else if(arg == "--model")
			a.model = value();
		else if(arg == "--tape")
			a.tape = value();
		else if(arg == "--offset")
			a.options.offset = std::stoi(value());
		else if(arg == "--colour")
			a.options.colour = std::stoi(value());
		else if(arg == "--help" || arg == "-h") {
			cout << usage;
			exit(0);
		}
		else if(arg.compare(0, 2, "--") == 0)
			throw std::runtime_error("unknown option " + arg);
		else
			a.pictures.push_back(arg);
	}
	if(a.options.colour < 0 || a.options.colour > 12)
		throw std::runtime_error("--colour must be 0 to 12");
	return a;
}

static void list_printers() {
	const auto found = find_printers();
	if(found.empty())
		cout << "No DYMO printer found. Is it plugged in and switched on? Try: lsusb -d 0922:" << endl;
	for(const auto& f : found) {
		const Model* model = model_for(f.product, f.id);
		cout << f.device << "  0922:" << std::hex << f.product << std::dec << "  " << (model ? model->description : "unknown model") << "  " << f.id << endl;
	}
}

static string hex(const Bytes& bytes) {
	static const char* digit = "0123456789abcdef";
	string s;
	for(auto b : bytes) {
		s += digit[b >> 4];
		s += digit[b & 15];
		s += ' ';
	}
	return s;
}

static void show_status(const Port& port, const Model& model) {
	const Status status = ask_status(port, model);
	cout << model.description << ": " << describe(status) << endl;
	if(status.answered)
		cout << "status bytes: " << hex(status.raw) << endl;

	if(model.family == Family::Xtl) {
		const int part = ask_xtl_cartridge(port);
		const auto cartridge = xtl_cartridge(part);
		if(part == 0)
			cout << "cartridge: could not be read" << endl;
		else if(!cartridge)
			cout << "cartridge: part number " << part << ", which is not in the table" << endl;
		else
			cout << "cartridge: part number " << part << ", " << (cartridge->continuous ? std::to_string(cartridge->mm) + " mm " : "pre-sized ")
			     << (cartridge->heat_shrink ? "heat-shrink tube" : "labels") << endl;
	}
	else if(model.cut_mode) {
		const Bytes extended = ask_rhino_extended(port);
		cout << "extended status: " << (extended.empty() ? "no answer" : hex(extended)) << endl;
		cout << "firmware: " << ask_rhino_version(port) << endl;
	}
}

static Dots load(const string& path, bool threshold, bool already_page) {
	std::ifstream in(path, std::ios::binary);
	if(!in)
		throw std::runtime_error("cannot open " + path);
	const picture::Grey grey = picture::read_pnm(in);
	const Dots dots = threshold ? picture::threshold(grey) : picture::diffuse(grey);
	return already_page ? dots : label_to_page(dots);
}

static int run(int argc, char** argv) {
	Arguments a = parse(argc, argv);
	const Log log = [](const string& text) { cerr << text << endl; };

	if(a.list) {
		list_printers();
		return 0;
	}
	if(!a.status && !a.pattern && a.pictures.empty()) {
		cerr << usage;
		return 2;
	}

	const Model* model = a.model.empty() ? nullptr : find_model(a.model);
	if(!a.model.empty() && !model)
		throw std::runtime_error("unknown model " + a.model);

	Port port;
	if(!a.output.empty()) {
		if(!model)
			throw std::runtime_error("--output needs --model");
		port = open_port(a.output, false);
	}
	else {
		Found found;
		if(a.device.empty()) {
			const auto all = find_printers();
			if(all.empty())
				throw std::runtime_error("no DYMO printer found (try --list, or give --device)");
			found = all.front();
		}
		else {
			found.device = a.device;
			for(const auto& f : find_printers())
				if(f.device == a.device)
					found = f;
		}
		port = open_port(found.device, true);

		if(!model) {
			model = model_for(found.product, found.id);
			if(!model)
				throw std::runtime_error("cannot tell what model " + found.device + " is; give --model");
			if(model->family == Family::Rhino && found.id.find('+') == string::npos && string(model->name) != "rhino6500")
				model = guess_rhino(port, log);
		}
		log(string("Printer: ") + model->description + " on " + found.device);
	}

	if(a.status) {
		show_status(port, *model);
		return 0;
	}

	const Tape* tape = nullptr;
	if(!a.tape.empty()) {
		tape = find_tape(*model, a.tape);
		if(!tape)
			throw std::runtime_error("no tape called " + a.tape + " for this model");
	}
	else if(model->family == Family::Xtl && port.read) {
		const int part = ask_xtl_cartridge(port);
		const auto cartridge = xtl_cartridge(part);
		if(cartridge && !cartridge->continuous)
			throw std::runtime_error("cartridge " + std::to_string(part) + " holds pre-sized labels, which this driver cannot print yet");
		if(cartridge)
			tape = find_tape(*model, cartridge->mm, cartridge->heat_shrink);
		if(tape)
			log("Cartridge " + std::to_string(part) + ": tape " + tape->name);
		else
			log("Could not tell what cartridge is loaded (part number " + std::to_string(part) + ").");
	}
	if(!tape) {
		tape = find_tape(*model, "12");
		log("Assuming 12 mm tape. Say --tape if that is wrong.");
	}

	vector<Dots> pages;
	if(a.pattern) {
		pages.push_back(test_pattern(*model, *tape));
		a.options.whole_head = true;
		a.options.offset = 0;
	}
	for(const auto& path : a.pictures)
		pages.push_back(load(path, a.threshold, a.page));

	print(port, *model, *tape, pages, a.options, log);
	log("Sent " + std::to_string(pages.size()) + (pages.size() == 1 ? " label." : " labels."));
	return 0;
}

int main(int argc, char** argv) {
	try {
		return run(argc, argv);
	}
	catch(const std::exception& e) {
		cerr << "dymoprint: " << e.what() << endl;
		return 1;
	}
}
