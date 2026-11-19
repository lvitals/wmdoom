/*
 * doomface.c -- decode Doom STF* face patches from an IWAD
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "doomface.h"
#include "wadlib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

typedef struct FaceFrame {
	char name[9];
	int w, h;
	unsigned char *rgba;	/* w*h*4, straight RGBA; 0 alpha = empty */
} FaceFrame;

struct DoomFace {
	FaceFrame *frames;
	int nframes;
	int cur;
	int seq_i;
	int hold;		/* remaining ticks on current gesture */
	int *idle_seq;
	int nidle;
	int *run_seq;
	int nrun;
	int grin_idx;		/* STFEVL0, or -1 */
};

/* ticks to hold a frame (caller advances once per ~200 ms) */
#define HOLD_NORMAL	8	/* ~1.6 s between gesture swaps */
#define HOLD_TURN	2	/* ~0.4 s when looking left/right */
#define HOLD_GRIN	10	/* ~2 s excited smile on game start */

static int
is_turn_name(const char *name)
{
	return strncasecmp(name, "STFTL", 5) == 0
		|| strncasecmp(name, "STFTR", 5) == 0;
}

static int read_all(const char *path, unsigned char **out, size_t *out_len)
{
	FILE *f;
	long n;
	unsigned char *buf;

	f = fopen(path, "rb");
	if (!f)
		return -1;
	if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 16) {
		fclose(f);
		return -1;
	}
	rewind(f);
	buf = malloc((size_t)n);
	if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
		free(buf);
		fclose(f);
		return -1;
	}
	fclose(f);
	*out = buf;
	*out_len = (size_t)n;
	return 0;
}

static void
decode_patch(const unsigned char *data, size_t len, const unsigned char *pal,
	     FaceFrame *fr)
{
	int w, h, x, col, top, length, i, y, c, o;

	if (len < 8)
		return;
	w = (int)(short)(data[0] | (data[1] << 8));
	h = (int)(short)(data[2] | (data[3] << 8));
	if (w < 1 || h < 1 || w > 256 || h > 256)
		return;
	if (len < (size_t)(8 + 4 * w))
		return;
	fr->w = w;
	fr->h = h;
	fr->rgba = calloc((size_t)w * (size_t)h * 4, 1);
	if (!fr->rgba)
		return;

	for (x = 0; x < w; x++) {
		col = (int)(data[8 + 4 * x] | (data[9 + 4 * x] << 8)
			    | (data[10 + 4 * x] << 16) | (data[11 + 4 * x] << 24));
		if (col < 0 || (size_t)col >= len)
			continue;
		for (;;) {
			if ((size_t)col >= len)
				break;
			top = data[col++];
			if (top == 0xFF)
				break;
			if ((size_t)col + 2 >= len)
				break;
			length = data[col++];
			col++;	/* unused */
			for (i = 0; i < length; i++) {
				if ((size_t)col >= len)
					break;
				c = data[col++];
				y = top + i;
				if (y < 0 || y >= h)
					continue;
				o = (y * w + x) * 4;
				fr->rgba[o + 0] = pal[c * 3 + 0];
				fr->rgba[o + 1] = pal[c * 3 + 1];
				fr->rgba[o + 2] = pal[c * 3 + 2];
				fr->rgba[o + 3] = 255;
			}
			if ((size_t)col < len)
				col++;	/* unused */
		}
	}
}

static int
find_named(const FaceFrame *frames, int n, const char *name)
{
	int i;

	for (i = 0; i < n; i++) {
		if (strcasecmp(frames[i].name, name) == 0)
			return i;
	}
	return -1;
}

