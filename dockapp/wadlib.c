/*
 * wadlib.c -- IWAD discovery, title art, live preview for wmdoom
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "wadlib.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static unsigned
rd_u32(const unsigned char *p)
{
	return (unsigned)p[0] | ((unsigned)p[1] << 8)
		| ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static int
rd_i16(const unsigned char *p)
{
	return (int)(short)(p[0] | (p[1] << 8));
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

static void
lump_name(const unsigned char *raw8, char *out)
{
	int i;

	memcpy(out, raw8, 8);
	out[8] = 0;
	for (i = 0; i < 8 && out[i]; i++) {
		if (out[i] >= 'a' && out[i] <= 'z')
			out[i] = (char)(out[i] - 'a' + 'A');
	}
	out[i] = 0;
}

static int
find_lump(const unsigned char *wad, size_t wad_len, const char *want,
	  unsigned *off, unsigned *size)
{
	unsigned num, dirofs, i;
	char name[9];

	if (wad_len < 12)
		return 0;
	num = rd_u32(wad + 4);
	dirofs = rd_u32(wad + 8);
	if ((size_t)dirofs + (size_t)num * 16 > wad_len)
		return 0;
	for (i = 0; i < num; i++) {
		const unsigned char *dir = wad + dirofs + i * 16;

		lump_name(dir + 8, name);
		if (strcmp(name, want) == 0) {
			*off = rd_u32(dir);
			*size = rd_u32(dir + 4);
			if ((size_t)(*off) + *size <= wad_len)
				return 1;
			return 0;
		}
	}
	return 0;
}

/* True if TEXTURE1/TEXTURE2 defines a wall texture name (Doom TEXTURE lump). */
static int
texture_defined(const unsigned char *wad, size_t wad_len, const char *want)
{
	static const char *const lumps[] = { "TEXTURE1", "TEXTURE2", NULL };
	unsigned off, size, num, i, j;
	char name[9];

	for (j = 0; lumps[j]; j++) {
		if (!find_lump(wad, wad_len, lumps[j], &off, &size) || size < 4)
			continue;
		num = rd_u32(wad + off);
		if (num < 1 || num > 100000)
			continue;
		if ((size_t)4 + (size_t)num * 4 > size)
			continue;
		for (i = 0; i < num; i++) {
			unsigned toff = rd_u32(wad + off + 4 + i * 4);

			if (toff + 8 > size)
				continue;
			lump_name(wad + off + toff, name);
			if (strcmp(name, want) == 0)
				return 1;
		}
	}
	return 0;
}

/* Any Doom map marker: ExMy or MAPnn. */
static int
wad_has_map(const unsigned char *wad, size_t wad_len)
{
	unsigned num, dirofs, i;
	char name[9];

	if (wad_len < 12)
		return 0;
	num = rd_u32(wad + 4);
	dirofs = rd_u32(wad + 8);
	if ((size_t)dirofs + (size_t)num * 16 > wad_len)
		return 0;
	for (i = 0; i < num; i++) {
		lump_name(wad + dirofs + i * 16 + 8, name);
		if (name[0] == 'E' && name[1] >= '1' && name[1] <= '9'
		    && name[2] == 'M' && name[3] >= '1' && name[3] <= '9'
		    && name[4] == '\0')
			return 1;
		if (name[0] == 'M' && name[1] == 'A' && name[2] == 'P'
		    && name[3] >= '0' && name[3] <= '9'
		    && name[4] >= '0' && name[4] <= '9' && name[5] == '\0')
			return 1;
	}
	return 0;
}

/*
 * Playable = this engine can init the IWAD. Derived from what startup
 * always loads (R_Init / P_InitSwitchList), not from game titles.
 * Episode-1 switch SW1BRCOM is required for every gamemode path.
 */
static int
wad_engine_ok(const unsigned char *wad, size_t wad_len)
{
	unsigned off, size;
	static const char *const need[] = {
		"PLAYPAL", "COLORMAP", "PNAMES", "TEXTURE1",
		"F_START", "F_END", "S_START", "S_END", NULL
	};
	int i;

	for (i = 0; need[i]; i++) {
		if (!find_lump(wad, wad_len, need[i], &off, &size))
			return 0;
	}
	if (!wad_has_map(wad, wad_len))
		return 0;
	/* P_InitSwitchList → R_TextureNumForName("SW1BRCOM") for episode >= 1 */
	if (!texture_defined(wad, wad_len, "SW1BRCOM"))
		return 0;
	return 1;
}

