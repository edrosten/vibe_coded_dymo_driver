# Needs a compiler with C++23: g++ 13 or newer (make CXX=g++-13 if g++ is older).
CXXFLAGS=-Wall -Wextra -std=c++23 -g -O2
OBJECTS=src/dymoprint.o src/picture.o src/printers.o src/device.o

dymoprint: $(OBJECTS)
	$(CXX) -o $@ $^

$(OBJECTS): $(wildcard src/*.hpp)

clean:
	rm -f dymoprint $(OBJECTS)
