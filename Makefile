# POSIX Doom (C99) — GLFW + OpenGL video, OpenAL + FluidSynth audio
# Layout: src/ sources, wad/ IWAD+SoundFont, build/ objects + binary
#
#   make                          # engine + tools + wmdoom
#   make install PREFIX=/usr/local
#   make uninstall PREFIX=/usr/local
#
# Installs binaries to $(PREFIX)/bin and wad/ to $(PREFIX)/share/doom/
# wmdoom needs libwings and its dockapp API (pkg-config), or WINGS=/path/to/libwings.

CC      ?= cc
SRC     := src
BUILD   := build
WAD     := wad
PREFIX  ?= /usr/local
DESTDIR ?=
BINDIR  := $(PREFIX)/bin
DATADIR := $(PREFIX)/share/doom

GUI_CFLAGS := $(shell pkg-config --cflags glfw3 gl 2>/dev/null)
GUI_LIBS   := $(shell pkg-config --libs glfw3 gl 2>/dev/null)
ifeq ($(strip $(GUI_LIBS)),)
GUI_LIBS := -lglfw -lGL
endif

AUD_CFLAGS := $(shell pkg-config --cflags openal fluidsynth 2>/dev/null)
AUD_LIBS   := $(shell pkg-config --libs openal fluidsynth 2>/dev/null)
ifeq ($(strip $(AUD_LIBS)),)
AUD_LIBS := -lopenal -lfluidsynth
endif

# NORMALUNIX: original Unix code paths. Video via GLFW; audio via OpenAL+FluidSynth.
# _DEFAULT_SOURCE: POSIX APIs under -std=c99
# DOOMDATADIR: where make install puts IWADs / SoundFont
CFLAGS  ?= -O2 -g -Wall -Wno-unused-const-variable -std=c99 -D_DEFAULT_SOURCE -DNORMALUNIX \
	-DDOOMDATADIR=\"$(DATADIR)\" $(GUI_CFLAGS) $(AUD_CFLAGS)
LDFLAGS ?=
LIBS    := $(GUI_LIBS) $(AUD_LIBS) -lm

SRCS := \
	doomdef.c doomstat.c dstrings.c \
	i_system.c i_sound.c i_video.c i_net.c i_main.c \
	tables.c f_finale.c f_wipe.c \
	d_main.c d_net.c d_items.c g_game.c \
	m_menu.c m_misc.c m_argv.c m_bbox.c m_fixed.c m_swap.c m_cheat.c m_random.c \
	am_map.c \
	p_ceilng.c p_doors.c p_enemy.c p_floor.c p_inter.c p_lights.c \
	p_map.c p_maputl.c p_plats.c p_pspr.c p_setup.c p_sight.c \
	p_spec.c p_switch.c p_mobj.c p_telept.c p_tick.c p_saveg.c p_user.c \
	r_bsp.c r_data.c r_draw.c r_main.c r_plane.c r_segs.c r_sky.c r_things.c \
	w_wad.c wi_stuff.c v_video.c \
	st_lib.c st_stuff.c hu_stuff.c hu_lib.c \
	s_sound.c z_zone.c info.c sounds.c mus2mid.c

OBJS := $(addprefix $(BUILD)/,$(SRCS:.c=.o))
BIN  := $(BUILD)/doom

.PHONY: all clean run install install-wads uninstall dockapp tools

all: $(BIN) tools dockapp

dockapp:
	$(MAKE) -C dockapp DOOMDATADIR="$(DATADIR)" WINGS="$(WINGS)"

tools:
	$(MAKE) -C tools

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: $(SRC)/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

# DOOMDATADIR is in the objects that look for the data: built again when it changes
# (make, then make install PREFIX=/usr: the game looks where the data was put)
$(BUILD)/datadir: FORCE | $(BUILD)
	@echo '$(DATADIR)' | cmp -s - $@ || echo '$(DATADIR)' > $@
$(BUILD)/d_main.o $(BUILD)/i_sound.o: $(BUILD)/datadir

.PHONY: FORCE
FORCE:

$(BIN): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

run: $(BIN)
	DOOMWADDIR="$(CURDIR)/$(WAD)" ./$(BIN)

# Copy every IWAD (.wad/.WAD) and SoundFont under wad/ (any subdir) into share/doom/
install-wads:
	mkdir -p $(DESTDIR)$(DATADIR)
	@if [ -d "$(WAD)" ]; then \
		find "$(WAD)" \( -iname '*.wad' -o -iname '*.sf2' \) -type f | while read -r f; do \
			rel=$${f#$(WAD)/}; \
			dir=$(DESTDIR)$(DATADIR)/$$(dirname "$$rel"); \
			mkdir -p "$$dir"; \
			cp "$$f" "$(DESTDIR)$(DATADIR)/$$rel"; \
			echo "install: $$rel"; \
		done; \
	else \
		echo "install: warning: $(WAD)/ not found"; \
	fi

install: all install-wads
	mkdir -p $(DESTDIR)$(BINDIR)
	cp $(BIN) $(DESTDIR)$(BINDIR)/doom
	chmod 755 $(DESTDIR)$(BINDIR)/doom
	$(MAKE) -C tools install PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)"
	$(MAKE) -C dockapp install PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)" \
		DOOMDATADIR="$(DATADIR)" WINGS="$(WINGS)"

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/doom
	rm -rf $(DESTDIR)$(DATADIR)
	$(MAKE) -C tools uninstall PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)"
	$(MAKE) -C dockapp uninstall PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)"

clean:
	rm -rf $(BUILD)
	-$(MAKE) -C dockapp clean
	$(MAKE) -C tools clean
