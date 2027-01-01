# Needs g++ 13 or newer for C++23 (make CXX=g++-13 if g++ is older), and
# cxxopts (apt install libcxxopts-dev).
CXXFLAGS=-Wall -Wextra -std=c++23 -g -O2 -MMD -MP
OBJECTS=src/dymoprint.o src/picture.o src/printers.o src/cartridge.o src/file.o

dymoprint: $(OBJECTS)
	$(CXX) -o $@ $^

# The compiler writes each object's header dependencies beside it (-MMD).
-include $(OBJECTS:.o=.d)

.PHONY: clean
clean:
	rm -f dymoprint $(OBJECTS) $(OBJECTS:.o=.d)
