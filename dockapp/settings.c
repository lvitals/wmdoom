/*
 * settings.c -- full DOOM settings (libwings tabs ↔ ~/.doomrc)
 *
 * Tabs: Game (IWAD) | Keyboard | Mouse | Video | Audio
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "settings.h"
#include "wadlib.h"

#include <WINGs/WINGs.h>
#include <WINGs/WUtil.h>
#include <wraster.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define PREVIEW_MIN_W	160
#define PREVIEW_MIN_H	120	/* 4:3 */

#define KEY_RIGHTARROW	0xae
#define KEY_LEFTARROW	0xac
#define KEY_UPARROW	0xad
#define KEY_DOWNARROW	0xaf
#define KEY_RSHIFT	(0x80 + 0x36)
#define KEY_RCTRL	(0x80 + 0x1d)
#define KEY_RALT	(0x80 + 0x38)

enum {
	ACT_UP = 0, ACT_DOWN, ACT_LEFT, ACT_RIGHT,
	ACT_STRAFE_L, ACT_STRAFE_R, ACT_FIRE, ACT_USE, ACT_STRAFE, ACT_SPEED,
	NACTS
};

typedef struct {
	const char *label;
	const char *rc_name;
	int value;
	int def;
} ActionBind;

typedef struct {
	const char *name;
	int *val;
	int def;
} RcInt;

typedef struct {
	WMWindow *win;
	WMTabView *tabs;
	WMFrame *gamePage, *keyPage, *mousePage, *videoPage, *audioPage;
	/* Game / IWAD */
	WMList *wadList;
	WMLabel *wadPreview;
	WMButton *wadSelect;
	WMPixmap *previewPix;
	WMScreen *scr;
	int preview_w, preview_h;
	int preview_row;
	unsigned char *preview_rgb;
	int preview_sw, preview_sh;
	/* Keyboard */
	WMList *keyList;
	WMLabel *keyHint, *keyCurrent;
	WMButton *captureBtn;
	/* Mouse */
	WMButton *useMouse, *freelook, *invertY, *wheelWeapon;
	WMLabel *sensLabel, *sensLow, *sensHigh;
	WMSlider *sens;
	WMPopUpButton *mbFire, *mbStrafe, *mbForward;
	WMLabel *mbFireL, *mbStrafeL, *mbForwardL;
	/* Video */
	WMLabel *scrLabel, *gammaLabel, *detailLabel, *aspectLabel;
	WMSlider *screenblocks, *gamma;
	WMPopUpButton *detail, *aspect;
	WMButton *showMessages;
	/* Audio */
	WMLabel *sfxLabel, *musLabel, *chanLabel;
	WMSlider *sfxVol, *musVol, *channels;
	/* Footer */
	WMButton *saveBtn, *closeBtn;
	WMLabel *status;
	int capturing;
	int capture_row;	/* action locked while capturing (list typeahead must not steal) */
	int realized;
	int visible;
} SettingsUI;

static SettingsUI ui;

/*
 * Doom's settings have few values (gamma five): each one a mark on the
 * slider, the knob going to the mark nearest the pointer (libwings' tick
 * marks). With a libwings without them, the knob moves by hundredths of a
 * step and the value is the nearest step.
 */
#ifdef WM_SLIDER_TICK_MARKS
#define SLIDER_SCALE 1
#else
#define SLIDER_SCALE 100
#endif

static int
slider_get(WMSlider *s)
{
	int v = WMGetSliderValue(s);

	return (v + (v >= 0 ? SLIDER_SCALE / 2 : -SLIDER_SCALE / 2)) / SLIDER_SCALE;
}

static void
slider_set(WMSlider *s, int value)
{
	WMSetSliderValue(s, value * SLIDER_SCALE);
}

static void
slider_range(WMSlider *s, int min, int max)
{
	WMSetSliderMinValue(s, min * SLIDER_SCALE);
	WMSetSliderMaxValue(s, max * SLIDER_SCALE);
	WMSetSliderContinuous(s, True);
#ifdef WM_SLIDER_TICK_MARKS
	WMSetSliderNumberOfTickMarks(s, max - min + 1);
	WMSetSliderAllowsTickMarkValuesOnly(s, True);
#endif
}

#define GAME_HINT "Preview updates as you browse. Select default for the dock."

static SettingsIwadFn iwad_handler;
static void *iwad_userdata;
static WadList wads;
static char current_iwad[512];

static ActionBind binds[NACTS] = {
	{ "Forward",       "key_up",          KEY_UPARROW,   KEY_UPARROW },
	{ "Backward",      "key_down",        KEY_DOWNARROW, KEY_DOWNARROW },
	{ "Turn left",     "key_left",        KEY_LEFTARROW, KEY_LEFTARROW },
	{ "Turn right",    "key_right",       KEY_RIGHTARROW,KEY_RIGHTARROW },
	{ "Strafe left",   "key_strafeleft",  ',',           ',' },
	{ "Strafe right",  "key_straferight", '.',           '.' },
	{ "Fire",          "key_fire",        KEY_RCTRL,     KEY_RCTRL },
	{ "Use / open",    "key_use",         ' ',           ' ' },
	{ "Strafe (mod)",  "key_strafe",      KEY_RALT,      KEY_RALT },
	{ "Run (mod)",     "key_speed",       KEY_RSHIFT,    KEY_RSHIFT },
};

static int cfg_usemouse = 1;
static int cfg_mouselook = 1;
static int cfg_mouse_invert;
static int cfg_mouse_wheel_weapon = 1;
static int cfg_mouse_sensitivity = 5;
static int cfg_mouseb_fire;
static int cfg_mouseb_strafe = 1;
static int cfg_mouseb_forward = 2;
static int cfg_screenblocks = 9;
static int cfg_detaillevel;
static int cfg_usegamma;
static int cfg_show_messages = 1;
static int cfg_display_aspect;	/* 0=4:3, 1=16:9, 2=16:10 */
static int cfg_sfx_volume = 8;
static int cfg_music_volume = 8;
static int cfg_snd_channels = 8;

