/*
 * wmdoom.c -- Doom marine face dockapp
 *
 * Left click launches the default IWAD. Middle/right opens Settings
 * (Game/IWAD with side preview, Keyboard, Mouse, Video, Audio).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <WINGs/WCmdRun.h>
#include <WINGs/WDockApp.h>
#include "doomface.h"
#include "settings.h"
#include "wadlib.h"

#include <WINGs/WUtil.h>

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <unistd.h>

#define FACE_SYNC_NAME	"wmdoom-face"
#define TICK_MS		200

typedef struct {
	DoomFace *face;
	DockApp *app;
	WMUserDefaults *prefs;
	WadList wads;
	int sel;
	int default_idx;
	char doom_bin[512];
	char wad_path[512];
	int was_running;
	int syncing;
} State;

static State st;

static void
face_sync_path(char *buf, size_t buflen)
{
	const char *dir;

	dir = getenv("XDG_RUNTIME_DIR");
	if (!dir || !dir[0])
		dir = "/tmp";
	snprintf(buf, buflen, "%s/%s", dir, FACE_SYNC_NAME);
}

static int
read_live_face(char *name, size_t namelen)
{
	char path[320];
	FILE *f;
	size_t n;

	if (!name || namelen < 2)
		return 0;
	face_sync_path(path, sizeof(path));
	f = fopen(path, "r");
	if (!f)
		return 0;
	if (!fgets(name, (int)namelen, f)) {
		fclose(f);
		return 0;
	}
	fclose(f);
	n = strlen(name);
	while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r'
			 || name[n - 1] == ' '))
		name[--n] = 0;
	return n > 0;
}

/* the game of this user: another account's does not count (nor keep this one from playing) */
static int
doom_running(void)
{
	const char *base;
	DIR *d;
	struct dirent *e;
	struct stat sb;
	char path[320], comm[64];
	FILE *f;
	int running = 0;

	if (st.doom_bin[0] == '\0')
		return 0;
	base = strrchr(st.doom_bin, '/');
	base = base ? base + 1 : st.doom_bin;
	d = opendir("/proc");
	if (!d)
		return 0;
	while (!running && (e = readdir(d)) != NULL) {
		if (e->d_name[0] < '1' || e->d_name[0] > '9')
			continue;
		snprintf(path, sizeof(path), "/proc/%.32s", e->d_name);
		if (stat(path, &sb) != 0 || sb.st_uid != getuid())
			continue;
		snprintf(path, sizeof(path), "/proc/%.32s/comm", e->d_name);
		f = fopen(path, "r");
		if (!f)
			continue;
		if (fgets(comm, sizeof(comm), f)) {
			comm[strcspn(comm, "\n")] = '\0';
			/* the kernel keeps 15 characters of the name */
			running = strncmp(comm, base, 15) == 0;
		}
		fclose(f);
	}
	closedir(d);
	return running;
}

/* Resolve to an absolute executable path (execl needs it; "doom" alone fails). */
static int
set_doom_bin(char *buf, size_t buflen, const char *path)
{
	char *r;

	if (!path || !path[0] || access(path, X_OK) != 0)
		return 0;
	r = realpath(path, NULL);
	if (r) {
		snprintf(buf, buflen, "%s", r);
		free(r);
		return 1;
	}
	snprintf(buf, buflen, "%s", path);
	return 1;
}

static int
find_doom_bin(char *buf, size_t buflen)
{
	static const char *const locals[] = {
		"../build/doom", "build/doom", "./build/doom",
		"/usr/local/bin/doom", "/usr/bin/doom", NULL
	};
	const char *env;
	const char *pathenv;
	char probe[512];
	int i;

	env = getenv("WMDOOM");
	if (env && set_doom_bin(buf, buflen, env))
		return 1;
	for (i = 0; locals[i]; i++) {
		if (set_doom_bin(buf, buflen, locals[i]))
			return 1;
	}
	/* Search PATH for an absolute doom (never store bare "doom"). */
	pathenv = getenv("PATH");
	if (pathenv && cmd_have("doom")) {
		const char *p = pathenv;

		while (*p) {
			const char *colon;
			size_t n;

			colon = strchr(p, ':');
			n = colon ? (size_t)(colon - p) : strlen(p);
			if (n > 0 && n < sizeof(probe) - 6) {
				memcpy(probe, p, n);
				probe[n] = '\0';
				snprintf(probe + n, sizeof(probe) - n, "/doom");
				if (set_doom_bin(buf, buflen, probe))
					return 1;
			}
			if (!colon)
				break;
			p = colon + 1;
		}
	}
	return 0;
}

static int
index_of_wad(const char *path)
{
	int i;

	for (i = 0; i < st.wads.count; i++) {
		if (strcmp(st.wads.items[i].path, path) == 0)
			return i;
	}
	return -1;
}

