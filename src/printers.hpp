// The printers: where each tape sits, and the bytes that make a print job.
//
// docs/PROTOCOL.md says where every number and byte comes from. It was all
// read out of DYMO's Windows driver. NONE OF IT HAS BEEN TRIED ON A PRINTER
// YET.
#pragma once

#include "picture.hpp"

#include <iosfwd>
#include <string>

// Write the print job for one label. `dots` is the label as read: its left
// edge is printed first and its height runs across the tape, where it is
// centred on the printable part. Whatever does not fit is dropped.
//
// model: rhino6000, rhino6000plus or xtl300.
// tape: width in mm, 6 9 12 19 or 24; or 6hs, heat-shrink tube on an XTL.
void print_label(std::ostream& out, const Image& dots, const std::string& model, const std::string& tape);
