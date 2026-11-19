//-----------------------------------------------------------------------------
// MUS → type-0 MIDI converter (Ben Ryves / Chocolate Doom lineage).
// Standalone memory in → memory out for FluidSynth.
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomtype.h"
#include "mus2mid.h"

#define NUM_CHANNELS 16
#define MIDI_PERCUSSION_CHAN 9
#define MUS_PERCUSSION_CHAN 15

enum {
	mus_releasekey = 0x00,
	mus_presskey = 0x10,
	mus_pitchwheel = 0x20,
	mus_systemevent = 0x30,
	mus_changecontroller = 0x40,
	mus_scoreend = 0x60
};

enum {
	midi_releasekey = 0x80,
	midi_presskey = 0x90,
	midi_changecontroller = 0xB0,
	midi_changepatch = 0xC0,
	midi_pitchwheel = 0xE0
};

typedef struct {
	byte id[4];
	unsigned short scorelength;
	unsigned short scorestart;
	unsigned short primarychannels;
	unsigned short secondarychannels;
	unsigned short instrumentcount;
} musheader;

typedef struct {
	byte *data;
	size_t len;
	size_t pos;
	size_t cap;
} mbuf_t;

static byte channelvelocities[NUM_CHANNELS];
static unsigned int queuedtime;
static unsigned int tracksize;
static int channel_map[NUM_CHANNELS];

static const byte controller_map[] = {
	0x00, 0x20, 0x01, 0x07, 0x0A, 0x0B, 0x5B, 0x5D,
	0x40, 0x43, 0x78, 0x7B, 0x7E, 0x7F, 0x79
};

static const byte midiheader[] = {
	'M', 'T', 'h', 'd',
	0x00, 0x00, 0x00, 0x06,
	0x00, 0x00,
	0x00, 0x01,
	0x00, 0x46,
	'M', 'T', 'r', 'k',
	0x00, 0x00, 0x00, 0x00
};

static int
mread(mbuf_t *b, void *out, size_t n)
{
	if (b->pos + n > b->len)
		return 0;
	memcpy(out, b->data + b->pos, n);
	b->pos += n;
	return 1;
}

static int
mwrite(mbuf_t *b, const void *in, size_t n)
{
	if (b->pos + n > b->cap) {
		size_t ncap = b->cap ? b->cap * 2 : 4096;
		byte *p;
		while (ncap < b->pos + n)
			ncap *= 2;
		p = realloc(b->data, ncap);
		if (!p)
			return 0;
		b->data = p;
		b->cap = ncap;
	}
	memcpy(b->data + b->pos, in, n);
	b->pos += n;
	if (b->pos > b->len)
		b->len = b->pos;
	return 1;
}

static int
WriteTime(unsigned int time, mbuf_t *out)
{
	unsigned int buffer = time & 0x7F;
	byte writeval;

	while ((time >>= 7) != 0) {
		buffer <<= 8;
		buffer |= ((time & 0x7F) | 0x80);
	}
	for (;;) {
		writeval = (byte)(buffer & 0xFF);
		if (!mwrite(out, &writeval, 1))
			return 1;
		++tracksize;
		if ((buffer & 0x80) != 0)
			buffer >>= 8;
		else {
			queuedtime = 0;
			return 0;
		}
	}
}

static int
WriteEndTrack(mbuf_t *out)
{
	byte endtrack[] = { 0xFF, 0x2F, 0x00 };
	if (WriteTime(queuedtime, out))
		return 1;
	if (!mwrite(out, endtrack, 3))
		return 1;
	tracksize += 3;
	return 0;
}

static int
WritePressKey(byte channel, byte key, byte velocity, mbuf_t *out)
{
	byte working = (byte)(midi_presskey | channel);
	if (WriteTime(queuedtime, out))
		return 1;
	if (!mwrite(out, &working, 1))
		return 1;
	working = key & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	working = velocity & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	tracksize += 3;
	return 0;
}

static int
WriteReleaseKey(byte channel, byte key, mbuf_t *out)
{
	byte working = (byte)(midi_releasekey | channel);
	if (WriteTime(queuedtime, out))
		return 1;
	if (!mwrite(out, &working, 1))
		return 1;
	working = key & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	working = 0;
	if (!mwrite(out, &working, 1))
		return 1;
	tracksize += 3;
	return 0;
}

static int
WritePitchWheel(byte channel, short wheel, mbuf_t *out)
{
	byte working = (byte)(midi_pitchwheel | channel);
	if (WriteTime(queuedtime, out))
		return 1;
	if (!mwrite(out, &working, 1))
		return 1;
	working = wheel & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	working = (wheel >> 7) & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	tracksize += 3;
	return 0;
}

static int
WriteChangePatch(byte channel, byte patch, mbuf_t *out)
{
	byte working = (byte)(midi_changepatch | channel);
	if (WriteTime(queuedtime, out))
		return 1;
	if (!mwrite(out, &working, 1))
		return 1;
	working = patch & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	tracksize += 2;
	return 0;
}

static int
WriteChangeController_Valued(byte channel, byte control, byte value, mbuf_t *out)
{
	byte working = (byte)(midi_changecontroller | channel);
	if (WriteTime(queuedtime, out))
		return 1;
	if (!mwrite(out, &working, 1))
		return 1;
	working = control & 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	working = value;
	if (working & 0x80)
		working = 0x7F;
	if (!mwrite(out, &working, 1))
		return 1;
	tracksize += 3;
	return 0;
}

static int
WriteChangeController_Valueless(byte channel, byte control, mbuf_t *out)
{
	return WriteChangeController_Valued(channel, control, 0, out);
}

