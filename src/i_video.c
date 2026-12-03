//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	DOOM graphics via GLFW + OpenGL (Wayland/X11 agnostic).
//	Framebuffer width is 320 / 384 / 426 (4:3 / 16:10 / 16:9) × 200 —
//	wider FOV on the sides, HUD/sprites keep original proportions.
//	Scaled nearest-neighbor to fill the window (no black bars).
//	Map collisions / hitscan stay world-space (unaffected by width).
//	USB/Bluetooth gamepads via GLFW gamepad API.
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>

#include <GLFW/glfw3.h>
#include <GL/gl.h>

#include "doomstat.h"
#include "i_system.h"
#include "v_video.h"
#include "m_argv.h"
#include "d_main.h"
#include "doomdef.h"

extern int usemouse;
extern int usejoystick;
extern int display_aspect;	/* 0=4:3, 1=16:9, 2=16:10 */
extern int mouse_wheel_weapon;
extern int next_weapon;		/* -1 prev, +1 next; consumed in G_BuildTiccmd */

static GLFWwindow	*window;
static GLuint		tex;
static unsigned char	rgb[MAXSCREENWIDTH * SCREENHEIGHT * 3];
static unsigned char	palette_rgb[256 * 3];

static int		multiply = 3;
static int		mouse_buttons;
static double		last_mx, last_my;
static int		grab_wanted;	/* mouse capture enabled (usemouse / -grabmouse) */
static int		grabbed;	/* cursor currently captured */
static int		grab_paused;	/* user released with Ctrl+Alt+G until click */
static int		fullscreen;
static int		windowed_w;
static int		windowed_h;
static int		gamepad_id = -1;

#define STICK_DEADZONE	0.25f

/* Window shape matches the chosen aspect (FB already has correct pixel aspect). */
static float
window_aspect(void)
{
	switch (display_aspect) {
	case 1:  return 16.0f / 9.0f;
	case 2:  return 16.0f / 10.0f;
	default: return 4.0f / 3.0f;
	}
}

/*
 * Capture or release the mouse; Ctrl+Alt+G releases, click / focus re-grabs.
 * On Wayland, CURSOR_DISABLED only sticks while the window has input focus —
 * grabbing at init (before focus) often fails and leaves a free desktop cursor.
 */
static void
set_mouse_grab(int on)
{
	if (!window)
		return;

	if (on) {
		if (!grab_wanted || grab_paused)
			return;
		/* Wayland rejects pointer-lock without focus */
		if (!glfwGetWindowAttrib(window, GLFW_FOCUSED))
			return;
		glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
		if (glfwRawMouseMotionSupported())
			glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
		glfwGetCursorPos(window, &last_mx, &last_my);
		mouse_buttons = 0;
		grabbed = (glfwGetInputMode(window, GLFW_CURSOR)
			   == GLFW_CURSOR_DISABLED);
	} else {
		glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
		mouse_buttons = 0;
		grabbed = 0;
	}
}

static void
focus_cb(GLFWwindow *w, int focused)
{
	(void)w;
	if (!grab_wanted)
		return;
	if (focused && !grab_paused)
		set_mouse_grab(1);
	else if (!focused && grabbed) {
		/* Drop lock on blur without treating it as user pause */
		glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
		mouse_buttons = 0;
		grabbed = 0;
	}
}

/* Keep pointer-lock alive: compositor may drop it; retry while focused. */
static void
ensure_mouse_grab(void)
{
	int mode;

	if (!window || !grab_wanted || grab_paused)
		return;
	if (!glfwGetWindowAttrib(window, GLFW_FOCUSED))
		return;
	mode = glfwGetInputMode(window, GLFW_CURSOR);
	if (mode != GLFW_CURSOR_DISABLED) {
		grabbed = 0;
		set_mouse_grab(1);
	} else {
		grabbed = 1;
	}
}

