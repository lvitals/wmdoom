/*
 * canvas.c -- anti-aliased 2D drawing for the dockapps, without cairo
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "canvas.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SUBSAMPLES 16	/* sub-scanlines per pixel row */
#define ELLIPSE_SEGMENTS 96

Canvas *canvas_create(unsigned width, unsigned height)
{
	Canvas *cv;

	if (width == 0 || height == 0)
		return NULL;
	cv = calloc(1, sizeof(*cv));
	if (cv == NULL)
		return NULL;
	cv->width = width;
	cv->height = height;
	cv->pixels = calloc((size_t)width * height, sizeof(uint32_t));
	cv->coverage = calloc((size_t)width + 1, sizeof(float));
	if (cv->pixels == NULL || cv->coverage == NULL) {
		canvas_destroy(cv);
		return NULL;
	}
	return cv;
}

void canvas_destroy(Canvas *cv)
{
	if (cv == NULL)
		return;
	free(cv->pixels);
	free(cv->coverage);
	free(cv->edges);
	free(cv);
}

static uint32_t premultiply(uint32_t argb)
{
	unsigned a = argb >> 24;
	unsigned r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;

	r = (r * a + 127) / 255;
	g = (g * a + 127) / 255;
	b = (b * a + 127) / 255;
	return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

void canvas_clear(Canvas *cv, uint32_t argb)
{
	uint32_t p = premultiply(argb);
	size_t i, n = (size_t)cv->width * cv->height;

	for (i = 0; i < n; i++)
		cv->pixels[i] = p;
}

uint32_t canvas_get(const Canvas *cv, int x, int y)
{
	uint32_t p;
	unsigned a, r, g, b;

	if (x < 0 || y < 0 || (unsigned)x >= cv->width || (unsigned)y >= cv->height)
		return 0;
	p = cv->pixels[(size_t)y * cv->width + (unsigned)x];
	a = p >> 24;
	if (a == 0)
		return 0;
	r = (((p >> 16) & 0xff) * 255 + a / 2) / a;
	g = (((p >> 8) & 0xff) * 255 + a / 2) / a;
	b = ((p & 0xff) * 255 + a / 2) / a;
	return ((uint32_t)a << 24) | ((uint32_t)(r > 255 ? 255 : r) << 16) |
		((uint32_t)(g > 255 ? 255 : g) << 8) | (b > 255 ? 255 : b);
}

/* --- path --------------------------------------------------------------- */

static void add_edge(Canvas *cv, double x0, double y0, double x1, double y1)
{
	CanvasEdge *e;

	if (y0 == y1 || isnan(x0) || isnan(y0) || isnan(x1) || isnan(y1))
		return;	/* horizontal edges cross no sub-scanline */
	if (cv->nedges == cv->edgesCap) {
		int cap = cv->edgesCap ? cv->edgesCap * 2 : 64;
		CanvasEdge *n = realloc(cv->edges, (size_t)cap * sizeof(*n));

		if (n == NULL)
			return;
		cv->edges = n;
		cv->edgesCap = cap;
	}
	e = &cv->edges[cv->nedges++];
	if (y0 < y1) {
		e->x0 = x0, e->y0 = y0, e->x1 = x1, e->y1 = y1, e->dir = 1;
	} else {
		e->x0 = x1, e->y0 = y1, e->x1 = x0, e->y1 = y0, e->dir = -1;
	}
}

void canvas_close_path(Canvas *cv)
{
	if (cv->open)
		add_edge(cv, cv->lastX, cv->lastY, cv->startX, cv->startY);
	cv->open = 0;
	cv->lastX = cv->startX;
	cv->lastY = cv->startY;
}

void canvas_set_scale(Canvas *cv, double k, double ox, double oy)
{
	cv->scale = k == 1 && ox == 0 && oy == 0 ? 0 : k;
	cv->offsetX = ox;
	cv->offsetY = oy;
}

double canvas_width(const Canvas *cv)
{
	return cv->scale > 0 ? (cv->width - 2 * cv->offsetX) / cv->scale : cv->width;
}

double canvas_height(const Canvas *cv)
{
	return cv->scale > 0 ? (cv->height - 2 * cv->offsetY) / cv->scale : cv->height;
}

/* a point of the drawing to the pixels */
#define MAP(cv, x, y) \
	do { \
		if ((cv)->scale > 0) { \
			x = x * (cv)->scale + (cv)->offsetX; \
			y = y * (cv)->scale + (cv)->offsetY; \
		} \
	} while (0)

void canvas_move_to(Canvas *cv, double x, double y)
{
	MAP(cv, x, y);
	canvas_close_path(cv);
	cv->startX = cv->lastX = x;
	cv->startY = cv->lastY = y;
	cv->open = 1;
}

void canvas_line_to(Canvas *cv, double x, double y)
{
	if (!cv->open) {
		canvas_move_to(cv, x, y);
		return;
	}
	MAP(cv, x, y);
	add_edge(cv, cv->lastX, cv->lastY, x, y);
	cv->lastX = x;
	cv->lastY = y;
}

void canvas_clear_path(Canvas *cv)
{
	cv->nedges = 0;
	cv->open = 0;
}

void canvas_rectangle(Canvas *cv, double x, double y, double w, double h)
{
	canvas_move_to(cv, x, y);
	canvas_line_to(cv, x + w, y);
	canvas_line_to(cv, x + w, y + h);
	canvas_line_to(cv, x, y + h);
	canvas_close_path(cv);
}

void canvas_ellipse(Canvas *cv, double cx, double cy, double rx, double ry,
		    int counter_clockwise)
{
	int i;

	for (i = 0; i <= ELLIPSE_SEGMENTS; i++) {
		double t = 2 * M_PI * i / ELLIPSE_SEGMENTS;
		double x, y;

		if (counter_clockwise)
			t = -t;
		x = cx + rx * cos(t);
		y = cy + ry * sin(t);
		if (i == 0)
			canvas_move_to(cv, x, y);
		else
			canvas_line_to(cv, x, y);
	}
	canvas_close_path(cv);
}

/* --- filling ------------------------------------------------------------ */

typedef struct {
	double x;
	int dir;
} Crossing;

/* by x: insertion, as there are a few of them (two for a segment of the display) */
static void sort_crossings(Crossing *xs, int n)
{
	int i, j;

	for (i = 1; i < n; i++) {
		Crossing c = xs[i];

		for (j = i; j > 0 && xs[j - 1].x > c.x; j--)
			xs[j] = xs[j - 1];
		xs[j] = c;
	}
}

/* adds the coverage of [xa, xb) at weight w to one row */
static void add_span(float *cov, unsigned width, double xa, double xb, float w)
{
	int ia, ib, i;

	if (xa < 0)
		xa = 0;
	if (xb > width)
		xb = width;
	if (xb <= xa)
		return;
	ia = (int)xa;
	ib = (int)xb;
	if (ia == ib) {
		cov[ia] += (float)(xb - xa) * w;
		return;
	}
	cov[ia] += (float)(ia + 1 - xa) * w;
	for (i = ia + 1; i < ib; i++)
		cov[i] += w;
	if ((unsigned)ib < width)
		cov[ib] += (float)(xb - ib) * w;
}

/* argb (straight) over the premultiplied pixel *p, c of it covered */
static void blend_pixel(uint32_t *p, uint32_t argb, float c)
{
	unsigned a = argb >> 24, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
	unsigned sa, inv, da, dr, dg, db;
	uint32_t d;

	if (c <= 0.0f)
		return;
	if (c > 1.0f)
		c = 1.0f;
	sa = (unsigned)(a * c + 0.5f);
	if (sa == 0)
		return;
	if (sa == 255) {
		*p = argb;	/* opaque: premultiplied is the same */
		return;
	}
	inv = 255 - sa;
	d = *p;
	da = sa + ((d >> 24) * inv + 127) / 255;
	dr = (r * sa + 127) / 255 + (((d >> 16) & 0xff) * inv + 127) / 255;
	dg = (g * sa + 127) / 255 + (((d >> 8) & 0xff) * inv + 127) / 255;
	db = (b * sa + 127) / 255 + ((d & 0xff) * inv + 127) / 255;
	*p = ((uint32_t)(da > 255 ? 255 : da) << 24) | ((uint32_t)(dr > 255 ? 255 : dr) << 16) |
	     ((uint32_t)(dg > 255 ? 255 : dg) << 8) | (db > 255 ? 255 : db);
}

/* the coverage of columns x0 to x1 (excluded) of row y */
static void blend_row(Canvas *cv, unsigned y, unsigned x0, unsigned x1, uint32_t argb)
{
	uint32_t *row = cv->pixels + (size_t)y * cv->width;
	unsigned x;

	for (x = x0; x < x1; x++)
		blend_pixel(&row[x], argb, cv->coverage[x]);
}

void canvas_fill(Canvas *cv, uint32_t argb)
{
	Crossing *xs;
	double ymin, ymax, xmin, xmax;
	int i, py, py0, py1;
	unsigned cx0, cx1;

	canvas_close_path(cv);
	if (cv->nedges == 0 || (argb >> 24) == 0) {
		canvas_clear_path(cv);
		return;
	}
	xs = malloc((size_t)cv->nedges * sizeof(*xs));
	if (xs == NULL) {
		canvas_clear_path(cv);
		return;
	}
	xmin = cv->edges[0].x0 < cv->edges[0].x1 ? cv->edges[0].x0 : cv->edges[0].x1;
	xmax = cv->edges[0].x0 > cv->edges[0].x1 ? cv->edges[0].x0 : cv->edges[0].x1;
	ymin = cv->edges[0].y0;
	ymax = cv->edges[0].y1;
	for (i = 1; i < cv->nedges; i++) {
		const CanvasEdge *e = &cv->edges[i];

		if (e->x0 < xmin)
			xmin = e->x0;
		if (e->x1 < xmin)
			xmin = e->x1;
		if (e->x0 > xmax)
			xmax = e->x0;
		if (e->x1 > xmax)
			xmax = e->x1;
		if (cv->edges[i].y0 < ymin)
			ymin = cv->edges[i].y0;
		if (cv->edges[i].y1 > ymax)
			ymax = cv->edges[i].y1;
	}
	py0 = ymin < 0 ? 0 : (int)floor(ymin);
	py1 = ymax > cv->height ? (int)cv->height : (int)ceil(ymax);
	/* only the columns the path spans are cleared and blended */
	cx0 = xmin <= 0 ? 0 : xmin >= cv->width ? cv->width : (unsigned)floor(xmin);
	cx1 = xmax <= 0 ? 0 : xmax >= cv->width ? cv->width : (unsigned)ceil(xmax) + 1;
	if (cx1 > cv->width)
		cx1 = cv->width;
	if (cx0 >= cx1) {
		free(xs);
		canvas_clear_path(cv);
		return;
	}

	for (py = py0; py < py1; py++) {
		int s, any = 0;

		memset(cv->coverage + cx0, 0, (cx1 - cx0 + 1) * sizeof(float));
		for (s = 0; s < SUBSAMPLES; s++) {
			double y = py + (s + 0.5) / SUBSAMPLES;
			int n = 0, k, winding = 0;
			double start = 0;

			for (i = 0; i < cv->nedges; i++) {
				const CanvasEdge *e = &cv->edges[i];

				if (y < e->y0 || y >= e->y1)
					continue;
				xs[n].x = e->x0 + (y - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0);
				xs[n].dir = e->dir;
				n++;
			}
			if (n < 2)
				continue;
			sort_crossings(xs, n);
			for (k = 0; k < n; k++) {
				int before = winding;

				winding += xs[k].dir;
				if (before == 0 && winding != 0) {
					start = xs[k].x;
				} else if (before != 0 && winding == 0) {
					add_span(cv->coverage, cv->width, start, xs[k].x,
						 1.0f / SUBSAMPLES);
					any = 1;
				}
			}
		}
		if (any)
			blend_row(cv, (unsigned)py, cx0, cx1, argb);
	}
	free(xs);
	canvas_clear_path(cv);
}

/* --- shortcuts ---------------------------------------------------------- */

/* the overlap of [a, b) with the pixel [p, p + 1) */
static float overlap(double a, double b, int p)
{
	double lo = a > p ? a : p, hi = b < p + 1 ? b : p + 1;

	return hi > lo ? (float)(hi - lo) : 0.0f;
}

/*
 * Straight to the pixels, each covered by its exact overlap with the
 * rectangle: the large panels cost no path (the dockapp's windows grow).
 */
void canvas_fill_rect(Canvas *cv, double x, double y, double w, double h, uint32_t argb)
{
	int px, py, px0, px1, py0, py1;

	canvas_clear_path(cv);
	if (cv->scale > 0) {
		MAP(cv, x, y);
		w *= cv->scale;
		h *= cv->scale;
	}
	if (w <= 0 || h <= 0 || (argb >> 24) == 0)
		return;
	px0 = x < 0 ? 0 : (int)floor(x);
	py0 = y < 0 ? 0 : (int)floor(y);
	px1 = x + w > cv->width ? (int)cv->width : (int)ceil(x + w);
	py1 = y + h > cv->height ? (int)cv->height : (int)ceil(y + h);
	for (py = py0; py < py1; py++) {
		uint32_t *row = cv->pixels + (size_t)py * cv->width;
		float cy = overlap(y, y + h, py);

		if (cy >= 1.0f && (argb >> 24) == 0xff) {
			/* a whole row of an opaque colour: the edges blended, the rest stored */
			int in0 = (int)ceil(x), in1 = (int)floor(x + w);

			if (in0 < px0)
				in0 = px0;
			if (in1 > px1)
				in1 = px1;
			for (px = px0; px < in0; px++)
				blend_pixel(&row[px], argb, overlap(x, x + w, px));
			for (px = in0; px < in1; px++)
				row[px] = argb;
			for (px = in1 > in0 ? in1 : in0; px < px1; px++)
				blend_pixel(&row[px], argb, overlap(x, x + w, px));
			continue;
		}
		for (px = px0; px < px1; px++)
			blend_pixel(&row[px], argb, cy * overlap(x, x + w, px));
	}
}

void canvas_line(Canvas *cv, double x0, double y0, double x1, double y1, double width,
		 uint32_t argb)
{
	double dx = x1 - x0, dy = y1 - y0, len = sqrt(dx * dx + dy * dy), nx, ny;

	if (len == 0 || width <= 0)
		return;	/* cairo draws nothing for a degenerate butt line */
	nx = -dy / len * width / 2;
	ny = dx / len * width / 2;
	canvas_clear_path(cv);
	canvas_move_to(cv, x0 + nx, y0 + ny);
	canvas_line_to(cv, x1 + nx, y1 + ny);
	canvas_line_to(cv, x1 - nx, y1 - ny);
	canvas_line_to(cv, x0 - nx, y0 - ny);
	canvas_fill(cv, argb);
}

void canvas_ellipse_ring(Canvas *cv, double cx, double cy, double rx, double ry,
			 double thick_x, double thick_y, uint32_t argb)
{
	double ix = rx - thick_x / 2, iy = ry - thick_y / 2;

	canvas_clear_path(cv);
	canvas_ellipse(cv, cx, cy, rx + thick_x / 2, ry + thick_y / 2, 0);
	if (ix > 0 && iy > 0)
		canvas_ellipse(cv, cx, cy, ix, iy, 1);	/* the other way: a hole */
	canvas_fill(cv, argb);
}

void canvas_bezel(Canvas *cv, double x, double y, double width, double height,
		  double bw, int raised)
{
	const uint32_t light = 0x99ffffff, dark = 0x66000000;
	uint32_t nw = raised ? light : dark, se = raised ? dark : light;

	if (width < 2 * bw || height < 2 * bw)
		return;
	/*
	 * Four thin rectangles, straight to the pixels: a path around the whole
	 * area would cost a pass over every row of it (a window maximized).
	 * The north-west edges lit when raised, the south-east ones when sunken;
	 * of the two corners where they meet, the north-east one goes with the
	 * north-west edges, the south-west one with the south-east edges.
	 */
	canvas_fill_rect(cv, x, y, width - bw, bw, nw);			/* top */
	canvas_fill_rect(cv, x, y + bw, bw, height - 2 * bw, nw);		/* left */
	canvas_fill_rect(cv, x + bw, y + height - bw, width - bw, bw, se);	/* bottom */
	canvas_fill_rect(cv, x + width - bw, y + bw, bw, height - 2 * bw, se);	/* right */
	canvas_fill_rect(cv, x + width - bw, y, bw, bw, nw);			/* the corners */
	canvas_fill_rect(cv, x, y + height - bw, bw, bw, se);
}

void canvas_to_rgba(const Canvas *cv, unsigned char *rgba)
{
	size_t i, n = (size_t)cv->width * cv->height;

	for (i = 0; i < n; i++) {
		uint32_t p = cv->pixels[i];

		/* opaque or empty pixels, nearly all of them, need no division */
		if ((p >> 24) != 0xff && (p >> 24) != 0)
			p = canvas_get(cv, (int)(i % cv->width), (int)(i / cv->width));
		else if ((p >> 24) == 0)
			p = 0;
		*rgba++ = (unsigned char)(p >> 16);
		*rgba++ = (unsigned char)(p >> 8);
		*rgba++ = (unsigned char)p;
		*rgba++ = (unsigned char)(p >> 24);
	}
}

double canvas_zoom(const Canvas *cv)
{
	return cv->zoom > 0 ? cv->zoom : 1.0;
}

double canvas_frame_width(const Canvas *cv)
{
	return cv->frameWidth > 0 ? cv->frameWidth : cv->width;
}

double canvas_frame_height(const Canvas *cv)
{
	return cv->frameHeight > 0 ? cv->frameHeight : cv->height;
}
