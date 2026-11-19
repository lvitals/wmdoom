//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	SFX + music mixed through one OpenAL Soft device.
//	Music: FluidSynth renders to PCM, streamed into OpenAL (no second
//	audio driver — SFX and music play together).
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <unistd.h>

#include <AL/al.h>
#include <AL/alc.h>
#include <fluidsynth.h>

#include "z_zone.h"
#include "i_system.h"
#include "i_sound.h"
#include "m_argv.h"
#include "w_wad.h"
#include "doomdef.h"
#include "doomstat.h"
#include "sounds.h"
#include "mus2mid.h"

#define NUM_CHANNELS		16
#define NORM_PITCH		128

#define MUSIC_RATE		44100
#define MUSIC_CHUNK		2048
#define MUSIC_BUFFERS		4

/* ---- OpenAL ------------------------------------------------------------- */

static ALCdevice		*al_device;
static ALCcontext	*al_context;
static ALuint		al_sources[NUM_CHANNELS];
static ALuint		al_buffers[NUMSFX];
static int		sfx_lengths[NUMSFX];
static int		sfx_rates[NUMSFX];
static int		channel_handles[NUM_CHANNELS];
static int		channel_ids[NUM_CHANNELS];
static int		channel_start[NUM_CHANNELS];
static int		sfx_inited;
static int		al_ok;

/* ---- FluidSynth music → OpenAL stream ---------------------------------- */

static fluid_settings_t		*fs_settings;
static fluid_synth_t		*fs_synth;
static fluid_player_t		*fs_player;
static byte			*registered_midi;
static size_t			registered_midi_len;
static int			music_handle_gen;
static int			music_current_handle;
static int			music_looping;
static int			music_paused;
static int			music_volume = 8;
static int			music_inited;
static int			music_playing;

static ALuint			music_source;
static ALuint			music_bufs[MUSIC_BUFFERS];
static short			music_pcm[MUSIC_CHUNK * 2];
static int			music_stream_ready;

static const char *
find_soundfont(void)
{
	static char path[512];
	const char *env;
	static const char *const locals[] = {
		"wad/default.sf2", "./wad/default.sf2", "default.sf2", NULL
	};
	int i;

	env = getenv("DOOMSF2");
	if (env && access(env, R_OK) == 0)
		return env;

	env = getenv("HOME");
	if (env && env[0]) {
		snprintf(path, sizeof(path), "%s/wad/default.sf2", env);
		if (access(path, R_OK) == 0)
			return path;
	}

	for (i = 0; locals[i]; i++) {
		if (access(locals[i], R_OK) == 0)
			return locals[i];
	}

#ifdef DOOMDATADIR
	snprintf(path, sizeof(path), "%s/default.sf2", DOOMDATADIR);
	if (access(path, R_OK) == 0)
		return path;
#endif
	return NULL;
}

static float
music_gain(void)
{
	int v = music_volume;
	if (v < 0)
		v = 0;
	if (v > 15) {
		if (v > 127)
			v = 127;
		return (float)v / 127.0f * 0.55f;
	}
	return (float)v / 15.0f * 0.55f;
}

static void
apply_music_gain(void)
{
	if (!music_stream_ready)
		return;
	alSourcef(music_source, AL_GAIN,
		  (music_paused || !music_playing) ? 0.0f : music_gain());
}

static int
fill_music_buffer(ALuint buf)
{
	ALenum err;

	if (!fs_synth)
		return -1;

	memset(music_pcm, 0, sizeof(music_pcm));
	fluid_synth_write_s16(fs_synth, MUSIC_CHUNK,
			      music_pcm, 0, 2,
			      music_pcm, 1, 2);
	(void)alGetError();	/* clear leftover SFX errors */
	alBufferData(buf, AL_FORMAT_STEREO16, music_pcm,
		     (ALsizei)(MUSIC_CHUNK * 2 * sizeof(short)), MUSIC_RATE);
	err = alGetError();
	if (err != AL_NO_ERROR) {
		fprintf(stderr, "I_music: alBufferData failed: 0x%x\n",
			(unsigned)err);
		return -1;
	}
	return 0;
}

static void
music_stream_start(void)
{
	int i;
	ALint queued;

	if (!music_stream_ready || !fs_synth)
		return;

	alSourceStop(music_source);
	alGetSourcei(music_source, AL_BUFFERS_QUEUED, &queued);
	while (queued-- > 0) {
		ALuint b;
		alSourceUnqueueBuffers(music_source, 1, &b);
	}

	for (i = 0; i < MUSIC_BUFFERS; i++) {
		if (fill_music_buffer(music_bufs[i]) != 0)
			return;
	}
	alSourceQueueBuffers(music_source, MUSIC_BUFFERS, music_bufs);
	music_playing = 1;
	music_paused = 0;
	apply_music_gain();
	alSourcePlay(music_source);
}