static void
toggle_fullscreen(void)
{
	GLFWmonitor *mon;
	const GLFWvidmode *mode;
	int mx, my;

	if (!window)
		return;

	if (!fullscreen) {
		glfwGetWindowSize(window, &windowed_w, &windowed_h);
		mon = glfwGetPrimaryMonitor();
		if (!mon)
			return;
		mode = glfwGetVideoMode(mon);
		if (!mode)
			return;
		glfwGetMonitorPos(mon, &mx, &my);

		/* Borderless: no title bar / window chrome in fullscreen */
		glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_FALSE);
		glfwSetWindowAttrib(window, GLFW_RESIZABLE, GLFW_FALSE);
		glfwSetWindowMonitor(window, mon, mx, my,
				     mode->width, mode->height,
				     mode->refreshRate);
		fullscreen = 1;
	} else {
		if (windowed_w < 1)
			windowed_w = SCREENWIDTH * multiply;
		if (windowed_h < 1)
			windowed_h = (int)(windowed_w / window_aspect() + 0.5f);
		glfwSetWindowMonitor(window, NULL, 100, 100,
				     windowed_w, windowed_h, GLFW_DONT_CARE);
		glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_TRUE);
		glfwSetWindowAttrib(window, GLFW_RESIZABLE, GLFW_TRUE);
		fullscreen = 0;
	}
}

static int
wayland(void)
{
#ifdef GLFW_PLATFORM_WAYLAND
	return glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
#else
	return 0;
#endif
}

static int
xlatekey(int key)
{
	switch (key) {
	case GLFW_KEY_LEFT:		return KEY_LEFTARROW;
	case GLFW_KEY_RIGHT:		return KEY_RIGHTARROW;
	case GLFW_KEY_DOWN:		return KEY_DOWNARROW;
	case GLFW_KEY_UP:		return KEY_UPARROW;
	case GLFW_KEY_ESCAPE:		return KEY_ESCAPE;
	case GLFW_KEY_ENTER:
	case GLFW_KEY_KP_ENTER:		return KEY_ENTER;
	case GLFW_KEY_TAB:		return KEY_TAB;
	case GLFW_KEY_F1:		return KEY_F1;
	case GLFW_KEY_F2:		return KEY_F2;
	case GLFW_KEY_F3:		return KEY_F3;
	case GLFW_KEY_F4:		return KEY_F4;
	case GLFW_KEY_F5:		return KEY_F5;
	case GLFW_KEY_F6:		return KEY_F6;
	case GLFW_KEY_F7:		return KEY_F7;
	case GLFW_KEY_F8:		return KEY_F8;
	case GLFW_KEY_F9:		return KEY_F9;
	case GLFW_KEY_F10:		return KEY_F10;
	case GLFW_KEY_F11:		return KEY_F11;
	case GLFW_KEY_F12:		return KEY_F12;
	case GLFW_KEY_BACKSPACE:
	case GLFW_KEY_DELETE:		return KEY_BACKSPACE;
	case GLFW_KEY_PAUSE:		return KEY_PAUSE;
	case GLFW_KEY_EQUAL:
	case GLFW_KEY_KP_EQUAL:		return KEY_EQUALS;
	case GLFW_KEY_MINUS:
	case GLFW_KEY_KP_SUBTRACT:	return KEY_MINUS;
	case GLFW_KEY_LEFT_SHIFT:
	case GLFW_KEY_RIGHT_SHIFT:	return KEY_RSHIFT;
	case GLFW_KEY_LEFT_CONTROL:
	case GLFW_KEY_RIGHT_CONTROL:	return KEY_RCTRL;
	case GLFW_KEY_LEFT_ALT:
	case GLFW_KEY_RIGHT_ALT:
	case GLFW_KEY_LEFT_SUPER:
	case GLFW_KEY_RIGHT_SUPER:	return KEY_RALT;
	case GLFW_KEY_SPACE:		return ' ';
	case GLFW_KEY_COMMA:		return ',';
	case GLFW_KEY_PERIOD:		return '.';
	case GLFW_KEY_SLASH:		return '/';
	case GLFW_KEY_SEMICOLON:	return ';';
	case GLFW_KEY_APOSTROPHE:	return '\'';
	case GLFW_KEY_LEFT_BRACKET:	return '[';
	case GLFW_KEY_RIGHT_BRACKET:	return ']';
	case GLFW_KEY_BACKSLASH:	return '\\';
	case GLFW_KEY_GRAVE_ACCENT:	return '`';
	default:
		if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
			return key - GLFW_KEY_A + 'a';
		if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
			return key - GLFW_KEY_0 + '0';
		return 0;
	}
}

