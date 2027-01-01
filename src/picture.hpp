// Pictures: 8-bit grey in, 1-bit dots out. Nothing in here knows about any
// printer.
//
// The greyscale conversion is the one from
// https://github.com/edrosten/adafruit-thermal-printer-driver
// (rastertoadafruitmini.cpp): a 1/2.2 gamma curve, then Jarvis-Judice-Ninke
// error diffusion, scanning every row left to right.
#ifndef DYMO_PICTURE_HPP
#define DYMO_PICTURE_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace picture {

using std::array;
using std::vector;

// 8 bits per pixel, 255 is white, rows top to bottom.
struct Grey {
	int width = 0;
	int height = 0;
	vector<unsigned char> pixels;

	Grey() = default;
	Grey(int w, int h, unsigned char fill = 255) : width(w), height(h), pixels(static_cast<size_t>(w) * h, fill) {}
	unsigned char& at(int x, int y) { return pixels[static_cast<size_t>(y) * width + x]; }
	unsigned char at(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
	const unsigned char* row(int y) const { return pixels.data() + static_cast<size_t>(y) * width; }
	unsigned char* row(int y) { return pixels.data() + static_cast<size_t>(y) * width; }
};

// One byte per dot, 1 means print a dot. Same layout as Grey.
struct Dots {
	int width = 0;
	int height = 0;
	vector<unsigned char> dots;

