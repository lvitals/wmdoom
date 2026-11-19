#ifndef __MUS2MID_H__
#define __MUS2MID_H__

#include <stddef.h>
#include "doomtype.h"

int mus2mid_convert(const byte *mus, size_t muslen, byte **midi_out, size_t *midilen);

#endif
