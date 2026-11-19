/*
 * canvas.h -- anti-aliased 2D drawing for the dockapps, without cairo
 *
 * A canvas is a buffer of premultiplied ARGB32 pixels (0xAARRGGBB). Shapes
 * are built as a path of closed contours and filled with the non-zero
 * winding rule: 16 sub-scanlines per pixel row, the horizontal coverage of
 * each span computed exactly, so edges are as smooth as cairo's for the
 * small sizes dockapps draw at. Colors are given straight (not
 * premultiplied) as 0xAARRGGBB.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef WAYMAKER_APPS_CANVAS_H
#define WAYMAKER_APPS_CANVAS_H

#include <stdint.h>

typedef struct CanvasEdge {
	double x0, y0, x1, y1;	/* y0 < y1 */
	int dir;	/* +1 going down, -1 going up */
} CanvasEdge;

typedef struct Canvas {
	unsigned width, height;
	uint32_t *pixels;	/* premultiplied ARGB, width x height, no padding */
	/* the path being built */
	CanvasEdge *edges;
	int nedges, edgesCap;
	double startX, startY, lastX, lastY;
	int open;	/* a contour has been started and not closed */
	float *coverage;	/* one row, width + 1 */
	/* what is drawn is scaled and moved (canvas_set_scale): a picture made for
	 * one size drawn sharp at another; 0: none */
	double scale, offsetX, offsetY;
	/* the zoom of the content (Ctrl + / Ctrl - / Ctrl 0 in a window of a
	 * dockapp): text and what goes with it drawn this much larger in the
	 * same canvas; 0: none (1) */
	double zoom;
	/* the window it is shown in, in pixels, when it scrolls (larger than the
	 * window): a layout takes its scale from it; 0: the canvas's own size */
	double frameWidth, frameHeight;
} Canvas;

Canvas *canvas_create(unsigned width, unsigned height);
void canvas_destroy(Canvas *cv);
/* replaces every pixel; 0 is transparent */
void canvas_clear(Canvas *cv, uint32_t argb);
/* a pixel as straight (not premultiplied) ARGB, for tests; 0 outside */
uint32_t canvas_get(const Canvas *cv, int x, int y);

/*
 * From now on coordinates and sizes are k times larger and moved by (ox,
 * oy): a layout made for one size fills a larger canvas, its lines and
 * text drawn at the pixels they cover, not stretched. k 1, 0, 0: none.
 */
void canvas_set_scale(Canvas *cv, double k, double ox, double oy);
/* the size the drawing sees: the pixels divided by the scale */
double canvas_width(const Canvas *cv);
double canvas_height(const Canvas *cv);
/* the zoom of the content, 1 when none was set */
double canvas_zoom(const Canvas *cv);
/* the window around it (frameWidth, frameHeight), else the canvas's size */
double canvas_frame_width(const Canvas *cv);
double canvas_frame_height(const Canvas *cv);

/* the path: contours are closed by fill, or when a new one starts */
void canvas_move_to(Canvas *cv, double x, double y);
void canvas_line_to(Canvas *cv, double x, double y);
void canvas_close_path(Canvas *cv);
void canvas_rectangle(Canvas *cv, double x, double y, double w, double h);
/* counter_clockwise picks the direction, to cut holes with the other */
void canvas_ellipse(Canvas *cv, double cx, double cy, double rx, double ry,
		    int counter_clockwise);
/* fills the path (non-zero rule), blending argb over the pixels, and clears it */
void canvas_fill(Canvas *cv, uint32_t argb);
void canvas_clear_path(Canvas *cv);

/* shortcuts */
void canvas_fill_rect(Canvas *cv, double x, double y, double w, double h, uint32_t argb);
/* a straight line of the given width with butt ends, as cairo strokes it */
void canvas_line(Canvas *cv, double x0, double y0, double x1, double y1, double width,
		 uint32_t argb);
/* the outline of an ellipse: horizontal and vertical thickness may differ */
void canvas_ellipse_ring(Canvas *cv, double cx, double cy, double rx, double ry,
			 double thick_x, double thick_y, uint32_t argb);

/*
 * The relief wlmaker draws around its displays: the top and left edges
 * light, the bottom and right ones dark when raised (the other way round
 * when sunken), bezel_width thick.
 */
void canvas_bezel(Canvas *cv, double x, double y, double width, double height,
		  double bezel_width, int raised);

/* straight RGBA bytes (RImage's layout), width x height x 4 */
void canvas_to_rgba(const Canvas *cv, unsigned char *rgba);

#endif