	Dots() = default;
	Dots(int w, int h) : width(w), height(h), dots(static_cast<size_t>(w) * h, 0) {}
	unsigned char& at(int x, int y) { return dots[static_cast<size_t>(y) * width + x]; }
	unsigned char at(int x, int y) const { return dots[static_cast<size_t>(y) * width + x]; }
	const unsigned char* row(int y) const { return dots.data() + static_cast<size_t>(y) * width; }
	unsigned char* row(int y) { return dots.data() + static_cast<size_t>(y) * width; }
	bool row_is_blank(int y) const {
		return std::all_of(row(y), row(y) + width, [](unsigned char d) { return d == 0; });
	}
};

////////////////////////////////////////////////////////////////////////////////
//
// Grey to dots
//

constexpr array<array<int, 5>, 3> diffusion_coefficients = {{
		{{0, 0, 0, 7, 5}},
		{{3, 5, 7, 5, 3}},
		{{1, 3, 5, 3, 1}}
}};
constexpr double diffusion_divisor = 48;

// The exponent is the reference driver's. It pushes mid greys towards white,
// which suits a printer whose dots spread. Tune here if the tape disagrees.
constexpr double gamma_exponent = 1 / 2.2;

inline double degamma(int p) {
	return std::pow(p / 255., gamma_exponent);
}

// Error diffusion. Solid black and solid white always come out exactly, so
// text and barcodes are untouched. As in the reference driver, a row that is
// entirely white is passed over without disturbing the error carried so far.
inline Dots diffuse(const Grey& in) {
	Dots out(in.width, in.height);
	vector<vector<double>> errors(diffusion_coefficients.size(), vector<double>(in.width, 0.0));

	for(int y = 0; y < in.height; y++) {
		const unsigned char* line = in.row(y);
		if(std::all_of(line, line + in.width, [](unsigned char p) { return p == 255; }))
			continue;

		for(int i = 0; i < in.width; i++) {
			double pixel = degamma(line[i]) + errors[0][i];
			double actual = pixel > 0.5 ? 1 : 0;
			double error = pixel - actual;

			for(int r = 0; r < static_cast<int>(diffusion_coefficients.size()); r++)
				for(int c = -2; c <= 2; c++)
					if(i + c >= 0 && i + c < in.width)
						errors[r][i + c] += error * diffusion_coefficients[r][c + 2] / diffusion_divisor;

			out.at(i, y) = actual != 1;
		}

		// Roll the buffer round.
		std::rotate(errors.begin(), errors.begin() + 1, errors.end());
		std::fill(errors.back().begin(), errors.back().end(), 0.0);
	}
	return out;
}

// Plain cut at mid grey, for text and barcodes that were rendered with
// anti-aliasing and should not be speckled.
inline Dots threshold(const Grey& in, int level = 128) {
	Dots out(in.width, in.height);
	for(size_t i = 0; i < in.pixels.size(); i++)
		out.dots[i] = in.pixels[i] < level;
	return out;
}

////////////////////////////////////////////////////////////////////////////////
//
// Geometry
//

// Quarter turn clockwise: the left column becomes the top row.
template<class Picture>
Picture rotate_clockwise(const Picture& in) {
	Picture out(in.height, in.width);
	for(int y = 0; y < in.height; y++)
		for(int x = 0; x < in.width; x++)
			out.at(in.height - 1 - y, x) = in.at(x, y);
	return out;
}

// Quarter turn anticlockwise: the right column becomes the top row.
template<class Picture>
Picture rotate_anticlockwise(const Picture& in) {
	Picture out(in.height, in.width);
	for(int y = 0; y < in.height; y++)
		for(int x = 0; x < in.width; x++)
			out.at(y, in.width - 1 - x) = in.at(x, y);
	return out;
}

// Put a picture of dots onto a strip `width` dots wide, centred. Whatever
// hangs over either side is cut off; the return value says how many columns
// with dots in them were lost that way.
inline Dots centre_on_strip(const Dots& in, int width, int* dotted_columns_lost = nullptr) {
	Dots out(width, in.height);
	// Division rounds towards zero, so an odd difference puts the spare
	// column on the same side whether the picture is narrower or wider than
	// the strip, and centring there and back again is the identity.
	const int shift = (width - in.width) / 2;
	vector<bool> lost(in.width, false);

	for(int y = 0; y < in.height; y++)
		for(int x = 0; x < in.width; x++) {
			if(!in.at(x, y))
				continue;
			if(x + shift >= 0 && x + shift < width)
				out.at(x + shift, y) = 1;
			else
				lost[x] = true;
		}

	if(dotted_columns_lost)
		*dotted_columns_lost = static_cast<int>(std::count(lost.begin(), lost.end(), true));
	return out;
}

// Drop blank rows from the top and the bottom. A picture with no dots at all
// comes back with no rows.
inline Dots crop_blank_rows(const Dots& in) {
	int first = 0, last = in.height;
	while(first < last && in.row_is_blank(first))
		first++;
	while(last > first && in.row_is_blank(last - 1))
		last--;

	Dots out(in.width, last - first);
	std::copy(in.row(first), in.row(first) + static_cast<size_t>(out.height) * in.width, out.dots.begin());
	return out;
}

////////////////////////////////////////////////////////////////////////////////
//
// Netpbm files: enough to get test pictures in and out without a library.
//

namespace detail {
	inline int pnm_number(std::istream& in) {
		// Skips white space and # comments, then reads a decimal number.
		for(;;) {
			int c = in.peek();
			if(c == '#')
				in.ignore(1 << 30, '\n');
			else if(c == ' ' || c == '\t' || c == '\n' || c == '\r')
				in.get();
			else
				break;
		}
		int n = -1;
		in >> n;
		if(!in || n < 0)
			throw std::runtime_error("bad PNM header");
		return n;
	}
}

// Reads P1, P2, P4, P5 (bitmap or greymap, plain or raw).
inline Grey read_pnm(std::istream& in) {
	char p = 0, kind = 0;
	in.get(p);
	in.get(kind);
	if(p != 'P' || (kind != '1' && kind != '2' && kind != '4' && kind != '5'))
		throw std::runtime_error("not a PBM or PGM file (colour pictures must be converted to grey first)");

	const int width = detail::pnm_number(in);
	const int height = detail::pnm_number(in);
	const bool bitmap = kind == '1' || kind == '4';
	const int maxval = bitmap ? 1 : detail::pnm_number(in);
	if(width <= 0 || height <= 0 || width > 100000 || height > 1000000 || maxval < 1 || maxval > 65535)
		throw std::runtime_error("unreasonable PNM dimensions");

	Grey out(width, height);

	if(kind == '1') {
		// Plain bitmap: 1 is black, digits need not be separated.
		for(auto& px : out.pixels) {
			char c = 0;
			do in.get(c); while(in && c != '0' && c != '1');
			px = c == '1' ? 0 : 255;
		}
	}
	else if(kind == '2') {
		for(auto& px : out.pixels)
			px = static_cast<unsigned char>(detail::pnm_number(in) * 255 / maxval);
	}
	else {
		in.get(); // the single white space after the header
		if(kind == '4') {
			vector<char> line((width + 7) / 8);
			for(int y = 0; y < height; y++) {
				in.read(line.data(), line.size());
				for(int x = 0; x < width; x++)
					out.at(x, y) = (line[x / 8] >> (7 - x % 8)) & 1 ? 0 : 255;
			}
		}
		else {
			const int bytes = maxval > 255 ? 2 : 1;
			vector<char> line(static_cast<size_t>(width) * bytes);
			for(int y = 0; y < height; y++) {
				in.read(line.data(), line.size());
				for(int x = 0; x < width; x++) {
					int v = static_cast<unsigned char>(line[x * bytes]);
					if(bytes == 2)
						v = v << 8 | static_cast<unsigned char>(line[x * bytes + 1]);
					out.at(x, y) = static_cast<unsigned char>(v * 255 / maxval);
				}
			}
		}
	}

	if(!in)
		throw std::runtime_error("PNM file is truncated");
	return out;
}

// Writes dots as a raw PBM (P4).
inline void write_pbm(std::ostream& out, const Dots& d) {
	out << "P4\n" << d.width << " " << d.height << "\n";
	vector<char> line((d.width + 7) / 8);
	for(int y = 0; y < d.height; y++) {
		std::fill(line.begin(), line.end(), 0);
		for(int x = 0; x < d.width; x++)
			if(d.at(x, y))
				line[x / 8] |= static_cast<char>(0x80 >> (x % 8));
		out.write(line.data(), line.size());
	}
}

} // namespace picture

#endif