static int
wad_flags(const char *path, int *playable, int *has_faces)
{
	unsigned char *wad = NULL;
	size_t len = 0;
	unsigned off, size;

	*playable = 0;
	*has_faces = 0;
	if (read_all(path, &wad, &len) != 0)
		return 0;
	if (len < 12 || (memcmp(wad, "IWAD", 4) && memcmp(wad, "PWAD", 4))) {
		free(wad);
		return 0;
	}
	*playable = wad_engine_ok(wad, len);
	if (find_lump(wad, len, "STFST01", &off, &size)
	    || find_lump(wad, len, "STFST00", &off, &size))
		*has_faces = 1;
	free(wad);
	return 1;
}

static int
abspath(const char *in, char *out, size_t outlen)
{
	char *r;

	if (!in || !out || outlen < 2)
		return 0;
	r = realpath(in, NULL);
	if (!r)
		return 0;
	snprintf(out, outlen, "%s", r);
	free(r);
	return 1;
}

static void
copy_trunc(char *dst, size_t dstlen, const char *src)
{
	size_t n;

	if (!dst || dstlen < 1)
		return;
	if (!src) {
		dst[0] = '\0';
		return;
	}
	n = strlen(src);
	if (n >= dstlen)
		n = dstlen - 1;
	memcpy(dst, src, n);
	dst[n] = '\0';
}

static void
pretty_label(const char *basename, int playable, char *out, size_t outlen)
{
	char tmp[sizeof(((WadInfo *)0)->name)];
	size_t n;
	int i;

	copy_trunc(tmp, sizeof(tmp), basename);
	n = strlen(tmp);
	if (n > 4 && strcasecmp(tmp + n - 4, ".wad") == 0)
		tmp[n - 4] = '\0';
	/* Label = basename without .wad (no hardcoded IWAD aliases). */
	if (tmp[0] >= 'a' && tmp[0] <= 'z')
		tmp[0] = (char)(tmp[0] - 'a' + 'A');
	for (i = 1; tmp[i]; i++) {
		if (tmp[i - 1] == ' ' && tmp[i] >= 'a' && tmp[i] <= 'z')
			tmp[i] = (char)(tmp[i] - 'a' + 'A');
	}
	copy_trunc(out, outlen, tmp);
	(void)playable;
}

static void
add_wad(WadList *list, const char *path)
{
	WadInfo *w;
	const char *base;
	char resolved[512];
	char name[sizeof(((WadInfo *)0)->name)];
	int playable, faces, i;
	struct stat st;

	if (!list || list->count >= WADLIB_MAX)
		return;
	if (!abspath(path, resolved, sizeof(resolved)))
		return;
	if (stat(resolved, &st) != 0 || !S_ISREG(st.st_mode))
		return;
	if (!wad_flags(resolved, &playable, &faces))
		return;
	/* Unsupported / invalid for this engine: never offer in the picker. */
	if (!playable)
		return;
	base = strrchr(resolved, '/');
	base = base ? base + 1 : resolved;
	copy_trunc(name, sizeof(name), base);
	for (i = 0; i < list->count; i++) {
		if (list->items[i].dev == st.st_dev && list->items[i].ino == st.st_ino)
			return;
		if (strcmp(list->items[i].path, resolved) == 0)
			return;
		if (strcasecmp(list->items[i].name, name) == 0)
			return;
	}
	w = &list->items[list->count];
	memset(w, 0, sizeof(*w));
	copy_trunc(w->path, sizeof(w->path), resolved);
	copy_trunc(w->name, sizeof(w->name), name);
	pretty_label(name, playable, w->label, sizeof(w->label));
	w->playable = 1;
	w->has_faces = faces;
	w->dev = st.st_dev;
	w->ino = st.st_ino;
	list->count++;
}

static void
scan_dir(WadList *list, const char *dir)
{
	DIR *d;
	struct dirent *e;
	char path[576];
	size_t n;

	d = opendir(dir);
	if (!d)
		return;
	while ((e = readdir(d)) != NULL) {
		n = strlen(e->d_name);
		if (n < 5)
			continue;
		if (strcasecmp(e->d_name + n - 4, ".wad") != 0)
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		add_wad(list, path);
	}
	closedir(d);
}

