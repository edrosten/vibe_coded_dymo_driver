// Checks picture.hpp against the loop in the reference driver
// (rastertoadafruitmini.cpp, "Enhance resolution" off), transcribed below.
#include "../src/picture.hpp"

#include <iostream>
#include <random>
#include <sstream>

using namespace picture;
using std::cerr;
using std::endl;

int failures = 0;

#define CHECK(x) do { if(!(x)) { cerr << __FILE__ << ":" << __LINE__ << ": failed: " #x << endl; failures++; } } while(0)

// The reference: one row at a time, three rows of error, blank rows skipped.
Dots reference(const Grey& in) {
	Dots out(in.width, in.height);
	vector<vector<double>> errors(3, vector<double>(in.width, 0.0));
	for(int y = 0; y < in.height; y++) {
		vector<unsigned char> buffer(in.row(y), in.row(y) + in.width);
		if(std::find_if(buffer.begin(), buffer.end(), [](auto c) { return c != 255; }) == buffer.end())
			continue;
		for(int i = 0; i < (int)buffer.size(); i++) {
			double low_val = 0;
			double pixel = degamma(buffer[i]) + errors[0][i];
			double actual = pixel > (1 + low_val) / 2 ? 1 : low_val;
			double error = pixel - actual;
			for(int r = 0; r < (int)diffusion_coefficients.size(); r++)
				for(int cc = 0; cc < (int)diffusion_coefficients[0].size(); cc++) {
					int c = cc - 2;
					if(i + c >= 0 && i + c < (int)buffer.size())
						errors[r][i + c] += error * diffusion_coefficients[r][cc] / diffusion_divisor;
				}
			out.at(i, y) = actual != 1;
		}
		std::rotate(errors.begin(), errors.begin() + 1, errors.end());
		for(auto& p : errors.back())
			p = 0;
	}
	return out;
}

int main() {
	std::mt19937 rng(1234);

	// Same dots as the reference on random pictures of random size.
	for(int trial = 0; trial < 200; trial++) {
		Grey g(1 + rng() % 300, 1 + rng() % 60);
		for(auto& p : g.pixels)
			p = rng() % 7 == 0 ? 255 : rng() % 256;
		for(int y = 0; y < g.height; y++)
			if(rng() % 5 == 0)
				std::fill(g.row(y), g.row(y) + g.width, 255);
		CHECK(diffuse(g).dots == reference(g).dots);
	}

	// Pure black and pure white survive, even next to noise.
	{
		Grey g(128, 400);
		for(auto& p : g.pixels) {
			int r = rng() % 3;
			p = r == 0 ? 0 : r == 1 ? 255 : rng() % 256;
		}
		Dots d = diffuse(g);
		bool ok = true;
		for(size_t i = 0; i < g.pixels.size(); i++)
			if((g.pixels[i] == 0 && !d.dots[i]) || (g.pixels[i] == 255 && d.dots[i]))
				ok = false;
		CHECK(ok);
	}

	// A flat field prints 1 - (v/255)^(1/2.2) of its dots.
	for(int v : {32, 64, 128, 192}) {
		Grey g(256, 256, v);
		Dots d = diffuse(g);
		double got = std::count(d.dots.begin(), d.dots.end(), 1) / double(d.dots.size());
		double want = 1 - degamma(v);
		CHECK(std::abs(got - want) < 0.01);
	}

	// Threshold.
	{
		Grey g(3, 1);
		g.pixels = {0, 127, 128};
		CHECK((threshold(g).dots == vector<unsigned char>{1, 1, 0}));
	}

	// Rotation: two quarter turns one way and two the other agree, and four make a whole.
	{
		Grey g(5, 3);
		for(size_t i = 0; i < g.pixels.size(); i++)
			g.pixels[i] = i;
		Grey cw = rotate_clockwise(g);
		CHECK(cw.width == 3 && cw.height == 5);
		CHECK(cw.at(2, 0) == g.at(0, 0));   // top left goes to top right
		CHECK(cw.at(0, 0) == g.at(0, 2));   // bottom left goes to top left
		Grey acw = rotate_anticlockwise(g);
		CHECK(acw.at(0, 4) == g.at(0, 0));  // top left goes to bottom left
		CHECK(rotate_anticlockwise(cw).pixels == g.pixels);
		CHECK(rotate_clockwise(rotate_clockwise(g)).pixels == rotate_anticlockwise(rotate_anticlockwise(g)).pixels);
	}

	// Centring on a strip.
	{
		Dots d(4, 1);
		d.dots = {1, 0, 0, 1};
		int lost = -1;
		Dots wide = centre_on_strip(d, 8, &lost);
		CHECK((wide.dots == vector<unsigned char>{0, 0, 1, 0, 0, 1, 0, 0}) && lost == 0);
		Dots narrow = centre_on_strip(d, 2, &lost);
		CHECK((narrow.dots == vector<unsigned char>{0, 0}) && lost == 2);
		Dots odd = centre_on_strip(d, 5, &lost);
		CHECK((odd.dots == vector<unsigned char>{1, 0, 0, 1, 0}) && lost == 0);
		// An odd difference leaves the spare column on the same side both ways round.
		Dots five(5, 1);
		five.dots = {1, 1, 1, 1, 1};
		CHECK(centre_on_strip(centre_on_strip(five, 8), 5).dots == five.dots);
		CHECK(centre_on_strip(centre_on_strip(d, 5), 4).dots == d.dots);
	}

	// Cropping.
	{
		Dots d(2, 5);
		d.at(1, 1) = 1;
		d.at(0, 3) = 1;
		Dots c = crop_blank_rows(d);
		CHECK(c.height == 3 && c.at(1, 0) == 1 && c.at(0, 2) == 1);
		CHECK(crop_blank_rows(Dots(3, 4)).height == 0);
	}

	// PNM in, in all four flavours, and PBM out.
	{
		std::istringstream p1("P1\n# comment\n3 2\n1 0 1\n010\n");
		Grey g = read_pnm(p1);
		CHECK(g.width == 3 && g.height == 2 && (g.pixels == vector<unsigned char>{0, 255, 0, 255, 0, 255}));

		std::istringstream p2("P2 2 1 15 0 15");
		CHECK((read_pnm(p2).pixels == vector<unsigned char>{0, 255}));

		std::istringstream p4(std::string("P4 10 1\n") + '\x80' + '\x40');
		Grey g4 = read_pnm(p4);
		CHECK(g4.at(0, 0) == 0 && g4.at(1, 0) == 255 && g4.at(9, 0) == 0 && g4.at(8, 0) == 255);

		std::istringstream p5(std::string("P5 2 1 255\n") + '\x00' + '\x80');
		CHECK((read_pnm(p5).pixels == vector<unsigned char>{0, 128}));

		std::istringstream p5w(std::string("P5 1 1 65535\n") + '\xff' + '\xff');
		CHECK(read_pnm(p5w).pixels[0] == 255);

		std::ostringstream out;
		write_pbm(out, threshold(g));
		std::istringstream back(out.str());
		CHECK(read_pnm(back).pixels == g.pixels);

		std::istringstream bad("P6 1 1 255\nabc");
		bool threw = false;
		try { read_pnm(bad); } catch(std::exception&) { threw = true; }
		CHECK(threw);
		std::istringstream cut(std::string("P5 4 4 255\n") + "ab");
		threw = false;
		try { read_pnm(cut); } catch(std::exception&) { threw = true; }
		CHECK(threw);
	}

	if(failures)
		cerr << failures << " check(s) failed" << endl;
	else
		cerr << "test_picture: all passed" << endl;
	return failures != 0;
}
