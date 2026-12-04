# wmdoom

**wmdoom** is Doom for the desktop of [Waymaker](https://github.com/lvitals/waymaker):
the game, ported to C99 and POSIX with GLFW and OpenGL for the picture and
OpenAL and FluidSynth for the sound, and a dockapp that puts the marine's
face in the Dock. The face looks around while you are away and follows the
one of the status bar while you play. A click starts the game; the middle or
the right button opens its settings: the IWAD to play, with a preview of its
title screen, the keys, the mouse, the video and the sound.

The engine is id Software's released source (see [README.TXT](README.TXT),
John Carmack's notes on it), under the GNU GPL 2.0.

## What there is

| Directory | |
|---|---|
| `src/` | the engine: `build/doom` |
| `dockapp/` | `wmdoom`, the dockapp ([dockapp/README.md](dockapp/README.md)) |
| `tools/` | `extract_doom_faces`: the faces of an IWAD as PNG files |
| `wad/` | the IWADs (DOOM, DOOM II, Freedoom 1 and 2) and the SoundFont for the music |

## Dependencies

To build: a C99 compiler, GNU make and pkg-config. The engine needs GLFW 3,
OpenGL, OpenAL and FluidSynth; the dockapp needs libwings, the toolkit of
Waymaker, and zlib. libwings comes with Waymaker: installed with it (`sudo
make install` in Waymaker's tree, or the `waymaker` package of Waymaker
OS), the dockapp finds it through `pkg-config libwings`.

**Arch Linux**

```
sudo pacman -S --needed base-devel pkgconf glfw mesa openal fluidsynth zlib
```

**Debian**

```
sudo apt install build-essential pkg-config libglfw3-dev libgl-dev \
    libopenal-dev libfluidsynth-dev zlib1g-dev
```

**FreeBSD**

```
sudo pkg install gmake pkgconf glfw mesa-libs openal-soft fluidsynth
```

**OpenBSD**

```
doas pkg_add gmake glfw openal fluidsynth
```

**NetBSD**

```
sudo pkgin install gmake pkgconf glfw MesaLib openal-soft fluidsynth
```

On the BSDs `make` is BSD make: build with `gmake` (the commands below
with `gmake` for `make`). There the dockapp does not see the game running
(it reads Linux's `/proc`): the face goes on looking around while you play.

## Install

```
make
sudo make install PREFIX=/usr
```

`make install` puts `doom`, `wmdoom` and `extract_doom_faces` in
`PREFIX/bin`, the IWADs and the SoundFont of `wad/` in `PREFIX/share/doom`,
the icon of the dockapp in `share/icons/hicolor` and its entry in
`share/waymaker/dockapps`, where WPrefs › Dockapps finds it. Start it there,
or run `wmdoom`: the Dock keeps it and starts it again with the session.
`sudo make uninstall PREFIX=/usr` takes all of it away.

`PREFIX` is `/usr/local` when it is not given. The place of the data is
built into the programs: a `make` with one `PREFIX` and a `make install` with
another builds them again for the place where the data goes.

To update, `make` and `sudo make install` again: the dockapp is put beside
the one installed and renamed over it, and the Dock starts the new one.

Without Waymaker's libwings installed, build the dockapp from a built tree of
Waymaker:

```
make WINGS=/path/to/waymaker/libwings
```

## The IWADs

The game and the dockapp look for IWADs in `$DOOMWADDIR`, `~/wad`,
`./wad`, the `share/doom` of the installation, then where the systems put
them: `~/.local/share/doom`, the `doom` and `games/doom` folders of
`$XDG_DATA_DIRS`, `/usr/local/share/doom`, `/usr/share/doom`,
`/usr/share/games/doom` (Debian's) and `/usr/pkg/share/doom` (NetBSD's).

The first time, the dockapp plays DOOM (then DOOM II, Freedoom...); the
settings choose another, kept in `~/.config/waymaker/WmDoom`. With no IWAD
at all, the dockapp still comes to the Dock, a red ring for a face: a click
opens the settings, and running `wmdoom` in a terminal says where it looked.

The engine's own settings (keys, mouse, video, sound) are in `~/.doomrc`.

## Play without installing

```
make
make run                          # the game, with the IWADs of wad/
dockapp/wmdoom --doom build/doom  # the dockapp, with this build of the game
```
