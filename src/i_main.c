// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// $Log:$
//
// DESCRIPTION:
//	Main program, simply calls D_DoomMain high level loop.
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <string.h>

#include "doomdef.h"
#include "m_argv.h"
#include "d_main.h"

static void
PrintHelp(const char *argv0)
{
	printf(
"Usage: %s [options]\n"
"\n"
"Video\n"
"  -2, -3, -4          Window scale (default -3)\n"
"  -fullscreen, -full  Borderless fullscreen\n"
"  -grabmouse          Capture / hide the mouse cursor\n"
"  Ctrl+Alt+G          Release mouse (click window to re-grab)\n"
"  -iwad PATH          Use this IWAD (DOOM.WAD, DOOM2.WAD, …)\n"
"  -noblit             Disable screen blit (debug)\n"
"  -nodraw             Disable drawing (debug)\n"
"\n"
"Audio\n"
"  -nosound            Disable all sound\n"
"  -nosfx              Disable sound effects only\n"
"  -nomusic            Disable music only\n"
"\n"
"Game\n"
"  -skill <1-5>        Starting skill level\n"
"  -episode <n>        Starting episode\n"
"  -warp <e> <m>       Warp to episode/map (or map for Doom II)\n"
"  -loadgame <slot>    Load savegame slot\n"
"  -fast               Fast monsters\n"
"  -respawn            Monster respawn\n"
"  -nomonsters         No monsters\n"
"  -deathmatch         Deathmatch mode\n"
"  -altdeath           Alt deathmatch (altdeath)\n"
"  -turbo <10-255>     Player speed percent (default 200 if bare)\n"
"  -timer <n>          Level time limit (minutes)\n"
"  -avg                Austin Virtual Gaming timer preset\n"
"\n"
"WAD / demos\n"
"  -file <wad...>      Load PWAD file(s)\n"
"  -playdemo <demo>    Play demo lump/file\n"
"  -timedemo <demo>    Benchmark demo\n"
"  -record <demo>      Record a demo\n"
"  -maxdemo <size>     Demo buffer size (KiB)\n"
"\n"
"Config / paths\n"
"  -config <file>      Alternate config (default ~/.doomrc)\n"
"  -cdrom              Use c:/doomdata style paths (legacy)\n"
"  -devparm            Developer mode\n"
"  -debugfile          Write debugN.txt\n"
"\n"
"Network (legacy)\n"
"  -net <players>      Network game\n"
"  -port <n>           Network port\n"
"  -dup <n>            Tic duplexing\n"
"  -extratic           Extra tic networking\n"
"\n"
"Environment\n"
"  DOOMWADDIR          IWAD directory ($HOME/wad or ./wad if unset)\n"
"  DOOMSF2             SoundFont file (wad/default.sf2 if unset)\n"
"  DOOMSF2             Path to SoundFont (.sf2) for music\n"
"\n"
"Keys in game: F11 or Alt+Enter toggles borderless fullscreen.\n"
"Controls: Options → CONTROLS (saved to ~/.doomrc).\n"
"\n"
"Examples:\n"
"  %s\n"
"  %s -fullscreen\n"
"  %s -warp 1 1 -skill 3\n"
"  %s -file mods/cool.wad\n",
		argv0, argv0, argv0, argv0, argv0);
}

static int
WantHelp(void)
{
	int i;

	for (i = 1; i < myargc; i++) {
		if (!strcmp(myargv[i], "-h")
		    || !strcmp(myargv[i], "-help")
		    || !strcmp(myargv[i], "--help")
		    || !strcmp(myargv[i], "-?"))
			return 1;
	}
	return 0;
}

int
main
( int		argc,
  char**	argv ) 
{ 
	myargc = argc; 
	myargv = argv; 

	if (WantHelp()) {
		PrintHelp(argv[0] ? argv[0] : "doom");
		return 0;
	}

	D_DoomMain (); 

	return 0;
} 
