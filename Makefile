# Needs g++ 13 or newer for C++23 (make CXX=g++-13 if g++ is older), and
# cxxopts (apt install libcxxopts-dev).
CXXFLAGS=-Wall -Wextra -std=c++23 -g -O2
OBJECTS=src/dymoprint.o src/picture.o src/printers.o src/cartridge.o

dymoprint: $(OBJECTS)
	$(CXX) -o $@ $^

$(OBJECTS): $(wildcard src/*.hpp)

clean:
	rm -f dymoprint $(OBJECTS)
