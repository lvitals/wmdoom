# Doom IWAD helper tools (C99)
#
#   make
#   make install PREFIX=/usr/local
#   ./extract_doom_faces ../wad/DOOM.WAD -o ../dockapp/faces
#
# SPDX-License-Identifier: GPL-3.0-or-later

.POSIX:
.SUFFIXES:
.SUFFIXES: .c .o

CC = cc
CFLAGS = -std=c99 -O2 -g -Wall -Wextra -Wpedantic
LDFLAGS =
LIBS = -lz
PREFIX = /usr/local
DESTDIR =

all: extract_doom_faces

extract_doom_faces: extract_doom_faces.o
	$(CC) $(LDFLAGS) -o $@ extract_doom_faces.o $(LIBS)

.c.o:
	$(CC) $(CFLAGS) -c -o $@ $<

install: extract_doom_faces
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp extract_doom_faces $(DESTDIR)$(PREFIX)/bin/extract_doom_faces
	chmod 755 $(DESTDIR)$(PREFIX)/bin/extract_doom_faces

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/extract_doom_faces

clean:
	rm -f extract_doom_faces *.o

.PHONY: all clean install uninstall
