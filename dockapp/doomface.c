/*
 * doomface.c -- Doom STF* faces for the dock
 *
 * Source of truth is always the IWAD (dynamic per game version). On first
 * load we extract PLAYPAL + STF* into one compact .face cache under
 * $XDG_CACHE_HOME/wmdoom/ (indexed 8-bit + shared palette). Later loads
 * read the cache when the WAD mtime/size still match — same pixels, less
 * CPU/RAM than re-parsing the WAD or shipping PNGs.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "doomface.h"
#include "wadlib.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define FACE_MAGIC		"WMFACE01"
#define FACE_TRANSPARENT	0xFF

typedef struct FaceFrame {
	char name[9];
	int w, h;
	unsigned char *pix;	/* w*h indices; FACE_TRANSPARENT = empty */
} FaceFrame;

struct DoomFace {
	unsigned char pal[768];
	int has_pal;
	FaceFrame *frames;
	int nframes;
	int cur;
	int seq_i;
	int hold;
	int *idle_seq;
	int nidle;
	int *run_seq;
	int nrun;
	int grin_idx;
	/* one RGBA buffer for the current frame (built on demand) */
	unsigned char *rgba;
	int rgba_cur;
	int rgba_w, rgba_h;
};

#define HOLD_NORMAL	8
#define HOLD_TURN	2
#define HOLD_GRIN	10

static int
is_turn_name(const char *name)
{
	return strncasecmp(name, "STFTL", 5) == 0
		|| strncasecmp(name, "STFTR", 5) == 0;
}

static uint32_t
rd_u32(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
		| ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void
wr_u32(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)(v & 0xff);
	p[1] = (unsigned char)((v >> 8) & 0xff);
	p[2] = (unsigned char)((v >> 16) & 0xff);
	p[3] = (unsigned char)((v >> 24) & 0xff);
}