void
wadlib_scan(WadList *list, const char *hint_dir)
{
	const char *env;
	char buf[512];
	int i;

	if (!list)
		return;
	memset(list, 0, sizeof(*list));

	if (hint_dir && hint_dir[0]) {
		scan_dir(list, hint_dir);
		snprintf(buf, sizeof(buf), "%s/doom64", hint_dir);
		scan_dir(list, buf);
	}
	env = getenv("DOOMWADDIR");
	if (env && env[0])
		scan_dir(list, env);

	env = getenv("HOME");
	if (env && env[0]) {
		snprintf(buf, sizeof(buf), "%s/wad", env);
		scan_dir(list, buf);
	}

	{
		static const char *const locals[] = {
			"../wad", "wad", "./wad", NULL
		};

		for (i = 0; locals[i]; i++)
			scan_dir(list, locals[i]);
	}

#ifdef DOOMDATADIR
	scan_dir(list, DOOMDATADIR);
#endif
}

static unsigned char *
decode_patch_rgb(const unsigned char *data, size_t len, const unsigned char *pal,
		 int *out_w, int *out_h)
{
	int w, h, x, col, top, length, i, y, c, o;
	unsigned char *rgb;

	if (len < 8)
		return NULL;
	w = rd_i16(data);
	h = rd_i16(data + 2);
	if (w < 1 || h < 1 || w > 512 || h > 512)
		return NULL;
	if (len < (size_t)(8 + 4 * w))
		return NULL;
	rgb = calloc((size_t)w * (size_t)h * 3, 1);
	if (!rgb)
		return NULL;
	for (x = 0; x < w; x++) {
		col = (int)rd_u32(data + 8 + 4 * x);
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
				if ((size_t)col >= len)
					break;
				c = data[col++];
				y = top + i;
				if (y < 0 || y >= h)
					continue;
				o = (y * w + x) * 3;
				rgb[o + 0] = pal[c * 3 + 0];
				rgb[o + 1] = pal[c * 3 + 1];
				rgb[o + 2] = pal[c * 3 + 2];
			}
			if ((size_t)col < len)
				col++;
		}
	}
	*out_w = w;
	*out_h = h;
	return rgb;
}

/* Minimal 8-bit RGB/RGBA PNG (Doom64 TITLE lump). */
static void
png_paeth(unsigned char a, unsigned char b, unsigned char c, unsigned char *out)
{
	int p = (int)a + (int)b - (int)c;
	int pa = p - (int)a; if (pa < 0) pa = -pa;
	int pb = p - (int)b; if (pb < 0) pb = -pb;
	int pc = p - (int)c; if (pc < 0) pc = -pc;
	if (pa <= pb && pa <= pc)
		*out = a;
	else if (pb <= pc)
		*out = b;
	else
		*out = c;
}

static int
png_unfilter(unsigned char *raw, int h, int stride, int bpp)
{
	int y, i;
	unsigned char *row, *prev;

	for (y = 0; y < h; y++) {
		row = raw + (size_t)y * (size_t)stride;
		prev = y ? raw + (size_t)(y - 1) * (size_t)stride : NULL;
		switch (row[0]) {
		case 0:
			break;
		case 1:
			for (i = bpp + 1; i < stride; i++)
				row[i] = (unsigned char)(row[i] + row[i - bpp]);
			break;
		case 2:
			if (!prev)
				return -1;
			for (i = 1; i < stride; i++)
				row[i] = (unsigned char)(row[i] + prev[i]);
			break;
		case 3:
			for (i = 1; i < stride; i++) {
				unsigned char left = (i >= bpp + 1) ? row[i - bpp] : 0;
				unsigned char up = prev ? prev[i] : 0;
				row[i] = (unsigned char)(row[i] + (left + up) / 2);
			}
			break;
		case 4:
			for (i = 1; i < stride; i++) {
				unsigned char left = (i >= bpp + 1) ? row[i - bpp] : 0;
				unsigned char up = prev ? prev[i] : 0;
				unsigned char ul = (prev && i >= bpp + 1) ? prev[i - bpp] : 0;
				unsigned char pr;
				png_paeth(left, up, ul, &pr);
				row[i] = (unsigned char)(row[i] + pr);
			}
			break;
		default:
			return -1;
		}
		row[0] = 0;
	}
	return 0;
}

