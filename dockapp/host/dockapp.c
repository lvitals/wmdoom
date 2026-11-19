/*
 * dockapp.c -- the small host the Waymaker dockapps run in
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "dockapp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

struct DockApp {
	/* these two fields must come first, in this order (a libwings widget) */
	int widgetClass;
	WMView *view;

	const DockAppSpec *spec;
	WMScreen *screen;
	WMWindow *win;
	Canvas *canvas;
	WMHandlerID timer;
};

static int dockAppClass;

WMScreen *dockapp_screen(DockApp *app)
{
	return app->screen;
}

void dockapp_redraw(DockApp *app)
{
	if (app->view)
		WMRedisplayView(app->view);
}

void dockapp_quit(DockApp *app)
{
	(void)app;
	exit(0);
}

void dockapp_outlined_string(WMPainter *p, WMFont *font, WMColor *fill, WMColor *outline,
			     int x, int y, const char *text)
{
	int dx, dy, n = (int)strlen(text);

	for (dy = -1; dy <= 1; dy++)
		for (dx = -1; dx <= 1; dx++)
			if (dx || dy)
				WMPaintString(p, font, outline, x + dx, y + dy, text, n);
	WMPaintString(p, font, fill, x, y, text, n);
}

/* the canvas follows the size of the view */
static int ensure_size(DockApp *app, unsigned w, unsigned h)
{
	if (app->canvas && app->canvas->width == w && app->canvas->height == h)
		return 1;
	canvas_destroy(app->canvas);
	app->canvas = canvas_create(w, h);
	return app->canvas != NULL;
}

static void paint(WMView *view, WMPainter *p, void *data)
{
	DockApp *app = data;
	WMSize size = WMGetViewSize(view);

	if (size.width == 0 || size.height == 0 || !ensure_size(app, size.width, size.height))
		return;
	canvas_clear(app->canvas, 0);
	app->spec->draw(app, app->canvas, app->spec->data);
	/* the canvas is in the painter's own format: no conversion */
	WMPaintARGB(p, app->canvas->pixels, app->canvas->width, app->canvas->height, app->canvas->width, 0, 0);
	if (app->spec->overlay)
		app->spec->overlay(app, p, size.width, size.height, app->spec->data);
}

static void handle_view(WMEvent *event, void *data)
{
	DockApp *app = data;
	WMSize size;

	if (event->type != MotionNotify || app->spec->pointer == NULL)
		return;
	size = WMGetViewSize(app->view);
	if (size.width == 0 || size.height == 0)
		return;
	app->spec->pointer(app, (event->x + 0.5) / size.width, (event->y + 0.5) / size.height,
			   app->spec->data);
}

static void handle_button(WMEvent *event, void *data)
{
	DockApp *app = data;
	WMSize size;

	if (event->type != ButtonPress || app->spec->button == NULL)
		return;
	size = WMGetViewSize(app->view);
	if (size.width == 0 || size.height == 0)
		return;
	app->spec->button(app, event->button, (event->x + 0.5) / size.width, (event->y + 0.5) / size.height,
			  app->spec->data);
}

static void handle_window(WMEvent *event, void *data)
{
	DockApp *app = data;

	if (event->type != KeyPress)
		return;
	if (event->keysym == WK_Escape || event->keysym == 'q' || event->keysym == 'Q')
		dockapp_quit(app);
}

static void close_window(WMWidget *self, void *data)
{
	(void)self;
	dockapp_quit(data);
}

/* milliseconds until the next tick */
static int next_tick(const DockAppSpec *spec)
{
	struct timeval tv;
	int ms;

	if (!spec->align_second)
		return spec->interval_ms;
	gettimeofday(&tv, NULL);
	ms = 1000 - (int)(tv.tv_usec / 1000);
	return ms > 0 ? ms : 1;
}

static void tick(void *data)
{
	DockApp *app = data;

	app->timer = WMAddTimerHandler(next_tick(app->spec), tick, app);
	if (app->spec->tick)
		app->spec->tick(app, app->spec->data);
	dockapp_redraw(app);
}