static void
music_stream_update(void)
{
	ALint processed;
	ALint state;

	if (!music_stream_ready || !music_playing || !fs_synth)
		return;

	alGetSourcei(music_source, AL_BUFFERS_PROCESSED, &processed);
	while (processed-- > 0) {
		ALuint buf;
		alSourceUnqueueBuffers(music_source, 1, &buf);
		if (fill_music_buffer(buf) == 0)
			alSourceQueueBuffers(music_source, 1, &buf);
	}

	alGetSourcei(music_source, AL_SOURCE_STATE, &state);
	if (state != AL_PLAYING && music_playing && !music_paused)
		alSourcePlay(music_source);
}

static void
music_stream_stop(void)
{
	ALint queued;

	if (!music_stream_ready)
		return;
	music_playing = 0;
	alSourceStop(music_source);
	alGetSourcei(music_source, AL_BUFFERS_QUEUED, &queued);
	while (queued-- > 0) {
		ALuint b;
		alSourceUnqueueBuffers(music_source, 1, &b);
	}
	apply_music_gain();
}

/* Doom DMX lump → OpenAL buffer. Returns 0 on success. */
static int
load_sfx_buffer(int sfx_id)
{
	sfxinfo_t *sfx = &S_sfx[sfx_id];
	unsigned char *lump;
	int lumpnum;
	int lumplen;
	unsigned short rate;
	unsigned int samples;
	ALenum err;

	if (al_buffers[sfx_id])
		return 0;

	if (sfx->link) {
		int link_id = (int)(sfx->link - S_sfx);
		if (load_sfx_buffer(link_id) != 0)
			return -1;
		al_buffers[sfx_id] = al_buffers[link_id];
		sfx_lengths[sfx_id] = sfx_lengths[link_id];
		sfx_rates[sfx_id] = sfx_rates[link_id];
		sfx->data = (void *)(uintptr_t)1;
		return 0;
	}

	/* Always resolve by name. I_InitSound runs before S_Init, when
	   lumpnum is still 0 (not -1) and would load the wrong lump. */
	sfx->lumpnum = I_GetSfxLumpNum(sfx);
	lumpnum = sfx->lumpnum;
	if (lumpnum < 0)
		return -1;

	lumplen = W_LumpLength(lumpnum);
	if (lumplen < 8)
		return -1;

	lump = (unsigned char *)W_CacheLumpNum(lumpnum, PU_STATIC);
	rate = (unsigned short)(lump[2] | (lump[3] << 8));
	samples = (unsigned int)(lump[4] | (lump[5] << 8)
				 | (lump[6] << 16) | (lump[7] << 24));
	if (rate == 0)
		rate = 11025;
	if (samples > (unsigned)(lumplen - 8))
		samples = (unsigned)(lumplen - 8);

	alGenBuffers(1, &al_buffers[sfx_id]);
	alBufferData(al_buffers[sfx_id], AL_FORMAT_MONO8,
		     lump + 8, (ALsizei)samples, (ALsizei)rate);
	err = alGetError();
	if (err != AL_NO_ERROR) {
		fprintf(stderr, "I_InitSound: alBufferData(%s): 0x%x\n",
			sfx->name, (unsigned)err);
		alDeleteBuffers(1, &al_buffers[sfx_id]);
		al_buffers[sfx_id] = 0;
		Z_ChangeTag(lump, PU_CACHE);
		return -1;
	}

	sfx_lengths[sfx_id] = (int)samples;
	sfx_rates[sfx_id] = rate;
	sfx->data = (void *)(uintptr_t)1;
	Z_ChangeTag(lump, PU_CACHE);
	return 0;
}

void I_SetChannels(void)
{
}

void I_SetSfxVolume(int volume)
{
	(void)volume;
}

void I_SetMusicVolume(int volume)
{
	music_volume = volume;
	apply_music_gain();
}

int I_GetSfxLumpNum(sfxinfo_t *sfx)
{
	char namebuf[9];
	sprintf(namebuf, "ds%s", sfx->name);
	if (W_CheckNumForName(namebuf) == -1)
		return W_GetNumForName("dspistol");
	return W_GetNumForName(namebuf);
}