static RcInt rc_ints[] = {
	{ "use_mouse", &cfg_usemouse, 1 },
	{ "mouselook", &cfg_mouselook, 1 },
	{ "mouse_invert", &cfg_mouse_invert, 0 },
	{ "mouse_wheel_weapon", &cfg_mouse_wheel_weapon, 1 },
	{ "mouse_sensitivity", &cfg_mouse_sensitivity, 5 },
	{ "mouseb_fire", &cfg_mouseb_fire, 0 },
	{ "mouseb_strafe", &cfg_mouseb_strafe, 1 },
	{ "mouseb_forward", &cfg_mouseb_forward, 2 },
	{ "screenblocks", &cfg_screenblocks, 9 },
	{ "detaillevel", &cfg_detaillevel, 0 },
	{ "usegamma", &cfg_usegamma, 0 },
	{ "show_messages", &cfg_show_messages, 1 },
	{ "display_aspect", &cfg_display_aspect, 0 },
	{ "sfx_volume", &cfg_sfx_volume, 8 },
	{ "music_volume", &cfg_music_volume, 8 },
	{ "snd_channels", &cfg_snd_channels, 8 },
	{ NULL, NULL, 0 }
};

void
settings_set_iwad_handler(SettingsIwadFn fn, void *userdata)
{
	iwad_handler = fn;
	iwad_userdata = userdata;
}

void
settings_set_current_iwad(const char *wad_path)
{
	if (wad_path && wad_path[0])
		snprintf(current_iwad, sizeof(current_iwad), "%s", wad_path);
	else
		current_iwad[0] = '\0';
}

static char *
doomrc_path(char *buf, size_t buflen)
{
	const char *home = getenv("HOME");

	if (!home || !home[0])
		home = ".";
	snprintf(buf, buflen, "%s/.doomrc", home);
	return buf;
}

static const char *
doom_key_name(int key)
{
	static char buf[32];

	if (key == 0)
		return "(none)";
	switch (key) {
	case KEY_LEFTARROW:	return "Left";
	case KEY_RIGHTARROW:	return "Right";
	case KEY_UPARROW:	return "Up";
	case KEY_DOWNARROW:	return "Down";
	case KEY_RCTRL:		return "Ctrl";
	case KEY_RSHIFT:	return "Shift";
	case KEY_RALT:		return "Alt";
	case ' ':		return "space";
	default:
		if (key >= 33 && key < 127) {
			buf[0] = (char)key;
			buf[1] = 0;
			return buf;
		}
		snprintf(buf, sizeof(buf), "0x%02x", key & 0xff);
		return buf;
	}
}

static int
keysym_to_doom(unsigned sym)
{
	if (sym >= 'A' && sym <= 'Z')
		sym = sym - 'A' + 'a';
	switch (sym) {
	case WK_Left: case WK_KP_Left:		return KEY_LEFTARROW;
	case WK_Right: case WK_KP_Right:	return KEY_RIGHTARROW;
	case WK_Up: case WK_KP_Up:		return KEY_UPARROW;
	case WK_Down: case WK_KP_Down:		return KEY_DOWNARROW;
	case WK_Control_L: case WK_Control_R:	return KEY_RCTRL;
	case WK_Shift_L: case WK_Shift_R:	return KEY_RSHIFT;
	case WK_Alt_L: case WK_Alt_R:
	case WK_Super_L:			return KEY_RALT;
	case WK_space:				return ' ';
	default:
		if (sym >= 33 && sym < 127)
			return (int)sym;
		return 0;
	}
}

static int
is_modifier(unsigned sym)
{
	return (sym >= 0xffe1 && sym <= 0xffee) || sym == 0xfe03;
}

static void
clamp_cfg(void)
{
	if (cfg_mouse_sensitivity < 0) cfg_mouse_sensitivity = 0;
	if (cfg_mouse_sensitivity > 12) cfg_mouse_sensitivity = 12;
	if (cfg_screenblocks < 3) cfg_screenblocks = 3;
	if (cfg_screenblocks > 11) cfg_screenblocks = 11;
	if (cfg_usegamma < 0) cfg_usegamma = 0;
	if (cfg_usegamma > 4) cfg_usegamma = 4;
	if (cfg_sfx_volume < 0) cfg_sfx_volume = 0;
	if (cfg_sfx_volume > 15) cfg_sfx_volume = 15;
	if (cfg_music_volume < 0) cfg_music_volume = 0;
	if (cfg_music_volume > 15) cfg_music_volume = 15;
	if (cfg_snd_channels < 1) cfg_snd_channels = 1;
	if (cfg_snd_channels > 16) cfg_snd_channels = 16;
	if (cfg_detaillevel) cfg_detaillevel = 1;
	if (cfg_mouseb_fire < 0 || cfg_mouseb_fire > 2) cfg_mouseb_fire = 0;
	if (cfg_mouseb_strafe < 0 || cfg_mouseb_strafe > 2) cfg_mouseb_strafe = 1;
	if (cfg_mouseb_forward < 0 || cfg_mouseb_forward > 2) cfg_mouseb_forward = 2;
	if (cfg_mouse_wheel_weapon) cfg_mouse_wheel_weapon = 1;
	if (cfg_display_aspect < 0 || cfg_display_aspect > 2) cfg_display_aspect = 0;
}

