// The printers: where each tape sits, and the bytes that make a print job.
//
// docs/PROTOCOL.md says where every number and byte comes from. It was all
// read out of DYMO's Windows driver. NONE OF IT HAS BEEN TRIED ON A PRINTER
// YET.
#pragma once

#include "picture.hpp"

#include <string>
#include <vector>

using Bytes = std::vector<unsigned char>;

// The bytes that print one label, as pieces to be written to the printer one
// after another, each with its own write.
//
// dots: the label as read. Its left edge is printed first and its height
//       runs across the tape, where it is centred on the printable part.
// model, tape: names from the tables in printers.cpp.
//
// Throws if the model or tape is unknown or the label is too high for the
// tape.
std::vector<Bytes> print_job(const Image& dots, const std::string& model, const std::string& tape);
