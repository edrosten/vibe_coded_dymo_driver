// Reading back what is loaded. Only an XTL can say: its cartridges carry a
// chip. A Rhino reports nothing about its tape (on a 6000+ the user types
// the width in on the printer's keypad).
#pragma once

#include <string>

// Ask the XTL at `device` (/dev/usb/lpN) for its cartridge's DYMO part
// number: seven digits, as printed on the cartridge. Throws if there is no
// answer or no readable cartridge.
int xtl_cartridge(const std::string& device);

// The tape that part number is, as print_job names tapes. Throws for a
// cartridge this driver cannot print on (pre-sized labels, or wider than an
// XTL 300 takes).
std::string xtl_tape(int part);