static void
save_default_wad(void)
{
	if (!st.prefs || st.wad_path[0] == '\0')
		return;
	WMSetUDStringForKey(st.prefs, st.wad_path, "IWAD");
	WMSaveUserDefaults(st.prefs);
}

static int
set_wad_path(const char *path)
{
	char *r;

	if (!path || !path[0])
		return 0;
	r = realpath(path, NULL);
	if (r) {
		snprintf(st.wad_path, sizeof(st.wad_path), "%s", r);
		free(r);
		return 1;
	}
	/* already absolute or missing — keep as given */
	snprintf(st.wad_path, sizeof(st.wad_path), "%s", path);
	return access(st.wad_path, R_OK) == 0;
}

static int
reload_face(const char *path)
{
	DoomFace *nf;

	if (!set_wad_path(path))
		return 0;
	nf = doomface_load(st.wad_path);
	if (!nf)
		return 0;
	doomface_destroy(st.face);
	st.face = nf;
	doomface_idle_reset(st.face);
	st.syncing = 0;
	st.default_idx = index_of_wad(st.wad_path);
	if (st.default_idx < 0)
		st.default_idx = st.sel;
	save_default_wad();
	settings_set_current_iwad(st.wad_path);
	return 1;
}

static void
launch_doom(void)
{
	pid_t pid;
	const WadInfo *w;
	const char *iwad;

	if (st.doom_bin[0] == '\0' && !find_doom_bin(st.doom_bin, sizeof(st.doom_bin))) {
		fprintf(stderr, "wmdoom: doom binary not found (set WMDOOM=)\n");
		return;
	}
	if (doom_running())
		return;

	iwad = st.wad_path;
	if ((!iwad || !iwad[0]) && st.default_idx >= 0 && st.default_idx < st.wads.count)
		iwad = st.wads.items[st.default_idx].path;
	w = (st.default_idx >= 0 && st.default_idx < st.wads.count)
		? &st.wads.items[st.default_idx] : NULL;
	if (w && !w->playable) {
		fprintf(stderr, "wmdoom: '%s' is not playable with this engine\n", w->name);
		return;
	}
	if (!iwad || !iwad[0] || access(iwad, R_OK) != 0) {
		fprintf(stderr, "wmdoom: no IWAD to launch\n");
		return;
	}

	pid = fork();
	if (pid < 0)
		return;
	if (pid == 0) {
		if (fork() == 0) {
			char *argv[5];
			int n = 0;

			setsid();
			/*
			 * Always pass -iwad. Never fall back to a bare exec
			 * without it (that auto-picks doom2.wad from the wad dir).
			 */
			argv[n++] = st.doom_bin;
			argv[n++] = "-iwad";
			argv[n++] = (char *)iwad;
			argv[n] = NULL;
			execv(st.doom_bin, argv);
			execvp(st.doom_bin, argv);
			fprintf(stderr, "wmdoom: exec %s failed: %s\n",
				st.doom_bin, strerror(errno));
			_exit(127);
		}
		_exit(0);
	}
	while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
		;
}

/* no face to show (no IWAD yet): a dark tile, a red ring; a click opens the settings */
static void
draw_no_face(Canvas *cv)
{
	double w = cv->width, h = cv->height, r = (w < h ? w : h) * 0.3;

	canvas_clear(cv, 0);
	canvas_fill_rect(cv, w * 0.12, h * 0.12, w * 0.76, h * 0.76, 0xff2a2a2au);
	canvas_ellipse_ring(cv, w / 2, h / 2, r, r, r * 0.25, r * 0.25, 0xffb01818u);
}

static void
draw_tile(DockApp *app, Canvas *cv, void *data)
{
	(void)app;
	(void)data;
	if (st.face)
		doomface_draw(st.face, cv, 1);
	else
		draw_no_face(cv);
}

static void
tick(DockApp *app, void *data)
{
	int running;
	char live[16];

	(void)data;
	st.app = app;
	running = doom_running();
	if (running != st.was_running) {
		if (running) {
			doomface_run_reset(st.face);
			st.syncing = 0;
		} else {
			doomface_idle_reset(st.face);
			st.syncing = 0;
		}
		st.was_running = running;
	}

	if (running) {
		if (doomface_holding(st.face)) {
			doomface_advance(st.face, 1);
		} else if (read_live_face(live, sizeof(live))
			   && doomface_set_name(st.face, live)) {
			st.syncing = 1;
		} else {
			st.syncing = 0;
			doomface_advance(st.face, 1);
		}
	} else {
		doomface_advance(st.face, 0);
	}

	dockapp_redraw(app);
}

static void
on_settings_iwad(const char *path, void *userdata)
{
	(void)userdata;
	if (!path || !reload_face(path)) {
		fprintf(stderr, "wmdoom: failed to set IWAD %s\n", path ? path : "(null)");
		return;
	}
	st.sel = st.default_idx;
	if (st.app)
		dockapp_redraw(st.app);
	fprintf(stderr, "wmdoom: default IWAD %s\n", st.wad_path);
}