static void
build_sequences(DoomFace *df)
{
	/*
	 * Idle: mostly centre / slight glance; turn left/right only rarely
	 * so those frames are not on screen often.
	 */
	static const char *const idle_names[] = {
		"STFST01", "STFST00", "STFST01", "STFST02",
		"STFST01", "STFST00", "STFST01", "STFST02",
		"STFST01",
		"STFTL00",
		"STFST01", "STFST00", "STFST01", "STFST02",
		"STFST01", "STFST00", "STFST01", "STFST02",
		"STFST01",
		"STFTR00",
	};
	/* Running fallback when live sync is unavailable (no turn spam) */
	static const char *const run_names[] = {
		"STFEVL0",
		"STFST00", "STFST01", "STFST02",
		"STFKILL0", "STFOUCH0",
		"STFST10", "STFST11", "STFST12",
		"STFKILL1", "STFEVL1",
		"STFST20", "STFST21", "STFST22",
		"STFKILL2", "STFEVL2", "STFOUCH2",
		"STFST30", "STFST31", "STFST32",
		"STFKILL3", "STFGOD0",
		"STFST40", "STFKILL4", "STFEVL4",
		"STFST00",
	};
	int i, idx, n;

	df->grin_idx = find_named(df->frames, df->nframes, "STFEVL0");

	n = (int)(sizeof(idle_names) / sizeof(idle_names[0]));
	df->idle_seq = calloc((size_t)n, sizeof(int));
	df->nidle = 0;
	for (i = 0; i < n; i++) {
		idx = find_named(df->frames, df->nframes, idle_names[i]);
		if (idx >= 0)
			df->idle_seq[df->nidle++] = idx;
	}

	n = (int)(sizeof(run_names) / sizeof(run_names[0]));
	df->run_seq = calloc((size_t)n, sizeof(int));
	df->nrun = 0;
	for (i = 0; i < n; i++) {
		idx = find_named(df->frames, df->nframes, run_names[i]);
		if (idx >= 0)
			df->run_seq[df->nrun++] = idx;
	}

	if (df->nidle > 0) {
		df->cur = df->idle_seq[0];
		df->hold = HOLD_NORMAL;
	}
}

static void
arm_hold(DoomFace *df)
{
	if (!df || df->nframes < 1 || df->cur < 0 || df->cur >= df->nframes)
		return;
	df->hold = is_turn_name(df->frames[df->cur].name) ? HOLD_TURN : HOLD_NORMAL;
}