static float
doom_pitch_to_al(int pitch)
{
	if (pitch < 0)
		pitch = 0;
	if (pitch > 255)
		pitch = 255;
	return (float)pow(2.0, ((double)pitch - (double)NORM_PITCH) / 64.0);
}

static void
set_source_params(ALuint src, int vol, int sep, int pitch)
{
	float gain;
	float pan;

	if (vol < 0)
		vol = 0;
	if (vol > 15)
		vol = 15;
	gain = (float)vol / 15.0f;

	pan = ((float)sep - 128.0f) / 128.0f;
	if (pan < -1.0f)
		pan = -1.0f;
	if (pan > 1.0f)
		pan = 1.0f;

	alSourcef(src, AL_GAIN, gain);
	alSourcef(src, AL_PITCH, doom_pitch_to_al(pitch));
	alSource3f(src, AL_POSITION, pan, 0.0f, -1.0f);
}

int
I_StartSound(int id, int vol, int sep, int pitch, int priority)
{
	static unsigned short handlenums = 0;
	int i;
	int slot;
	int oldest;
	int oldestnum;
	int rc;
	ALint state;

	(void)priority;

	if (!sfx_inited)
		return 0;
	if (id < 1 || id >= NUMSFX)
		return 0;
	if (!al_buffers[id] && load_sfx_buffer(id) != 0)
		return 0;

	if (id == sfx_sawup || id == sfx_sawidl || id == sfx_sawful
	    || id == sfx_sawhit || id == sfx_stnmov || id == sfx_pistol) {
		for (i = 0; i < NUM_CHANNELS; i++) {
			if (channel_ids[i] == id) {
				alSourceStop(al_sources[i]);
				channel_handles[i] = 0;
				channel_ids[i] = 0;
			}
		}
	}

	oldest = gametic;
	oldestnum = 0;
	slot = -1;
	for (i = 0; i < NUM_CHANNELS; i++) {
		alGetSourcei(al_sources[i], AL_SOURCE_STATE, &state);
		if (state != AL_PLAYING) {
			slot = i;
			break;
		}
		if (channel_start[i] < oldest) {
			oldest = channel_start[i];
			oldestnum = i;
		}
	}
	if (slot < 0)
		slot = oldestnum;

	alSourceStop(al_sources[slot]);
	alSourcei(al_sources[slot], AL_BUFFER, AL_NONE);
	alSourcei(al_sources[slot], AL_BUFFER, (ALint)al_buffers[id]);
	set_source_params(al_sources[slot], vol, sep, pitch);
	alSourcePlay(al_sources[slot]);

	if (!handlenums)
		handlenums = 100;
	rc = handlenums++;
	channel_handles[slot] = rc;
	channel_ids[slot] = id;
	channel_start[slot] = gametic;
	return rc;
}

void I_StopSound(int handle)
{
	int i;
	if (!sfx_inited)
		return;
	for (i = 0; i < NUM_CHANNELS; i++) {
		if (channel_handles[i] == handle) {
			alSourceStop(al_sources[i]);
			channel_handles[i] = 0;
			channel_ids[i] = 0;
			return;
		}
	}
}

int I_SoundIsPlaying(int handle)
{
	int i;
	ALint state;
	if (!sfx_inited || !handle)
		return 0;
	for (i = 0; i < NUM_CHANNELS; i++) {
		if (channel_handles[i] == handle) {
			alGetSourcei(al_sources[i], AL_SOURCE_STATE, &state);
			return state == AL_PLAYING;
		}
	}
	return 0;
}

void I_UpdateSound(void)
{
	music_stream_update();
}

void I_SubmitSound(void)
{
}

void
I_UpdateSoundParams(int handle, int vol, int sep, int pitch)
{
	int i;
	if (!sfx_inited)
		return;
	for (i = 0; i < NUM_CHANNELS; i++) {
		if (channel_handles[i] == handle) {
			set_source_params(al_sources[i], vol, sep, pitch);
			return;
		}
	}
}