static void
key_cb(GLFWwindow *w, int key, int scancode, int action, int mods)
{
	event_t ev;
	int dk;

	(void)w;
	(void)scancode;
	if (action != GLFW_PRESS && action != GLFW_RELEASE)
		return;

	/* F11 or Alt+Enter: toggle fullscreen (not passed to the game) */
	if (action == GLFW_PRESS) {
		if (key == GLFW_KEY_F11
		    || (key == GLFW_KEY_ENTER && (mods & GLFW_MOD_ALT))) {
			toggle_fullscreen();
			return;
		}
		/* Ctrl+Alt+G: release mouse so the desktop is usable again */
		if (key == GLFW_KEY_G && grab_wanted && grabbed
		    && (mods & GLFW_MOD_CONTROL) && (mods & GLFW_MOD_ALT)) {
			grab_paused = 1;
			set_mouse_grab(0);
			return;
		}
	}
	if (key == GLFW_KEY_F11)
		return;
	if (key == GLFW_KEY_ENTER && (mods & GLFW_MOD_ALT))
		return;
	/* swallow Ctrl+Alt+G while handling grab release (incl. keyup) */
	if (key == GLFW_KEY_G && grab_wanted
	    && (mods & GLFW_MOD_CONTROL) && (mods & GLFW_MOD_ALT))
		return;

	dk = xlatekey(key);
	if (!dk)
		return;
	ev.type = (action == GLFW_PRESS) ? ev_keydown : ev_keyup;
	ev.data1 = dk;
	ev.data2 = ev.data3 = 0;
	D_PostEvent(&ev);
}

static void
post_mouse(void)
{
	event_t ev;

	if (!usemouse)
		return;

	ev.type = ev_mouse;
	ev.data1 = mouse_buttons;
	ev.data2 = 0;
	ev.data3 = 0;
	D_PostEvent(&ev);
}

static void
button_cb(GLFWwindow *w, int button, int action, int mods)
{
	int bit;

	(void)w;
	(void)mods;
	if (!usemouse)
		return;

	/* Click the window to take control back after Ctrl+Alt+G */
	if (!grabbed) {
		if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_LEFT
		    && grab_wanted) {
			grab_paused = 0;
			set_mouse_grab(1);
		}
		return;
	}

	if (button == GLFW_MOUSE_BUTTON_LEFT)
		bit = 1;
	else if (button == GLFW_MOUSE_BUTTON_RIGHT)
		bit = 2;
	else if (button == GLFW_MOUSE_BUTTON_MIDDLE)
		bit = 4;
	else
		return;

	if (action == GLFW_PRESS)
		mouse_buttons |= bit;
	else
		mouse_buttons &= ~bit;
	post_mouse();
}

static void
cursor_cb(GLFWwindow *w, double x, double y)
{
	event_t ev;
	double dx, dy;

	(void)w;
	if (!usemouse || !grabbed)
		return;

	dx = x - last_mx;
	dy = y - last_my;
	last_mx = x;
	last_my = y;

	if (dx == 0 && dy == 0)
		return;

	ev.type = ev_mouse;
	ev.data1 = mouse_buttons;
	ev.data2 = (int)(dx * 4.0);
	ev.data3 = (int)(-dy * 4.0);
	D_PostEvent(&ev);
}

static void
scroll_cb(GLFWwindow *w, double xoff, double yoff)
{
	(void)w;
	(void)xoff;
	if (!usemouse || !mouse_wheel_weapon || !grabbed)
		return;
	if (yoff > 0.0)
		next_weapon = 1;	/* scroll up → next weapon */
	else if (yoff < 0.0)
		next_weapon = -1;	/* scroll down → previous */
}

static void
error_cb(int code, const char *msg)
{
	fprintf(stderr, "doom: %s (GLFW error %#x)\n",
		msg ? msg : "?", (unsigned)code);
}

static void
joystick_cb(int jid, int event)
{
	if (event == GLFW_CONNECTED) {
		if (glfwJoystickIsGamepad(jid)) {
			gamepad_id = jid;
			fprintf(stderr, "I_video: gamepad connected: %s\n",
				glfwGetGamepadName(jid)
				? glfwGetGamepadName(jid) : "unknown");
		}
	} else if (event == GLFW_DISCONNECTED) {
		if (jid == gamepad_id) {
			fprintf(stderr, "I_video: gamepad disconnected\n");
			gamepad_id = -1;
		}
	}
}

