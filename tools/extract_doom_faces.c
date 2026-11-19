/*
 * extract_doom_faces.c -- extract Doom status-bar face patches (STF*) to PNG
 *
 * Usage: extract_doom_faces [wad] [-o outdir]
 * Default wad: wad/DOOM.WAD  Default out: dockapp/faces
 *
 * C99; needs zlib for PNG IDAT compression.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

static unsigned
rd_u32(const unsigned char *p)
{
	return (unsigned)p[0]
		| ((unsigned)p[1] << 8)
		| ((unsigned)p[2] << 16)
		| ((unsigned)p[3] << 24);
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

static unsigned char *
decode_patch(const unsigned char *data, size_t len, const unsigned char *pal,
	     int *out_w, int *out_h)
{
	int w, h, x, col, top, length, i, y, c, o;
	unsigned char *rgba;

	if (len < 8)
		return NULL;
	w = rd_i16(data);
	h = rd_i16(data + 2);
	if (w < 1 || h < 1 || w > 256 || h > 256)
		return NULL;
	if (len < (size_t)(8 + 4 * w))
		return NULL;
	rgba = calloc((size_t)w * (size_t)h * 4, 1);
	if (!rgba)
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
			col++;	/* unused */
			for (i = 0; i < length; i++) {
				if ((size_t)col >= len)
					break;
				c = data[col++];
				y = top + i;
				if (y < 0 || y >= h)
					continue;
				o = (y * w + x) * 4;
				rgba[o + 0] = pal[c * 3 + 0];
				rgba[o + 1] = pal[c * 3 + 1];
				rgba[o + 2] = pal[c * 3 + 2];
				rgba[o + 3] = 255;
			}
			if ((size_t)col < len)
				col++;	/* unused */
		}
	}
	*out_w = w;
	*out_h = h;
	return rgba;
}

static unsigned
crc32_png(const unsigned char *tag, size_t tag_len,
	  const unsigned char *payload, size_t payload_len)
{
	unsigned long c;

	c = crc32(0L, Z_NULL, 0);
	c = crc32(c, tag, (uInt)tag_len);
	if (payload_len)
		c = crc32(c, payload, (uInt)payload_len);
	return (unsigned)(c & 0xffffffffUL);
}

static int
write_chunk(FILE *f, const char *tag, const unsigned char *payload, size_t len)
{
	unsigned char lenbe[4];
	unsigned crc;
	unsigned char crcbe[4];

	lenbe[0] = (unsigned char)((len >> 24) & 0xff);
	lenbe[1] = (unsigned char)((len >> 16) & 0xff);
	lenbe[2] = (unsigned char)((len >> 8) & 0xff);
	lenbe[3] = (unsigned char)(len & 0xff);
	if (fwrite(lenbe, 1, 4, f) != 4)
		return -1;
	if (fwrite(tag, 1, 4, f) != 4)
		return -1;
	if (len && fwrite(payload, 1, len, f) != len)
		return -1;
	crc = crc32_png((const unsigned char *)tag, 4, payload, len);
	crcbe[0] = (unsigned char)((crc >> 24) & 0xff);
	crcbe[1] = (unsigned char)((crc >> 16) & 0xff);
	crcbe[2] = (unsigned char)((crc >> 8) & 0xff);
	crcbe[3] = (unsigned char)(crc & 0xff);
	if (fwrite(crcbe, 1, 4, f) != 4)
		return -1;
	return 0;
}

static int
write_png(const char *path, int w, int h, const unsigned char *rgba)
{
	FILE *f;
	unsigned char *raw = NULL;
	unsigned char *comp = NULL;
	uLongf comp_len;
	unsigned char ihdr[13];
	int y, ok = -1;
	size_t raw_len;

	/* filter byte 0 + RGBA row */
	raw_len = (size_t)h * (1 + (size_t)w * 4);
	raw = malloc(raw_len);
	if (!raw)
		return -1;
	for (y = 0; y < h; y++) {
		raw[(size_t)y * (1 + (size_t)w * 4)] = 0;
		memcpy(raw + (size_t)y * (1 + (size_t)w * 4) + 1,
		       rgba + (size_t)y * (size_t)w * 4,
		       (size_t)w * 4);
	}

	comp_len = compressBound(raw_len);
	comp = malloc(comp_len);
	if (!comp)
		goto done;
	if (compress2(comp, &comp_len, raw, raw_len, 9) != Z_OK)
		goto done;

	f = fopen(path, "wb");
	if (!f)
		goto done;

	static const unsigned char sig[8] = {
		0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a
	};
	if (fwrite(sig, 1, 8, f) != 8) {
		fclose(f);
		goto done;
	}

	ihdr[0] = (unsigned char)((w >> 24) & 0xff);
	ihdr[1] = (unsigned char)((w >> 16) & 0xff);
	ihdr[2] = (unsigned char)((w >> 8) & 0xff);
	ihdr[3] = (unsigned char)(w & 0xff);
	ihdr[4] = (unsigned char)((h >> 24) & 0xff);
	ihdr[5] = (unsigned char)((h >> 16) & 0xff);
	ihdr[6] = (unsigned char)((h >> 8) & 0xff);
	ihdr[7] = (unsigned char)(h & 0xff);
	ihdr[8] = 8;	/* bit depth */
	ihdr[9] = 6;	/* RGBA */
	ihdr[10] = 0;
	ihdr[11] = 0;
	ihdr[12] = 0;

	if (write_chunk(f, "IHDR", ihdr, sizeof(ihdr)) != 0
	    || write_chunk(f, "IDAT", comp, (size_t)comp_len) != 0
	    || write_chunk(f, "IEND", NULL, 0) != 0) {
		fclose(f);
		goto done;
	}
	fclose(f);
	ok = 0;
done:
	free(raw);
	free(comp);
	return ok;
}

