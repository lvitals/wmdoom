/*
 * doomface.h -- Doom status-bar face frames from an IWAD (STF* lumps)
 *
 * Extracts PLAYPAL + STF* from the selected IWAD into one compact .face
 * cache (~/.cache/wmdoom/), then draws it in its 4:3 proportions,
 * smoothly scaled, with a dark outline. Cache is
 * rebuilt when the WAD changes (mtime/size).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef WAYMAKER_APPS_DOOMFACE_H
#define WAYMAKER_APPS_DOOMFACE_H

#include <WINGs/WCanvas.h>

#include <stddef.h>

typedef struct DoomFace DoomFace;

/* NULL when the WAD could not be read or has no faces */
DoomFace *doomface_load(const char *wad_path);
void doomface_destroy(DoomFace *df);

/* how many decoded face frames (STFB backgrounds included) */
int doomface_count(const DoomFace *df);
/* set frame index (wrapped); returns the index used */
int doomface_set(DoomFace *df, int index);
int doomface_get(const DoomFace *df);

/* set current frame by lump name (e.g. "STFEVL0"); 1 on success */
int doomface_set_name(DoomFace *df, const char *name);

/*
 * Idle look-around sequence (straight faces at full health) and a livelier
 * sequence when the game is running. advance picks the next index; turn
 * frames (STFTL/STFTR) are held briefly, other gestures longer.
 */
void doomface_idle_reset(DoomFace *df);
void doomface_run_reset(DoomFace *df);
void doomface_advance(DoomFace *df, int running);

/* show the excited grin (STFEVL0) — used when launching the game */
void doomface_grin(DoomFace *df);

/* 1 while a gesture hold (grin / normal / turn) is still counting down */
int doomface_holding(const DoomFace *df);

/* paint face centred on the canvas; bezel optional */
void doomface_draw(const DoomFace *df, Canvas *cv, int bezel);

/* try common IWAD locations; writes path into buf when found */
int doomface_find_wad(char *buf, size_t buflen);

#endif