static void
find_gamepad(void)
{
	int jid;

	gamepad_id = -1;
	for (jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; jid++) {
		if (glfwJoystickPresent(jid) && glfwJoystickIsGamepad(jid)) {
			gamepad_id = jid;
			fprintf(stderr, "I_video: using gamepad: %s\n",
				glfwGetGamepadName(jid)
				? glfwGetGamepadName(jid) : "unknown");
			return;
		}
	}
}

static int
axis_dir(float v)
{
	if (v < -STICK_DEADZONE)
		return -1;
	if (v > STICK_DEADZONE)
		return 1;
	return 0;
}

static void
poll_gamepad(void)
{
	GLFWgamepadstate st;
	event_t ev;
	int buttons;
	int xmove, ymove;
	float lx, ly, rx, lt, rt;

	if (!usejoystick)
		return;
	if (gamepad_id < 0)
		find_gamepad();
	if (gamepad_id < 0)
		return;
	if (!glfwGetGamepadState(gamepad_id, &st))
		return;

	/*
	 * Classic Doom joy bits: 0=fire, 1=strafe, 2=speed, 3=use
	 * (remappable via joyb_* in .doomrc / Controls menu)
	 */
	buttons = 0;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_A]
	    || st.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER])
		buttons |= 1;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_B]
	    || st.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER])
		buttons |= 2;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_Y]
	    || st.buttons[GLFW_GAMEPAD_BUTTON_LEFT_THUMB])
		buttons |= 4;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_X]
	    || st.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB])
		buttons |= 8;

	lt = st.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER];
	rt = st.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER];
	/* GLFW triggers are often -1..+1; treat >0.3 as pressed */
	if (rt > 0.3f)
		buttons |= 1;	/* fire */
	if (lt > 0.3f)
		buttons |= 4;	/* run */

	lx = st.axes[GLFW_GAMEPAD_AXIS_LEFT_X];
	ly = st.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
	rx = st.axes[GLFW_GAMEPAD_AXIS_RIGHT_X];

	xmove = axis_dir(lx);
	if (!xmove)
		xmove = axis_dir(rx);	/* look/turn with right stick X */
	ymove = axis_dir(ly);

	if (st.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT])
		xmove = -1;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT])
		xmove = 1;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP])
		ymove = -1;
	if (st.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN])
		ymove = 1;

	/* Start → Escape (menu) is handled as a key event once on edge —
	   keep continuous joy state for movement/buttons only. */
	(void)st.buttons[GLFW_GAMEPAD_BUTTON_START];

	ev.type = ev_joystick;
	ev.data1 = buttons;
	ev.data2 = xmove;
	ev.data3 = ymove;
	D_PostEvent(&ev);

	/* Edge-detect Start → ESC for menu */
	{
		static int prev_start;
		int start = st.buttons[GLFW_GAMEPAD_BUTTON_START];
		if (start && !prev_start) {
			event_t kev;
			kev.type = ev_keydown;
			kev.data1 = KEY_ESCAPE;
			kev.data2 = kev.data3 = 0;
			D_PostEvent(&kev);
		}
		prev_start = start;
	}
}

void I_ShutdownGraphics(void)
{
	if (tex) {
		glDeleteTextures(1, &tex);
		tex = 0;
	}
	if (window) {
		glfwDestroyWindow(window);
		window = 0;
	}
	glfwTerminate();
}

void I_StartFrame(void)
{
}

void I_StartTic(void)
{
	if (!window)
		return;
	glfwPollEvents();
	/*
	 * The close button, or the compositor gone (the session ended): GLFW
	 * reports both so, and without the compositor no menu can be answered.
	 */
	if (glfwWindowShouldClose(window))
		I_Quit();
	ensure_mouse_grab();
	poll_gamepad();
}

void I_UpdateNoBlit(void)
{
}

/*
 * Downscale the framebuffer for the dockapp picker (low CPU / RAM).
 * Written atomically to $XDG_RUNTIME_DIR/wmdoom-preview.
 */