int dockapp_run(int *argc, char **argv, const DockAppSpec *spec)
{
	DockApp *app = calloc(1, sizeof(*app));
	unsigned w = spec->width ? spec->width : DOCKAPP_SIZE;
	unsigned h = spec->height ? spec->height : DOCKAPP_SIZE;

	if (app == NULL)
		return EXIT_FAILURE;
	app->spec = spec;
	WMInitializeApplication(spec->name, argc, argv);
	app->screen = WMOpenScreen(NULL);
	if (app->screen == NULL) {
		fprintf(stderr, "%s: cannot open the display\n", spec->name);
		return EXIT_FAILURE;
	}
	if (spec->window)
		app->win = WMCreateWindow(app->screen, spec->name);
	else
		app->win = WMCreateDockAppWindow(app->screen, spec->name);
	WMSetWindowTitle(app->win, spec->title ? spec->title : spec->name);
	WMSetWindowCloseAction(app->win, close_window, app);
	WMSetWindowZoomEnabled(app->win, False);
	WMResizeWidget(app->win, w, h);
	WMCreateEventHandler(WMWidgetView(app->win), KeyPressMask, handle_window, app);
	if (spec->pointer) {
		/* the pointer outside the dockapp too, where the compositor tells:
		 * those motions come to the window, not to the view under the pointer */
		WMSetDockAppFollowsPointer(app->win, True);
		WMCreateEventHandler(WMWidgetView(app->win), PointerMotionMask, handle_view, app);
	}

	if (dockAppClass == 0)
		dockAppClass = W_RegisterUserWidget();
	app->widgetClass = dockAppClass;
	app->view = WMCreateView(WMWidgetView(app->win), app);
	WMSetViewPaintProc(app->view, paint, app);
	WMSetViewExpandsToParent(app->view, 0, 0, 0, 0);
	WMCreateEventHandler(app->view, PointerMotionMask, handle_view, app);
	if (spec->button)
		WMCreateEventHandler(app->view, ButtonPressMask, handle_button, app);

	WMRealizeWidget(app->win);
	WMMapSubwidgets(app->win);
	WMMapWidget(app->win);
	if (spec->interval_ms > 0 || spec->align_second)
		app->timer = WMAddTimerHandler(next_tick(spec), tick, app);
	WMScreenMainLoop(app->screen);
	return EXIT_SUCCESS;
}

/* --- a window of the dockapp's own ------------------------------------------ */

struct DockWindow {
	/* these two fields must come first, in this order (a libwings widget) */
	int widgetClass;
	WMView *view;	/* the picture: the window's size, or the content's in the scroll view */

	const DockWindowSpec *spec;	/* points at its own copy: the caller's may be gone */
	DockWindowSpec specCopy;
	int held;	/* the left button pressed on it and not let go */
	DockApp *app;
	WMWindow *win;
	/* with spec->content_size: the picture in a scroll view, scrollers when it does not fit */
	WMScrollView *scroll;
	int hasV, hasH;
	char *selection;	/* dockwindow_set_selection: what Ctrl C copies */
	Canvas *canvas;
	/* canvas pixels per view unit: the output scale times the zoom, the
	 * picture drawn at the device's resolution (sharp when zoomed); 1 for
	 * a fullscreen one, drawn at the logical size */
	double scale;
	/* Ctrl + / Ctrl - / Ctrl 0: the content's zoom (the text larger in the
	 * same window), handed to the drawing as the canvas's zoom */
	double zoom;
	/* the canvas no longer shows what the dockapp would draw: dockwindow_redraw,
	 * a new size or zoom. Otherwise a paint (a configure of the compositor, the
	 * focus) shows the canvas as it is: a maximized 4K window costs a full draw */
	int dirty;
	/* dockwindow_set_list: its panel in pixels of the canvas, its rows, its scroller */
	struct {
		WMScroller *scroller;
		double x, y, width, height;
		int first, visible, total;
		int shown;
	} list;
};

#define LIST_SCROLLER_WIDTH 14	/* the narrowest a NeXTSTEP scroller keeps its knob */
#define LIST_WHEEL_ROWS 3

#define SCROLLER_ROOM 21	/* a WINGs scroller and its line */

