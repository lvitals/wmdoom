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
//  DoomDef - basic defines for DOOM, e.g. Version, game mode
//   and skill level, and display parameters.
//
//-----------------------------------------------------------------------------

#ifdef __GNUG__
#pragma implementation "doomdef.h"
#endif
#include "doomdef.h"

#include <stdio.h>

/* Runtime framebuffer width — 320 / 384 / 426 (see D_ApplyDisplayAspect). */
int SCREENWIDTH = ORIGWIDTH;
int wide_delta;

extern int display_aspect;

void
D_ApplyDisplayAspect(void)
{
	switch (display_aspect) {
	case 1:	/* 16:9 — 200 × (16/9) / (5/6 pixel aspect) ≈ 426 */
		SCREENWIDTH = 426;
		break;
	case 2:	/* 16:10 ≈ 384 */
		SCREENWIDTH = 384;
		break;
	default:
		SCREENWIDTH = ORIGWIDTH;
		break;
	}
	if (SCREENWIDTH > MAXSCREENWIDTH)
		SCREENWIDTH = MAXSCREENWIDTH;
	if (SCREENWIDTH < ORIGWIDTH)
		SCREENWIDTH = ORIGWIDTH;
	/* Keep even for column alignment. */
	SCREENWIDTH &= ~1;
	wide_delta = (SCREENWIDTH - ORIGWIDTH) / 2;
	printf("D_ApplyDisplayAspect: %dx%d (wide_delta=%d)\n",
	       SCREENWIDTH, SCREENHEIGHT, wide_delta);
}