void I_ShutdownSound(void)
{
	int i;

	I_ShutdownMusic();

	if (!al_ok)
		return;

	if (sfx_inited) {
		for (i = 0; i < NUM_CHANNELS; i++)
			alSourceStop(al_sources[i]);
		alDeleteSources(NUM_CHANNELS, al_sources);

		for (i = 1; i < NUMSFX; i++) {
			if (al_buffers[i] && (!S_sfx[i].link
			    || al_buffers[i] != al_buffers[(int)(S_sfx[i].link - S_sfx)]))
				alDeleteBuffers(1, &al_buffers[i]);
			al_buffers[i] = 0;
			S_sfx[i].data = 0;
		}
	}

	if (al_context) {
		alcMakeContextCurrent(NULL);
		alcDestroyContext(al_context);
		al_context = NULL;
	}
	if (al_device) {
		alcCloseDevice(al_device);
		al_device = NULL;
	}
	sfx_inited = 0;
	al_ok = 0;
	fprintf(stderr, "I_ShutdownSound: closed OpenAL\n");
}

static int
open_al(void)
{
	int i;

	al_device = alcOpenDevice(NULL);
	if (!al_device) {
		fprintf(stderr, "I_InitSound: alcOpenDevice failed\n");
		return 0;
	}
	al_context = alcCreateContext(al_device, NULL);
	if (!al_context || !alcMakeContextCurrent(al_context)) {
		fprintf(stderr, "I_InitSound: OpenAL context failed\n");
		if (al_context)
			alcDestroyContext(al_context);
		alcCloseDevice(al_device);
		al_device = NULL;
		al_context = NULL;
		return 0;
	}
	alDistanceModel(AL_NONE);
	alGenSources(NUM_CHANNELS, al_sources);
	for (i = 0; i < NUM_CHANNELS; i++) {
		alSourcef(al_sources[i], AL_ROLLOFF_FACTOR, 0.0f);
		alSourcei(al_sources[i], AL_SOURCE_RELATIVE, AL_TRUE);
	}
	al_ok = 1;
	return 1;
}

void I_InitSound(void)
{
	int i;

	if (M_CheckParm("-nosound")) {
		fprintf(stderr, "I_InitSound: disabled (-nosound)\n");
		return;
	}

	memset(al_buffers, 0, sizeof(al_buffers));
	memset(channel_handles, 0, sizeof(channel_handles));
	memset(channel_ids, 0, sizeof(channel_ids));

	if (!open_al())
		return;

	if (!M_CheckParm("-nosfx")) {
		sfx_inited = 1;
		for (i = 1; i < NUMSFX; i++)
			load_sfx_buffer(i);
		fprintf(stderr, "I_InitSound: OpenAL Soft, %d sfx channels\n",
			NUM_CHANNELS);
	} else {
		fprintf(stderr, "I_InitSound: SFX disabled (-nosfx)\n");
	}

	I_InitMusic();
}

/* ---- Music -------------------------------------------------------------- */

void I_InitMusic(void)
{
	const char *sf;
	int i;

	if (M_CheckParm("-nomusic") || M_CheckParm("-nosound")) {
		fprintf(stderr, "I_InitMusic: disabled\n");
		return;
	}
	if (!al_ok) {
		fprintf(stderr, "I_InitMusic: needs OpenAL\n");
		return;
	}

	sf = find_soundfont();
	if (!sf) {
		fprintf(stderr, "I_InitMusic: no SoundFont (put default.sf2 in wad/)\n");
		return;
	}

	fs_settings = new_fluid_settings();
	if (!fs_settings)
		return;

	fluid_settings_setnum(fs_settings, "synth.sample-rate", (double)MUSIC_RATE);
	fluid_settings_setnum(fs_settings, "synth.gain", 0.6);
	fluid_settings_setint(fs_settings, "synth.polyphony", 128);

	fs_synth = new_fluid_synth(fs_settings);
	if (!fs_synth) {
		delete_fluid_settings(fs_settings);
		fs_settings = NULL;
		return;
	}

	if (fluid_synth_sfload(fs_synth, sf, 1) == FLUID_FAILED) {
		fprintf(stderr, "I_InitMusic: sfload failed: %s\n", sf);
		delete_fluid_synth(fs_synth);
		delete_fluid_settings(fs_settings);
		fs_synth = NULL;
		fs_settings = NULL;
		return;
	}

	/* Stream FluidSynth into OpenAL — same device as SFX */
	alGenSources(1, &music_source);
	alGenBuffers(MUSIC_BUFFERS, music_bufs);
	alSourcef(music_source, AL_ROLLOFF_FACTOR, 0.0f);
	alSourcei(music_source, AL_SOURCE_RELATIVE, AL_TRUE);
	alSource3f(music_source, AL_POSITION, 0.0f, 0.0f, -1.0f);
	music_stream_ready = 1;

	for (i = 0; i < MUSIC_BUFFERS; i++)
		(void)i;

	music_inited = 1;
	apply_music_gain();
	fprintf(stderr, "I_InitMusic: FluidSynth→OpenAL + %s\n", sf);
}