#define PREVIEW_W	160
#define PREVIEW_H	100
#define PREVIEW_EVERY	3
#define PREVIEW_NAME	"wmdoom-preview"

static void
publish_preview(void)
{
	static int skip;
	static unsigned char small[PREVIEW_W * PREVIEW_H * 3];
	char path[320], tmp[340];
	const char *dir;
	FILE *f;
	int x, y, sx, sy;
	unsigned char hdr[8];

	if (++skip % PREVIEW_EVERY)
		return;

	for (y = 0; y < PREVIEW_H; y++) {
		sy = (y * SCREENHEIGHT) / PREVIEW_H;
		for (x = 0; x < PREVIEW_W; x++) {
			sx = (x * SCREENWIDTH) / PREVIEW_W;
			memcpy(small + (y * PREVIEW_W + x) * 3,
			       rgb + (sy * SCREENWIDTH + sx) * 3, 3);
		}
	}

	dir = getenv("XDG_RUNTIME_DIR");
	if (!dir || !dir[0])
		dir = "/tmp";
	snprintf(path, sizeof(path), "%s/%s", dir, PREVIEW_NAME);
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);

	hdr[0] = 'D'; hdr[1] = 'M'; hdr[2] = 'P'; hdr[3] = 'V';
	hdr[4] = (unsigned char)(PREVIEW_W & 0xff);
	hdr[5] = (unsigned char)((PREVIEW_W >> 8) & 0xff);
	hdr[6] = (unsigned char)(PREVIEW_H & 0xff);
	hdr[7] = (unsigned char)((PREVIEW_H >> 8) & 0xff);

	f = fopen(tmp, "wb");
	if (!f)
		return;
	if (fwrite(hdr, 1, 8, f) != 8
	    || fwrite(small, 1, sizeof(small), f) != sizeof(small)) {
		fclose(f);
		remove(tmp);
		return;
	}
	fclose(f);
	rename(tmp, path);
}

void I_FinishUpdate(void)
{
	static int lasttic;
	int tics;
	int i;
	int x, y;
	byte *src;
	unsigned char *dst;
	int fw, fh;
	int view_w, view_h, view_x, view_y;

	if (!window)
		return;

	if (devparm) {
		i = I_GetTime();
		tics = i - lasttic;
		lasttic = i;
		if (tics > 20)
			tics = 20;
		for (i = 0; i < tics * 2; i += 2)
			screens[0][(SCREENHEIGHT - 1) * SCREENWIDTH + i] = 0xff;
		for (; i < 20 * 2; i += 2)
			screens[0][(SCREENHEIGHT - 1) * SCREENWIDTH + i] = 0x0;
	}

	src = screens[0];
	dst = rgb;
	for (y = 0; y < SCREENHEIGHT; y++) {
		for (x = 0; x < SCREENWIDTH; x++) {
			unsigned char *c = &palette_rgb[src[x] * 3];
			dst[0] = c[0];
			dst[1] = c[1];
			dst[2] = c[2];
			dst += 3;
		}
		src += SCREENWIDTH;
	}

	glfwGetFramebufferSize(window, &fw, &fh);
	if (fw < 1)
		fw = 1;
	if (fh < 1)
		fh = 1;

	/*
	 * Fill the whole window/FS — no letterbox. FB width already matches
	 * the aspect (320/384/426 × 200), so stretching to the window keeps
	 * Doom pixel aspect and shows the wider view with no black bars.
	 */
	view_x = 0;
	view_y = 0;
	view_w = fw;
	view_h = fh;

	glViewport(0, 0, fw, fh);
	glClearColor(0.f, 0.f, 0.f, 1.f);
	glClear(GL_COLOR_BUFFER_BIT);

	glViewport(view_x, view_y, view_w, view_h);

	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0, 1, 1, 0, -1, 1);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	glBindTexture(GL_TEXTURE_2D, tex);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
			SCREENWIDTH, SCREENHEIGHT,
			GL_RGB, GL_UNSIGNED_BYTE, rgb);

	glEnable(GL_TEXTURE_2D);
	glBegin(GL_QUADS);
	glTexCoord2f(0, 0); glVertex2f(0, 0);
	glTexCoord2f(1, 0); glVertex2f(1, 0);
	glTexCoord2f(1, 1); glVertex2f(1, 1);
	glTexCoord2f(0, 1); glVertex2f(0, 1);
	glEnd();
	glDisable(GL_TEXTURE_2D);

	publish_preview();

	glfwSwapBuffers(window);
}

