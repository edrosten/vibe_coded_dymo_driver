# DYMO Rhino / XTL label printer driver for Linux.
#
#   make            the command line tool and the tests (needs only a C++17 compiler)
#   make app        the IPP printer application (needs the packages below)
#   make filter     the classic CUPS filter and PPDs (needs libcups2-dev, cups-ppdc)
#   make check      run the tests
#
# The printer application needs the development files for CUPS, libusb and
# Avahi:
#   sudo apt install libcups2-dev libcupsimage2-dev libusb-1.0-0-dev libavahi-client-dev
# or, without root, ./tools/fetch_deps.sh, which unpacks them into deps/.
# PAPPL itself is built from the pinned copy in vendor/pappl:
#   git submodule update --init

CXX=g++ -Wall -Wextra -std=c++17 -g -ggdb -O2

# Headers fetched without root, if they are there.
ifneq ($(wildcard deps/pkgconfig),)
export PKG_CONFIG_PATH:=$(CURDIR)/deps/pkgconfig:$(PKG_CONFIG_PATH)
endif

PAPPL=build/pappl
CUPS_CFLAGS=$(shell pkg-config --cflags cups 2>/dev/null || cups-config --cflags)
CUPS_LIBS=$(shell pkg-config --libs cups 2>/dev/null || cups-config --image --libs)

all: build/dymoprint build/dymodecode tests

app: build/dymo-printer-app

filter: build/rastertodymo build/ppd

tests: build/test_picture build/test_dymo

check: tests
	build/test_picture
	build/test_dymo
	tests/roundtrip.sh

build/dymoprint: src/dymoprint.cpp src/dymo.hpp src/picture.hpp
	@mkdir -p build
	$(CXX) -o $@ $<

build/dymodecode: src/dymodecode.cpp src/dymo.hpp src/picture.hpp
	@mkdir -p build
	$(CXX) -o $@ $<

build/test_%: tests/test_%.cpp src/dymo.hpp src/picture.hpp
	@mkdir -p build
	$(CXX) -fsanitize=address,undefined -o $@ $<

# PAPPL builds in its own source tree, so build a copy and leave the submodule clean.
$(PAPPL)/pappl/libpappl.a:
	@test -f vendor/pappl/configure || { echo "vendor/pappl is empty: run git submodule update --init"; exit 1; }
	@mkdir -p build
	rm -rf $(PAPPL)
	cp -a vendor/pappl $(PAPPL)
	rm -rf $(PAPPL)/.git
	cd $(PAPPL) && ./configure --disable-shared --disable-libpam --with-dnssd=avahi --with-tls=gnutls > configure.log 2>&1 || { tail -20 configure.log; exit 1; }
	$(MAKE) -C $(PAPPL)/pappl libpappl.a > $(PAPPL)/make.log 2>&1 || { tail -20 $(PAPPL)/make.log; exit 1; }

# The libraries PAPPL was configured with, from its own Makedefs.
build/dymo-printer-app: src/dymo-printer-app.cpp src/dymo.hpp src/picture.hpp $(PAPPL)/pappl/libpappl.a
	$(CXX) -I$(PAPPL) $(CUPS_CFLAGS) -o $@ $< $(PAPPL)/pappl/libpappl.a \
		$$(sed -n 's/^LIBS[[:space:]]*=//p' $(PAPPL)/Makedefs) -lm

build/rastertodymo: src/rastertodymo.cpp src/dymo.hpp src/picture.hpp
	@mkdir -p build
	$(CXX) $(CUPS_CFLAGS) -o $@ $< $(CUPS_LIBS)

build/ppd: src/dymo.drv
	ppdc -d build/ppd src/dymo.drv

clean:
	rm -fr build

.PHONY: all app filter tests check clean