static int
mkdir_p(const char *path)
{
	char tmp[512];
	size_t len, i;

	if (!path || !path[0])
		return -1;
	snprintf(tmp, sizeof(tmp), "%s", path);
	len = strlen(tmp);
	if (len && tmp[len - 1] == '/')
		tmp[len - 1] = 0;
	for (i = 1; tmp[i]; i++) {
		if (tmp[i] != '/')
			continue;
		tmp[i] = 0;
		if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
			return -1;
		tmp[i] = '/';
	}
	if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
		return -1;
	return 0;
}

static void
lump_name(const unsigned char *raw8, char *out)
{
	int i;

	memcpy(out, raw8, 8);
	out[8] = 0;
	for (i = 0; i < 8; i++) {
		if (out[i] == 0)
			break;
		if (out[i] >= 'a' && out[i] <= 'z')
			out[i] = (char)(out[i] - 'a' + 'A');
	}
	out[i] = 0;
}

int
main(int argc, char **argv)
{
	const char *wad_path = "wad/DOOM.WAD";
	const char *out_dir = "dockapp/faces";
	unsigned char *wad = NULL;
	size_t wad_len = 0;
	unsigned num, dirofs, i;
	const unsigned char *pal = NULL;
	char manpath[576];
	FILE *man = NULL;
	int count = 0;
	int a;

	for (a = 1; a < argc; a++) {
		if (strcmp(argv[a], "-o") == 0 || strcmp(argv[a], "--out") == 0) {
			if (a + 1 >= argc) {
				fprintf(stderr, "extract_doom_faces: -o needs a path\n");
				return EXIT_FAILURE;
			}
			out_dir = argv[++a];
		} else if (strcmp(argv[a], "-h") == 0
			   || strcmp(argv[a], "--help") == 0) {
			printf("Usage: %s [wad] [-o outdir]\n"
			       "Extract STF* face patches from an IWAD to PNG files.\n",
			       argv[0]);
			return EXIT_SUCCESS;
		} else if (argv[a][0] == '-') {
			fprintf(stderr, "extract_doom_faces: unknown option '%s'\n",
				argv[a]);
			return EXIT_FAILURE;
		} else {
			wad_path = argv[a];
		}
	}

	if (read_all(wad_path, &wad, &wad_len) != 0) {
		fprintf(stderr, "extract_doom_faces: cannot read %s\n", wad_path);
		return EXIT_FAILURE;
	}
	if (wad_len < 12
	    || (memcmp(wad, "IWAD", 4) != 0 && memcmp(wad, "PWAD", 4) != 0)) {
		fprintf(stderr, "extract_doom_faces: not a WAD: %s\n", wad_path);
		free(wad);
		return EXIT_FAILURE;
	}

	num = rd_u32(wad + 4);
	dirofs = rd_u32(wad + 8);
	if ((size_t)dirofs + (size_t)num * 16 > wad_len) {
		fprintf(stderr, "extract_doom_faces: bad directory\n");
		free(wad);
		return EXIT_FAILURE;
	}

	for (i = 0; i < num; i++) {
		const unsigned char *dir = wad + dirofs + i * 16;
		unsigned off = rd_u32(dir);
		unsigned size = rd_u32(dir + 4);
		char name[9];

		lump_name(dir + 8, name);
		if (strcmp(name, "PLAYPAL") == 0 && size >= 768
		    && (size_t)off + 768 <= wad_len) {
			pal = wad + off;
			break;
		}
	}
	if (!pal) {
		fprintf(stderr, "extract_doom_faces: PLAYPAL missing\n");
		free(wad);
		return EXIT_FAILURE;
	}

	if (mkdir_p(out_dir) != 0) {
		fprintf(stderr, "extract_doom_faces: cannot create %s\n", out_dir);
		free(wad);
		return EXIT_FAILURE;
	}

	snprintf(manpath, sizeof(manpath), "%s/MANIFEST.txt", out_dir);
	man = fopen(manpath, "w");
	if (!man) {
		fprintf(stderr, "extract_doom_faces: cannot write %s\n", manpath);
		free(wad);
		return EXIT_FAILURE;
	}

	for (i = 0; i < num; i++) {
		const unsigned char *dir = wad + dirofs + i * 16;
		unsigned off = rd_u32(dir);
		unsigned size = rd_u32(dir + 4);
		char name[9];
		char path[640];
		unsigned char *rgba;
		int w, h;

		lump_name(dir + 8, name);
		if (strncmp(name, "STF", 3) != 0)
			continue;
		if ((size_t)off + size > wad_len || size < 8)
			continue;

		rgba = decode_patch(wad + off, size, pal, &w, &h);
		if (!rgba)
			continue;

		snprintf(path, sizeof(path), "%s/%s.png", out_dir, name);
		if (write_png(path, w, h, rgba) != 0) {
			fprintf(stderr, "extract_doom_faces: failed %s\n", path);
			free(rgba);
			continue;
		}
		fprintf(man, "%s.png %dx%d\n", name, w, h);
		printf("%s.png %dx%d\n", name, w, h);
		free(rgba);
		count++;
	}

	fclose(man);
	free(wad);
	printf("wrote %d faces to %s\n", count, out_dir);
	return count > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