static unsigned char *
decode_png_rgb(const unsigned char *png, size_t len, int *out_w, int *out_h)
{
	size_t pos = 8;
	int w = 0, h = 0, color = -1, bd = 0;
	unsigned char *idat = NULL;
	size_t idat_len = 0, idat_cap = 0;
	unsigned char plte[256 * 3];
	int plte_n = 0;
	unsigned char *raw = NULL, *rgb = NULL;
	uLongf raw_len;
	int x, y, bpp, stride;

	memset(plte, 0, sizeof(plte));
	if (len < 16 || memcmp(png, "\x89PNG\r\n\x1a\n", 8) != 0)
		return NULL;

	while (pos + 12 <= len) {
		unsigned clen = ((unsigned)png[pos] << 24) | ((unsigned)png[pos + 1] << 16)
			| ((unsigned)png[pos + 2] << 8) | png[pos + 3];
		const char *tag = (const char *)(png + pos + 4);
		const unsigned char *payload = png + pos + 8;

		if (pos + 12 + clen > len)
			break;
		if (memcmp(tag, "IHDR", 4) == 0 && clen >= 13) {
			w = (int)(((unsigned)payload[0] << 24) | ((unsigned)payload[1] << 16)
				  | ((unsigned)payload[2] << 8) | payload[3]);
			h = (int)(((unsigned)payload[4] << 24) | ((unsigned)payload[5] << 16)
				  | ((unsigned)payload[6] << 8) | payload[7]);
			bd = payload[8];
			color = payload[9];
		} else if (memcmp(tag, "PLTE", 4) == 0 && clen >= 3 && clen % 3 == 0) {
			plte_n = (int)(clen / 3);
			if (plte_n > 256)
				plte_n = 256;
			memcpy(plte, payload, (size_t)plte_n * 3);
		} else if (memcmp(tag, "IDAT", 4) == 0 && clen > 0) {
			if (idat_len + clen > idat_cap) {
				size_t nc = idat_cap ? idat_cap * 2 : clen + 64;
				unsigned char *nbuf;

				while (nc < idat_len + clen)
					nc *= 2;
				nbuf = realloc(idat, nc);
				if (!nbuf) {
					free(idat);
					return NULL;
				}
				idat = nbuf;
				idat_cap = nc;
			}
			memcpy(idat + idat_len, payload, clen);
			idat_len += clen;
		} else if (memcmp(tag, "IEND", 4) == 0)
			break;
		pos += 12 + clen;
	}

	if (w < 1 || h < 1 || w > 1024 || h > 1024 || bd != 8 || !idat) {
		free(idat);
		return NULL;
	}
	if (color == 2)
		bpp = 3;
	else if (color == 6)
		bpp = 4;
	else if (color == 3 && plte_n > 0)
		bpp = 1;
	else {
		free(idat);
		return NULL;
	}
	stride = 1 + w * bpp;
	raw_len = (uLongf)stride * (uLongf)h;
	raw = malloc(raw_len);
	if (!raw || uncompress(raw, &raw_len, idat, idat_len) != Z_OK
	    || png_unfilter(raw, h, stride, bpp) != 0) {
		free(idat);
		free(raw);
		return NULL;
	}
	free(idat);
	rgb = malloc((size_t)w * (size_t)h * 3);
	if (!rgb) {
		free(raw);
		return NULL;
	}
	for (y = 0; y < h; y++) {
		unsigned char *row = raw + (size_t)y * (size_t)stride + 1;

		for (x = 0; x < w; x++) {
			unsigned char *d = rgb + (y * w + x) * 3;

			if (color == 3) {
				int idx = row[x];
				if (idx >= plte_n)
					idx = 0;
				d[0] = plte[idx * 3 + 0];
				d[1] = plte[idx * 3 + 1];
				d[2] = plte[idx * 3 + 2];
			} else {
				unsigned char *s = row + x * bpp;
				d[0] = s[0];
				d[1] = s[1];
				d[2] = s[2];
			}
		}
	}
	free(raw);
	*out_w = w;
	*out_h = h;
	return rgb;
}