void I_ShutdownMusic(void)
{
	if (!music_inited && !fs_synth)
		return;

	music_stream_stop();

	if (fs_player) {
		fluid_player_stop(fs_player);
		delete_fluid_player(fs_player);
		fs_player = NULL;
	}
	free(registered_midi);
	registered_midi = NULL;
	registered_midi_len = 0;

	if (music_stream_ready) {
		alDeleteSources(1, &music_source);
		alDeleteBuffers(MUSIC_BUFFERS, music_bufs);
		music_stream_ready = 0;
	}

	if (fs_synth) {
		delete_fluid_synth(fs_synth);
		fs_synth = NULL;
	}
	if (fs_settings) {
		delete_fluid_settings(fs_settings);
		fs_settings = NULL;
	}
	music_inited = 0;
	music_current_handle = 0;
	fprintf(stderr, "I_ShutdownMusic: closed FluidSynth stream\n");
}

void I_PlaySong(int handle, int looping)
{
	if (!music_inited || !fs_synth || !registered_midi)
		return;
	if (handle != music_current_handle)
		return;

	music_looping = looping;
	music_paused = 0;

	if (fs_player) {
		fluid_player_stop(fs_player);
		delete_fluid_player(fs_player);
		fs_player = NULL;
	}

	fluid_synth_all_sounds_off(fs_synth, -1);
	fluid_synth_all_notes_off(fs_synth, -1);
	fluid_synth_system_reset(fs_synth);

	fs_player = new_fluid_player(fs_synth);
	if (!fs_player)
		return;

	if (fluid_player_add_mem(fs_player, (const char *)registered_midi,
				 registered_midi_len) != FLUID_OK) {
		fprintf(stderr, "I_PlaySong: add_mem failed\n");
		return;
	}
	fluid_player_set_loop(fs_player, looping ? -1 : 0);
	if (fluid_player_play(fs_player) != FLUID_OK) {
		fprintf(stderr, "I_PlaySong: play failed\n");
		return;
	}
	music_stream_start();
	fprintf(stderr, "I_PlaySong: handle=%d loop=%d gain=%.2f\n",
		handle, looping, music_gain());
}

void I_PauseSong(int handle)
{
	(void)handle;
	if (!music_inited)
		return;
	music_paused = 1;
	apply_music_gain();
}

void I_ResumeSong(int handle)
{
	(void)handle;
	if (!music_inited)
		return;
	music_paused = 0;
	apply_music_gain();
}

void I_StopSong(int handle)
{
	(void)handle;
	if (!music_inited)
		return;
	music_stream_stop();
	if (fs_player) {
		fluid_player_stop(fs_player);
		fluid_synth_all_sounds_off(fs_synth, -1);
		fluid_synth_all_notes_off(fs_synth, -1);
	}
	music_paused = 0;
}

void I_UnRegisterSong(int handle)
{
	(void)handle;
	music_stream_stop();
	if (fs_player) {
		fluid_player_stop(fs_player);
		delete_fluid_player(fs_player);
		fs_player = NULL;
	}
	free(registered_midi);
	registered_midi = NULL;
	registered_midi_len = 0;
	music_current_handle = 0;
}

int I_RegisterSong(void *data, int len)
{
	byte *midi = NULL;
	size_t midilen = 0;
	int muslen;

	if (!music_inited || !data)
		return 0;

	muslen = len;
	if (muslen <= 0) {
		const byte *m = (const byte *)data;
		unsigned short scorelength;
		unsigned short scorestart;
		if (m[0] != 'M' || m[1] != 'U' || m[2] != 'S' || m[3] != 0x1A)
			return 0;
		scorelength = (unsigned short)(m[4] | (m[5] << 8));
		scorestart = (unsigned short)(m[6] | (m[7] << 8));
		muslen = (int)scorestart + (int)scorelength;
	}

	free(registered_midi);
	registered_midi = NULL;
	registered_midi_len = 0;

	if (mus2mid_convert((const byte *)data, (size_t)muslen, &midi, &midilen) != 0
	    || !midi || midilen == 0) {
		fprintf(stderr, "I_RegisterSong: mus2mid failed\n");
		return 0;
	}

	registered_midi = midi;
	registered_midi_len = midilen;
	music_current_handle = ++music_handle_gen;
	if (music_current_handle == 0)
		music_current_handle = ++music_handle_gen;
	return music_current_handle;
}