void I_ReadScreen(byte *scr)
{
	memcpy(scr, screens[0], SCREENWIDTH * SCREENHEIGHT);
}

void I_SetPalette(byte *palette)
{
	int i;
	byte *p = palette;

	for (i = 0; i < 256; i++) {
		palette_rgb[i * 3 + 0] = gammatable[usegamma][*p++];
		palette_rgb[i * 3 + 1] = gammatable[usegamma][*p++];
		palette_rgb[i * 3 + 2] = gammatable[usegamma][*p++];
	}
}

void I_InitGraphics(void)
{
	int ww, wh;
	static int firsttime = 1;

	if (!firsttime)
		return;
	firsttime = 0;

	signal(SIGINT, (void (*)(int))I_Quit);

	if (M_CheckParm("-2"))
		multiply = 2;
	if (M_CheckParm("-3"))
		multiply = 3;
	if (M_CheckParm("-4"))
		multiply = 4;

	grab_wanted = !!M_CheckParm("-grabmouse") || usemouse;

	glfwSetErrorCallback(error_cb);
	if (!glfwInit())
		I_Error("Could not initialize GLFW");

	/* the dockapp's name: the Dock shows the game as its tile's */
#ifdef GLFW_WAYLAND_APP_ID
	glfwWindowHintString(GLFW_WAYLAND_APP_ID, "wmdoom");
#endif
#ifdef GLFW_X11_CLASS_NAME
	glfwWindowHintString(GLFW_X11_CLASS_NAME, "wmdoom");
	glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "wmdoom");
#endif

	if (display_aspect < 0 || display_aspect > 2)
		display_aspect = 0;

	ww = SCREENWIDTH * multiply;
	wh = (int)(ww / window_aspect() + 0.5f);	/* 4:3 / 16:9 / 16:10 window */
	windowed_w = ww;
	windowed_h = wh;

	if (M_CheckParm("-fullscreen") || M_CheckParm("-full")) {
		GLFWmonitor *mon = glfwGetPrimaryMonitor();
		const GLFWvidmode *mode = mon ? glfwGetVideoMode(mon) : NULL;

		/* Create already borderless-fullscreen (no decorations) */
		glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
		glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
		if (mon && mode) {
			window = glfwCreateWindow(mode->width, mode->height,
						  "DOOM", mon, NULL);
			fullscreen = 1;
		}
	}

	if (!window) {
		glfwWindowHint(GLFW_DECORATED, GLFW_TRUE);
		glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
		window = glfwCreateWindow(ww, wh, "DOOM", NULL, NULL);
	}
	if (!window) {
		glfwTerminate();
		I_Error("Could not create GLFW window");
	}

	glfwMakeContextCurrent(window);
	/* Vsync ~60 Hz — uncapped swap made high-sens mouselook stutter. */
	glfwSwapInterval(1);

	glfwSetKeyCallback(window, key_cb);
	glfwSetMouseButtonCallback(window, button_cb);
	glfwSetCursorPosCallback(window, cursor_cb);
	glfwSetScrollCallback(window, scroll_cb);
	glfwSetWindowFocusCallback(window, focus_cb);
	glfwSetJoystickCallback(joystick_cb);

	/* Show first, then grab — Wayland needs focus for pointer-lock. */
	glfwShowWindow(window);
	glfwFocusWindow(window);
	if (grab_wanted)
		set_mouse_grab(1);

	glfwGetCursorPos(window, &last_mx, &last_my);

	find_gamepad();

	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB,
		     SCREENWIDTH, SCREENHEIGHT, 0,
		     GL_RGB, GL_UNSIGNED_BYTE, rgb);

	{
		const char *ar = "4:3";

		if (display_aspect == 1)
			ar = "16:9";
		else if (display_aspect == 2)
			ar = "16:10";
		printf("I_InitGraphics: GLFW %s (%dx%d window, fb %dx%d %s, %s)\n",
		       glfwGetVersionString(), ww, wh,
		       SCREENWIDTH, SCREENHEIGHT, ar,
		       wayland() ? "Wayland" : "other");
	}
}