static void
load_doomrc(void)
{
	char path[512], line[256], name[64];
	FILE *f;
	int i, val;

	for (i = 0; i < NACTS; i++)
		binds[i].value = binds[i].def;
	for (i = 0; rc_ints[i].name; i++)
		*rc_ints[i].val = rc_ints[i].def;

	doomrc_path(path, sizeof(path));
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%63s %i", name, &val) != 2)
			continue;
		for (i = 0; i < NACTS; i++) {
			if (strcmp(name, binds[i].rc_name) == 0) {
				binds[i].value = val;
				break;
			}
		}
		for (i = 0; rc_ints[i].name; i++) {
			if (strcmp(name, rc_ints[i].name) == 0) {
				*rc_ints[i].val = val;
				break;
			}
		}
	}
	fclose(f);
	clamp_cfg();
}

static int
save_doomrc(void)
{
	char path[512], tmp[544], line[256], name[64];
	FILE *in, *out;
	int i, written_key[NACTS], written_rc[32];
	int nrc;

	for (nrc = 0; rc_ints[nrc].name; nrc++)
		;
	memset(written_key, 0, sizeof(written_key));
	memset(written_rc, 0, sizeof(written_rc));

	doomrc_path(path, sizeof(path));
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	in = fopen(path, "r");
	out = fopen(tmp, "w");
	if (!out) {
		if (in)
			fclose(in);
		return 0;
	}
	if (in) {
		while (fgets(line, sizeof(line), in)) {
			int skip = 0;

			if (sscanf(line, "%63s", name) == 1) {
				for (i = 0; i < NACTS; i++) {
					if (strcmp(name, binds[i].rc_name) == 0) {
						fprintf(out, "%s\t\t%i\n",
							binds[i].rc_name, binds[i].value);
						written_key[i] = 1;
						skip = 1;
						break;
					}
				}
				for (i = 0; !skip && i < nrc; i++) {
					if (strcmp(name, rc_ints[i].name) == 0) {
						fprintf(out, "%s\t\t%i\n",
							rc_ints[i].name, *rc_ints[i].val);
						written_rc[i] = 1;
						skip = 1;
					}
				}
			}
			if (!skip)
				fputs(line, out);
		}
		fclose(in);
	}
	for (i = 0; i < NACTS; i++) {
		if (!written_key[i])
			fprintf(out, "%s\t\t%i\n", binds[i].rc_name, binds[i].value);
	}
	for (i = 0; i < nrc; i++) {
		if (!written_rc[i])
			fprintf(out, "%s\t\t%i\n", rc_ints[i].name, *rc_ints[i].val);
	}
	fclose(out);
	if (rename(tmp, path) != 0) {
		unlink(tmp);
		return 0;
	}
	return 1;
}

static void
set_status(const char *msg)
{
	if (ui.status)
		WMSetLabelText(ui.status, msg);
}

static void
clear_preview_pix(void)
{
	if (ui.wadPreview)
		WMSetLabelImage(ui.wadPreview, NULL);
	if (ui.previewPix) {
		WMReleasePixmap(ui.previewPix);
		ui.previewPix = NULL;
	}
}

static void
clear_preview_cache(void)
{
	clear_preview_pix();
	free(ui.preview_rgb);
	ui.preview_rgb = NULL;
	ui.preview_sw = ui.preview_sh = 0;
	ui.preview_row = -1;
}

/* Render cached title RGB into the current preview_w x preview_h (4:3) frame. */
static void
render_preview(void)
{
	int x, y, dw, dh;
	RImage *src = NULL, *fitted = NULL;
	RColor black = { 0, 0, 0, 255 };
	WMPixmap *pix;

	clear_preview_pix();
	if (!ui.scr || !ui.wadPreview || !ui.preview_rgb ||
	    ui.preview_sw < 1 || ui.preview_sh < 1 ||
	    ui.preview_w < 1 || ui.preview_h < 1)
		return;

	WMSetLabelText(ui.wadPreview, NULL);
	src = RCreateImage((unsigned)ui.preview_sw, (unsigned)ui.preview_sh, False);
	if (!src)
		return;
	for (y = 0; y < ui.preview_sh; y++) {
		for (x = 0; x < ui.preview_sw; x++) {
			int o = (y * ui.preview_sw + x) * 3;
			RColor c;

			c.red = ui.preview_rgb[o];
			c.green = ui.preview_rgb[o + 1];
			c.blue = ui.preview_rgb[o + 2];
			c.alpha = 255;
			RPutPixel(src, x, y, &c);
		}
	}

	dw = ui.preview_w;
	dh = ui.preview_h;
	{
		RImage *scaled = RScaleImage(src, (unsigned)dw, (unsigned)dh);

		RReleaseImage(src);
		src = scaled;
	}
	if (!src)
		return;
	fitted = RMakeCenteredImage(src, (unsigned)dw, (unsigned)dh, &black);
	RReleaseImage(src);
	if (!fitted)
		return;
	pix = WMCreatePixmapFromRImage(ui.scr, fitted, 127);
	RReleaseImage(fitted);
	if (!pix)
		return;
	ui.previewPix = pix;
	WMSetLabelImage(ui.wadPreview, pix);
	WMSetLabelImagePosition(ui.wadPreview, WIPImageOnly);
}

/* Load IWAD title (cached) and paint into the responsive 4:3 preview. */
static void
show_wad_preview(int row)
{
	unsigned char *rgb = NULL;
	int sw = 0, sh = 0;

	if (!ui.scr || !ui.wadPreview || row < 0 || row >= wads.count) {
		clear_preview_cache();
		return;
	}
	if (row == ui.preview_row && ui.preview_rgb) {
		render_preview();
		return;
	}
	clear_preview_cache();
	if (!wadlib_load_title(wads.items[row].path, &rgb, &sw, &sh) || !rgb || sw < 1 || sh < 1) {
		WMSetLabelText(ui.wadPreview, "No preview");
		free(rgb);
		return;
	}
	ui.preview_rgb = rgb;
	ui.preview_sw = sw;
	ui.preview_sh = sh;
	ui.preview_row = row;
	render_preview();
}

