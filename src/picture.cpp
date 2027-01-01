#include "picture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <stdexcept>

using namespace std;

static int pgm_number(istream& in) {
	while(in >> ws && in.peek() == '#')
		in.ignore(1 << 30, '\n');
	int n = -1;
	in >> n;
	return n;
}

Image read_pgm(const string& path) {
	ifstream in(path, ios::binary);
	string magic;
	in >> magic;
	const int width = pgm_number(in), height = pgm_number(in), maxval = pgm_number(in);
	if(!in || magic != "P5" || width < 1 || height < 1 || maxval != 255)
		throw runtime_error(format("cannot read {} as a raw 8-bit PGM file", path));

	Image grey(width, height);
	in.get();
	in.read(reinterpret_cast<char*>(grey.data.data()), grey.data.size());
	if(!in)
		throw runtime_error(format("{} is cut short", path));
	return grey;
}

// As in https://github.com/edrosten/adafruit-thermal-printer-driver
// (rastertoadafruitmini.cpp): a 1/2.2 gamma curve, then Jarvis-Judice-Ninke
// error diffusion. Solid black and solid white come out exactly.
constexpr array<array<int, 5>, 3> diffusion_coefficients = {{
		{{0, 0, 0, 7, 5}},
		{{3, 5, 7, 5, 3}},
		{{1, 3, 5, 3, 1}}
}};
constexpr double diffusion_divisor = 48;

Image diffuse(const Image& grey) {
	Image dots(grey.width, grey.height);
	array<vector<double>, 3> errors;
	errors.fill(vector<double>(grey.width, 0.0));

	for(int y = 0; y < grey.height; y++) {
		for(int i = 0; i < grey.width; i++) {
			const double pixel = pow(grey.at(i, y) / 255., 1 / 2.2) + errors[0][i];
			const double actual = pixel > 0.5 ? 1 : 0;
			const double error = pixel - actual;

			for(int r = 0; r < 3; r++)
				for(int c = -2; c <= 2; c++)
					if(i + c >= 0 && i + c < grey.width)
						errors[r][i + c] += error * diffusion_coefficients[r][c + 2] / diffusion_divisor;

			dots.at(i, y) = actual != 1;
		}

		// Roll the buffer round.
		ranges::rotate(errors, errors.begin() + 1);
		ranges::fill(errors.back(), 0.0);
	}
	return dots;
}