DoomFace *
doomface_load(const char *wad_path)
{
	DoomFace *df;
	unsigned char *wad = NULL;
	size_t wad_len = 0;
	unsigned num, dirofs, i;
	const unsigned char *pal = NULL;
	FaceFrame *tmp;
	int cap = 0;

	if (!wad_path || read_all(wad_path, &wad, &wad_len) != 0)
		return NULL;
	if (wad_len < 12 || (memcmp(wad, "IWAD", 4) && memcmp(wad, "PWAD", 4))) {
		free(wad);
		return NULL;
	}
	num = wad[4] | (wad[5] << 8) | (wad[6] << 16) | (wad[7] << 24);
	dirofs = wad[8] | (wad[9] << 8) | (wad[10] << 16) | (wad[11] << 24);
	if ((size_t)dirofs + (size_t)num * 16 > wad_len) {
		free(wad);
		return NULL;
	}

	/* PLAYPAL when present (classic Doom); Doom 64 has none */
	for (i = 0; i < num; i++) {
		unsigned off, size;
		char name[9];
		const unsigned char *dir = wad + dirofs + i * 16;

		off = dir[0] | (dir[1] << 8) | (dir[2] << 16) | (dir[3] << 24);
		size = dir[4] | (dir[5] << 8) | (dir[6] << 16) | (dir[7] << 24);
		memcpy(name, dir + 8, 8);
		name[8] = 0;
		if (strcasecmp(name, "PLAYPAL") == 0 && size >= 768
		    && (size_t)off + 768 <= wad_len) {
			pal = wad + off;
			break;
		}
	}

	df = calloc(1, sizeof(*df));
	if (!df) {
		free(wad);
		return NULL;
	}

	if (pal) {
		for (i = 0; i < num; i++) {
			unsigned off, size;
			char name[9];
			const unsigned char *dir = wad + dirofs + i * 16;
			FaceFrame fr;

			off = dir[0] | (dir[1] << 8) | (dir[2] << 16) | (dir[3] << 24);
			size = dir[4] | (dir[5] << 8) | (dir[6] << 16) | (dir[7] << 24);
			memcpy(name, dir + 8, 8);
			name[8] = 0;
			if (strncasecmp(name, "STF", 3) != 0)
				continue;
			if ((size_t)off + size > wad_len || size < 8)
				continue;

			memset(&fr, 0, sizeof(fr));
			memcpy(fr.name, name, 8);
			decode_patch(wad + off, size, pal, &fr);
			if (!fr.rgba)
				continue;

			if (df->nframes >= cap) {
				cap = cap ? cap * 2 : 64;
				tmp = realloc(df->frames, (size_t)cap * sizeof(*tmp));
				if (!tmp) {
					free(fr.rgba);
					break;
				}
				df->frames = tmp;
			}
			df->frames[df->nframes++] = fr;
		}
	}
	free(wad);

	/*
	 * No STF* faces (e.g. Doom 64): synthesize one frame from TITLEPIC
	 * or TITLE so the dock still shows something for that IWAD.
	 */
	if (df->nframes < 1) {
		unsigned char *trgb = NULL;
		int tw = 0, th = 0;
		FaceFrame fr;

		if (wadlib_load_title(wad_path, &trgb, &tw, &th) && trgb) {
			memset(&fr, 0, sizeof(fr));
			snprintf(fr.name, sizeof(fr.name), "TITLE");
			fr.w = tw;
			fr.h = th;
			fr.rgba = calloc((size_t)tw * (size_t)th * 4, 1);
			if (fr.rgba) {
				int p;

				for (p = 0; p < tw * th; p++) {
					fr.rgba[p * 4 + 0] = trgb[p * 3 + 0];
					fr.rgba[p * 4 + 1] = trgb[p * 3 + 1];
					fr.rgba[p * 4 + 2] = trgb[p * 3 + 2];
					fr.rgba[p * 4 + 3] = 255;
				}
				df->frames = malloc(sizeof(*df->frames));
				if (df->frames) {
					df->frames[0] = fr;
					df->nframes = 1;
					df->cur = 0;
					df->grin_idx = 0;
				} else {
					free(fr.rgba);
				}
			}
			free(trgb);
		}
	}

	if (df->nframes < 1) {
		doomface_destroy(df);
		return NULL;
	}
	build_sequences(df);
	return df;
}

void
doomface_destroy(DoomFace *df)
{
	int i;

	if (!df)
		return;
	for (i = 0; i < df->nframes; i++)
		free(df->frames[i].rgba);
	free(df->frames);
	free(df->idle_seq);
	free(df->run_seq);
	free(df);
}

int
doomface_count(const DoomFace *df)
{
	return df ? df->nframes : 0;
}

int
doomface_set(DoomFace *df, int index)
{
	if (!df || df->nframes < 1)
		return 0;
	if (index < 0)
		index = 0;
	df->cur = index % df->nframes;
	arm_hold(df);
	return df->cur;
}

int
doomface_set_name(DoomFace *df, const char *name)
{
	int idx;

	if (!df || !name || !name[0])
		return 0;
	idx = find_named(df->frames, df->nframes, name);
	if (idx < 0)
		return 0;
	df->cur = idx;
	df->hold = 0;	/* live sync / explicit set: next advance may move */
	return 1;
}

int
doomface_get(const DoomFace *df)
{
	return df ? df->cur : 0;
}

void
doomface_grin(DoomFace *df)
{
	if (!df)
		return;
	if (df->grin_idx >= 0)
		df->cur = df->grin_idx;
	df->hold = HOLD_GRIN;
	df->seq_i = 0;
}

int
doomface_holding(const DoomFace *df)
{
	return df && df->hold > 0;
}

void
doomface_idle_reset(DoomFace *df)
{
	if (!df)
		return;
	df->seq_i = 0;
	if (df->nidle > 0)
		df->cur = df->idle_seq[0];
	arm_hold(df);
}

void
doomface_run_reset(DoomFace *df)
{
	if (!df)
		return;
	df->seq_i = 0;
	/* open with the excited grin when the game starts */
	if (df->grin_idx >= 0)
		df->cur = df->grin_idx;
	else if (df->nrun > 0)
		df->cur = df->run_seq[0];
	df->hold = HOLD_GRIN;
}