static void
on_wad_row(WMWidget *w, void *data)
{
	int row = WMGetListSelectedItemRow(ui.wadList);

	(void)w;
	(void)data;
	show_wad_preview(row);
}

static int
index_of_current_iwad(void)
{
	int i;
	const char *base;

	if (!current_iwad[0])
		return -1;
	for (i = 0; i < wads.count; i++) {
		if (strcmp(wads.items[i].path, current_iwad) == 0)
			return i;
	}
	/* Fallback: basename match if path forms differ. */
	base = strrchr(current_iwad, '/');
	base = base ? base + 1 : current_iwad;
	for (i = 0; i < wads.count; i++) {
		if (strcasecmp(wads.items[i].name, base) == 0)
			return i;
	}
	return -1;
}

static void
refresh_wad_list(void)
{
	int i, sel;

	wadlib_scan(&wads, NULL);
	if (!ui.wadList)
		return;
	WMClearList(ui.wadList);
	for (i = 0; i < wads.count; i++)
		WMAddListItem(ui.wadList, wads.items[i].label);
	sel = index_of_current_iwad();
	if (sel < 0)
		sel = 0;
	if (wads.count > 0) {
		WMSelectListItem(ui.wadList, sel);
		show_wad_preview(sel);
	} else {
		clear_preview_cache();
		if (ui.wadPreview)
			WMSetLabelText(ui.wadPreview, "No IWADs");
	}
}

static void
refresh_key_list(void)
{
	int i, sel;
	char row[96];

	if (!ui.keyList)
		return;
	sel = WMGetListSelectedItemRow(ui.keyList);
	WMClearList(ui.keyList);
	for (i = 0; i < NACTS; i++) {
		snprintf(row, sizeof(row), "%-14s  %s", binds[i].label,
			 doom_key_name(binds[i].value));
		WMAddListItem(ui.keyList, row);
	}
	if (sel >= 0 && sel < NACTS)
		WMSelectListItem(ui.keyList, sel);
	else if (NACTS > 0)
		WMSelectListItem(ui.keyList, 0);
}

static void
update_key_current(void)
{
	int row = ui.capturing ? ui.capture_row
		: (ui.keyList ? WMGetListSelectedItemRow(ui.keyList) : -1);
	char buf[80];

	if (row < 0 || row >= NACTS) {
		WMSetLabelText(ui.keyCurrent, "Select an action");
		return;
	}
	if (ui.capturing)
		snprintf(buf, sizeof(buf), "%s: press a key…", binds[row].label);
	else
		snprintf(buf, sizeof(buf), "%s = %s", binds[row].label,
			 doom_key_name(binds[row].value));
	WMSetLabelText(ui.keyCurrent, buf);
}

static void
update_value_labels(void)
{
	char buf[64];

	snprintf(buf, sizeof(buf), "Mouse sensitivity: %d / 12", cfg_mouse_sensitivity);
	WMSetLabelText(ui.sensLabel, buf);
	snprintf(buf, sizeof(buf), "Screen size (screenblocks): %d", cfg_screenblocks);
	WMSetLabelText(ui.scrLabel, buf);
	snprintf(buf, sizeof(buf), "Gamma: %d / 4", cfg_usegamma);
	WMSetLabelText(ui.gammaLabel, buf);
	snprintf(buf, sizeof(buf), "SFX volume: %d / 15", cfg_sfx_volume);
	WMSetLabelText(ui.sfxLabel, buf);
	snprintf(buf, sizeof(buf), "Music volume: %d / 15", cfg_music_volume);
	WMSetLabelText(ui.musLabel, buf);
	snprintf(buf, sizeof(buf), "Sound channels: %d", cfg_snd_channels);
	WMSetLabelText(ui.chanLabel, buf);
}

static void
set_capturing(int on)
{
	if (on) {
		int row = ui.keyList ? WMGetListSelectedItemRow(ui.keyList) : -1;

		if (row < 0 || row >= NACTS)
			return;
		ui.capture_row = row;
		ui.capturing = 1;
		/* Focus the button so WMList typeahead does not eat letters like 's'. */
		if (ui.captureBtn)
			WMSetFocusToWidget(ui.captureBtn);
	} else {
		ui.capturing = 0;
		ui.capture_row = -1;
		if (ui.keyList)
			WMSetFocusToWidget(ui.keyList);
	}
	if (ui.win)
		WMSetWindowInhibitsShortcuts(ui.win, ui.capturing);
	if (ui.captureBtn)
		WMSetButtonText(ui.captureBtn, ui.capturing ? "Cancel" : "Capture key");
	update_key_current();
}

static void
sync_ui_to_cfg(void)
{
	cfg_usemouse = WMGetButtonSelected(ui.useMouse) ? 1 : 0;
	cfg_mouselook = WMGetButtonSelected(ui.freelook) ? 1 : 0;
	cfg_mouse_invert = WMGetButtonSelected(ui.invertY) ? 1 : 0;
	cfg_mouse_wheel_weapon = WMGetButtonSelected(ui.wheelWeapon) ? 1 : 0;
	cfg_mouse_sensitivity = slider_get(ui.sens);
	cfg_mouseb_fire = WMGetPopUpButtonSelectedItem(ui.mbFire);
	cfg_mouseb_strafe = WMGetPopUpButtonSelectedItem(ui.mbStrafe);
	cfg_mouseb_forward = WMGetPopUpButtonSelectedItem(ui.mbForward);
	cfg_screenblocks = slider_get(ui.screenblocks);
	cfg_usegamma = slider_get(ui.gamma);
	cfg_detaillevel = WMGetPopUpButtonSelectedItem(ui.detail);
	cfg_display_aspect = WMGetPopUpButtonSelectedItem(ui.aspect);
	cfg_show_messages = WMGetButtonSelected(ui.showMessages) ? 1 : 0;
	cfg_sfx_volume = slider_get(ui.sfxVol);
	cfg_music_volume = slider_get(ui.musVol);
	cfg_snd_channels = slider_get(ui.channels);
	clamp_cfg();
}

