# wmdoom — Doom face dockapp for Waymaker
#
# Host sources (canvas, dockapp, cmdrun) are vendored under host/.
# Needs libwings via pkg-config, or WINGS=/path/to/libwings (built tree).
# No Waymaker apps/ source tree required.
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

CPPFLAGS_BASE = -D_XOPEN_SOURCE=700 -DDOOMDATADIR=\"$(DOOMDATADIR)\" -I. -Ihost

HOST_OBJS = host/canvas.o host/dockapp.o host/cmdrun.o
APP_OBJS = wmdoom.o doomface.o wadlib.o settings.o

all: wmdoom

wmdoom: check-wings $(APP_OBJS) $(HOST_OBJS)
	@if [ -n "$(WINGS)" ]; then \
		$(CC) $(LDFLAGS) -o $@ $(APP_OBJS) $(HOST_OBJS) $(WINGS)/libwings.a $(LIBS); \
	else \
		$(CC) $(LDFLAGS) -o $@ $(APP_OBJS) $(HOST_OBJS) $(WINGS_LIBS) $(LIBS); \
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

host/canvas.o: host/canvas.c host/canvas.h
host/dockapp.o: host/dockapp.c host/dockapp.h host/canvas.h
host/cmdrun.o: host/cmdrun.c host/cmdrun.h
wmdoom.o: wmdoom.c doomface.h wadlib.h settings.h host/canvas.h host/dockapp.h host/cmdrun.h
doomface.o: doomface.c doomface.h wadlib.h host/canvas.h
wadlib.o: wadlib.c wadlib.h host/canvas.h
settings.o: settings.c settings.h host/dockapp.h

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

install: wmdoom
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp wmdoom $(DESTDIR)$(PREFIX)/bin/wmdoom
	chmod 755 $(DESTDIR)$(PREFIX)/bin/wmdoom

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/wmdoom

clean:
	rm -f wmdoom *.o host/*.o

.PHONY: all clean faces install uninstall check-wings
