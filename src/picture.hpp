// Pictures: grey in, dots out. Nothing in here knows about any printer.
#pragma once

#include <string>
#include <vector>

// Used for grey pictures (255 is white) and for dots (1 prints a dot).
struct Image {
	int width, height;
	std::vector<unsigned char> data;

	Image(int w, int h) : width(w), height(h), data(static_cast<size_t>(w) * h, 0) {}
	unsigned char& at(int x, int y) { return data[static_cast<size_t>(y) * width + x]; }
	unsigned char at(int x, int y) const { return data[static_cast<size_t>(y) * width + x]; }
};

// Raw 8-bit PGM (P5) only: "convert picture.png picture.pgm" makes one.
Image read_pgm(const std::string& path);

// Grey to dots by error diffusion.
Image diffuse(const Image& grey);
