// Pictures: grey in, dots out. Nothing in here knows about any printer.
#pragma once

#include <string>
#include <vector>

// A rectangle of pixels. Used for grey pictures (255 is white) and for dots
// (1 prints a dot).
class Image {
public:
	Image(int width, int height) : width(width), height(height), rows(height, std::vector<unsigned char>(width, 0)) {}

	unsigned char& at(int x, int y) { return rows[y][x]; }
	unsigned char at(int x, int y) const { return rows[y][x]; }

	const int width, height;

private:
	std::vector<std::vector<unsigned char>> rows;
};

// Raw 8-bit PGM (P5) only: "convert picture.png picture.pgm" makes one.
Image read_pgm(const std::string& path);

// Grey to dots by error diffusion.
Image diffuse(const Image& grey);