static void
sync_cfg_to_ui(void)
{
	WMSetButtonSelected(ui.useMouse, cfg_usemouse);
	WMSetButtonSelected(ui.freelook, cfg_mouselook);
	WMSetButtonSelected(ui.invertY, cfg_mouse_invert);
	WMSetButtonSelected(ui.wheelWeapon, cfg_mouse_wheel_weapon);
	slider_set(ui.sens, cfg_mouse_sensitivity);
	WMSetPopUpButtonSelectedItem(ui.mbFire, cfg_mouseb_fire);
	WMSetPopUpButtonSelectedItem(ui.mbStrafe, cfg_mouseb_strafe);
	WMSetPopUpButtonSelectedItem(ui.mbForward, cfg_mouseb_forward);
	slider_set(ui.screenblocks, cfg_screenblocks);
	slider_set(ui.gamma, cfg_usegamma);
	WMSetPopUpButtonSelectedItem(ui.detail, cfg_detaillevel);
	WMSetPopUpButtonSelectedItem(ui.aspect, cfg_display_aspect);
	WMSetButtonSelected(ui.showMessages, cfg_show_messages);
	slider_set(ui.sfxVol, cfg_sfx_volume);
	slider_set(ui.musVol, cfg_music_volume);
	slider_set(ui.channels, cfg_snd_channels);
	update_value_labels();
}

static void on_slider(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	sync_ui_to_cfg();
	update_value_labels();
}

static void on_capture(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	if (!ui.keyList || WMGetListSelectedItemRow(ui.keyList) < 0)
		return;
	set_capturing(!ui.capturing);
}

static void on_key_select(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	/* List typeahead (e.g. 's' → Strafe) must not abort Capture for Backward. */
	if (ui.capturing) {
		if (ui.capture_row >= 0 && ui.capture_row < NACTS)
			WMSelectListItem(ui.keyList, ui.capture_row);
		update_key_current();
		return;
	}
	update_key_current();
}

static void on_key_press(WMEvent *ev, void *data)
{
	int row, dk;

	(void)data;
	if (!ui.capturing || !ev || ev->type != KeyPress || is_modifier(ev->keysym))
		return;
	dk = keysym_to_doom(ev->keysym);
	/* Prefer printable UTF-8 from the event when keysym is not a Doom key. */
	if (!dk && ev->text[0] && (unsigned char)ev->text[0] < 0x80) {
		unsigned c = (unsigned char)ev->text[0];

		if (c >= 'A' && c <= 'Z')
			c = c - 'A' + 'a';
		if (c >= 33 && c < 127)
			dk = (int)c;
	}
	if (!dk)
		return;
	row = ui.capture_row;
	if (row < 0 || row >= NACTS)
		return;
	/* One key → one action: keep the new bind, clear any previous owner. */
	{
		int i;
		const char *cleared = NULL;

		for (i = 0; i < NACTS; i++) {
			if (i != row && binds[i].value == dk) {
				cleared = binds[i].label;
				binds[i].value = 0;
			}
		}
		binds[row].value = dk;
		set_capturing(0);
		refresh_key_list();
		update_key_current();
		if (cleared) {
			char msg[128];

			snprintf(msg, sizeof(msg), "%s → %s; cleared %s",
				 binds[row].label, doom_key_name(dk), cleared);
			set_status(msg);
		} else {
			char msg[96];

			snprintf(msg, sizeof(msg), "%s → %s",
				 binds[row].label, doom_key_name(dk));
			set_status(msg);
		}
	}
}

static void on_wad_select(WMWidget *w, void *data)
{
	int row = WMGetListSelectedItemRow(ui.wadList);

	(void)w;
	(void)data;
	if (row < 0 || row >= wads.count)
		return;
	settings_set_current_iwad(wads.items[row].path);
	if (iwad_handler)
		iwad_handler(wads.items[row].path, iwad_userdata);
	set_status("Default IWAD updated");
}

static void on_save(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	sync_ui_to_cfg();
	if (save_doomrc())
		set_status("Saved ~/.doomrc — applies on next doom launch");
	else
		set_status("Could not write ~/.doomrc");
}

static void on_close(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	set_capturing(0);
	ui.visible = 0;
	if (ui.win)
		WMUnmapWidget(ui.win);
}

/* the line under the pages: the Game page's hint while it is shown, nothing on the others */
static void
tab_selected(WMTabViewDelegate *self, WMTabView *tabs, WMTabViewItem *item)
{
	(void)self;
	(void)tabs;
	set_status(item && WMGetTabViewItemIdentifier(item) == 1 ? GAME_HINT : "");
}

static WMTabViewDelegate tab_delegate = { NULL, NULL, tab_selected, NULL, NULL };

static WMFrame *
make_page(int id, const char *label)
{
	WMFrame *page = WMCreateFrame(ui.win);

	WMSetFrameRelief(page, WRFlat);
	WMAddTabViewItemWithView(ui.tabs, WMWidgetView(page), id, label);
	return page;
}

static WMPopUpButton *
make_mouse_btn_popup(WMFrame *page)
{
	WMPopUpButton *p = WMCreatePopUpButton(page);

	WMAddPopUpButtonItem(p, "Left");
	WMAddPopUpButtonItem(p, "Middle");
	WMAddPopUpButtonItem(p, "Right");
	return p;
}

