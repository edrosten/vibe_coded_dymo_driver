// dymoprint: turn a picture into a print job for a DYMO Rhino 6000,
// Rhino 6000+ or XTL 300 label printer. The job goes to standard output.
#include "cartridge.hpp"
#include "picture.hpp"
#include "printers.hpp"

#include <cxxopts.hpp>

#include <iostream>

using namespace std;

int main(int argc, char** argv) {
	try {
		cxxopts::Options options("dymoprint",
			"Print a picture on a DYMO label printer.\n\n"
			"The picture is a raw 8-bit PGM drawn the way the label is read: its left\n"
			"edge comes out of the printer first and its height runs across the tape.\n");
		options.add_options()
			("m,model", "rhino6000plus, rhino6000 or xtl300", cxxopts::value<string>()->default_value("rhino6000plus"))
			("t,tape", "width in mm: 6 9 12 19 24, or 6hs on an XTL", cxxopts::value<string>()->default_value("12"))
			("c,cartridge", "XTL only: ask the printer at this device which tape is loaded, and stop", cxxopts::value<string>(), "DEVICE")
			("h,help", "show this")
			("picture", "", cxxopts::value<string>());
		options.parse_positional({"picture"});
		options.positional_help("picture.pgm > /dev/usb/lp0");
		const auto args = options.parse(argc, argv);

		if(args.count("help")) {
			cout << options.help();
			return 0;
		}
		if(args.count("cartridge")) {
			const int part = xtl_cartridge(args["cartridge"].as<string>());
			const string tape = xtl_tape(part);
			cout << "cartridge " << part << ": tape " << tape << endl;
			return 0;
		}
		if(args.count("picture") != 1 || !args.unmatched().empty())
			throw runtime_error("give one picture (--help says how)");

		const Image dots = diffuse(read_pgm(args["picture"].as<string>()));
		for(const Bytes& piece : print_job(dots, args["model"].as<string>(), args["tape"].as<string>()))
			cout.write(reinterpret_cast<const char*>(piece.data()), piece.size()).flush();
		if(!cout)
			throw runtime_error("could not write the print job");
		return 0;
	}
	catch(const exception& e) {
		cerr << "dymoprint: " << e.what() << endl;
		return 1;
	}
}
