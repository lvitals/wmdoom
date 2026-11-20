/*
 * settings.h -- libwings settings for wmdoom (IWAD, keys, mouse, video, audio)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef WMDOOM_SETTINGS_H
#define WMDOOM_SETTINGS_H

#include <WINGs/WDockApp.h>

typedef void (*SettingsIwadFn)(const char *wad_path, void *userdata);

/* Called when the user sets the default IWAD from the Game tab. */
void settings_set_iwad_handler(SettingsIwadFn fn, void *userdata);

/* Current default IWAD path — list highlights this row when Settings opens. */
void settings_set_current_iwad(const char *wad_path);

/* Toggle the settings window (middle / right click on the dock tile). */
void settings_toggle(DockApp *app);

#endif