static void
layout_settings(void)
{
	WMSize size;
	int w, h, pw, ph, lw, y;

	if (!ui.win)
		return;
	size = WMGetViewSize(WMWidgetView(ui.win));
	w = (int)size.width;
	h = (int)size.height;
	WMMoveWidget(ui.tabs, 10, 10);
	WMResizeWidget(ui.tabs, (unsigned)(w - 20), (unsigned)(h - 70));
	WMMoveWidget(ui.status, 10, h - 56);
	WMResizeWidget(ui.status, (unsigned)(w - 220), 22);
	WMMoveWidget(ui.saveBtn, w - 200, h - 40);
	WMMoveWidget(ui.closeBtn, w - 100, h - 40);

	/* Game: list left, responsive 4:3 preview right */
	size = WMGetViewSize(WMWidgetView(ui.gamePage));
	pw = (int)size.width;
	ph = (int)size.height;
	lw = pw / 3;
	if (lw < 160)
		lw = 160;
	if (lw > 320)
		lw = 320;
	if (lw > pw - PREVIEW_MIN_W - 36)
		lw = pw - PREVIEW_MIN_W - 36;
	if (lw < 120)
		lw = 120;
	{
		int avail_w = pw - lw - 36;
		int avail_h = ph - 16;
		int prev_w, prev_h, ox, oy;

		if (avail_w < PREVIEW_MIN_W)
			avail_w = PREVIEW_MIN_W;
		if (avail_h < PREVIEW_MIN_H)
			avail_h = PREVIEW_MIN_H;
		/* largest 4:3 that fits the right column */
		if (avail_w * 3 >= avail_h * 4) {
			prev_h = avail_h;
			prev_w = prev_h * 4 / 3;
		} else {
			prev_w = avail_w;
			prev_h = prev_w * 3 / 4;
		}
		if (prev_w < PREVIEW_MIN_W) {
			prev_w = PREVIEW_MIN_W;
			prev_h = PREVIEW_MIN_H;
		}
		ox = lw + 20 + (avail_w - prev_w) / 2;
		oy = 8 + (avail_h - prev_h) / 2;
		if (oy < 8)
			oy = 8;
		WMMoveWidget(ui.wadList, 8, 8);
		WMResizeWidget(ui.wadList, (unsigned)lw, (unsigned)(ph - 70));
		WMMoveWidget(ui.wadPreview, ox, oy);
		WMResizeWidget(ui.wadPreview, (unsigned)prev_w, (unsigned)prev_h);
		if (prev_w != ui.preview_w || prev_h != ui.preview_h) {
			ui.preview_w = prev_w;
			ui.preview_h = prev_h;
			if (ui.preview_row >= 0 && ui.preview_rgb)
				render_preview();
			else if (ui.wadList) {
				int row = WMGetListSelectedItemRow(ui.wadList);

				if (row >= 0)
					show_wad_preview(row);
			}
		}
	}
	WMMoveWidget(ui.wadSelect, 8, ph - 52);
	WMResizeWidget(ui.wadSelect, 140, 26);

	/* Keyboard */
	size = WMGetViewSize(WMWidgetView(ui.keyPage));
	pw = (int)size.width;
	ph = (int)size.height;
	lw = (pw - 28) * 55 / 100;
	WMMoveWidget(ui.keyList, 8, 8);
	WMResizeWidget(ui.keyList, (unsigned)lw, (unsigned)(ph - 16));
	WMMoveWidget(ui.keyCurrent, lw + 20, 8);
	WMResizeWidget(ui.keyCurrent, (unsigned)(pw - lw - 28), 22);
	WMMoveWidget(ui.captureBtn, lw + 20, 36);
	WMResizeWidget(ui.captureBtn, 120, 26);
	WMMoveWidget(ui.keyHint, lw + 20, 72);
	WMResizeWidget(ui.keyHint, (unsigned)(pw - lw - 28), 100);

	/* Mouse */
	size = WMGetViewSize(WMWidgetView(ui.mousePage));
	pw = (int)size.width;
	y = 12;
	WMMoveWidget(ui.useMouse, 16, y); WMResizeWidget(ui.useMouse, pw - 32, 24); y += 32;
	WMMoveWidget(ui.freelook, 16, y); WMResizeWidget(ui.freelook, pw - 32, 24); y += 32;
	WMMoveWidget(ui.invertY, 16, y); WMResizeWidget(ui.invertY, pw - 32, 24); y += 32;
	WMMoveWidget(ui.wheelWeapon, 16, y); WMResizeWidget(ui.wheelWeapon, pw - 32, 24); y += 36;
	WMMoveWidget(ui.sensLabel, 16, y); WMResizeWidget(ui.sensLabel, pw - 32, 20); y += 24;
	WMMoveWidget(ui.sensLow, 16, y + 2); WMResizeWidget(ui.sensLow, 40, 20);
	WMMoveWidget(ui.sensHigh, pw - 56, y + 2); WMResizeWidget(ui.sensHigh, 40, 20);
	WMMoveWidget(ui.sens, 60, y); WMResizeWidget(ui.sens, (unsigned)(pw - 120), 24); y += 40;
	WMMoveWidget(ui.mbFireL, 16, y); WMResizeWidget(ui.mbFireL, 100, 20);
	WMMoveWidget(ui.mbFire, 120, y); WMResizeWidget(ui.mbFire, 120, 22); y += 30;
	WMMoveWidget(ui.mbStrafeL, 16, y); WMResizeWidget(ui.mbStrafeL, 100, 20);
	WMMoveWidget(ui.mbStrafe, 120, y); WMResizeWidget(ui.mbStrafe, 120, 22); y += 30;
	WMMoveWidget(ui.mbForwardL, 16, y); WMResizeWidget(ui.mbForwardL, 100, 20);
	WMMoveWidget(ui.mbForward, 120, y); WMResizeWidget(ui.mbForward, 120, 22);

	/* Video */
	size = WMGetViewSize(WMWidgetView(ui.videoPage));
	pw = (int)size.width;
	y = 12;
	WMMoveWidget(ui.aspectLabel, 16, y); WMResizeWidget(ui.aspectLabel, 100, 20);
	WMMoveWidget(ui.aspect, 120, y); WMResizeWidget(ui.aspect, 200, 22); y += 36;
	WMMoveWidget(ui.scrLabel, 16, y); WMResizeWidget(ui.scrLabel, pw - 32, 20); y += 24;
	WMMoveWidget(ui.screenblocks, 16, y); WMResizeWidget(ui.screenblocks, pw - 32, 24); y += 36;
	WMMoveWidget(ui.detailLabel, 16, y); WMResizeWidget(ui.detailLabel, 80, 20);
	WMMoveWidget(ui.detail, 100, y); WMResizeWidget(ui.detail, 140, 22); y += 36;
	WMMoveWidget(ui.gammaLabel, 16, y); WMResizeWidget(ui.gammaLabel, pw - 32, 20); y += 24;
	WMMoveWidget(ui.gamma, 16, y); WMResizeWidget(ui.gamma, pw - 32, 24); y += 36;
	WMMoveWidget(ui.showMessages, 16, y); WMResizeWidget(ui.showMessages, pw - 32, 24);

	/* Audio */
	size = WMGetViewSize(WMWidgetView(ui.audioPage));
	pw = (int)size.width;
	y = 12;
	WMMoveWidget(ui.sfxLabel, 16, y); WMResizeWidget(ui.sfxLabel, pw - 32, 20); y += 24;
	WMMoveWidget(ui.sfxVol, 16, y); WMResizeWidget(ui.sfxVol, pw - 32, 24); y += 40;
	WMMoveWidget(ui.musLabel, 16, y); WMResizeWidget(ui.musLabel, pw - 32, 20); y += 24;
	WMMoveWidget(ui.musVol, 16, y); WMResizeWidget(ui.musVol, pw - 32, 24); y += 40;
	WMMoveWidget(ui.chanLabel, 16, y); WMResizeWidget(ui.chanLabel, pw - 32, 20); y += 24;
	WMMoveWidget(ui.channels, 16, y); WMResizeWidget(ui.channels, pw - 32, 24);
}