/*
 * The size of the picture for the window as it is and the zoom: the
 * window's when it fits, larger (with a scroller, the content scrolled)
 * when the dockapp says what it shows needs more, at the right or below.
 */
static void layout_window(DockWindow *w)
{
	WMSize full = WMGetViewSize(WMWidgetView(w->win));
	unsigned need_w, need_h, aw = full.width, ah = full.height;
	int v = 0, h = 0, pass;

	if (w->scroll == NULL || full.width == 0 || full.height == 0)
		return;
	/* the scrollers take room: what is left may need the other one too */
	for (pass = 0; pass < 3; pass++) {
		aw = (unsigned)WMAX(1, (int)full.width - (v ? SCROLLER_ROOM : 0));
		ah = (unsigned)WMAX(1, (int)full.height - (h ? SCROLLER_ROOM : 0));
		w->spec->content_size(w, full.width, full.height, aw, ah, w->zoom, &need_w, &need_h, w->spec->data);
		v = v || need_h > ah;
		h = h || need_w > aw;
	}
	aw = (unsigned)WMAX(1, (int)full.width - (v ? SCROLLER_ROOM : 0));
	ah = (unsigned)WMAX(1, (int)full.height - (h ? SCROLLER_ROOM : 0));
	if (v != w->hasV) {
		WMSetScrollViewHasVerticalScroller(w->scroll, v ? True : False);
		w->hasV = v;
	}
	if (h != w->hasH) {
		WMSetScrollViewHasHorizontalScroller(w->scroll, h ? True : False);
		w->hasH = h;
	}
	WMResizeView(w->view, need_w > aw ? need_w : aw, need_h > ah ? need_h : ah);
}

static void window_resized(void *self, WMNotification *notif)
{
	(void)notif;
	layout_window(self);
}

/* the zoom as drawn: what was asked, no more than the picture of this size can show */
static double effective_zoom(DockWindow *w)
{
	double zoom = w->zoom > 0 ? w->zoom : 1.0, max;
	unsigned width, height;

	if (w->spec->max_zoom == NULL)
		return zoom;
	dockwindow_size(w, &width, &height);
	if (width == 0 || height == 0)
		return zoom;
	max = w->spec->max_zoom(w, width, height, w->spec->data);
	return zoom > max ? max : zoom;
}

static void window_paint(WMView *view, WMPainter *p, void *data)
{
	DockWindow *w = data;
	WMSize size = WMGetViewSize(view), full = WMGetViewSize(WMWidgetView(w->win));
	unsigned cw, ch;
	double zoom, frameWidth, frameHeight;

	if (size.width == 0 || size.height == 0)
		return;
	w->scale = w->spec->fullscreen ? 1.0 : WMPainterDeviceScale(p);
	if (w->scale <= 0)
		w->scale = 1.0;
	cw = (unsigned)(size.width * w->scale + 0.5);
	ch = (unsigned)(size.height * w->scale + 0.5);
	if (w->canvas == NULL || w->canvas->width != cw || w->canvas->height != ch) {
		canvas_destroy(w->canvas);
		w->canvas = canvas_create(cw, ch);
		if (w->canvas == NULL)
			return;
		w->dirty = 1;
	}
	zoom = effective_zoom(w);
	/* the window around it, for a layout that scrolls: its scale comes from the window */
	frameWidth = w->scroll ? full.width * w->scale : 0;
	frameHeight = w->scroll ? full.height * w->scale : 0;
	if (zoom != w->canvas->zoom || frameWidth != w->canvas->frameWidth || frameHeight != w->canvas->frameHeight)
		w->dirty = 1;
	w->canvas->zoom = zoom;
	w->canvas->frameWidth = frameWidth;
	w->canvas->frameHeight = frameHeight;
	if (w->dirty) {
		w->spec->draw(w, w->canvas, w->spec->data);	/* it paints all of it: no clearing first */
		w->dirty = 0;
	}
	if (w->spec->fullscreen)
		WMPaintARGB(p, w->canvas->pixels, cw, ch, cw, 0, 0);
	else
		WMPaintDeviceARGB(p, w->canvas->pixels, cw, ch, cw, 0, 0);
}