int
wadlib_load_title(const char *wad_path, unsigned char **rgb, int *w, int *h)
{
	unsigned char *wad = NULL;
	size_t len = 0;
	unsigned off, size, poff, psize;
	const unsigned char *pal;
	unsigned char *out = NULL;

	if (!wad_path || !rgb || !w || !h)
		return 0;
	*rgb = NULL;
	if (read_all(wad_path, &wad, &len) != 0)
		return 0;

	if (find_lump(wad, len, "TITLEPIC", &off, &size)
	    && find_lump(wad, len, "PLAYPAL", &poff, &psize) && psize >= 768) {
		pal = wad + poff;
		out = decode_patch_rgb(wad + off, size, pal, w, h);
	} else if (find_lump(wad, len, "TITLE", &off, &size)) {
		out = decode_png_rgb(wad + off, size, w, h);
	}
	free(wad);
	if (!out)
		return 0;
	*rgb = out;
	return 1;
}

int
wadlib_read_live_preview(unsigned char *rgb, int *w, int *h)
{
	char path[320];
	const char *dir;
	FILE *f;
	unsigned char hdr[8];
	int pw, ph;
	size_t need;

	if (!rgb || !w || !h)
		return 0;
	dir = getenv("XDG_RUNTIME_DIR");
	if (!dir || !dir[0])
		dir = "/tmp";
	snprintf(path, sizeof(path), "%s/wmdoom-preview", dir);
	f = fopen(path, "rb");
	if (!f)
		return 0;
	if (fread(hdr, 1, 8, f) != 8 || memcmp(hdr, "DMPV", 4) != 0) {
		fclose(f);
		return 0;
	}
	pw = hdr[4] | (hdr[5] << 8);
	ph = hdr[6] | (hdr[7] << 8);
	if (pw < 1 || ph < 1 || pw > WADLIB_PREVIEW_W || ph > WADLIB_PREVIEW_H) {
		fclose(f);
		return 0;
	}
	need = (size_t)pw * (size_t)ph * 3;
	if (fread(rgb, 1, need, f) != need) {
		fclose(f);
		return 0;
	}
	fclose(f);
	*w = pw;
	*h = ph;
	return 1;
}