static void on_resized(void *self, WMNotification *notif)
{
	(void)self;
	(void)notif;
	layout_settings();
}

static void
build_window(DockApp *app)
{
	ui.scr = dockapp_screen(app);
	if (!ui.scr)
		return;
	load_doomrc();

	ui.win = WMCreateWindow(ui.scr, "WmDoomSettings");
	WMSetWindowTitle(ui.win, "DOOM Settings");
	WMSetWindowCloseAction(ui.win, on_close, NULL);
	WMResizeWidget(ui.win, 620, 460);
	WMSetWindowMinSize(ui.win, 520, 380);

	ui.tabs = WMCreateTabView(ui.win);
	ui.gamePage = make_page(1, "Game");
	ui.keyPage = make_page(2, "Keyboard");
	ui.mousePage = make_page(3, "Mouse");
	ui.videoPage = make_page(4, "Video");
	ui.audioPage = make_page(5, "Audio");
	WMSetTabViewDelegate(ui.tabs, &tab_delegate);

	/* Game: IWAD list + side title preview */
	ui.wadList = WMCreateList(ui.gamePage);
	WMSetListAction(ui.wadList, on_wad_row, NULL);
	ui.preview_w = PREVIEW_MIN_W;
	ui.preview_h = PREVIEW_MIN_H;
	ui.preview_row = -1;
	ui.preview_rgb = NULL;
	ui.capture_row = -1;
	ui.wadPreview = WMCreateLabel(ui.gamePage);
	WMSetLabelRelief(ui.wadPreview, WRSunken);
	WMSetLabelTextAlignment(ui.wadPreview, WACenter);
	WMSetLabelImagePosition(ui.wadPreview, WIPImageOnly);
	WMResizeWidget(ui.wadPreview, (unsigned)ui.preview_w, (unsigned)ui.preview_h);
	ui.wadSelect = WMCreateButton(ui.gamePage, WBTMomentaryPush);
	WMSetButtonText(ui.wadSelect, "Select default");
	WMSetButtonAction(ui.wadSelect, on_wad_select, NULL);
	WMSetBalloonTextForView(GAME_HINT, WMWidgetView(ui.wadSelect));

	/* Keyboard */
	ui.keyList = WMCreateList(ui.keyPage);
	WMSetListAction(ui.keyList, on_key_select, NULL);
	ui.keyCurrent = WMCreateLabel(ui.keyPage);
	ui.captureBtn = WMCreateButton(ui.keyPage, WBTMomentaryPush);
	WMSetButtonText(ui.captureBtn, "Capture key");
	WMSetButtonAction(ui.captureBtn, on_capture, NULL);
	ui.keyHint = WMCreateLabel(ui.keyPage);
	WMSetLabelWraps(ui.keyHint, True);
	WMSetLabelText(ui.keyHint, "Select an action, Capture key, then press the key.");

	/* Mouse */
	ui.useMouse = WMCreateButton(ui.mousePage, WBTSwitch);
	WMSetButtonText(ui.useMouse, "Enable mouse");
	ui.freelook = WMCreateButton(ui.mousePage, WBTSwitch);
	WMSetButtonText(ui.freelook, "Free look (all directions)");
	ui.invertY = WMCreateButton(ui.mousePage, WBTSwitch);
	WMSetButtonText(ui.invertY, "Invert look Y");
	ui.wheelWeapon = WMCreateButton(ui.mousePage, WBTSwitch);
	WMSetButtonText(ui.wheelWeapon, "Mouse wheel cycles weapons");
	ui.sensLabel = WMCreateLabel(ui.mousePage);
	ui.sensLow = WMCreateLabel(ui.mousePage);
	WMSetLabelText(ui.sensLow, "Low");
	ui.sensHigh = WMCreateLabel(ui.mousePage);
	WMSetLabelText(ui.sensHigh, "High");
	WMSetLabelTextAlignment(ui.sensHigh, WARight);
	ui.sens = WMCreateSlider(ui.mousePage);
	WMResizeWidget(ui.sens, 200, 24);
	slider_range(ui.sens, 0, 12);
	WMSetSliderKnobThickness(ui.sens, 18);
	WMSetSliderAction(ui.sens, on_slider, NULL);
	ui.mbFireL = WMCreateLabel(ui.mousePage);
	WMSetLabelText(ui.mbFireL, "Fire button");
	ui.mbFire = make_mouse_btn_popup(ui.mousePage);
	ui.mbStrafeL = WMCreateLabel(ui.mousePage);
	WMSetLabelText(ui.mbStrafeL, "Strafe button");
	ui.mbStrafe = make_mouse_btn_popup(ui.mousePage);
	ui.mbForwardL = WMCreateLabel(ui.mousePage);
	WMSetLabelText(ui.mbForwardL, "Forward button");
	ui.mbForward = make_mouse_btn_popup(ui.mousePage);

	/* Video */
	ui.aspectLabel = WMCreateLabel(ui.videoPage);
	WMSetLabelText(ui.aspectLabel, "Aspect ratio");
	ui.aspect = WMCreatePopUpButton(ui.videoPage);
	WMAddPopUpButtonItem(ui.aspect, "4:3 (original)");
	WMAddPopUpButtonItem(ui.aspect, "16:9 (wider view)");
	WMAddPopUpButtonItem(ui.aspect, "16:10 (wider view)");
	ui.scrLabel = WMCreateLabel(ui.videoPage);
	ui.screenblocks = WMCreateSlider(ui.videoPage);
	slider_range(ui.screenblocks, 3, 11);
	WMSetSliderAction(ui.screenblocks, on_slider, NULL);
	ui.detailLabel = WMCreateLabel(ui.videoPage);
	WMSetLabelText(ui.detailLabel, "Detail");
	ui.detail = WMCreatePopUpButton(ui.videoPage);
	WMAddPopUpButtonItem(ui.detail, "High");
	WMAddPopUpButtonItem(ui.detail, "Low");
	ui.gammaLabel = WMCreateLabel(ui.videoPage);
	ui.gamma = WMCreateSlider(ui.videoPage);
	slider_range(ui.gamma, 0, 4);
	WMSetSliderAction(ui.gamma, on_slider, NULL);
	ui.showMessages = WMCreateButton(ui.videoPage, WBTSwitch);
	WMSetButtonText(ui.showMessages, "Show messages");

	/* Audio */
	ui.sfxLabel = WMCreateLabel(ui.audioPage);
	ui.sfxVol = WMCreateSlider(ui.audioPage);
	slider_range(ui.sfxVol, 0, 15);
	WMSetSliderAction(ui.sfxVol, on_slider, NULL);
	ui.musLabel = WMCreateLabel(ui.audioPage);
	ui.musVol = WMCreateSlider(ui.audioPage);
	slider_range(ui.musVol, 0, 15);
	WMSetSliderAction(ui.musVol, on_slider, NULL);
	ui.chanLabel = WMCreateLabel(ui.audioPage);
	ui.channels = WMCreateSlider(ui.audioPage);
	slider_range(ui.channels, 1, 16);
	WMSetSliderAction(ui.channels, on_slider, NULL);

	ui.status = WMCreateLabel(ui.win);
	WMSetLabelRelief(ui.status, WRSunken);
	ui.saveBtn = WMCreateButton(ui.win, WBTMomentaryPush);
	WMSetButtonText(ui.saveBtn, "Save");
	WMResizeWidget(ui.saveBtn, 90, 26);
	WMSetButtonAction(ui.saveBtn, on_save, NULL);
	ui.closeBtn = WMCreateButton(ui.win, WBTMomentaryPush);
	WMSetButtonText(ui.closeBtn, "Close");
	WMResizeWidget(ui.closeBtn, 90, 26);
	WMSetButtonAction(ui.closeBtn, on_close, NULL);

	WMMapSubwidgets(ui.gamePage);
	WMMapSubwidgets(ui.keyPage);
	WMMapSubwidgets(ui.mousePage);
	WMMapSubwidgets(ui.videoPage);
	WMMapSubwidgets(ui.audioPage);

	refresh_wad_list();
	refresh_key_list();
	sync_cfg_to_ui();
	update_key_current();
	set_status(GAME_HINT);

	WMCreateEventHandler(WMWidgetView(ui.win), KeyPressMask, on_key_press, NULL);
	WMCreateEventHandler(WMWidgetView(ui.keyList), KeyPressMask, on_key_press, NULL);
	WMCreateEventHandler(WMWidgetView(ui.captureBtn), KeyPressMask, on_key_press, NULL);
	WMSetViewNotifySizeChanges(WMWidgetView(ui.win), True);
	WMAddNotificationObserver(on_resized, NULL, WMViewSizeDidChangeNotification,
				  WMWidgetView(ui.win));

	layout_settings();
	WMRealizeWidget(ui.win);
	WMMapSubwidgets(ui.win);
	ui.realized = 1;
	ui.visible = 0;
}

void
settings_toggle(DockApp *app)
{
	if (!ui.realized)
		build_window(app);
	if (!ui.win)
		return;
	if (ui.visible) {
		on_close(NULL, NULL);
		return;
	}
	load_doomrc();
	refresh_wad_list();
	refresh_key_list();
	sync_cfg_to_ui();
	update_key_current();
	WMSelectTabViewItemAtIndex(ui.tabs, 0);
	WMMapWidget(ui.win);
	WMRaiseWidget(ui.win);
	ui.visible = 1;
	layout_settings();
	/* the hint of the Game page, in the line under the pages: beside the list it overlapped the preview */
	set_status(GAME_HINT);
}