/* view units to pixels of the canvas */
static int canvas_coord(const DockWindow *w, int v)
{
	return (int)((v + 0.5) * w->scale);
}

/* the list from another first row: the dockapp redraws it, which places the scroller's knob */
static void list_move(DockWindow *w, int first)
{
	int last = w->list.total - w->list.visible;

	if (first > last)
		first = last;
	if (first < 0)
		first = 0;
	if (first == w->list.first)
		return;
	w->list.first = first;
	if (w->spec->list_scroll)
		w->spec->list_scroll(w, first, w->spec->data);
}

static void list_action(WMWidget *self, void *data)
{
	DockWindow *w = data;
	int page = w->list.visible > 1 ? w->list.visible - 1 : 1, range = w->list.total - w->list.visible;

	switch (WMGetScrollerHitPart(self)) {
	case WSDecrementLine: list_move(w, w->list.first - 1); break;
	case WSIncrementLine: list_move(w, w->list.first + 1); break;
	case WSDecrementPage: list_move(w, w->list.first - page); break;
	case WSIncrementPage: list_move(w, w->list.first + page); break;
	case WSDecrementWheel: list_move(w, w->list.first - LIST_WHEEL_ROWS); break;
	case WSIncrementWheel: list_move(w, w->list.first + LIST_WHEEL_ROWS); break;
	case WSKnob: list_move(w, (int)(WMGetScrollerValue(self) * (float)range + 0.5f)); break;
	default: break;
	}
}

void dockwindow_set_list(DockWindow *w, double x, double y, double width, double height, int first, int visible,
			 int total)
{
	WMScroller *s;
	double k = w->scale > 0 ? w->scale : 1.0;
	int sx, sy, sh;

	w->list.x = x;
	w->list.y = y;
	w->list.width = width;
	w->list.height = height;
	w->list.first = first;
	w->list.visible = visible;
	w->list.total = total;
	if (total <= visible) {
		if (w->list.shown)
			WMUnmapWidget(w->list.scroller);
		w->list.shown = 0;
		return;
	}
	if (w->list.scroller == NULL) {
		/* over the list, hidden until the pointer reaches it or the list moves, as wterm's */
		s = w->list.scroller = WMCreateScroller(w->win);
		WMSetScrollerArrowsPosition(s, WSAMinEnd);
		WMSetScrollerThickness(s, LIST_SCROLLER_WIDTH);
		WMSetScrollerOverlay(s, True);
		WMSetScrollerFadeTimes(s, 150, 800);
		WMSetScrollerAction(s, list_action, w);
		WMRealizeWidget(s);
	}
	s = w->list.scroller;
	/* inside the panel's bezel, its right edge; only what changed, as this runs while painting */
	sx = (int)((x + width) / k) - LIST_SCROLLER_WIDTH - 2;
	sy = (int)(y / k) + 2;
	sh = (int)(height / k) - 4;
	if (sh < 2 * LIST_SCROLLER_WIDTH)
		sh = 2 * LIST_SCROLLER_WIDTH;
	{
		WMPoint at = WMGetViewPosition(WMWidgetView(s));

		if (at.x != sx || at.y != sy)
			WMMoveWidget(s, sx, sy);
	}
	if ((int)WMWidgetWidth(s) != LIST_SCROLLER_WIDTH || (int)WMWidgetHeight(s) != sh)
		WMResizeWidget(s, LIST_SCROLLER_WIDTH, (unsigned)sh);
	{
		float value = (float)first / (float)(total - visible), proportion = (float)visible / (float)total;

		if (WMGetScrollerValue(s) != value || WMGetScrollerKnobProportion(s) != proportion)
			WMSetScrollerParameters(s, value, proportion);
	}
	if (!w->list.shown) {
		WMMapWidget(s);
		w->list.shown = 1;
	}
}

double dockwindow_list_room(DockWindow *w)
{
	/* the scroller 2 in from the panel's edge, 6 more before the text */
	return (LIST_SCROLLER_WIDTH + 2 + 6) * (w->scale > 0 ? w->scale : 1.0);
}

