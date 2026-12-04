// audio.h - the speaker: ES8311 codec on I2S plus its amplifier, and a small synthesiser for
// the ringtones (core.c). Silent and without clocks between sounds, so light sleep goes on;
// while a sound plays the power stays up (power_hold).
#pragma once
#include <stdbool.h>
#include "core.h"

void audio_init(void);   // amplifier off; the codec starts with the first sound
// plays ringtone `tone` at volume `level` (0..10) again and again for `secs` seconds
// (0: once); replaces whatever is playing
void audio_ring(int tone, int level, int secs);
// plays these notes once (copied, at most 512)
void audio_notes(const note_t *notes, int count, int level);
// the Morse key: a tone at hz that audio_key() switches on and off, until audio_stop()
void audio_key_begin(int hz, int level);
void audio_key(bool on);
void audio_stop(void);
bool audio_playing(void);
