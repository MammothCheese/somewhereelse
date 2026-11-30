/* Song engine: plays converted MIDI songs on integer-only synth voices (FM-1 rules: no float, no 64-bit divide). */
#ifndef ENGINE_H
#define ENGINE_H
#include <stdint.h>

typedef struct {                /* one song event, 8 bytes */
    uint32_t tick;
    uint8_t type;               /* 0 note on (a note, b vel)  1 note off  2 CC (a num, b val)  3 bend (a lsb7, b msb7) */
    uint8_t trk, a, b;
} ev_t;

typedef struct {
    const char *name, *style;
    uint32_t spt_q16;           /* samples per tick, Q16 */
    uint32_t spb;               /* samples per beat */
    uint32_t end_tick;
    uint8_t ntr;
    const char *const *tracks;  /* preset name per track */
    uint32_t nev;
    const ev_t *ev;
} song_def_t;

extern const song_def_t SONG_DEFS[];
extern const int SONG_COUNT;

typedef struct {
    uint32_t peak_voices;       /* most voices sounding at once (incl. release tails) */
    uint32_t steals;            /* voices taken from a sounding note */
    uint32_t voice_samples[5];  /* per kind: sub, fm, organ, pluck, drum */
} eng_stats_t;
extern eng_stats_t eng_stats;

void eng_init(void);
int eng_song_start(int idx);                    /* 0 ok, -1 unknown preset/style (from SONG_DEFS) */
int eng_song_play(const song_def_t *def);       /* the same, for a song built anywhere (the composer) */
int eng_render(int16_t *out, uint32_t n);       /* stereo interleaved Q15, n frames (<= 256); 0 when finished */

/* the game's hooks */
int eng_song_play_ovl(const song_def_t *def, const ev_t *ev, uint32_t n, uint32_t mask);   /* tracks (bits) replaced by ev */
void eng_trk_cc(int trk, int num, int val);    /* a track's control (CC), set now */
void eng_live(int trk, int note, int vel);      /* a note from the keys (vel 0 = off), played at the next block */
extern volatile int32_t eng_mute_trk;           /* the song's notes on this track are not started (-1 none) */
extern volatile uint32_t eng_tick;              /* where the song is, in ticks (480 a beat) */
extern volatile int32_t eng_rate, eng_pitch, eng_filter, eng_rev, eng_dly, eng_cho, eng_rev_floor, eng_drive;
extern volatile uint32_t eng_trk_off;
extern volatile int32_t eng_wow;
extern volatile int32_t eng_seek_tick;
extern volatile int32_t eng_loop;
extern volatile int32_t eng_keys_trk;      /* the player's keys' track: never stolen for the song's notes */          /* the song goes round (the mixtape) */
void eng_song_swap(const song_def_t *def, uint32_t rel);
int eng_song_swap_busy(void);   /* a new version of the song playing, from where it is */

#endif