static uint32_t
premul_rgb(unsigned char r, unsigned char g, unsigned char b)
{
	return 0xff000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

void
wadlib_blit_rgb(Canvas *cv, int dx, int dy, int dw, int dh,
		const unsigned char *rgb, int sw, int sh)
{
	int x, y, sx, sy, o;
	uint32_t *pix;

	if (!cv || !rgb || sw < 1 || sh < 1 || dw < 1 || dh < 1)
		return;
	pix = cv->pixels;
	for (y = 0; y < dh; y++) {
		if (dy + y < 0 || dy + y >= (int)cv->height)
			continue;
		sy = (y * sh) / dh;
		if (sy >= sh)
			sy = sh - 1;
		for (x = 0; x < dw; x++) {
			if (dx + x < 0 || dx + x >= (int)cv->width)
				continue;
			sx = (x * sw) / dw;
			if (sx >= sw)
				sx = sw - 1;
			o = (sy * sw + sx) * 3;
			pix[(size_t)(dy + y) * cv->width + (size_t)(dx + x)] =
				premul_rgb(rgb[o], rgb[o + 1], rgb[o + 2]);
		}
	}
}

/* 5x7 capitals + digits + few symbols (bit rows top→bottom) */
static const unsigned char FONT5[][7] = {
	{0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}, /* A */
	{0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e},
	{0x0e,0x11,0x10,0x10,0x10,0x11,0x0e},
	{0x1e,0x11,0x11,0x11,0x11,0x11,0x1e},
	{0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f},
	{0x1f,0x10,0x10,0x1e,0x10,0x10,0x10},
	{0x0e,0x11,0x10,0x13,0x11,0x11,0x0f},
	{0x11,0x11,0x11,0x1f,0x11,0x11,0x11},
	{0x0e,0x04,0x04,0x04,0x04,0x04,0x0e},
	{0x01,0x01,0x01,0x01,0x11,0x11,0x0e},
	{0x11,0x12,0x14,0x18,0x14,0x12,0x11},
	{0x10,0x10,0x10,0x10,0x10,0x10,0x1f},
	{0x11,0x1b,0x15,0x15,0x11,0x11,0x11},
	{0x11,0x19,0x15,0x13,0x11,0x11,0x11},
	{0x0e,0x11,0x11,0x11,0x11,0x11,0x0e},
	{0x1e,0x11,0x11,0x1e,0x10,0x10,0x10},
	{0x0e,0x11,0x11,0x11,0x15,0x12,0x0d},
	{0x1e,0x11,0x11,0x1e,0x14,0x12,0x11},
	{0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e},
	{0x1f,0x04,0x04,0x04,0x04,0x04,0x04},
	{0x11,0x11,0x11,0x11,0x11,0x11,0x0e},
	{0x11,0x11,0x11,0x11,0x0a,0x0a,0x04},
	{0x11,0x11,0x11,0x15,0x15,0x1b,0x11},
	{0x11,0x11,0x0a,0x04,0x0a,0x11,0x11},
	{0x11,0x11,0x0a,0x04,0x04,0x04,0x04},
	{0x1f,0x01,0x02,0x04,0x08,0x10,0x1f}, /* Z */
	{0x0e,0x11,0x13,0x15,0x19,0x11,0x0e}, /* 0 */
	{0x04,0x0c,0x04,0x04,0x04,0x04,0x0e},
	{0x0e,0x11,0x01,0x06,0x08,0x10,0x1f},
	{0x1f,0x01,0x02,0x06,0x01,0x11,0x0e},
	{0x02,0x06,0x0a,0x12,0x1f,0x02,0x02},
	{0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e},
	{0x06,0x08,0x10,0x1e,0x11,0x11,0x0e},
	{0x1f,0x01,0x02,0x04,0x08,0x08,0x08},
	{0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e},
	{0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c}, /* 9 */
};

static int
glyph_index(char c)
{
	if (c >= 'a' && c <= 'z')
		c = (char)(c - 'a' + 'A');
	if (c >= 'A' && c <= 'Z')
		return c - 'A';
	if (c >= '0' && c <= '9')
		return 26 + (c - '0');
	return -1;
}

int
wadlib_text_height(int scale)
{
	if (scale < 1)
		scale = 1;
	return 7 * scale;
}

int
wadlib_text_width(const char *text, int scale)
{
	int w = 0;

	if (!text)
		return 0;
	if (scale < 1)
		scale = 1;
	for (; *text; text++) {
		if (*text == ' ' || *text == '.' || *text == '_' || *text == '-'
		    || *text == '(' || *text == ')')
			w += 4 * scale;
		else if (glyph_index(*text) >= 0)
			w += 6 * scale;
		else
			w += 6 * scale;
	}
	return w;
}

static void
fill_block(Canvas *cv, int x, int y, int scale, uint32_t argb)
{
	int dx, dy;
	uint32_t *pix = cv->pixels;

	for (dy = 0; dy < scale; dy++) {
		int py = y + dy;

		if (py < 0 || py >= (int)cv->height)
			continue;
		for (dx = 0; dx < scale; dx++) {
			int px = x + dx;

			if (px < 0 || px >= (int)cv->width)
				continue;
			pix[(size_t)py * cv->width + (size_t)px] = argb;
		}
	}
}

void
wadlib_draw_text_scaled(Canvas *cv, int x, int y, const char *text,
			uint32_t argb, int scale)
{
	int row, col, g;
	unsigned char bits;

	if (!cv || !text)
		return;
	if (scale < 1)
		scale = 1;
	if (scale > 8)
		scale = 8;

	for (; *text; text++) {
		if (*text == ' ') {
			x += 4 * scale;
			continue;
		}
		if (*text == '.' || *text == '_' || *text == '-') {
			fill_block(cv, x, y + 5 * scale, scale, argb);
			x += 4 * scale;
			continue;
		}
		if (*text == '(' || *text == ')') {
			x += 4 * scale;
			continue;
		}
		g = glyph_index(*text);
		if (g < 0) {
			x += 6 * scale;
			continue;
		}
		for (row = 0; row < 7; row++) {
			bits = FONT5[g][row];
			for (col = 0; col < 5; col++) {
				if (!(bits & (0x10 >> col)))
					continue;
				fill_block(cv, x + col * scale, y + row * scale, scale, argb);
			}
		}
		x += 6 * scale;
	}
}

void
wadlib_draw_text(Canvas *cv, int x, int y, const char *text, uint32_t argb)
{
	wadlib_draw_text_scaled(cv, x, y, text, argb, 1);
}