/* the wheel the dockapp did not take: over a list it moves; the content scrolls (Shift: across) */
static void scroll_wheel(DockWindow *w, unsigned button, unsigned state, int x, int y)
{
	WMRect r;
	WMSize size;
	int dx = 0, dy = 0, step = 40;

	if (w->list.shown && (button == 4 || button == 5) && x >= w->list.x && x < w->list.x + w->list.width &&
	    y >= w->list.y && y < w->list.y + w->list.height) {
		list_move(w, w->list.first + (button == 4 ? -LIST_WHEEL_ROWS : LIST_WHEEL_ROWS));
		WMFlashScroller(w->list.scroller);
		return;
	}
	if (w->scroll == NULL)
		return;
	if (button == 4 || button == 5)
		*((state & ShiftMask) ? &dx : &dy) = button == 4 ? -step : step;
	else if (button == 6 || button == 7)
		dx = button == 6 ? -step : step;
	else
		return;
	r = WMGetScrollViewVisibleRect(w->scroll);
	size = WMGetViewSize(w->view);
	r.pos.x = WMAX(0, WMIN(r.pos.x + dx, (int)size.width - (int)r.size.width));
	r.pos.y = WMAX(0, WMIN(r.pos.y + dy, (int)size.height - (int)r.size.height));
	WMScrollViewScrollPoint(w->scroll, r.pos);
}

static void window_event(WMEvent *event, void *data)
{
	DockWindow *w = data;
	int x = canvas_coord(w, event->x), y = canvas_coord(w, event->y);
	int zoom = w->spec->fullscreen ? 2 : WMZoomKeyDirection(event);

	if (event->type == KeyPress && (event->state & ControlMask) && (event->keysym == 'c' || event->keysym == 'C') &&
	    w->selection) {
		WMSetSelectionText(w->view, WMSelectionClipboard, w->selection);
		return;
	}
	if (zoom != 2) {
		/* the content's zoom: the window keeps its size, the text grows in it (scrolled when it
		 * passes); from the zoom as drawn, so Ctrl - acts at once after Ctrl + met the limit */
		double before = effective_zoom(w);

		w->zoom = WMNextZoomStep(before, zoom);
		w->zoom = effective_zoom(w);
		if (w->zoom != before)
			dockwindow_redraw(w);
		return;
	}
	if (event->type == ButtonPress && event->button == 1 && event->view == w->view)
		w->held = 1;
	if (event->type == MotionNotify && w->held && w->spec->drag)
		w->spec->drag(w, x, y, 0, w->spec->data);
	else if (event->type == ButtonRelease && event->button == 1 && w->held) {
		w->held = 0;
		if (w->spec->drag)
			w->spec->drag(w, x, y, 1, w->spec->data);
	} else if (event->type == ButtonPress && event->view == w->view) {
		if (!(w->spec->button && w->spec->button(w, event->button, x, y, w->spec->data)))
			scroll_wheel(w, event->button, event->state, x, y);
	} else if (event->type == KeyPress && !(w->spec->key && w->spec->key(w, event->keysym, w->spec->data)) &&
		   event->keysym == WK_Escape)
		dockwindow_hide(w);
}

static void window_close(WMWidget *self, void *data)
{
	(void)self;
	dockwindow_hide(data);
}