void
doomface_advance(DoomFace *df, int running)
{
	int *seq;
	int n;

	if (!df)
		return;
	if (df->hold > 0) {
		df->hold--;
		return;
	}
	if (running && df->nrun > 0) {
		seq = df->run_seq;
		n = df->nrun;
	} else if (df->nidle > 0) {
		seq = df->idle_seq;
		n = df->nidle;
	} else {
		df->cur = (df->cur + 1) % df->nframes;
		arm_hold(df);
		return;
	}
	df->seq_i = (df->seq_i + 1) % n;
	df->cur = seq[df->seq_i];
	arm_hold(df);
}

static uint32_t
premul(unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
	if (a == 0)
		return 0;
	if (a == 255)
		return ((uint32_t)a << 24) | ((uint32_t)r << 16)
			| ((uint32_t)g << 8) | b;
	return ((uint32_t)a << 24)
		| ((uint32_t)((r * a + 127) / 255) << 16)
		| ((uint32_t)((g * a + 127) / 255) << 8)
		| (uint32_t)((b * a + 127) / 255);
}

void
doomface_draw(const DoomFace *df, Canvas *cv, int bezel)
{
	const FaceFrame *fr;
	double cw, ch, inset, scale, dw, dh, ox, oy;
	int x, y, sx, sy, src_x, src_y, o;
	unsigned char r, g, b, a;
	uint32_t *pix;

	(void)bezel;

	if (!df || !cv || df->nframes < 1)
		return;
	fr = &df->frames[df->cur];
	if (!fr->rgba || fr->w < 1 || fr->h < 1)
		return;

	cw = canvas_width(cv);
	ch = canvas_height(cv);

	/* transparent — dock theme shows through (host already cleared to 0) */
	canvas_clear(cv, 0);

	inset = 4.0;
	scale = (cw - 2 * inset) / (double)fr->w;
	if ((ch - 2 * inset) / (double)fr->h < scale)
		scale = (ch - 2 * inset) / (double)fr->h;
	if (scale < 1.0)
		scale = 1.0;
	dw = fr->w * scale;
	dh = fr->h * scale;
	ox = (cw - dw) * 0.5;
	oy = (ch - dh) * 0.5;

	pix = cv->pixels;
	for (y = 0; y < (int)dh; y++) {
		sy = (int)(oy + y);
		if (sy < 0 || sy >= (int)cv->height)
			continue;
		src_y = (int)(y / scale);
		if (src_y >= fr->h)
			src_y = fr->h - 1;
		for (x = 0; x < (int)dw; x++) {
			sx = (int)(ox + x);
			if (sx < 0 || sx >= (int)cv->width)
				continue;
			src_x = (int)(x / scale);
			if (src_x >= fr->w)
				src_x = fr->w - 1;
			o = (src_y * fr->w + src_x) * 4;
			a = fr->rgba[o + 3];
			if (!a)
				continue;
			r = fr->rgba[o + 0];
			g = fr->rgba[o + 1];
			b = fr->rgba[o + 2];
			pix[(size_t)sy * cv->width + (size_t)sx] = premul(r, g, b, a);
		}
	}
}

int
doomface_find_wad(char *buf, size_t buflen)
{
	WadList list;
	int i, best = -1;
	const char *env;

	if (!buf || buflen < 8)
		return 0;

	env = getenv("WMDOOM_WAD");
	if (env && access(env, R_OK) == 0) {
		snprintf(buf, buflen, "%s", env);
		return 1;
	}

	wadlib_scan(&list, NULL);
	for (i = 0; i < list.count; i++) {
		if (list.items[i].playable && list.items[i].has_faces) {
			best = i;
			break;
		}
		if (best < 0 && list.items[i].playable)
			best = i;
	}
	if (best < 0 && list.count > 0)
		best = 0;
	if (best < 0)
		return 0;
	snprintf(buf, buflen, "%s", list.items[best].path);
	return 1;
}
