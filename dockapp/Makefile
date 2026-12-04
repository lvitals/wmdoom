# wmdoom — Doom face dockapp for Waymaker
#
# Built on the dockapp API of libwings (WINGs/WDockApp.h, WCanvas.h, WCmdRun.h).
# Needs libwings via pkg-config, or WINGS=/path/to/libwings (built tree).
#
#   make
#   make WINGS=/path/to/libwings
#   make install PREFIX=/usr/local
#
# SPDX-License-Identifier: GPL-3.0-or-later

.POSIX:
.SUFFIXES:
.SUFFIXES: .c .o

CC = cc
CFLAGS = -std=c99 -O2 -g -Wall -Wextra -Wpedantic
LDFLAGS =
LIBS = -lm -lz
PREFIX = /usr/local
DESTDIR =
DOOMDATADIR = $(PREFIX)/share/doom

# Optional: directory with include/WINGs and libwings.a
WINGS =

# /usr/local is often missing from the default pkg-config search path
PC_PATH = /usr/local/lib/pkgconfig:$(PKG_CONFIG_PATH)
WINGS_CFLAGS = $(shell env PKG_CONFIG_PATH="$(PC_PATH)" pkg-config --cflags libwings 2>/dev/null)
WINGS_LIBS = $(shell env PKG_CONFIG_PATH="$(PC_PATH)" pkg-config --libs libwings 2>/dev/null)

CPPFLAGS_BASE = -D_XOPEN_SOURCE=700 -DDOOMDATADIR=\"$(DOOMDATADIR)\" -I.

APP_OBJS = wmdoom.o doomface.o wadlib.o settings.o

all: wmdoom

wmdoom: check-wings $(APP_OBJS)
	@if [ -n "$(WINGS)" ]; then \
		$(CC) $(LDFLAGS) -o $@ $(APP_OBJS) $(WINGS)/libwings.a $(LIBS); \
	else \
		$(CC) $(LDFLAGS) -o $@ $(APP_OBJS) $(WINGS_LIBS) $(LIBS); \
	fi

check-wings:
	@if [ -n "$(WINGS)" ]; then \
		test -f "$(WINGS)/libwings.a" || { echo "wmdoom: $(WINGS)/libwings.a not found" >&2; exit 1; }; \
		test -d "$(WINGS)/include" || { echo "wmdoom: $(WINGS)/include not found" >&2; exit 1; }; \
	elif ! env PKG_CONFIG_PATH="$(PC_PATH)" pkg-config --exists libwings 2>/dev/null; then \
		echo "wmdoom: libwings not found (pkg-config libwings)." >&2; \
		echo "  Install libwings, or: make WINGS=/path/to/libwings" >&2; \
		exit 1; \
	fi

wmdoom.o: wmdoom.c doomface.h wadlib.h settings.h datadir
doomface.o: doomface.c doomface.h wadlib.h
wadlib.o: wadlib.c wadlib.h datadir

# DOOMDATADIR is in wmdoom.o and wadlib.o: built again when it changes (make, then
# make install PREFIX=/usr: the dockapp looks where the data was put)
datadir: FORCE
	@echo '$(DOOMDATADIR)' | cmp -s - $@ || echo '$(DOOMDATADIR)' > $@

FORCE:
settings.o: settings.c settings.h

.c.o:
	@if [ -n "$(WINGS)" ]; then \
		$(CC) $(CFLAGS) $(CPPFLAGS_BASE) -I$(WINGS)/include $(CPPFLAGS) -c -o $@ $<; \
	else \
		$(CC) $(CFLAGS) $(CPPFLAGS_BASE) $(WINGS_CFLAGS) $(CPPFLAGS) -c -o $@ $<; \
	fi

faces: ../wad/DOOM.WAD ../tools/extract_doom_faces
	../tools/extract_doom_faces ../wad/DOOM.WAD -o faces

../tools/extract_doom_faces:
	cd ../tools && $(MAKE)

# the icon (the Cacodemon of ex-doom.ico, as SVG): WPrefs' Dockapps page and the
# Dock find it by the program's name in the hicolor icon theme
ICONDIR = $(PREFIX)/share/icons/hicolor/scalable/apps
# the dockapps folder of the Waymaker ecosystem: WPrefs' Dockapps page lists the
# dockapps that have a file there (name, description, icon, the command)
DOCKAPPSDIR = $(PREFIX)/share/waymaker/dockapps

install: wmdoom
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(ICONDIR) $(DESTDIR)$(DOCKAPPSDIR)
	# put beside it, then renamed over it: the one in the Dock is replaced too, and goes on
	cp wmdoom $(DESTDIR)$(PREFIX)/bin/wmdoom.new
	chmod 755 $(DESTDIR)$(PREFIX)/bin/wmdoom.new
	mv -f $(DESTDIR)$(PREFIX)/bin/wmdoom.new $(DESTDIR)$(PREFIX)/bin/wmdoom
	cp data/icons/hicolor/scalable/apps/wmdoom.svg $(DESTDIR)$(ICONDIR)/
	cp data/waymaker/dockapps/wmdoom.desktop $(DESTDIR)$(DOCKAPPSDIR)/

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/wmdoom $(DESTDIR)$(ICONDIR)/wmdoom.svg \
		$(DESTDIR)$(DOCKAPPSDIR)/wmdoom.desktop

clean:
	rm -f wmdoom *.o datadir

.PHONY: all clean faces install uninstall check-wings FORCE