static int
AllocateMIDIChannel(void)
{
	int result;
	int max = -1;
	int i;

	for (i = 0; i < NUM_CHANNELS; ++i)
		if (channel_map[i] > max)
			max = channel_map[i];
	result = max + 1;
	if (result == MIDI_PERCUSSION_CHAN)
		++result;
	return result;
}

static int
GetMIDIChannel(int mus_channel, mbuf_t *out)
{
	if (mus_channel == MUS_PERCUSSION_CHAN)
		return MIDI_PERCUSSION_CHAN;
	if (channel_map[mus_channel] == -1) {
		channel_map[mus_channel] = AllocateMIDIChannel();
		WriteChangeController_Valueless(channel_map[mus_channel], 0x7b, out);
	}
	return channel_map[mus_channel];
}

static unsigned short
rd_le16(const byte *p)
{
	return (unsigned short)(p[0] | (p[1] << 8));
}

int
mus2mid_convert(const byte *mus, size_t muslen, byte **midi_out, size_t *midilen)
{
	mbuf_t in, out;
	musheader hdr;
	byte eventdescriptor;
	int channel;
	int event;
	byte key;
	byte controllernumber;
	byte controllervalue;
	byte working;
	unsigned int timedelay;
	int hitscoreend = 0;
	int i;

	*midi_out = NULL;
	*midilen = 0;

	memset(&in, 0, sizeof(in));
	memset(&out, 0, sizeof(out));
	in.data = (byte *)mus;
	in.len = muslen;

	if (muslen < 16)
		return 1;
	memcpy(hdr.id, mus, 4);
	hdr.scorelength = rd_le16(mus + 4);
	hdr.scorestart = rd_le16(mus + 6);
	hdr.primarychannels = rd_le16(mus + 8);
	hdr.secondarychannels = rd_le16(mus + 10);
	hdr.instrumentcount = rd_le16(mus + 12);
	(void)hdr.scorelength;
	(void)hdr.primarychannels;
	(void)hdr.secondarychannels;
	(void)hdr.instrumentcount;

	if (hdr.id[0] != 'M' || hdr.id[1] != 'U' || hdr.id[2] != 'S' || hdr.id[3] != 0x1A)
		return 1;

	in.pos = hdr.scorestart;
	for (i = 0; i < NUM_CHANNELS; ++i) {
		channel_map[i] = -1;
		channelvelocities[i] = 127;
	}
	queuedtime = 0;
	tracksize = 0;

	if (!mwrite(&out, midiheader, sizeof(midiheader)))
		return 1;

	while (!hitscoreend) {
		while (!hitscoreend) {
			if (!mread(&in, &eventdescriptor, 1)) {
				free(out.data);
				return 1;
			}
			channel = GetMIDIChannel(eventdescriptor & 0x0F, &out);
			event = eventdescriptor & 0x70;

			switch (event) {
			case mus_releasekey:
				if (!mread(&in, &key, 1)
				    || WriteReleaseKey(channel, key, &out)) {
					free(out.data);
					return 1;
				}
				break;
			case mus_presskey:
				if (!mread(&in, &key, 1)) {
					free(out.data);
					return 1;
				}
				if (key & 0x80) {
					if (!mread(&in, &channelvelocities[channel], 1)) {
						free(out.data);
						return 1;
					}
					channelvelocities[channel] &= 0x7F;
				}
				if (WritePressKey(channel, key, channelvelocities[channel], &out)) {
					free(out.data);
					return 1;
				}
				break;
			case mus_pitchwheel:
				if (!mread(&in, &key, 1)
				    || WritePitchWheel(channel, (short)(key * 64), &out)) {
					free(out.data);
					return 1;
				}
				break;
			case mus_systemevent:
				if (!mread(&in, &controllernumber, 1)) {
					free(out.data);
					return 1;
				}
				if (controllernumber < 10 || controllernumber > 14) {
					free(out.data);
					return 1;
				}
				if (WriteChangeController_Valueless(channel,
				    controller_map[controllernumber], &out)) {
					free(out.data);
					return 1;
				}
				break;
			case mus_changecontroller:
				if (!mread(&in, &controllernumber, 1)
				    || !mread(&in, &controllervalue, 1)) {
					free(out.data);
					return 1;
				}
				if (controllernumber == 0) {
					if (WriteChangePatch(channel, controllervalue, &out)) {
						free(out.data);
						return 1;
					}
				} else {
					if (controllernumber < 1 || controllernumber > 9) {
						free(out.data);
						return 1;
					}
					if (WriteChangeController_Valued(channel,
					    controller_map[controllernumber],
					    controllervalue, &out)) {
						free(out.data);
						return 1;
					}
				}
				break;
			case mus_scoreend:
				hitscoreend = 1;
				break;
			default:
				free(out.data);
				return 1;
			}

			if (eventdescriptor & 0x80)
				break;
		}

		if (!hitscoreend) {
			timedelay = 0;
			for (;;) {
				if (!mread(&in, &working, 1)) {
					free(out.data);
					return 1;
				}
				timedelay = timedelay * 128 + (working & 0x7F);
				if ((working & 0x80) == 0)
					break;
			}
			queuedtime += timedelay;
		}
	}

	if (WriteEndTrack(&out)) {
		free(out.data);
		return 1;
	}

	out.data[18] = (byte)((tracksize >> 24) & 0xff);
	out.data[19] = (byte)((tracksize >> 16) & 0xff);
	out.data[20] = (byte)((tracksize >> 8) & 0xff);
	out.data[21] = (byte)(tracksize & 0xff);

	*midi_out = out.data;
	*midilen = out.len;
	return 0;
}
