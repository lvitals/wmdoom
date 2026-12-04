/*
 * wadlib.h -- scan IWADs, title previews, live game preview for wmdoom
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef WMDOOM_WADLIB_H
#define WMDOOM_WADLIB_H

#include <WINGs/WCanvas.h>

#include <stddef.h>
#include <sys/types.h>

#define WADLIB_MAX		32
#define WADLIB_PREVIEW_W	160
#define WADLIB_PREVIEW_H	100

/*
 * An open WAD: only its header and directory are in memory; a lump is read
 * from the file when it is asked for. The game's data stays on disk until
 * the game itself runs.
 */
typedef struct {
	char name[9];		/* upper case */
	unsigned off, size;
} WadLump;

typedef struct {
	int fd;
	WadLump *lumps;
	unsigned count;
} WadFile;

/* open a WAD (IWAD or PWAD) and read its directory; returns 1 on success */
int wadfile_open(WadFile *wad, const char *path);
void wadfile_close(WadFile *wad);
/* index of the first lump with this name (any case), or -1 */
int wadfile_find(const WadFile *wad, const char *name);
/* read a lump into a new buffer (free it); NULL if it cannot be read */
unsigned char *wadfile_read(const WadFile *wad, int index, size_t *len);

typedef struct {
	char path[512];
	char name[64];		/* basename */
	char label[80];		/* display name (no .wad) */
	int playable;		/* passed engine init checks (only these are listed) */
	int has_faces;		/* has STF* status-bar faces */
	dev_t dev;
	ino_t ino;
} WadInfo;

typedef struct {
	WadInfo items[WADLIB_MAX];
	int count;
} WadList;

/* fill list from wad/, wad/doom64/, doom64/ under the repo / DOOMWADDIR, and the system's places */
void wadlib_scan(WadList *list, const char *hint_dir);
/* the IWAD to play when none was chosen: DOOM, then DOOM2...; -1: none */
int wadlib_default_index(const WadList *list);

/* decode TITLEPIC (patch) or TITLE (PNG) into RGB; returns 1 on success */
int wadlib_load_title(const char *wad_path, unsigned char **rgb,
		      int *w, int *h);

/* read live preview published by the engine; rgb must hold PREVIEW_W*H*3 */
int wadlib_read_live_preview(unsigned char *rgb, int *w, int *h);

/* blit RGB into a canvas rectangle (nearest neighbour) */
void wadlib_blit_rgb(Canvas *cv, int dx, int dy, int dw, int dh,
		     const unsigned char *rgb, int sw, int sh);

/*
 * Pixel font (5x7), drawn at integer scale (1 = tiny, 2–4 typical).
 * Returns the advance width in pixels.
 */
int wadlib_text_width(const char *text, int scale);
int wadlib_text_height(int scale);
void wadlib_draw_text(Canvas *cv, int x, int y, const char *text, uint32_t argb);
void wadlib_draw_text_scaled(Canvas *cv, int x, int y, const char *text,
			     uint32_t argb, int scale);

#endif
