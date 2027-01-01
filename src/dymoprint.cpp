// dymoprint: print one picture on a DYMO Rhino 6000, Rhino 6000+ or XTL 300
// label printer.
#include "device.hpp"
#include "picture.hpp"
#include "printers.hpp"

#include <iostream>
#include <string>

#include <unistd.h>

using namespace std;

static const char* usage = R"(usage: dymoprint [options] picture.pgm
       dymoprint [options] -p
       dymoprint [options] -s

  -m MODEL   rhino6000plus (default), rhino6000 or xtl300
  -t TAPE    width in mm: 6 9 12 19 24, or 6hs on an XTL (default 12)
  -d PATH    printer device (default /dev/usb/lp0). A plain file works too,
             to see the bytes without a printer
  -p         print a ruler across the whole print head
  -s         ask the printer for its status, and stop

The picture is a raw 8-bit PGM drawn the way the label is read: its left edge
comes out of the printer first and its height runs across the tape.
)";

static int run(int argc, char** argv) {
	string model = "rhino6000plus", width = "12", path = "/dev/usb/lp0";
	bool pattern = false, status = false;

	for(int c; (c = getopt(argc, argv, "m:t:d:ps")) != -1;) {
		if(c == 'm')
			model = optarg;
		else if(c == 't')
			width = optarg;
		else if(c == 'd')
			path = optarg;
		else if(c == 'p')
			pattern = true;
		else if(c == 's')
			status = true;
		else
			return cerr << usage, 2;
	}
	if(argc - optind != (pattern || status ? 0 : 1))
		return cerr << usage, 2;

	const Printer& printer = find_printer(model);
	if(status) {
		Device device(path, true);
		show_status(device, printer);
		return 0;
	}

	// Anything wrong with the picture shows before the printer is touched.
	Tape tape = find_tape(printer, width);
	Image label(0, 0);
	if(pattern) {
		tape = {"", tape.line, 0, tape.line};
		label = test_pattern(printer, tape.line);
	}
	else {
		label = diffuse(read_pgm(argv[optind]));
		if(label.height > tape.count)
			cerr << "The picture is " << label.height << " dots high and the tape takes " << tape.count << ": the edges will be lost." << endl;
	}
	const Image lines = lay_on_tape(label, printer, tape);

	Device device(path, false);
	if(printer.xtl)
		send_xtl(device, xtl_job(lines));
	else
		device.write(rhino_job(lines, printer));
	return 0;
}

int main(int argc, char** argv) {
	try {
		return run(argc, argv);
	}
	catch(const exception& e) {
		cerr << "dymoprint: " << e.what() << endl;
		return 1;
	}
}