static uint16_t
rd_u16(const unsigned char *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

static void
wr_u16(unsigned char *p, uint16_t v)
{
	p[0] = (unsigned char)(v & 0xff);
	p[1] = (unsigned char)((v >> 8) & 0xff);
}

static int
read_all(const char *path, unsigned char **out, size_t *out_len)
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

static int
wad_stamp(const char *path, uint32_t *mtime, uint32_t *size)
{
	struct stat st;

	if (!path || stat(path, &st) != 0)
		return 0;
	*mtime = (uint32_t)st.st_mtime;
	*size = (uint32_t)st.st_size;
	return 1;
}

/* ~/.cache/wmdoom/<basename>-<mtime>-<size>.face */
static int
cache_path_for(const char *wad_path, char *out, size_t outlen)
{
	const char *home, *base, *cache;
	char dir[512];
	uint32_t mt = 0, sz = 0;
	char name[128];

	if (!wad_stamp(wad_path, &mt, &sz))
		return 0;
	base = strrchr(wad_path, '/');
	base = base ? base + 1 : wad_path;
	snprintf(name, sizeof(name), "%s", base);
	{
		char *dot = strrchr(name, '.');
		if (dot)
			*dot = '\0';
	}

	cache = getenv("XDG_CACHE_HOME");
	if (cache && cache[0]) {
		snprintf(dir, sizeof(dir), "%s/wmdoom", cache);
	} else {
		home = getenv("HOME");
		if (!home || !home[0])
			home = ".";
		snprintf(dir, sizeof(dir), "%s/.cache/wmdoom", home);
	}
	mkdir(dir, 0755);
	snprintf(out, outlen, "%s/%s-%08x-%08x.face", dir, name, mt, sz);
	return 1;
}

static void
decode_patch_indexed(const unsigned char *data, size_t len,
		     FaceFrame *fr)
{
	int w, h, x, col, top, length, i, y;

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
	fr->pix = malloc((size_t)w * (size_t)h);
	if (!fr->pix)
		return;
	memset(fr->pix, FACE_TRANSPARENT, (size_t)w * (size_t)h);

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
			col++;
			for (i = 0; i < length; i++) {
				unsigned char c;

				if ((size_t)col >= len)
					break;
				c = data[col++];
				y = top + i;
				if (y < 0 || y >= h)
					continue;
				/* keep opaque Doom index; 0xFF reserved for empty */
				fr->pix[y * w + x] = (c == FACE_TRANSPARENT)
					? (unsigned char)254 : c;
			}
			if ((size_t)col < len)
				col++;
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
	df->rgba_cur = -1;
}

static void
arm_hold(DoomFace *df)
{
	if (!df || df->nframes < 1 || df->cur < 0 || df->cur >= df->nframes)
		return;
	df->hold = is_turn_name(df->frames[df->cur].name) ? HOLD_TURN : HOLD_NORMAL;
}

static void
free_frames(DoomFace *df)
{
	int i;

	if (!df || !df->frames)
		return;
	for (i = 0; i < df->nframes; i++)
		free(df->frames[i].pix);
	free(df->frames);
	df->frames = NULL;
	df->nframes = 0;
}

static int
save_face_cache(const DoomFace *df, const char *wad_path, const char *cache)
{
	FILE *f;
	unsigned char hdr[8 + 4 + 4 + 4 + 768];
	uint32_t mt = 0, sz = 0;
	int i;

	if (!df || !cache || df->nframes < 1 || !df->has_pal)
		return 0;
	if (!wad_stamp(wad_path, &mt, &sz))
		return 0;

	f = fopen(cache, "wb");
	if (!f)
		return 0;

	memset(hdr, 0, sizeof(hdr));
	memcpy(hdr, FACE_MAGIC, 8);
	wr_u32(hdr + 8, mt);
	wr_u32(hdr + 12, sz);
	wr_u32(hdr + 16, (uint32_t)df->nframes);
	memcpy(hdr + 20, df->pal, 768);
	if (fwrite(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
		fclose(f);
		remove(cache);
		return 0;
	}

	for (i = 0; i < df->nframes; i++) {
		unsigned char meta[8 + 2 + 2];
		const FaceFrame *fr = &df->frames[i];
		size_t nbytes;

		memset(meta, 0, sizeof(meta));
		memcpy(meta, fr->name, 8);
		wr_u16(meta + 8, (uint16_t)fr->w);
		wr_u16(meta + 10, (uint16_t)fr->h);
		nbytes = (size_t)fr->w * (size_t)fr->h;
		if (fwrite(meta, 1, sizeof(meta), f) != sizeof(meta)
		    || !fr->pix
		    || fwrite(fr->pix, 1, nbytes, f) != nbytes) {
			fclose(f);
			remove(cache);
			return 0;
		}
	}
	fclose(f);
	return 1;
}

static DoomFace *
load_face_cache(const char *wad_path, const char *cache)
{
	unsigned char *buf = NULL;
	size_t len = 0, off;
	uint32_t mt = 0, sz = 0, nframes, want_mt, want_sz;
	DoomFace *df;
	unsigned i;

	if (!wad_stamp(wad_path, &want_mt, &want_sz))
		return NULL;
	if (read_all(cache, &buf, &len) != 0)
		return NULL;
	if (len < 8 + 4 + 4 + 4 + 768 || memcmp(buf, FACE_MAGIC, 8) != 0) {
		free(buf);
		return NULL;
	}
	mt = rd_u32(buf + 8);
	sz = rd_u32(buf + 12);
	nframes = rd_u32(buf + 16);
	if (mt != want_mt || sz != want_sz || nframes < 1 || nframes > 512) {
		free(buf);
		return NULL;
	}

	df = calloc(1, sizeof(*df));
	if (!df) {
		free(buf);
		return NULL;
	}
	memcpy(df->pal, buf + 20, 768);
	df->has_pal = 1;
	df->frames = calloc(nframes, sizeof(*df->frames));
	if (!df->frames) {
		free(buf);
		free(df);
		return NULL;
	}

	off = 8 + 4 + 4 + 4 + 768;
	for (i = 0; i < nframes; i++) {
		FaceFrame *fr = &df->frames[i];
		size_t nbytes;

		if (off + 12 > len)
			goto fail;
		memcpy(fr->name, buf + off, 8);
		fr->name[8] = '\0';
		fr->w = (int)rd_u16(buf + off + 8);
		fr->h = (int)rd_u16(buf + off + 10);
		off += 12;
		if (fr->w < 1 || fr->h < 1 || fr->w > 256 || fr->h > 256)
			goto fail;
		nbytes = (size_t)fr->w * (size_t)fr->h;
		if (off + nbytes > len)
			goto fail;
		fr->pix = malloc(nbytes);
		if (!fr->pix)
			goto fail;
		memcpy(fr->pix, buf + off, nbytes);
		off += nbytes;
		df->nframes++;
	}
	free(buf);
	build_sequences(df);
	return df;

fail:
	free(buf);
	doomface_destroy(df);
	return NULL;
}

static DoomFace *
extract_from_wad(const char *wad_path)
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
		memcpy(df->pal, pal, 768);
		df->has_pal = 1;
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
			decode_patch_indexed(wad + off, size, &fr);
			if (!fr.pix)
				continue;

			if (df->nframes >= cap) {
				cap = cap ? cap * 2 : 64;
				tmp = realloc(df->frames, (size_t)cap * sizeof(*tmp));
				if (!tmp) {
					free(fr.pix);
					break;
				}
				df->frames = tmp;
			}
			df->frames[df->nframes++] = fr;
		}
	}
	free(wad);

	/* No STF* (e.g. Doom 64): one RGB frame from TITLE — not cached as .face */
	if (df->nframes < 1) {
		unsigned char *trgb = NULL;
		int tw = 0, th = 0;
		FaceFrame fr;

		if (wadlib_load_title(wad_path, &trgb, &tw, &th) && trgb) {
			size_t n = (size_t)tw * (size_t)th;
			int p;

			memset(&fr, 0, sizeof(fr));
			snprintf(fr.name, sizeof(fr.name), "TITLE");
			fr.w = tw;
			fr.h = th;
			/* store as fake indexed via expanded rgba path: keep RGB in pix as triples? 
			 * Simpler: build a private 256 grey+color pal from unique colors is heavy.
			 * Keep TITLE as RGBA-only via pix unused and a side buffer — use has_pal=0
			 * and store R,G,B,A packed in a flat buffer pointed by pix (4 bytes/px). */
			fr.pix = malloc(n * 4);
			if (fr.pix) {
				for (p = 0; p < (int)n; p++) {
					fr.pix[p * 4 + 0] = trgb[p * 3 + 0];
					fr.pix[p * 4 + 1] = trgb[p * 3 + 1];
					fr.pix[p * 4 + 2] = trgb[p * 3 + 2];
					fr.pix[p * 4 + 3] = 255;
				}
				df->frames = malloc(sizeof(*df->frames));
				if (df->frames) {
					df->frames[0] = fr;
					df->nframes = 1;
					df->has_pal = 0;
					df->cur = 0;
					df->grin_idx = 0;
				} else {
					free(fr.pix);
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

DoomFace *
doomface_load(const char *wad_path)
{
	char cache[768];
	DoomFace *df;

	if (!wad_path || !wad_path[0])
		return NULL;

	if (cache_path_for(wad_path, cache, sizeof(cache))) {
		df = load_face_cache(wad_path, cache);
		if (df)
			return df;
	}

	df = extract_from_wad(wad_path);
	if (!df)
		return NULL;

	if (df->has_pal && cache[0])
		save_face_cache(df, wad_path, cache);

	return df;
}

void
doomface_destroy(DoomFace *df)
{
	if (!df)
		return;
	free_frames(df);
	free(df->idle_seq);
	free(df->run_seq);
	free(df->rgba);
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
	df->rgba_cur = -1;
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
	df->hold = 0;
	df->rgba_cur = -1;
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
	if (df->grin_idx >= 0) {
		df->cur = df->grin_idx;
		df->rgba_cur = -1;
	}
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
	if (df->nidle > 0) {
		df->cur = df->idle_seq[0];
		df->rgba_cur = -1;
	}
	arm_hold(df);
}

void
doomface_run_reset(DoomFace *df)
{
	if (!df)
		return;
	df->seq_i = 0;
	if (df->grin_idx >= 0)
		df->cur = df->grin_idx;
	else if (df->nrun > 0)
		df->cur = df->run_seq[0];
	df->rgba_cur = -1;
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
		df->rgba_cur = -1;
		arm_hold(df);
		return;
	}
	df->seq_i = (df->seq_i + 1) % n;
	df->cur = seq[df->seq_i];
	df->rgba_cur = -1;
	arm_hold(df);
}

/* Expand current indexed frame to rgba cache (TITLE already RGBA in pix). */
static int
ensure_rgba(DoomFace *df)
{
	const FaceFrame *fr;
	int n, i;

	if (!df || df->nframes < 1)
		return 0;
	if (df->rgba && df->rgba_cur == df->cur)
		return 1;

	fr = &df->frames[df->cur];
	if (!fr->pix || fr->w < 1 || fr->h < 1)
		return 0;

	n = fr->w * fr->h;
	free(df->rgba);
	df->rgba = malloc((size_t)n * 4);
	if (!df->rgba)
		return 0;
	df->rgba_w = fr->w;
	df->rgba_h = fr->h;
	df->rgba_cur = df->cur;

	if (!df->has_pal) {
		memcpy(df->rgba, fr->pix, (size_t)n * 4);
		return 1;
	}

	for (i = 0; i < n; i++) {
		unsigned char c = fr->pix[i];

		if (c == FACE_TRANSPARENT) {
			df->rgba[i * 4 + 0] = 0;
			df->rgba[i * 4 + 1] = 0;
			df->rgba[i * 4 + 2] = 0;
			df->rgba[i * 4 + 3] = 0;
		} else {
			df->rgba[i * 4 + 0] = df->pal[c * 3 + 0];
			df->rgba[i * 4 + 1] = df->pal[c * 3 + 1];
			df->rgba[i * 4 + 2] = df->pal[c * 3 + 2];
			df->rgba[i * 4 + 3] = 255;
		}
	}
	return 1;
}

/*
 * Doom drew its 320x200 screen on a 4:3 monitor: every pixel of the faces
 * is 1.2 times as tall as it is wide. Drawn with square pixels the marine
 * comes out wide; stretched by this much he has his own face again.
 */
#define FACE_PIXEL_ASPECT	1.2
/* the dark line around the face, in logical pixels, and its color */
#define FACE_OUTLINE		1.5
#define FACE_OUTLINE_R		0.06f
#define FACE_OUTLINE_G		0.05f
#define FACE_OUTLINE_B		0.05f
#define FACE_OUTLINE_A		0.92f
#define FACE_INSET		3.0

/* how much of [a, b) lies in [c, c + 1) */
static double
overlap(double a, double b, double c)
{
	double lo = a > c ? a : c, hi = b < c + 1 ? b : c + 1;

	return hi > lo ? hi - lo : 0;
}

/*
 * Each pixel of the canvas takes the colors of the pixels of the face it
 * covers, in proportion (a box filter): the face's pixels all come out the
 * same size, their edges blended, at any scale (nearest neighbour at 1.6
 * times makes some pixels one wide, others two). Under the face, a dark
 * line around its outline: the edge reads clean against any tile.
 */
void
doomface_draw(const DoomFace *df_const, Canvas *cv, int bezel)
{
	DoomFace *df = (DoomFace *)df_const;
	double k, inset, line, sx, sy, dw, dh, ox, oy;
	int W, H, fw, fh, x, y, i, j, reach;
	float *face;	/* premultiplied RGBA, W x H */
	float *edge;	/* the outline's alpha, W x H */

	(void)bezel;

	if (!df || !cv || df->nframes < 1)
		return;
	if (!ensure_rgba(df))
		return;

	fw = df->rgba_w;
	fh = df->rgba_h;
	W = (int)cv->width;
	H = (int)cv->height;
	canvas_clear(cv, 0);

	/* in pixels of the canvas: a HiDPI tile has more of them */
	k = cv->scale > 0 ? cv->scale : 1.0;
	inset = FACE_INSET * k;
	line = FACE_OUTLINE * k;
	sx = (W - 2 * (inset + line)) / (double)fw;
	if ((H - 2 * (inset + line)) / (fh * FACE_PIXEL_ASPECT) < sx)
		sx = (H - 2 * (inset + line)) / (fh * FACE_PIXEL_ASPECT);
	if (sx <= 0)
		return;
	sy = sx * FACE_PIXEL_ASPECT;
	dw = fw * sx;
	dh = fh * sy;
	ox = (W - dw) * 0.5;
	oy = (H - dh) * 0.5;

	face = calloc((size_t)W * H * 4, sizeof(float));
	edge = calloc((size_t)W * H, sizeof(float));
	if (!face || !edge) {
		free(face);
		free(edge);
		return;
	}

	for (y = 0; y < H; y++) {
		double v0 = (y - oy) / sy, v1 = (y + 1 - oy) / sy;

		if (v1 <= 0 || v0 >= fh)
			continue;
		for (x = 0; x < W; x++) {
			double u0 = (x - ox) / sx, u1 = (x + 1 - ox) / sx;
			double acc[4] = { 0, 0, 0, 0 }, area = (u1 - u0) * (v1 - v0);
			float *o = face + ((size_t)y * W + x) * 4;

			if (u1 <= 0 || u0 >= fw)
				continue;
			for (j = (int)(v0 < 0 ? 0 : v0); j < fh && j < v1; j++) {
				double wy = overlap(v0, v1, j);

				for (i = (int)(u0 < 0 ? 0 : u0); i < fw && i < u1; i++) {
					const unsigned char *p = df->rgba + ((size_t)j * fw + i) * 4;
					double w = wy * overlap(u0, u1, i) * p[3] / 255.0;

					acc[0] += w * p[0];
					acc[1] += w * p[1];
					acc[2] += w * p[2];
					acc[3] += w;
				}
			}
			o[0] = (float)(acc[0] / 255.0 / area);
			o[1] = (float)(acc[1] / 255.0 / area);
			o[2] = (float)(acc[2] / 255.0 / area);
			o[3] = (float)(acc[3] / area);
		}
	}

	/* the outline: the face's alpha spread by line pixels, its own edge soft */
	reach = (int)line + 1;
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			float best = 0;

			for (j = -reach; j <= reach; j++) {
				if (y + j < 0 || y + j >= H)
					continue;
				for (i = -reach; i <= reach; i++) {
					double d, c;
					float a;

					if (x + i < 0 || x + i >= W)
						continue;
					a = face[((size_t)(y + j) * W + x + i) * 4 + 3];
					if (a <= best)
						continue;
					d = i * i + j * j;
					c = line + 0.5 - (d > 0 ? sqrt(d) : 0);
					if (c > 1)
						c = 1;
					if (c > 0 && a * c > best)
						best = (float)(a * c);
				}
			}
			edge[(size_t)y * W + x] = best;
		}
	}

	/* the face over its outline */
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			const float *f = face + ((size_t)y * W + x) * 4;
			float e = edge[(size_t)y * W + x] * FACE_OUTLINE_A, rest = 1 - f[3];
			float r = f[0] + rest * e * FACE_OUTLINE_R;
			float g = f[1] + rest * e * FACE_OUTLINE_G;
			float b = f[2] + rest * e * FACE_OUTLINE_B;
			float a = f[3] + rest * e;

			if (a <= 0)
				continue;
			cv->pixels[(size_t)y * W + x] =
				((uint32_t)(a * 255 + 0.5f) << 24)
				| ((uint32_t)(r * 255 + 0.5f) << 16)
				| ((uint32_t)(g * 255 + 0.5f) << 8)
				| (uint32_t)(b * 255 + 0.5f);
		}
	}
	free(face);
	free(edge);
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
