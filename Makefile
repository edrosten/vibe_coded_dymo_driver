# DYMO Rhino / XTL label printer driver for Linux.
#
#   make            the command line tools and the tests (needs only a C++17 compiler)
#   make app        the IPP printer application (needs the packages below)
#   make check      run the tests
#   make install    install everything (PREFIX, DESTDIR; see docs/IPP.md)
#
# The printer application needs the development files for CUPS, libusb and
# Avahi:
#   sudo apt install libcups2-dev libcupsimage2-dev libusb-1.0-0-dev libavahi-client-dev
# or, without root, ./tools/fetch_deps.sh, which unpacks them into deps/.
# PAPPL itself is built from the pinned copy in vendor/pappl:
#   git submodule update --init

CXX=g++ -Wall -Wextra -std=c++17 -g -ggdb -O2

PREFIX=/usr/local
BINDIR=$(PREFIX)/bin
# Where systemd looks for user units. For an install under $HOME use
# USERUNITDIR=$HOME/.config/systemd/user
USERUNITDIR=$(PREFIX)/lib/systemd/user
# The udev rule needs root wherever the rest goes. Set UDEVDIR= to leave it out.
UDEVDIR=/etc/udev/rules.d

# Headers fetched without root, if they are there. $(shell) does not see
# exported variables in this make, so pkg-config is told directly as well.
PKG_CONFIG=pkg-config
ifneq ($(wildcard deps/pkgconfig),)
PKG_CONFIG=PKG_CONFIG_PATH=$(CURDIR)/deps/pkgconfig:$$PKG_CONFIG_PATH pkg-config
export PKG_CONFIG_PATH:=$(CURDIR)/deps/pkgconfig:$(PKG_CONFIG_PATH)
endif

PAPPL=build/pappl
# PAPPL 1.4.13 stops listening after every connection it accepts, until its
# next timer (up to 30 seconds), because the test for "too many clients" was
# lost from papplSystemRun. This puts it back in the copy that gets built.
PAPPL_FIX=sed -i 's/^    else if (system->listeners\[0\]\.events)$$/    else if (system->num_clients >= system->max_clients \&\& system->listeners[0].events)/'
# PAPPL waits 10 seconds in a USB read for a printer that says nothing, and
# then reports an error and drops anything that did arrive. The driver reads
# before every request to clear out stale replies, and mostly there are none.
# This makes such a read give up after 50 ms and return what it got (usually
# nothing, 0).
PAPPL_USB_FIX=sed -i 's/(int)bytes, &icount, 10000)) < 0)$$/(int)bytes, \&icount, 50)) < 0 \&\& error != LIBUSB_ERROR_TIMEOUT)/'
CUPS_CFLAGS=$(shell $(PKG_CONFIG) --cflags cups 2>/dev/null || cups-config --cflags 2>/dev/null)

HEADERS=src/dymo.hpp src/picture.hpp src/usblp.hpp

all: build/dymoprint build/dymodecode tests

app: build/dymo-printer-app

tests: build/test_picture build/test_dymo

check: all
	build/test_picture
	build/test_dymo
	tests/roundtrip.sh

build/dymoprint: src/dymoprint.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) -o $@ $<

build/dymodecode: src/dymodecode.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) -o $@ $<

build/test_%: tests/test_%.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) -fsanitize=address,undefined -o $@ $<

# PAPPL builds in its own source tree, so build a copy and leave the submodule clean.
$(PAPPL)/pappl/libpappl.a:
	@test -f vendor/pappl/configure || { echo "vendor/pappl is empty: run git submodule update --init"; exit 1; }
	@mkdir -p build
	rm -rf $(PAPPL)
	cp -a vendor/pappl $(PAPPL)
	rm -rf $(PAPPL)/.git
	$(PAPPL_FIX) $(PAPPL)/pappl/system.c
	@grep -q 'num_clients >= system->max_clients' $(PAPPL)/pappl/system.c || { echo "the PAPPL listening fix did not apply"; exit 1; }
	$(PAPPL_USB_FIX) $(PAPPL)/pappl/device-usb.c
	@grep -q 'icount, 50)) < 0 && error != LIBUSB_ERROR_TIMEOUT' $(PAPPL)/pappl/device-usb.c || { echo "the PAPPL USB read fix did not apply"; exit 1; }
	cd $(PAPPL) && ./configure --disable-shared --disable-libpam --with-dnssd=avahi --with-tls=gnutls > configure.log 2>&1 || { tail -20 configure.log; exit 1; }
	$(MAKE) -C $(PAPPL)/pappl libpappl.a > $(PAPPL)/make.log 2>&1 || { tail -20 $(PAPPL)/make.log; exit 1; }

# The libraries PAPPL was configured with, from its own Makedefs.
build/dymo-printer-app: src/dymo-printer-app.cpp $(HEADERS) $(PAPPL)/pappl/libpappl.a
	$(CXX) -I$(PAPPL) $(CUPS_CFLAGS) -o $@ $< $(PAPPL)/pappl/libpappl.a \
		$$(sed -n 's/^LIBS[[:space:]]*=//p' $(PAPPL)/Makedefs) -lm

install: all app
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(USERUNITDIR)
	install -m 755 build/dymoprint build/dymodecode build/dymo-printer-app $(DESTDIR)$(BINDIR)
	sed 's|@BINDIR@|$(BINDIR)|' systemd/dymo-printer-app.service > $(DESTDIR)$(USERUNITDIR)/dymo-printer-app.service
	chmod 644 $(DESTDIR)$(USERUNITDIR)/dymo-printer-app.service
ifneq ($(UDEVDIR),)
	install -d $(DESTDIR)$(UDEVDIR)
	install -m 644 udev/70-dymo-label.rules $(DESTDIR)$(UDEVDIR)
endif

clean:
	rm -fr build

.PHONY: all app tests check install clean