static void
button(DockApp *app, unsigned b, double x, double y, void *data)
{
	(void)x;
	(void)y;
	(void)data;
	if (b == 1 && st.face == NULL) {
		settings_toggle(app);	/* nothing to play yet: where an IWAD is chosen */
	} else if (b == 1) {
		launch_doom();
		doomface_grin(st.face);
		dockapp_redraw(app);
	} else if (b == 2 || b == 3) {
		/* Middle or right: full settings (IWAD + keys + mouse + video + audio) */
		settings_toggle(app);
	}
}

int
main(int argc, char **argv)
{
	DockAppSpec spec;
	char wad[512];
	char *prefspath;
	int i;

	memset(&st, 0, sizeof(st));
	wad[0] = 0;
	st.sel = -1;
	st.default_idx = -1;

	for (i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0)) {
			printf(
"Usage: %s [--doom PATH] [--wad PATH]\n"
"Doom marine face in the Dock.\n"
"  Left click     launch the selected IWAD\n"
"  Middle/Right   Settings (Game/IWAD, Keyboard, Mouse, Video, Audio)\n"
"  --doom PATH    doom binary (WMDOOM / build/doom)\n"
"  --wad PATH     initial IWAD (else saved default / scan)\n",
				argv[0]);
			return EXIT_SUCCESS;
		} else if (strcmp(argv[i], "--doom") == 0 && i + 1 < argc) {
			snprintf(st.doom_bin, sizeof(st.doom_bin), "%s", argv[++i]);
		} else if (strcmp(argv[i], "--wad") == 0 && i + 1 < argc) {
			snprintf(wad, sizeof(wad), "%s", argv[++i]);
		} else {
			fprintf(stderr, "wmdoom: unknown argument '%s'\n", argv[i]);
			return EXIT_FAILURE;
		}
	}

	prefspath = wdefaultspathfordomain("WmDoom");
	st.prefs = prefspath ? WMGetDefaultsFromPath(prefspath) : NULL;
	wfree(prefspath);

	wadlib_scan(&st.wads, NULL);

	if (wad[0] == '\0' && st.prefs) {
		char *saved = WMGetUDStringForKey(st.prefs, "IWAD");

		if (saved && saved[0] && access(saved, R_OK) == 0)
			snprintf(wad, sizeof(wad), "%s", saved);
	}
	if (wad[0] == '\0') {
		/* the first time: Doom itself, not the first file found */
		int best = wadlib_default_index(&st.wads);

		if (best >= 0)
			snprintf(wad, sizeof(wad), "%s", st.wads.items[best].path);
		else
			doomface_find_wad(wad, sizeof(wad));
	}
	/*
	 * Without an IWAD, or without the faces in it, the dockapp still
	 * comes to the Dock (a face of its own, the settings to choose one):
	 * quitting here, started from WPrefs or the Dock, nothing showed why.
	 */
	if (wad[0] == '\0')
		fprintf(stderr, "wmdoom: no IWAD found (install them in %s, or set DOOMWADDIR)\n",
			DOOMDATADIR);
	else if (!set_wad_path(wad))
		fprintf(stderr, "wmdoom: cannot resolve IWAD '%s'\n", wad);
	else if ((st.face = doomface_load(st.wad_path)) == NULL)
		fprintf(stderr, "wmdoom: failed to load faces from %s\n", st.wad_path);
	st.default_idx = st.wad_path[0] ? index_of_wad(st.wad_path) : -1;
	st.sel = st.default_idx >= 0 ? st.default_idx : 0;
	if (st.face)
		fprintf(stderr, "wmdoom: %d face frames from %s (%d IWADs found)\n",
			doomface_count(st.face), st.wad_path, st.wads.count);

	if (!find_doom_bin(st.doom_bin, sizeof(st.doom_bin)))
		fprintf(stderr, "wmdoom: warning: doom binary not found yet (set WMDOOM=)\n");
	else
		fprintf(stderr, "wmdoom: doom %s\n", st.doom_bin);
	settings_set_iwad_handler(on_settings_iwad, NULL);
	if (st.wad_path[0])
		settings_set_current_iwad(st.wad_path);
	doomface_idle_reset(st.face);
	st.was_running = doom_running();
	if (st.was_running)
		doomface_run_reset(st.face);

	memset(&spec, 0, sizeof(spec));
	spec.name = "WmDoom";
	spec.title = "DOOM";
	spec.draw = draw_tile;
	spec.button = button;
	spec.tick = tick;
	spec.interval_ms = TICK_MS;
	spec.data = &st;

	i = dockapp_run(&argc, argv, &spec);
	doomface_destroy(st.face);
	return i;
}