static DockWindow *create_window(DockApp *app, const DockWindowSpec *spec, int output)
{
	DockWindow *w = calloc(1, sizeof(*w));
	WMView *parent;

	if (w == NULL)
		return NULL;
	w->specCopy = *spec;
	w->spec = &w->specCopy;
	w->app = app;
	w->scale = 1.0;
	if (spec->fullscreen) {
		w->win = WMCreateWindowWithStyle(app->screen, spec->name, WMBorderlessWindowMask);
		if (output > 0)
			WMSetWindowFullscreenOutput(w->win, output);
		else
			WMSetWindowFullscreen(w->win, True);
	} else {
		w->win = WMCreateWindowWithStyle(app->screen, spec->name, WMTitledWindowMask | WMClosableWindowMask |
						 (spec->resizable ? WMResizableWindowMask : 0));
	}
	WMSetWindowTitle(w->win, spec->title ? spec->title : spec->name);
	WMSetWindowCloseAction(w->win, window_close, w);
	WMResizeWidget(w->win, spec->width, spec->height);
	/* one that scrolls may be made smaller than it was made for */
	if (!spec->fullscreen && spec->content_size && spec->resizable)
		WMSetWindowMinSize(w->win, spec->width / 2, spec->height / 3);
	else if (!spec->fullscreen)
		WMSetWindowMinSize(w->win, spec->width, spec->height);
	if (!spec->resizable && !spec->fullscreen)
		WMSetWindowMaxSize(w->win, spec->width, spec->height);
	/*
	 * Ctrl + / Ctrl - / Ctrl 0 zoom the content, not the window (libwings'
	 * zoom would scale the window, and the picture already follows its size):
	 * window_event takes them, the drawing reads canvas_zoom().
	 */
	WMSetWindowZoomEnabled(w->win, False);
	w->zoom = 1.0;
	w->widgetClass = dockAppClass;
	parent = WMWidgetView(w->win);
	if (spec->content_size && !spec->fullscreen) {
		w->scroll = WMCreateScrollView(w->win);
		WMSetScrollViewRelief(w->scroll, WRFlat);
		WMSetViewExpandsToParent(WMWidgetView(w->scroll), 0, 0, 0, 0);
		parent = WMWidgetView(w->scroll);
	}
	w->view = WMCreateView(parent, w);
	WMSetViewPaintProc(w->view, window_paint, w);
	if (w->scroll) {
		WMSetScrollViewContentView(w->scroll, w->view);
		/* the wheel comes to the dockapp first (a volume), then scrolls */
		WMSetViewHandlesWheel(w->view, True);
		WMSetViewNotifySizeChanges(WMWidgetView(w->win), True);
		WMAddNotificationObserver(window_resized, w, WMViewSizeDidChangeNotification, WMWidgetView(w->win));
		layout_window(w);
	} else {
		WMSetViewExpandsToParent(w->view, 0, 0, 0, 0);
	}
	WMCreateEventHandler(w->view, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, window_event, w);
	WMCreateEventHandler(WMWidgetView(w->win), KeyPressMask, window_event, w);
	WMRealizeWidget(w->win);
	WMMapSubwidgets(w->win);
	return w;
}

void dockwindow_show(DockWindow *w)
{
	WMMapWidget(w->win);
	WMRaiseWidget(w->win);
	dockwindow_redraw(w);
}

void dockwindow_hide(DockWindow *w)
{
	WMUnmapWidget(w->win);
}

int dockwindow_visible(DockWindow *w)
{
	return WMWidgetIsMapped(w->win);
}

void dockwindow_redraw(DockWindow *w)
{
	layout_window(w);	/* what it shows may need more room now, or less */
	w->dirty = 1;
	WMRedisplayView(w->view);
}

void dockwindow_size(DockWindow *w, unsigned *width, unsigned *height)
{
	WMSize size = WMGetViewSize(w->view);

	/* in pixels of the canvas, as the buttons' x and y */
	*width = (unsigned)(size.width * w->scale + 0.5);
	*height = (unsigned)(size.height * w->scale + 0.5);
}

DockWindow *dockwindow_create(DockApp *app, const DockWindowSpec *spec)
{
	return create_window(app, spec, 0);
}

DockWindow *dockwindow_create_on_output(DockApp *app, const DockWindowSpec *spec, int output)
{
	return create_window(app, spec, output);
}

int dockapp_output_count(DockApp *app)
{
	return WMScreenOutputCount(app->screen);
}

void dockwindow_destroy(DockWindow *w)
{
	if (w == NULL)
		return;
	if (w->scroll)
		WMRemoveNotificationObserver(w);
	WMDestroyWidget(w->win);	/* its view and the view of the picture go with it */
	canvas_destroy(w->canvas);
	free(w->selection);
	free(w);
}

double dockwindow_zoom(DockWindow *w)
{
	return effective_zoom(w);
}

void dockwindow_set_selection(DockWindow *w, const char *text)
{
	free(w->selection);
	w->selection = text && *text ? strdup(text) : NULL;
	/* the primary selection too, for the middle button elsewhere */
	if (w->selection)
		WMSetSelectionText(w->view, WMSelectionPrimary, w->selection);
}
